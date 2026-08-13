#include "server/TcpConnection.h"

#include "platform/SocketOperations.h"
#include "server/Channel.h"
#include "server/EventLoop.h"

#include <array>
#include <cassert>
#include <climits>
#include <iostream>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace webserver::server {

TcpConnection::TcpConnection(
    EventLoop& eventLoop,
    platform::SocketHandle clientSocket,
    const sockaddr_in& peerAddress,
    const std::size_t initialBufferSize)
    : eventLoop_(&eventLoop),
      socket_(std::move(clientSocket)),
      channel_(std::make_unique<Channel>(
          eventLoop,
          socket_.Get())),
      inputBuffer_(initialBufferSize),
      outputBuffer_(initialBufferSize),
      peerAddress_(peerAddress) {
    if (!socket_) {
        throw std::invalid_argument(
            "TcpConnection requires a valid client socket");
    }

    if (initialBufferSize == 0) {
        throw std::invalid_argument(
            "TcpConnection buffer size must be greater than zero");
    }
}

TcpConnection::~TcpConnection() noexcept {
    // Connecting表示尚未加入EventLoop，Disconnected表示已经安全移除。
    assert(
        state_ == State::Connecting ||
        state_ == State::Disconnected);

    assert(!channel_->IsAddedToLoop());
}

void TcpConnection::ConnectEstablished() {
    if (!eventLoop_->IsInLoopThread()) {
        throw std::logic_error(
            "ConnectEstablished must run in the EventLoop thread");
    }

    if (state_ != State::Connecting) {
        throw std::logic_error(
            "ConnectEstablished requires Connecting state");
    }

    if (!messageCallback_) {
        throw std::logic_error(
            "MessageCallback must be set before ConnectEstablished");
    }

    if (!closeCallback_) {
        throw std::logic_error(
            "CloseCallback must be set before ConnectEstablished");
    }

    const std::weak_ptr<TcpConnection> weakConnection =
        weak_from_this();

    if (weakConnection.expired()) {
        throw std::logic_error(
            "TcpConnection must be owned by shared_ptr");
    }

    // 回调不持有长期强引用，避免：
    // TcpConnection → Channel → 回调 → TcpConnection 的引用环。
    channel_->SetReadCallback(
        [weakConnection] {
            if (const auto connection =
                    weakConnection.lock()) {
                connection->HandleRead();
            }
        });

    channel_->SetWriteCallback(
        [weakConnection] {
            if (const auto connection =
                    weakConnection.lock()) {
                connection->HandleWrite();
            }
        });

    channel_->SetCloseCallback(
        [weakConnection] {
            if (const auto connection =
                    weakConnection.lock()) {
                connection->HandleClose();
            }
        });

    channel_->SetErrorCallback(
        [weakConnection] {
            if (const auto connection =
                    weakConnection.lock()) {
                connection->HandleError();
            }
        });

    // epoll_ctl不会在当前调用栈中同步执行Channel回调，
    // 因此成功加入EventLoop后再更新连接状态。
    channel_->EnableReading();
    state_ = State::Connected;
}

void TcpConnection::SetMessageCallback(
    MessageCallback callback) {
    if (state_ != State::Connecting) {
        throw std::logic_error(
            "MessageCallback cannot be changed after connection establishment");
    }

    if (!callback) {
        throw std::invalid_argument(
            "MessageCallback cannot be empty");
    }

    messageCallback_ = std::move(callback);
}

void TcpConnection::SetCloseCallback(
    CloseCallback callback) {
    if (state_ != State::Connecting) {
        throw std::logic_error(
            "CloseCallback cannot be changed after connection establishment");
    }

    if (!callback) {
        throw std::invalid_argument(
            "CloseCallback cannot be empty");
    }

    closeCallback_ = std::move(callback);
}

void TcpConnection::SetWriteCompleteCallback(
    WriteCompleteCallback callback) {
    if (state_ != State::Connecting) {
        throw std::logic_error(
            "WriteCompleteCallback cannot be changed after connection establishment");
    }

    writeCompleteCallback_ = std::move(callback);
}

SOCKET TcpConnection::GetSocket() const noexcept {
    return socket_.Get();
}

const sockaddr_in&
TcpConnection::PeerAddress() const noexcept {
    return peerAddress_;
}

TcpConnection::State
TcpConnection::GetState() const noexcept {
    return state_;
}

bool TcpConnection::IsConnected() const noexcept {
    return state_ == State::Connected;
}

void TcpConnection::HandleRead() {
    if (state_ == State::Disconnected) {
        return;
    }

    std::array<char, 64U * 1024U> receiveBuffer{};

    bool receivedAny = false;
    bool shouldClose = false;

    for (;;) {
        const int received = ::recv(
            socket_.Get(),
            receiveBuffer.data(),
            static_cast<int>(receiveBuffer.size()),
            0);

        if (received > 0) {
            if (state_ == State::Connected) {
                inputBuffer_.Append(
                    receiveBuffer.data(),
                    static_cast<std::size_t>(received));

                receivedAny = true;
            }

            // Disconnecting状态下只排空对端剩余数据，
            // 不再把新数据交给业务层，也不让inputBuffer_继续增长。
            continue;
        }

        if (received == 0) {
            // 对端已经完成发送并发来FIN。
            // 先保留关闭标记，让本轮已收到的数据得到处理。
            shouldClose = true;
            break;
        }

        // recv返回SOCKET_ERROR后必须立即读取错误码。
        const int errorCode =
            platform::GetLastSocketError();

        if (platform::IsWouldBlock(errorCode)) {
            // 非阻塞Socket当前已经没有更多数据。
            // 连接仍然有效，把控制权交还给EventLoop。
            break;
        }

        // 其他错误只关闭当前连接，不让异常终止整个服务器。
        shouldClose = true;
        break;
    }

    if (receivedAny &&
        state_ == State::Connected &&
        messageCallback_) {
        // shared_from_this()保证业务回调执行期间连接存活。
        const TcpConnectionPtr self =
            shared_from_this();

        messageCallback_(self, inputBuffer_);
    }

    if (shouldClose &&
        state_ != State::Disconnected) {
        HandleClose();
    }
}

void TcpConnection::HandleClose() {
    if (state_ == State::Disconnected) {
        return;
    }

    state_ = State::Disconnected;

    // EPOLL_CTL_DEL只移除监控登记，
    // 不销毁Channel，也不关闭Socket。
    channel_->Remove();

    if (closeCallback_) {
        // 保证CloseCallback执行期间当前连接仍然存活。
        const TcpConnectionPtr self =
            shared_from_this();

        closeCallback_(self);
    }
}

void TcpConnection::Send(const std::string_view data) {
    if (!eventLoop_->IsInLoopThread()) {
        throw std::logic_error(
            "TcpConnection::Send must run in the EventLoop thread");
    }

    if (state_ != State::Connected || data.empty()) {
        return;
    }

    std::size_t sentBytes = 0;

    // 只有旧数据已经全部发送时，才允许新数据尝试直接发送。
    // 这样可以保证多次Send调用之间的字节顺序。
    if (outputBuffer_.ReadableBytes() == 0 &&
        !channel_->IsWriting()) {
        const std::size_t firstChunk =
            data.size() > static_cast<std::size_t>(INT_MAX)
                ? static_cast<std::size_t>(INT_MAX)
                : data.size();

        const int result = ::send(
            socket_.Get(),
            data.data(),
            static_cast<int>(firstChunk),
            0);

        if (result > 0) {
            sentBytes = static_cast<std::size_t>(result);
        } else if (result == SOCKET_ERROR) {
            const int errorCode =
                platform::GetLastSocketError();

            if (!platform::IsWouldBlock(errorCode)) {
                // 单个连接发送失败，只关闭该连接。
                HandleClose();
                return;
            }
        } else {
            // 对非空数据发送却返回0，视为连接无法继续发送。
            HandleClose();
            return;
        }
    }

    if (sentBytes < data.size()) {
        outputBuffer_.Append(
            data.data() + sentBytes,
            data.size() - sentBytes);

        // 有剩余数据时才订阅EPOLLOUT。
        if (!channel_->IsWriting()) {
            channel_->EnableWriting();
        }

        return;
    }

    // 本次数据已经全部直接提交给系统发送缓冲区。
    QueueWriteComplete();
}

void TcpConnection::Shutdown() {
    if (!eventLoop_->IsInLoopThread()) {
        throw std::logic_error(
            "TcpConnection::Shutdown must run in the EventLoop thread");
    }

    if (state_ != State::Connected) {
        return;
    }

    state_ = State::Disconnecting;

    // 没有待发送数据时可以立即关闭写方向；
    // 否则由HandleWrite在Buffer清空后执行。
    if (outputBuffer_.ReadableBytes() == 0 &&
        !channel_->IsWriting()) {
        ShutdownWrite();
    }
}

void TcpConnection::HandleWrite() {
    if (state_ == State::Disconnected) {
        return;
    }

    if (!channel_->IsWriting()) {
        return;
    }

    while (outputBuffer_.ReadableBytes() > 0) {
        const std::size_t readableBytes =
            outputBuffer_.ReadableBytes();

        const std::size_t chunkSize =
            readableBytes > static_cast<std::size_t>(INT_MAX)
                ? static_cast<std::size_t>(INT_MAX)
                : readableBytes;

        const int result = ::send(
            socket_.Get(),
            outputBuffer_.Peek(),
            static_cast<int>(chunkSize),
            0);

        if (result > 0) {
            outputBuffer_.Retrieve(
                static_cast<std::size_t>(result));
            continue;
        }

        if (result == SOCKET_ERROR) {
            const int errorCode =
                platform::GetLastSocketError();

            if (platform::IsWouldBlock(errorCode)) {
                // 内核发送缓冲区暂时仍然没有空间，
                // 保持EPOLLOUT订阅，等待下一次通知。
                return;
            }
        }

        // send返回0或出现其他错误时，关闭当前连接。
        HandleClose();
        return;
    }

    // 待发送数据已经清空，不再订阅EPOLLOUT，
    // 防止Socket长期可写导致EventLoop忙循环。
    channel_->DisableWriting();

    QueueWriteComplete();

    if (state_ == State::Disconnecting) {
        ShutdownWrite();
    }
}

void TcpConnection::HandleError() {
    if (state_ == State::Disconnected) {
        return;
    }

    int socketError = 0;
    int optionLength =
        static_cast<int>(sizeof(socketError));

    if (::getsockopt(
            socket_.Get(),
            SOL_SOCKET,
            SO_ERROR,
            reinterpret_cast<char*>(&socketError),
            &optionLength) == SOCKET_ERROR) {
        socketError = platform::GetLastSocketError();
    }

    if (socketError != 0) {
        const std::error_code error(
            socketError,
            std::system_category());

        // 异步日志模块尚未实现，当前只在错误路径同步输出。
        std::cerr
            << "[ERROR] Client socket error: "
            << error.message()
            << " ("
            << socketError
            << ")\n";
    }

    HandleClose();
}

void TcpConnection::ShutdownWrite() {
    if (state_ != State::Disconnecting) {
        return;
    }

    if (::shutdown(socket_.Get(), SD_SEND) ==
        SOCKET_ERROR) {
        const int errorCode =
            platform::GetLastSocketError();

        // shutdown失败说明无法继续执行预期的半关闭流程。
        // 错误只影响当前连接。
        if (errorCode != WSAENOTCONN &&
            errorCode != WSAESHUTDOWN) {
            const std::error_code error(
                errorCode,
                std::system_category());

            std::cerr
                << "[ERROR] shutdown(SD_SEND) failed: "
                << error.message()
                << " ("
                << errorCode
                << ")\n";
        }

        HandleClose();
    }

    // shutdown成功后仍保持读事件，
    // 等待对端发送剩余数据并最终返回recv == 0。
}

void TcpConnection::QueueWriteComplete() {
    if (!writeCompleteCallback_) {
        return;
    }

    const std::weak_ptr<TcpConnection> weakConnection =
        weak_from_this();

    eventLoop_->QueueInLoop(
        [weakConnection] {
            if (const auto connection =
                    weakConnection.lock()) {
                if (connection->writeCompleteCallback_) {
                    connection->writeCompleteCallback_(
                        connection);
                }
            }
        });
}

}  // namespace webserver::server
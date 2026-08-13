#include "server/Acceptor.h"

#include "platform/SocketOperations.h"
#include "server/Channel.h"
#include "server/EventLoop.h"
#include "server/ServerConfig.h"

#include <exception>
#include <stdexcept>
#include <system_error>
#include <utility>
#include <ws2tcpip.h>

namespace webserver::server {

namespace {

// 创建已经绑定本地地址、但尚未调用listen()的非阻塞Socket。
platform::SocketHandle CreateBoundListenSocket(
    const ServerConfig& config) {
    if (config.listenBacklog <= 0) {
        throw std::invalid_argument(
            "listenBacklog must be greater than zero");
    }

    platform::SocketHandle listenSocket(
        ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));

    if (!listenSocket) {
        platform::ThrowSocketError("socket failed");
    }

    const BOOL reuseAddress = TRUE;
    if (::setsockopt(
            listenSocket.Get(),
            SOL_SOCKET,
            SO_REUSEADDR,
            reinterpret_cast<const char*>(&reuseAddress),
            static_cast<int>(sizeof(reuseAddress))) == SOCKET_ERROR) {
        platform::ThrowSocketError(
            "setsockopt(SO_REUSEADDR) failed");
    }

    // Reactor要求监听Socket不能阻塞EventLoop线程。
    platform::SetNonBlocking(listenSocket.Get());

    sockaddr_in listenAddress{};
    listenAddress.sin_family = AF_INET;
    listenAddress.sin_port = ::htons(config.port);

    const int addressResult = ::InetPtonA(
        AF_INET,
        config.listenAddress.c_str(),
        &listenAddress.sin_addr);

    if (addressResult == 0) {
        throw std::invalid_argument(
            "Invalid IPv4 listen address: " +
            config.listenAddress);
    }

    if (addressResult == -1) {
        platform::ThrowSocketError("InetPtonA failed");
    }

    if (::bind(
            listenSocket.Get(),
            reinterpret_cast<const sockaddr*>(&listenAddress),
            static_cast<int>(sizeof(listenAddress))) ==
        SOCKET_ERROR) {
        platform::ThrowSocketError("bind failed");
    }

    return listenSocket;
}

}  // namespace

Acceptor::Acceptor(
    EventLoop& eventLoop,
    const ServerConfig& config)
    : eventLoop_(&eventLoop),
      listenSocket_(CreateBoundListenSocket(config)),
      acceptChannel_(std::make_unique<Channel>(
          eventLoop,
          listenSocket_.Get())),
      listenBacklog_(config.listenBacklog) {
    // Channel只负责通知事件，真正的accept逻辑属于Acceptor。
    acceptChannel_->SetReadCallback(
        [this] {
            HandleRead();
        });
}

Acceptor::~Acceptor() noexcept {
    if (!acceptChannel_) {
        return;
    }

    try {
        // Remove同时清除订阅并执行必要的EPOLL_CTL_DEL。
        acceptChannel_->Remove();
    } catch (...) {
        // 不能继续销毁仍登记在EventLoop中的Channel，
        // 也不能让异常逃出析构函数。
        std::terminate();
    }
}

void Acceptor::SetNewConnectionCallback(
    NewConnectionCallback callback) {
    if (listening_) {
        throw std::logic_error(
            "Cannot replace connection callback after Listen");
    }

    if (!callback) {
        throw std::invalid_argument(
            "New connection callback cannot be empty");
    }

    newConnectionCallback_ = std::move(callback);
}

void Acceptor::Listen() {
    if (listening_) {
        throw std::logic_error(
            "Acceptor::Listen cannot be called twice");
    }

    if (!newConnectionCallback_) {
        throw std::logic_error(
            "New connection callback must be set before Listen");
    }

    if (::listen(
            listenSocket_.Get(),
            listenBacklog_) == SOCKET_ERROR) {
        platform::ThrowSocketError("listen failed");
    }

    // listen()成功后，操作系统中的Socket已经进入监听状态。
    listening_ = true;

    // 订阅监听Socket的读事件。
    // 新连接进入完成队列后，wepoll会返回EPOLLIN。
    acceptChannel_->EnableReading();
}

bool Acceptor::IsListening() const noexcept {
    return listening_;
}

void Acceptor::HandleRead() {
    if (!listening_) {
        throw std::logic_error(
            "Acceptor received an event before Listen");
    }

    for (;;) {
        sockaddr_in clientAddress{};
        int addressLength =
            static_cast<int>(sizeof(clientAddress));

        const SOCKET acceptedSocket = ::accept(
            listenSocket_.Get(),
            reinterpret_cast<sockaddr*>(&clientAddress),
            &addressLength);

        if (acceptedSocket == INVALID_SOCKET) {
            // 失败后立即保存错误码，防止被后续系统调用覆盖。
            const int errorCode =
                platform::GetLastSocketError();

            if (platform::IsWouldBlock(errorCode)) {
                // 当前完成连接队列已经取空。
                // 监听Socket仍然正常，结束本轮处理即可。
                break;
            }

            if (errorCode == WSAECONNRESET) {
                // 某个等待接收的客户端提前重置了连接。
                // 这不影响监听Socket，继续接收其他客户端。
                continue;
            }

            throw std::system_error(
                errorCode,
                std::system_category(),
                "accept failed");
        }

        // accept成功后立即交给RAII对象，确保后续任何异常
        // 都不会导致客户端Socket泄漏。
        platform::SocketHandle clientSocket(
            acceptedSocket);

        // 不依赖accept是否继承监听Socket的非阻塞属性，
        // 对每一个客户端Socket都进行显式设置。
        platform::SetNonBlocking(clientSocket.Get());

        // 通过移动把客户端Socket所有权交给上层。
        newConnectionCallback_(
            std::move(clientSocket),
            clientAddress);
    }
}

}  // namespace webserver::server
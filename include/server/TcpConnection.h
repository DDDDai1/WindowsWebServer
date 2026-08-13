#pragma once

#include "platform/SocketHandle.h"
#include "server/Buffer.h"

#include <cstddef>
#include <functional>
#include <memory>
#include <string_view>
#include <winsock2.h>

namespace webserver::server {

class Channel;
class EventLoop;
class TcpConnection;

using TcpConnectionPtr = std::shared_ptr<TcpConnection>;

// 表示一条已经由accept()建立的TCP客户端连接。
// 负责非阻塞收发、输入输出缓冲以及连接生命周期管理。
class TcpConnection final
    : public std::enable_shared_from_this<TcpConnection> {
public:
    enum class State {
        Connecting,
        Connected,
        Disconnecting,
        Disconnected
    };

    // 收到数据后的上层回调。
    // 上层通过Buffer读取并消费已经接收的数据。
    using MessageCallback = std::function<void(
        const TcpConnectionPtr& connection,
        Buffer& inputBuffer)>;

    // 连接关闭后的上层回调。
    // 上层通常在这里安排从连接表中延迟删除该连接。
    using CloseCallback = std::function<void(
        const TcpConnectionPtr& connection)>;

    // outputBuffer_中的数据全部发送完成后调用。
    using WriteCompleteCallback = std::function<void(
        const TcpConnectionPtr& connection)>;

    TcpConnection(
        EventLoop& eventLoop,
        platform::SocketHandle clientSocket,
        const sockaddr_in& peerAddress,
        std::size_t initialBufferSize);

    ~TcpConnection() noexcept;

    TcpConnection(const TcpConnection&) = delete;
    TcpConnection& operator=(const TcpConnection&) = delete;
    TcpConnection(TcpConnection&&) = delete;
    TcpConnection& operator=(TcpConnection&&) = delete;

    // 必须在对象由shared_ptr管理后调用。
    // 安装Channel回调、切换到Connected状态并订阅读事件。
    void ConnectEstablished();

    // 发送数据。无法立即发送完的数据将保存到outputBuffer_。
    void Send(std::string_view data);

    // 请求平滑关闭写方向。
    // 若仍有待发送数据，会等待outputBuffer_清空后再shutdown。
    void Shutdown();

    void SetMessageCallback(MessageCallback callback);
    void SetCloseCallback(CloseCallback callback);
    void SetWriteCompleteCallback(
        WriteCompleteCallback callback);

    [[nodiscard]] SOCKET GetSocket() const noexcept;
    [[nodiscard]] const sockaddr_in& PeerAddress() const noexcept;
    [[nodiscard]] State GetState() const noexcept;
    [[nodiscard]] bool IsConnected() const noexcept;

private:
    // ─── Channel事件处理 ───

    // 循环recv，直到WSAEWOULDBLOCK、对端关闭或发生错误。
    void HandleRead();

    // outputBuffer_可写时继续发送剩余数据。
    void HandleWrite();

    // 处理正常关闭或不可恢复的Socket错误。
    void HandleClose();

    // 查询并处理Socket错误。
    void HandleError();

    // 执行shutdown(socket, SD_SEND)，关闭本地写方向。
    void ShutdownWrite();

    // 将发送完成通知推迟到当前事件批次结束后执行。
    void QueueWriteComplete();

    EventLoop* eventLoop_{nullptr};

    // 必须声明在channel_之前，使析构时Channel先销毁、
    // 客户端Socket后关闭。
    platform::SocketHandle socket_;

    // Channel不拥有Socket，由TcpConnection独占。
    std::unique_ptr<Channel> channel_;

    // 已接收但尚未被上层消费的数据。
    Buffer inputBuffer_;

    // 尚未成功提交给系统发送缓冲区的数据。
    Buffer outputBuffer_;

    // 客户端IPv4地址和端口的副本。
    sockaddr_in peerAddress_{};

    State state_{State::Connecting};

    MessageCallback messageCallback_;
    CloseCallback closeCallback_;
    WriteCompleteCallback writeCompleteCallback_;
};

}  // namespace webserver::server
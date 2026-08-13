#pragma once

#include "platform/SocketHandle.h"

#include <functional>
#include <memory>
#include <winsock2.h>

namespace webserver::server {

    class Channel;
    class EventLoop;
    struct ServerConfig;

    // 监听器：负责创建监听Socket，并在监听Socket可读时接收新连接。
    // Acceptor只负责“接收并移交连接”，不负责客户端数据收发和HTTP处理。
    class Acceptor final {
    public:
        // 新连接回调：
        // SocketHandle按值传递，表示客户端Socket的所有权会移交给回调接收者。
        // sockaddr_in保存客户端的IPv4地址和端口。
        using NewConnectionCallback = std::function<void(
            platform::SocketHandle clientSocket,
            const sockaddr_in& clientAddress)>;

        Acceptor(EventLoop& eventLoop, const ServerConfig& config);
        ~Acceptor() noexcept;

        Acceptor(const Acceptor&) = delete;
        Acceptor& operator=(const Acceptor&) = delete;
        Acceptor(Acceptor&&) = delete;
        Acceptor& operator=(Acceptor&&) = delete;

        // 设置新连接到达时需要通知的上层函数。
        void SetNewConnectionCallback(NewConnectionCallback callback);

        // 开始监听，并让Channel订阅读事件。
        void Listen();

        [[nodiscard]] bool IsListening() const noexcept;

    private:
        // ─── 监听Socket的读事件处理 ───

        // 当监听Socket出现EPOLLIN时，由Channel调用。
        // 函数内部会循环accept，直到返回WSAEWOULDBLOCK。
        void HandleRead();

        // Acceptor只使用EventLoop，不拥有它。
        EventLoop* eventLoop_{nullptr};

        // 独占监听Socket，Acceptor析构时自动调用closesocket。
        platform::SocketHandle listenSocket_;

        // 独占监听Socket对应的Channel。
        // 使用unique_ptr保证Channel地址稳定。
        std::unique_ptr<Channel> acceptChannel_;

        // listen()使用的连接等待队列参数。
        int listenBacklog_{SOMAXCONN};

        // 保存上层提供的新连接处理函数。
        NewConnectionCallback newConnectionCallback_;

        // 防止Listen被重复调用，同时表示当前是否已经开始监听。
        bool listening_{false};
    };

}  // namespace webserver::server
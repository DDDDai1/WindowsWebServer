#include "http/HttpSession.h"
#include "http/StaticFileService.h"
#include "platform/SocketHandle.h"
#include "platform/WinSockRuntime.h"
#include "server/Acceptor.h"
#include "server/Buffer.h"
#include "server/EventLoop.h"
#include "server/ServerConfig.h"
#include "server/TcpConnection.h"

#include <ws2tcpip.h>

#include <exception>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace {

using webserver::http::HttpSession;
using webserver::http::StaticFileService;
using webserver::platform::SocketHandle;
using webserver::server::Buffer;
using webserver::server::TcpConnection;
using webserver::server::TcpConnectionPtr;

using ConnectionMap =
    std::unordered_map<SOCKET, TcpConnectionPtr>;

// ─── 输出新连接的客户端地址 ───

void PrintAcceptedClient(
    const SOCKET socket,
    const sockaddr_in& clientAddress) {

    char addressText[INET_ADDRSTRLEN]{};

    const char* convertedAddress =
        ::InetNtopA(
            AF_INET,
            &clientAddress.sin_addr,
            addressText,
            sizeof(addressText));

    std::cout
        << "[INFO] Accepted client "
        << (convertedAddress != nullptr
                ? convertedAddress
                : "<unknown>")
        << ':'
        << ::ntohs(clientAddress.sin_port)
        << ", socket="
        << socket
        << '\n';
}

}  // namespace

int main() {
    try {
        // Winsock必须最早构造、最晚析构，
        // 保证全部Socket操作都发生在Winsock有效期内。
        webserver::platform::WinSockRuntime winSockRuntime;

        const webserver::server::ServerConfig config{};

        // StaticFileService被所有HttpSession借用。
        // 它必须在ConnectionMap之前构造，
        // 这样才能在所有连接和Session销毁之后再析构。
        StaticFileService staticFileService(
            config.resourceDirectory,
            config.maximumStaticFileBytes);

        // EventLoop必须比Acceptor和TcpConnection活得更久。
        webserver::server::EventLoop eventLoop;

        // 当前由main保存全部活动连接。
        // 后续实现TcpServer后，连接表会迁移到TcpServer中。
        ConnectionMap connections;

        webserver::server::Acceptor acceptor(
            eventLoop,
            config);

        // ─── 新连接建立回调 ───

        acceptor.SetNewConnectionCallback(
            [&](SocketHandle clientSocket,
                const sockaddr_in& clientAddress) {

                const SOCKET socket =
                    clientSocket.Get();

                PrintAcceptedClient(
                    socket,
                    clientAddress);

                // TcpConnection取得客户端Socket所有权。
                auto connection =
                    std::make_shared<TcpConnection>(
                        eventLoop,
                        std::move(clientSocket),
                        clientAddress,
                        config.initialBufferSize);

                // 每条TCP连接都拥有独立的HTTP解析状态。
                // Session借用服务器级StaticFileService。
                auto session =
                    std::make_shared<HttpSession>(
                        staticFileService,
                        config.maximumRequestBytes);

                // ─── 安装HTTP消息回调 ───

                connection->SetMessageCallback(
                    [session](
                        const TcpConnectionPtr&
                            currentConnection,
                        Buffer& inputBuffer) {

                        // session按值捕获，保证消息回调存在期间
                        // HttpSession及其Parser始终有效。
                        session->OnMessage(
                            currentConnection,
                            inputBuffer);
                    });

                // ─── 安装连接关闭回调 ───

                connection->SetCloseCallback(
                    [&eventLoop, &connections](
                        const TcpConnectionPtr&
                            closedConnection) {

                        const SOCKET closedSocket =
                            closedConnection->GetSocket();

                        // 延迟任务不应该强制延长连接生命周期，
                        // 因此这里只捕获weak_ptr。
                        const std::weak_ptr<TcpConnection>
                            weakConnection =
                                closedConnection;

                        // 当前仍可能处于Channel::HandleEvent()
                        // 的调用栈中，因此把连接表删除操作推迟到
                        // 本轮事件处理结束之后。
                        eventLoop.QueueInLoop(
                            [&connections,
                             closedSocket,
                             weakConnection] {

                                const auto connection =
                                    weakConnection.lock();

                                const auto iterator =
                                    connections.find(
                                        closedSocket);

                                // 同时比较Socket和对象身份，
                                // 防止Socket编号被系统重用后
                                // 错误删除另一条新连接。
                                if (connection &&
                                    iterator !=
                                        connections.end() &&
                                    iterator->second ==
                                        connection) {

                                    connections.erase(
                                        iterator);

                                    std::cout
                                        << "[INFO] Closed socket="
                                        << closedSocket
                                        << '\n';
                                }
                            });
                    });

                // ─── 将连接加入所有权容器 ───

                const auto [iterator, inserted] =
                    connections.emplace(
                        socket,
                        connection);

                if (!inserted) {
                    throw std::logic_error(
                        "Duplicate client socket "
                        "in connection map");
                }

                try {
                    // 必须先让shared_ptr进入连接表，
                    // 再调用依赖shared_from_this()的初始化函数。
                    connection->ConnectEstablished();
                } catch (...) {
                    // 初始化失败时撤销连接表登记，
                    // 随后由RAII自动释放Connection和Socket。
                    connections.erase(iterator);
                    throw;
                }
            });

        // ─── 启动监听和事件循环 ───

        acceptor.Listen();

        std::cout
            << "[INFO] Windows Web Server Phase 3\n"
            << "[INFO] Listening on http://"
            << config.listenAddress
            << ':'
            << config.port
            << "/\n"
            << "[INFO] Static resource root: "
            << staticFileService.ResourceRoot().string()
            << '\n'
            << "[INFO] Waiting for HTTP requests\n";

        eventLoop.Loop();

        // TODO Phase 4:
        // 将耗时业务和静态文件读取交给工作线程池，
        // EventLoop只负责非阻塞网络I/O。
    } catch (const std::exception& error) {
        std::cerr
            << "[FATAL] "
            << error.what()
            << '\n';

        return 1;
    }

    return 0;
}
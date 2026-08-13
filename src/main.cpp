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
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace {

using webserver::platform::SocketHandle;
using webserver::server::Buffer;
using webserver::server::TcpConnection;
using webserver::server::TcpConnectionPtr;

using ConnectionMap =
    std::unordered_map<SOCKET, TcpConnectionPtr>;

std::string BuildResponse(
    const std::string_view status,
    const std::string_view body) {
    std::ostringstream response;

    response
        << "HTTP/1.1 "
        << status
        << "\r\n"
        << "Content-Type: text/html; charset=utf-8\r\n"
        << "Content-Length: "
        << body.size()
        << "\r\n"
        << "Connection: close\r\n"
        << "Server: WindowsWebServer-Phase2.4\r\n"
        << "\r\n"
        << body;

    return response.str();
}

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
        // Winsock必须比所有Socket资源更早构造、更晚析构。
        webserver::platform::WinSockRuntime winSockRuntime;

        const webserver::server::ServerConfig config{};

        // EventLoop必须比Acceptor和TcpConnection活得更久。
        webserver::server::EventLoop eventLoop;

        // 暂时由main保存所有活动连接。
        // 后续实现TcpServer后，连接表将迁移到TcpServer中。
        ConnectionMap connections;

        webserver::server::Acceptor acceptor(
            eventLoop,
            config);

        acceptor.SetNewConnectionCallback(
            [&](SocketHandle clientSocket,
                const sockaddr_in& clientAddress) {
                const SOCKET socket =
                    clientSocket.Get();

                PrintAcceptedClient(
                    socket,
                    clientAddress);

                auto connection =
                    std::make_shared<TcpConnection>(
                        eventLoop,
                        std::move(clientSocket),
                        clientAddress,
                        config.initialBufferSize);

                connection->SetMessageCallback(
                    [maximumRequestBytes =
                         config.maximumRequestBytes](
                        const TcpConnectionPtr& currentConnection,
                        Buffer& inputBuffer) {
                        if (inputBuffer.ReadableBytes() >
                            maximumRequestBytes) {
                            constexpr std::string_view body =
                                "<!doctype html>"
                                "<html lang=\"zh-CN\">"
                                "<body>"
                                "<h1>413 Payload Too Large</h1>"
                                "</body>"
                                "</html>";

                            // 当前阶段不保留超限请求。
                            inputBuffer.RetrieveAll();

                            currentConnection->Send(
                                BuildResponse(
                                    "413 Payload Too Large",
                                    body));

                            currentConnection->Shutdown();
                            return;
                        }

                        // TCP是字节流，一次recv不保证得到完整请求头。
                        // 请求头尚不完整时保留Buffer，等待后续数据。
                        if (inputBuffer.FindHeaderEnd() ==
                            nullptr) {
                            return;
                        }

                        constexpr std::string_view body =
                            "<!doctype html>"
                            "<html lang=\"zh-CN\">"
                            "<head>"
                            "<meta charset=\"utf-8\">"
                            "<title>Windows Web Server</title>"
                            "</head>"
                            "<body>"
                            "<h1>Hello from Reactor</h1>"
                            "<p>Phase 2.4: TcpConnection "
                            "non-blocking I/O works.</p>"
                            "</body>"
                            "</html>";

                        // Phase 2.4只处理一份请求，
                        // 暂不解析方法、路径和HTTP长连接。
                        inputBuffer.RetrieveAll();

                        currentConnection->Send(
                            BuildResponse("200 OK", body));

                        // 响应发送完成后关闭本地写方向。
                        currentConnection->Shutdown();
                    });

                connection->SetCloseCallback(
                    [&eventLoop, &connections](
                        const TcpConnectionPtr&
                            closedConnection) {
                        const SOCKET closedSocket =
                            closedConnection->GetSocket();

                        // 排队任务不应该强制延长连接生命周期。
                        const std::weak_ptr<TcpConnection>
                            weakConnection =
                                closedConnection;

                        // 当前仍处于Channel事件调用栈中，
                        // 把连接表删除延迟到本轮事件结束后。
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
                                // 防止错误删除其他连接。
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

                const auto [iterator, inserted] =
                    connections.emplace(
                        socket,
                        connection);

                if (!inserted) {
                    throw std::logic_error(
                        "Duplicate client socket in connection map");
                }

                try {
                    // 必须在shared_ptr已经进入连接表后，
                    // 才能安装weak_ptr回调并订阅EPOLLIN。
                    connection->ConnectEstablished();
                } catch (...) {
                    connections.erase(iterator);
                    throw;
                }
            });

        acceptor.Listen();

        std::cout
            << "[INFO] Windows Web Server Phase 2.4\n"
            << "[INFO] Listening on http://"
            << config.listenAddress
            << ':'
            << config.port
            << "/\n"
            << "[INFO] Waiting for HTTP requests\n";

        eventLoop.Loop();
    } catch (const std::exception& error) {
        std::cerr
            << "[FATAL] "
            << error.what()
            << '\n';

        return 1;
    }

    return 0;
}
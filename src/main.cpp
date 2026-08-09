#include "platform/SocketHandle.h"
#include "platform/WinSockRuntime.h"
#include "server/EventLoop.h"
#include "server/Buffer.h"
#include "server/ServerConfig.h"

#include <ws2tcpip.h>

#include <array>
#include <climits>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

using webserver::platform::SocketHandle;
using webserver::server::Buffer;
using webserver::server::ServerConfig;

[[noreturn]] void ThrowSocketError(const std::string_view operation) {
    std::ostringstream message;
    message << operation << " failed, WSA error=" << ::WSAGetLastError();
    throw std::runtime_error(message.str());
}

SocketHandle CreateListenSocket(const ServerConfig& config) {
    //AF_INET → IPv4、SOCK_STREAM → 字节流 socket、IPPROTO_TCP → TCP 协议
    SocketHandle listenSocket(::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    if (!listenSocket) {
        ThrowSocketError("socket");
    }

    const BOOL reuseAddress = TRUE;
    if (::setsockopt(listenSocket.Get(), SOL_SOCKET, SO_REUSEADDR,
                     reinterpret_cast<const char*>(&reuseAddress),
                     static_cast<int>(sizeof(reuseAddress))) == SOCKET_ERROR) {
        ThrowSocketError("setsockopt(SO_REUSEADDR)");
    }

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = ::htons(config.port);

    if (::InetPtonA(AF_INET, config.listenAddress.c_str(), &address.sin_addr) != 1) {
        throw std::runtime_error("Invalid listen address: " + config.listenAddress);
    }

    if (::bind(listenSocket.Get(), reinterpret_cast<const sockaddr*>(&address),
               static_cast<int>(sizeof(address))) == SOCKET_ERROR) {
        ThrowSocketError("bind");
    }

    if (::listen(listenSocket.Get(), config.listenBacklog) == SOCKET_ERROR) {
        ThrowSocketError("listen");
    }

    return listenSocket;
}

bool SendAll(const SOCKET socket, const std::string_view payload) {
    std::size_t sentBytes = 0;
    while (sentBytes < payload.size()) {
        const auto remaining = payload.size() - sentBytes;
        const int chunkSize = remaining > static_cast<std::size_t>(INT_MAX)
                                  ? INT_MAX
                                  : static_cast<int>(remaining);
        const int result = ::send(socket, payload.data() + sentBytes, chunkSize, 0);
        if (result == SOCKET_ERROR || result == 0) {
            return false;
        }
        sentBytes += static_cast<std::size_t>(result);
    }
    return true;
}

std::string BuildResponse(const std::string_view status,
                          const std::string_view body) {
    std::ostringstream response;
    response << "HTTP/1.1 " << status << "\r\n"
             << "Content-Type: text/html; charset=utf-8\r\n"
             << "Content-Length: " << body.size() << "\r\n"
             << "Connection: close\r\n"
             << "Server: WindowsWebServer-Phase1\r\n"
             << "\r\n"
             << body;
    return response.str();
}

void HandleClient(const SOCKET socket, const ServerConfig& config) {
    Buffer request(config.initialBufferSize);
    std::array<char, 4096> receiveBuffer{};

    while (request.FindHeaderEnd() == nullptr) {
        const int received = ::recv(socket, receiveBuffer.data(),
                                    static_cast<int>(receiveBuffer.size()), 0);
        if (received == 0) {
            return;
        }
        if (received == SOCKET_ERROR) {
            std::cerr << "[ERROR] recv failed, WSA error=" << ::WSAGetLastError() << '\n';
            return;
        }

        request.Append(receiveBuffer.data(), static_cast<std::size_t>(received));
        if (request.ReadableBytes() > config.maximumRequestBytes) {
            constexpr std::string_view body =
                "<!doctype html><html><body><h1>413 Payload Too Large</h1></body></html>";
            SendAll(socket, BuildResponse("413 Payload Too Large", body));
            return;
        }
    }

    // 阶段 1 只验证基础通信。完整 HTTP 状态机将在阶段 3 实现。
    constexpr std::string_view body = R"html(<!doctype html>
<html lang="zh-CN">
<head><meta charset="utf-8"><title>Windows Web Server</title></head>
<body>
  <h1>Hello from Windows Web Server</h1>
  <p>阶段 1：Winsock、RAII、Buffer 与基础 HTTP 通信已运行。</p>
</body>
</html>
)html";

    if (!SendAll(socket, BuildResponse("200 OK", body))) {
        std::cerr << "[ERROR] send failed, WSA error=" << ::WSAGetLastError() << '\n';
    }
}

}  // namespace

int main() {
    try {
        // 必须先初始化 Winsock，且最后销毁，使所有 SocketHandle 的生命周期被覆盖。
        webserver::platform::WinSockRuntime winSockRuntime;
        {
            // Phase 2.2 冒烟测试：
            // EventLoop 构造时创建 EpollHandle，析构时验证没有残留 Channel。
            webserver::server::EventLoop eventLoop;

            std::cout
                << "[INFO] EventLoop construction smoke test passed\n";
        }


        // EventLoop 将长期持有 EpollHandle，届时删除上面的临时冒烟测试。
        const ServerConfig config{};
        SocketHandle listenSocket = CreateListenSocket(config);

        std::cout << "[INFO] Windows Web Server Phase 1\n"
                  << "[INFO] Listening on http://" << config.listenAddress << ':'
                  << config.port << "/\n"
                  << "[INFO] Press Ctrl+C to stop\n";

        for (;;) {
            sockaddr_in clientAddress{};
            int addressLength = static_cast<int>(sizeof(clientAddress));
            SocketHandle clientSocket(::accept(
                listenSocket.Get(), reinterpret_cast<sockaddr*>(&clientAddress), &addressLength));

            if (!clientSocket) {
                std::cerr << "[ERROR] accept failed, WSA error=" << ::WSAGetLastError() << '\n';
                continue;
            }

            char addressText[INET_ADDRSTRLEN]{};
            ::InetNtopA(AF_INET, &clientAddress.sin_addr, addressText,
                        static_cast<DWORD>(sizeof(addressText)));
            std::cout << "[INFO] Accepted " << addressText << ':'
                      << ::ntohs(clientAddress.sin_port) << '\n';

            HandleClient(clientSocket.Get(), config);
            // clientSocket 离开作用域后自动 closesocket。
        }
    } catch (const std::exception& error) {
        std::cerr << "[FATAL] " << error.what() << '\n';
        return 1;
    }
}

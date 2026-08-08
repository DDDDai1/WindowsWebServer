#pragma once

#include <winsock2.h>

#include <utility>

namespace webserver::platform {

// 独占 SOCKET 的 RAII 封装，防止异常路径泄漏或重复关闭。
class SocketHandle final {
public:
    SocketHandle() noexcept = default;

    explicit SocketHandle(const SOCKET socket) noexcept
        : socket_(socket) {
    }

    ~SocketHandle() noexcept {
        Reset();
    }

    SocketHandle(const SocketHandle&) = delete;
    SocketHandle& operator=(const SocketHandle&) = delete;

    SocketHandle(SocketHandle&& other) noexcept
        : socket_(other.Release()) {
    }

    SocketHandle& operator=(SocketHandle&& other) noexcept {
        if (this != &other) {
            Reset(other.Release());
        }
        return *this;
    }

    [[nodiscard]] SOCKET Get() const noexcept {
        return socket_;
    }

    [[nodiscard]] bool IsValid() const noexcept {
        return socket_ != INVALID_SOCKET;
    }

    explicit operator bool() const noexcept {
        return IsValid();
    }

    SOCKET Release() noexcept {
        return std::exchange(socket_, INVALID_SOCKET);
    }

    void Reset(const SOCKET replacement = INVALID_SOCKET) noexcept {
        if (socket_ != INVALID_SOCKET) {
            // Windows socket 必须使用 closesocket，不能使用标准 close。
            ::closesocket(socket_);
        }
        socket_ = replacement;
    }

private:
    SOCKET socket_{INVALID_SOCKET};
};

}  // namespace webserver::platform

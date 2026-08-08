#pragma once

#include <winsock2.h>

#include <utility>

namespace webserver::platform {

// 独占 SOCKET 的 RAII 封装，防止异常路径泄漏或重复关闭。
class SocketHandle final {
public:
    //让编译器生成一个不会抛异常的默认构造函数，用于创建一个空的/未初始化的 Socket 句柄
    SocketHandle() noexcept = default;

    //含参构造
    explicit SocketHandle(const SOCKET socket) noexcept
        : socket_(socket) {
    }

    //析构 调用Reset()方法
    ~SocketHandle() noexcept {
        Reset();
    }

    //不可复制
    SocketHandle(const SocketHandle&) = delete;
    SocketHandle& operator=(const SocketHandle&) = delete;

    //可以移动
    SocketHandle(SocketHandle&& other) noexcept
        : socket_(other.Release()) {
    }
    SocketHandle& operator=(SocketHandle&& other) noexcept {
        if (this != &other) {
            Reset(other.Release());
        }
        return *this;
    }

    //Get() 借出句柄，让系统函数调用
    //[[nodiscard]] 是 C++17 引入的属性标记，意思是："这个函数的返回值不能被忽略"。
    [[nodiscard]] SOCKET Get() const noexcept {
        return socket_;
    }

    [[nodiscard]] bool IsValid() const noexcept {
        return socket_ != INVALID_SOCKET;
    }

    explicit operator bool() const noexcept {
        return IsValid();
    }

    //Release() 把所有权交出去
    SOCKET Release() noexcept {
        return std::exchange(socket_, INVALID_SOCKET);
    }

    //Reset() 关闭当前socket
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

#pragma once

#include <winsock2.h>

#include <string_view>

namespace webserver::platform {

    // 获取当前线程最近一次 Winsock 错误码。
    [[nodiscard]] int GetLastSocketError() noexcept;

    // 判断错误是否只是“当前操作暂时无法完成”。
    [[nodiscard]] bool IsWouldBlock(int errorCode) noexcept;

    // 使用最近一次 WSA 错误构造并抛出 std::system_error。
    [[noreturn]] void ThrowSocketError(std::string_view operation);

    // 将 socket 设置为非阻塞模式。
    // 该函数不取得 socket 所有权，也不会关闭 socket。
    void SetNonBlocking(SOCKET socket);

}  // namespace webserver::platform
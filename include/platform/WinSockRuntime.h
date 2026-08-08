#pragma once

#include <winsock2.h>

namespace webserver::platform {

// 进程级 Winsock 生命周期守卫。实例构造成功后才允许创建 socket。
class WinSockRuntime final {
public:
    WinSockRuntime();
    ~WinSockRuntime() noexcept;

    WinSockRuntime(const WinSockRuntime&) = delete;
    WinSockRuntime& operator=(const WinSockRuntime&) = delete;
    WinSockRuntime(WinSockRuntime&&) = delete;
    WinSockRuntime& operator=(WinSockRuntime&&) = delete;
};

}  // namespace webserver::platform

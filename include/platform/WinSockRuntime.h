#pragma once

#include <winsock2.h>

namespace webserver::platform {

// 进程级 Winsock 生命周期守卫。实例构造成功后才允许创建 socket。
class WinSockRuntime final {
public:
    WinSockRuntime();
    ~WinSockRuntime() noexcept;

    //将拷贝构造函数显式删除
    WinSockRuntime(const WinSockRuntime&) = delete;
    //将拷贝赋值运算符显式删除。
    WinSockRuntime& operator=(const WinSockRuntime&) = delete;
    //两者共同造成禁止复制

    //移动构造函数
    WinSockRuntime(WinSockRuntime&&) = delete;
    //移动赋值运算符
    WinSockRuntime& operator=(WinSockRuntime&&) = delete;
    //两者共同造成禁止移动
};

}  // namespace webserver::platform

//在Windows 中，调用socket()前必须先执行：WSAStartup(...)，程序结束时执行：WSACleanup()
//为什么封装成WinSockRuntime.h和WinSockRuntime.cpp类呢
//可以直接在 main() 中这样写：
//WSAStartup(...);
// 很多业务代码
//WSACleanup();
//问题是中间任何地方发生异常，都可能提前离开 main()：
//WSAStartup 成功
//→ 创建 socket 失败
//  → 抛出异常
//    → 跳过正常流程
//      → 可能忘记 WSACleanup
//因此使用 RAII：WinSockRuntime winSockRuntime;
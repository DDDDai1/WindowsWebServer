#pragma once

#include <wepoll.h>

namespace webserver::platform {

    // wepoll epoll HANDLE 的独占式 RAII 封装。
    //
    // 注意：epoll HANDLE 不是 SOCKET，必须使用 epoll_close() 释放。
    class EpollHandle final {
    public:
        // 创建一个新的 wepoll epoll 实例。
        // 创建失败时抛出 std::system_error。
        EpollHandle();

        // 析构时自动关闭当前 epoll HANDLE。
        ~EpollHandle() noexcept;

        EpollHandle(const EpollHandle&) = delete;
        EpollHandle& operator=(const EpollHandle&) = delete;

        EpollHandle(EpollHandle&& other) noexcept;
        EpollHandle& operator=(EpollHandle&& other) noexcept;

        [[nodiscard]] HANDLE Get() const noexcept;
        [[nodiscard]] bool IsValid() const noexcept;

        explicit operator bool() const noexcept;

        // 放弃所有权并返回原始 HANDLE。
        // 调用后当前对象变为无效状态，但不会关闭返回的 HANDLE。
        [[nodiscard]] HANDLE Release() noexcept;

        // 关闭当前 HANDLE，并可选择接管 replacement。
        void Reset(HANDLE replacement = nullptr) noexcept;

    private:
        HANDLE handle_{nullptr};
    };

}  // namespace webserver::platform
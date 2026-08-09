#include "platform/EpollHandle.h"

#include <system_error>
#include <utility>

#include "server/ServerConfig.h"

namespace webserver::platform {

    //创建一个事件监控中心
    EpollHandle::EpollHandle()
        : handle_(::epoll_create1(0)) {
        if (!IsValid()) {
            // wepoll 失败时会设置 Windows GetLastError()。
            const auto errorCode = static_cast<int>(::GetLastError());

            //保存：哪个操作失败，Windows 错误码是多少，系统对错误码的解释是什么
            throw std::system_error(
                errorCode,
                std::system_category(),
                "epoll_create1 failed");
        }
    }

    EpollHandle::~EpollHandle() noexcept {
        Reset();
    }

    //移动构造
    EpollHandle::EpollHandle(EpollHandle&& other) noexcept
        : handle_(other.Release()) {
    }

    EpollHandle& EpollHandle::operator=(EpollHandle&& other) noexcept {
        if (this != &other) {
            Reset(other.Release());
        }

        return *this;
    }

    HANDLE EpollHandle::Get() const noexcept {
        return handle_;
    }

    bool EpollHandle::IsValid() const noexcept {
        return handle_ != nullptr;
    }

    EpollHandle::operator bool() const noexcept {
        return IsValid();
    }

    HANDLE EpollHandle::Release() noexcept {
        return std::exchange(handle_, nullptr);
    }

    void EpollHandle::Reset(const HANDLE replacement) noexcept {
        if (handle_ == replacement) {
            return;
        }

        if (handle_ != nullptr) {
            // epoll HANDLE 必须通过 epoll_close() 释放。
            ::epoll_close(handle_);
        }

        handle_ = replacement;
    }

}  // namespace webserver::platform
#pragma once

#include <wepoll.h>

#include <cstdint>
#include <functional>
#include <winsock2.h>

namespace webserver::server {

class EventLoop;

// 一个 socket 对应一个 Channel。
// Channel 不拥有 socket，也不拥有 EventLoop。
class Channel final {
public:
    using EventCallback = std::function<void()>;

    Channel(EventLoop& ownerLoop, SOCKET socket);
    ~Channel() noexcept;

    Channel(const Channel&) = delete;
    Channel& operator=(const Channel&) = delete;
    Channel(Channel&&) = delete;
    Channel& operator=(Channel&&) = delete;

    // 根据 returnedEvents_ 调用对应回调。
    void HandleEvent();

    void SetReadCallback(EventCallback callback);
    void SetWriteCallback(EventCallback callback);
    void SetCloseCallback(EventCallback callback);
    void SetErrorCallback(EventCallback callback);

    [[nodiscard]] SOCKET GetSocket() const noexcept;

    [[nodiscard]] std::uint32_t InterestedEvents() const noexcept;
    [[nodiscard]] std::uint32_t ReturnedEvents() const noexcept;

    void SetReturnedEvents(std::uint32_t events) noexcept;

    [[nodiscard]] bool IsNoneEvent() const noexcept;
    [[nodiscard]] bool IsReading() const noexcept;
    [[nodiscard]] bool IsWriting() const noexcept;
    [[nodiscard]] bool IsAddedToLoop() const noexcept;

    void EnableReading();
    void DisableReading();

    void EnableWriting();
    void DisableWriting();

    // 取消全部订阅。若已注册，EventLoop 会执行 EPOLL_CTL_DEL。
    void DisableAll();

    // 从所属 EventLoop 中移除该 Channel。
    void Remove();

private:
    friend class EventLoop;

    static constexpr std::uint32_t kReadEvents =
        EPOLLIN | EPOLLPRI | EPOLLRDHUP;

    static constexpr std::uint32_t kWriteEvents = EPOLLOUT;

    void Update();

    EventLoop* ownerLoop_{nullptr};
    SOCKET socket_{INVALID_SOCKET};

    // 希望 wepoll 通知哪些事件。
    std::uint32_t interestedEvents_{0};

    // 本次 epoll_wait 实际返回了哪些事件。
    std::uint32_t returnedEvents_{0};

    // 是否已经加入所属 EventLoop 的 epoll 监控集合。
    bool addedToLoop_{false};

    EventCallback readCallback_;
    EventCallback writeCallback_;
    EventCallback closeCallback_;
    EventCallback errorCallback_;
};

}  // namespace webserver::server
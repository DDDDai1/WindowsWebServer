#pragma once

#include "platform/EpollHandle.h"

#include <wepoll.h>

#include <cstddef>
#include <functional>
#include <thread>
#include <unordered_set>
#include <vector>

namespace webserver::server {

    class Channel;

    // 单线程 Reactor 的核心事件循环。
    // 当前阶段只允许所属线程操作 EventLoop。
    class EventLoop final {
    public:
        using Task = std::function<void()>;

        EventLoop();
        ~EventLoop() noexcept;

        EventLoop(const EventLoop&) = delete;
        EventLoop& operator=(const EventLoop&) = delete;
        EventLoop(EventLoop&&) = delete;
        EventLoop& operator=(EventLoop&&) = delete;

        // 持续等待并分发事件，直到 Quit() 被调用。
        void Loop();

        // Phase 2 阶段只能从 EventLoop 所属线程调用。
        void Quit();

        // 由 Channel 调用，根据 Channel 状态执行 ADD/MOD/DEL。
        void UpdateChannel(Channel* channel);

        // 确保 Channel 已从 epoll 监控集合移除。
        void RemoveChannel(Channel* channel);

        // 将任务推迟到当前事件批次完成后执行。
        // Phase 4 再扩展为线程安全队列和跨线程唤醒。
        void QueueInLoop(Task task);

        [[nodiscard]] bool IsInLoopThread() const noexcept;

    private:
        static constexpr std::size_t kInitialEventCapacity = 64;
        static constexpr int kPollTimeoutMilliseconds = 10'000;

        void AssertInLoopThread() const;

        void ControlChannel(
            int operation,
            Channel* channel,
            epoll_event* event);

        void ExecutePendingTasks();

        std::thread::id ownerThreadId_;
        platform::EpollHandle epollHandle_;

        // epoll_wait 写入返回事件的连续内存。
        std::vector<epoll_event> activeEvents_;

        // 只保存地址用于登记检查，不拥有 Channel。
        std::unordered_set<Channel*> registeredChannels_;

        // 当前事件批次结束后执行。
        std::vector<Task> pendingTasks_;

        bool looping_{false};
        bool quit_{false};
    };

}  // namespace webserver::server
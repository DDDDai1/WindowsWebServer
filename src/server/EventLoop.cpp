#include "server/EventLoop.h"

#include "server/Channel.h"

#include <cassert>
#include <stdexcept>
#include <system_error>
#include <utility>

#include "server/ServerConfig.h"

namespace webserver::server {

namespace {

[[noreturn]] void ThrowEpollError(const char* operation) {
    // wepoll 失败后应立即保存 GetLastError()。
    const auto errorCode =
        static_cast<int>(::GetLastError());

    throw std::system_error(
        errorCode,
        std::system_category(),
        operation);
}

}  // namespace

EventLoop::EventLoop()
    : ownerThreadId_(std::this_thread::get_id()),
      epollHandle_(),
      activeEvents_(kInitialEventCapacity) {
}

EventLoop::~EventLoop() noexcept {
    // EventLoop 析构时不能仍处于 Loop() 中。
    assert(!looping_);

    // 所有 Channel 必须先由各自所有者移除。
    assert(registeredChannels_.empty());
}

void EventLoop::Loop() {
    AssertInLoopThread();

    if (looping_) {
        throw std::logic_error(
            "EventLoop::Loop cannot be entered twice");
    }

    looping_ = true;
    quit_ = false;

    try {
        while (!quit_) {
            const int eventCount = ::epoll_wait(
                epollHandle_.Get(),
                activeEvents_.data(),
                static_cast<int>(activeEvents_.size()),
                kPollTimeoutMilliseconds);

            if (eventCount < 0) {
                ThrowEpollError("epoll_wait failed");
            }

            for (int index = 0; index < eventCount; ++index) {
                epoll_event& event =
                    activeEvents_[static_cast<std::size_t>(index)];

                auto* channel =
                    static_cast<Channel*>(event.data.ptr);

                if (channel == nullptr) {
                    throw std::logic_error(
                        "epoll_wait returned a null Channel");
                }

                // 某个更早的回调可能已经取消了后续 Channel。
                // 未登记的 Channel 不再派发。
                if (registeredChannels_.find(channel) ==
                    registeredChannels_.end()) {
                    continue;
                }

                channel->SetReturnedEvents(event.events);
                channel->HandleEvent();
            }

            // 必须等本轮所有 Channel 回调结束后再执行销毁任务。
            ExecutePendingTasks();

            // 返回数量等于数组容量时，说明可能还有更多就绪事件。
            if (static_cast<std::size_t>(eventCount) ==
                activeEvents_.size()) {
                activeEvents_.resize(activeEvents_.size() * 2);
            }
        }
    } catch (...) {
        looping_ = false;
        throw;
    }

    looping_ = false;
}

void EventLoop::Quit() {
    AssertInLoopThread();
    quit_ = true;

    // TODO Phase 4:
    // 若从其他线程 Quit，需要使用 Wakeup Socket 唤醒 epoll_wait。
}

void EventLoop::UpdateChannel(Channel* channel) {
    AssertInLoopThread();

    if (channel == nullptr) {
        throw std::invalid_argument(
            "EventLoop::UpdateChannel received null");
    }

    if (channel->ownerLoop_ != this) {
        throw std::logic_error(
            "Channel belongs to another EventLoop");
    }

    epoll_event event{};
    event.events = channel->interestedEvents_;
    event.data.ptr = channel;

    if (!channel->addedToLoop_) {
        // 新 Channel 没有订阅任何事件时，不需要加入 wepoll。
        if (channel->IsNoneEvent()) {
            return;
        }

        if (registeredChannels_.find(channel) !=
            registeredChannels_.end()) {
            throw std::logic_error(
                "Channel state disagrees with EventLoop registry");
        }

        ControlChannel(
            EPOLL_CTL_ADD,
            channel,
            &event);

        registeredChannels_.insert(channel);
        channel->addedToLoop_ = true;
        return;
    }

    if (registeredChannels_.find(channel) ==
        registeredChannels_.end()) {
        throw std::logic_error(
            "Registered Channel is missing from EventLoop");
    }

    if (channel->IsNoneEvent()) {
        ControlChannel(
            EPOLL_CTL_DEL,
            channel,
            nullptr);

        registeredChannels_.erase(channel);
        channel->addedToLoop_ = false;
        return;
    }

    ControlChannel(
        EPOLL_CTL_MOD,
        channel,
        &event);
}

void EventLoop::RemoveChannel(Channel* channel) {
    AssertInLoopThread();

    if (channel == nullptr) {
        throw std::invalid_argument(
            "EventLoop::RemoveChannel received null");
    }

    if (channel->ownerLoop_ != this) {
        throw std::logic_error(
            "Channel belongs to another EventLoop");
    }

    if (!channel->addedToLoop_) {
        // 已经不在 epoll 中时，Remove 为安全的空操作。
        registeredChannels_.erase(channel);
        return;
    }

    ControlChannel(
        EPOLL_CTL_DEL,
        channel,
        nullptr);

    registeredChannels_.erase(channel);
    channel->addedToLoop_ = false;
}

void EventLoop::QueueInLoop(Task task) {
    AssertInLoopThread();

    if (!task) {
        throw std::invalid_argument(
            "EventLoop::QueueInLoop received empty task");
    }

    pendingTasks_.push_back(std::move(task));

    // TODO Phase 4:
    // 跨线程调用时需要互斥锁和 Wakeup Socket。
}

bool EventLoop::IsInLoopThread() const noexcept {
    return ownerThreadId_ == std::this_thread::get_id();
}

void EventLoop::AssertInLoopThread() const {
    if (!IsInLoopThread()) {
        throw std::logic_error(
            "EventLoop accessed from a non-owner thread");
    }
}

void EventLoop::ControlChannel(
    const int operation,
    Channel* channel,
    epoll_event* event) {
    if (::epoll_ctl(
            epollHandle_.Get(),
            operation,
            channel->GetSocket(),
            event) == -1) {
        ThrowEpollError("epoll_ctl failed");
    }
}

void EventLoop::ExecutePendingTasks() {
    // 使用临时数组，避免任务执行过程中修改当前遍历的 vector。
    while (!pendingTasks_.empty()) {
        std::vector<Task> tasks;
        tasks.swap(pendingTasks_);

        for (Task& task : tasks) {
            task();
        }
    }
}

}  // namespace webserver::server
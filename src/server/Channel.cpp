#include "server/Channel.h"

#include "server/EventLoop.h"

#include <cassert>
#include <stdexcept>
#include <utility>
#include <winsock2.h>

namespace webserver::server {

Channel::Channel(EventLoop& ownerLoop, const SOCKET socket)
    : ownerLoop_(&ownerLoop),
      socket_(socket) {
    if (socket_ == INVALID_SOCKET) {
        throw std::invalid_argument(
            "Channel cannot use INVALID_SOCKET");
    }
}

Channel::~Channel() noexcept {
    // Channel 析构前必须先从 wepoll 中移除。
    assert(!addedToLoop_);
}

void Channel::HandleEvent() {
    const std::uint32_t events = returnedEvents_;

    // 错误事件优先通知，但不在 Channel 中直接关闭资源。
    if ((events & EPOLLERR) != 0 && errorCallback_) {
        errorCallback_();
    }

    // 对端可能在发送完最后一批数据后关闭连接，
    // 所以先处理可读数据，再处理关闭通知。
    if ((events & (EPOLLIN | EPOLLPRI)) != 0 && readCallback_) {
        readCallback_();
    }

    if ((events & EPOLLOUT) != 0 && writeCallback_) {
        writeCallback_();
    }

    if ((events & (EPOLLHUP | EPOLLRDHUP)) != 0 &&
        closeCallback_) {
        closeCallback_();
    }
}

void Channel::SetReadCallback(EventCallback callback) {
    readCallback_ = std::move(callback);
}

void Channel::SetWriteCallback(EventCallback callback) {
    writeCallback_ = std::move(callback);
}

void Channel::SetCloseCallback(EventCallback callback) {
    closeCallback_ = std::move(callback);
}

void Channel::SetErrorCallback(EventCallback callback) {
    errorCallback_ = std::move(callback);
}

SOCKET Channel::GetSocket() const noexcept {
    return socket_;
}

std::uint32_t Channel::InterestedEvents() const noexcept {
    return interestedEvents_;
}

std::uint32_t Channel::ReturnedEvents() const noexcept {
    return returnedEvents_;
}

void Channel::SetReturnedEvents(
    const std::uint32_t events) noexcept {
    returnedEvents_ = events;
}

bool Channel::IsNoneEvent() const noexcept {
    return interestedEvents_ == 0;
}

bool Channel::IsReading() const noexcept {
    return (interestedEvents_ & kReadEvents) != 0;
}

bool Channel::IsWriting() const noexcept {
    return (interestedEvents_ & kWriteEvents) != 0;
}

bool Channel::IsAddedToLoop() const noexcept {
    return addedToLoop_;
}

void Channel::EnableReading() {
    const std::uint32_t oldEvents = interestedEvents_;
    interestedEvents_ |= kReadEvents;

    if (interestedEvents_ != oldEvents) {
        Update();
    }
}

void Channel::DisableReading() {
    const std::uint32_t oldEvents = interestedEvents_;
    interestedEvents_ &= ~kReadEvents;

    if (interestedEvents_ != oldEvents) {
        Update();
    }
}

void Channel::EnableWriting() {
    const std::uint32_t oldEvents = interestedEvents_;
    interestedEvents_ |= kWriteEvents;

    if (interestedEvents_ != oldEvents) {
        Update();
    }
}

void Channel::DisableWriting() {
    const std::uint32_t oldEvents = interestedEvents_;
    interestedEvents_ &= ~kWriteEvents;

    if (interestedEvents_ != oldEvents) {
        Update();
    }
}

void Channel::DisableAll() {
    if (interestedEvents_ == 0) {
        return;
    }

    interestedEvents_ = 0;
    Update();
}

void Channel::Remove() {
    // Remove 是终止当前登记关系，因此同时清空订阅状态。
    interestedEvents_ = 0;
    ownerLoop_->RemoveChannel(this);
}

void Channel::Update() {
    ownerLoop_->UpdateChannel(this);
}

}  // namespace webserver::server
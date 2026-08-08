#include "server/Buffer.h"

#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace webserver::server {

Buffer::Buffer(const std::size_t initialSize)
    : storage_(std::max<std::size_t>(initialSize, 1U)) {
}

std::size_t Buffer::ReadableBytes() const noexcept {
    return writerIndex_ - readerIndex_;
}

std::size_t Buffer::WritableBytes() const noexcept {
    return storage_.size() - writerIndex_;
}

const char* Buffer::Peek() const noexcept {
    return storage_.data() + readerIndex_;
}

char* Buffer::BeginWrite() noexcept {
    return storage_.data() + writerIndex_;
}

void Buffer::HasWritten(const std::size_t length) {
    if (length > WritableBytes()) {
        throw std::out_of_range("Buffer::HasWritten exceeds writable bytes");
    }
    writerIndex_ += length;
}

void Buffer::Retrieve(const std::size_t length) noexcept {
    if (length < ReadableBytes()) {
        readerIndex_ += length;
        return;
    }
    RetrieveAll();
}

void Buffer::RetrieveAll() noexcept {
    readerIndex_ = 0;
    writerIndex_ = 0;
}

std::string Buffer::RetrieveAllAsString() {
    std::string result(Peek(), ReadableBytes());
    RetrieveAll();
    return result;
}

void Buffer::Append(const char* data, const std::size_t length) {
    if (data == nullptr && length != 0) {
        throw std::invalid_argument("Buffer::Append received null data");
    }

    EnsureWritableBytes(length);
    if (length != 0) {
        std::memcpy(BeginWrite(), data, length);
        HasWritten(length);
    }
}

void Buffer::Append(const std::string_view data) {
    Append(data.data(), data.size());
}

const char* Buffer::FindCRLF() const noexcept {
    static constexpr char delimiter[] = "\r\n";
    const char* begin = Peek();
    const char* end = begin + ReadableBytes();
    const auto position = std::search(begin, end, std::begin(delimiter), std::end(delimiter) - 1);
    return position == end ? nullptr : position;
}

const char* Buffer::FindHeaderEnd() const noexcept {
    static constexpr char delimiter[] = "\r\n\r\n";
    const char* begin = Peek();
    const char* end = begin + ReadableBytes();
    const auto position = std::search(begin, end, std::begin(delimiter), std::end(delimiter) - 1);
    return position == end ? nullptr : position;
}

void Buffer::EnsureWritableBytes(const std::size_t length) {
    if (WritableBytes() < length) {
        MakeSpace(length);
    }
}

void Buffer::MakeSpace(const std::size_t length) {
    const std::size_t readable = ReadableBytes();

    if (readerIndex_ + WritableBytes() >= length) {
        // 前部空间足够时移动未读数据，避免不必要的 vector 扩容。
        std::memmove(storage_.data(), Peek(), readable);
        readerIndex_ = 0;
        writerIndex_ = readable;
        return;
    }

    storage_.resize(writerIndex_ + length);
}

}  // namespace webserver::server

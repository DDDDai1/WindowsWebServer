#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace webserver::server {

// 连续内存缓冲区。阶段 2 起分别作为连接的输入和输出缓冲区。
class Buffer final {
public:
    explicit Buffer(std::size_t initialSize = 4096);

    [[nodiscard]] std::size_t ReadableBytes() const noexcept;
    [[nodiscard]] std::size_t WritableBytes() const noexcept;
    [[nodiscard]] const char* Peek() const noexcept;
    [[nodiscard]] char* BeginWrite() noexcept;

    void HasWritten(std::size_t length);
    void Retrieve(std::size_t length) noexcept;
    void RetrieveAll() noexcept;
    [[nodiscard]] std::string RetrieveAllAsString();

    void Append(const char* data, std::size_t length);
    void Append(std::string_view data);

    [[nodiscard]] const char* FindCRLF() const noexcept;
    [[nodiscard]] const char* FindHeaderEnd() const noexcept;

private:
    void EnsureWritableBytes(std::size_t length);
    void MakeSpace(std::size_t length);

    //整块内存
    std::vector<char> storage_;
    //从哪里开始读
    std::size_t readerIndex_{0};
    //下一次从哪里开始写
    std::size_t writerIndex_{0};
};

}  // namespace webserver::server

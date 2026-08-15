#pragma once

#include "http/HttpRequest.h"

#include <cstddef>
#include <string_view>

namespace webserver::server {
class Buffer;
}

namespace webserver::http {

// 增量解析HTTP/1.0和HTTP/1.1请求。
// Parser保存跨多次recv的解析进度，但不负责网络读取和响应发送。
class HttpRequestParser final {
public:
    enum class State {
        RequestLine,
        Headers,
        Body,
        Complete,
        Error
    };

    enum class ParseResult {
        NeedMoreData,
        Complete,
        BadRequest,
        MethodNotAllowed,
        PayloadTooLarge
    };

    explicit HttpRequestParser(
        std::size_t maximumRequestBytes);

    HttpRequestParser(const HttpRequestParser&) = delete;
    HttpRequestParser& operator=(const HttpRequestParser&) = delete;
    HttpRequestParser(HttpRequestParser&&) = delete;
    HttpRequestParser& operator=(HttpRequestParser&&) = delete;

    // 尽可能解析Buffer中的数据。
    // 数据不足时保留当前状态，等待下一次recv继续解析。
    ParseResult Parse(server::Buffer& inputBuffer);

    // 仅在Parse返回Complete后调用。
    // 移出当前请求，并将Parser恢复到初始状态。
    [[nodiscard]] HttpRequest TakeRequest();

    [[nodiscard]] State GetState() const noexcept;
    [[nodiscard]] std::size_t ContentLength() const noexcept;
    [[nodiscard]] std::size_t ParsedBytes() const noexcept;

    // 丢弃当前解析结果并恢复到RequestLine状态。
    void Reset() noexcept;

private:
    enum class LineResult {
        Success,
        BadRequest,
        MethodNotAllowed
    };

    // ─── 请求行与请求头解析 ───

    [[nodiscard]] LineResult ParseRequestLine(
        std::string_view line);

    [[nodiscard]] bool ParseHeaderLine(
        std::string_view line);

    [[nodiscard]] bool ParseRequestTarget(
        std::string_view target);

    [[nodiscard]] bool ParseContentLength(
        std::string_view value);

    // ─── 字符与字段辅助检查 ───

    [[nodiscard]] static bool IsValidHeaderName(
        std::string_view name) noexcept;

    [[nodiscard]] static std::string_view TrimOptionalWhitespace(
        std::string_view text) noexcept;

    [[nodiscard]] bool WouldExceedLimit(
        std::size_t additionalBytes) const noexcept;

    void EnterErrorState() noexcept;

    State state_{State::RequestLine};
    HttpRequest request_;

    std::size_t maximumRequestBytes_{0};

    // 已经从Buffer中消费、且属于当前请求的字节数。
    std::size_t parsedBytes_{0};

    // 从Content-Length解析出的正文长度。
    std::size_t contentLength_{0};

    // 用于拒绝重复的Content-Length，防止报文边界歧义。
    bool hasContentLength_{false};

    // 用于拒绝重复的Host。
    // HttpRequest使用unordered_map保存请求头，重复字段一旦写入容器，
    // 后一个值就会覆盖前一个值，因此必须在Parser阶段记录。
    bool hasHost_{false};
};

}  // namespace webserver::http
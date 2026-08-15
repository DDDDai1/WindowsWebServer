#include "http/HttpResponse.h"

#include <cctype>
#include <stdexcept>
#include <utility>

namespace webserver::http {

namespace {

bool IsTokenCharacter(const char character) noexcept {
    const auto value =
        static_cast<unsigned char>(character);

    if (std::isalnum(value) != 0) {
        return true;
    }

    switch (character) {
    case '!':
    case '#':
    case '$':
    case '%':
    case '&':
    case '\'':
    case '*':
    case '+':
    case '-':
    case '.':
    case '^':
    case '_':
    case '`':
    case '|':
    case '~':
        return true;

    default:
        return false;
    }
}

}  // namespace

HttpResponse::HttpResponse(
    const StatusCode statusCode)
    : statusCode_(statusCode) {
}

void HttpResponse::SetStatusCode(
    const StatusCode statusCode) noexcept {
    statusCode_ = statusCode;
}

void HttpResponse::SetHeader(
    std::string name,
    std::string value) {
    if (!IsValidHeaderName(name)) {
        throw std::invalid_argument(
            "Invalid HTTP response header name");
    }

    if (!IsValidHeaderValue(value)) {
        throw std::invalid_argument(
            "Invalid HTTP response header value");
    }

    std::string normalizedName =
        ToLowerAscii(name);

    // 这些字段由Serialize根据真实响应状态生成，
    // 不允许外部创建第二份矛盾信息。
    if (normalizedName == "content-length" ||
        normalizedName == "connection" ||
        normalizedName == "transfer-encoding") {
        throw std::invalid_argument(
            "Reserved HTTP response header");
    }

    headers_.insert_or_assign(
        std::move(normalizedName),
        std::move(value));
}

void HttpResponse::SetContentType(
    std::string contentType) {
    SetHeader(
        "content-type",
        std::move(contentType));
}

void HttpResponse::SetBody(std::string body) {
    body_ = std::move(body);
}

void HttpResponse::SetKeepAlive(
    const bool keepAlive) noexcept {
    keepAlive_ = keepAlive;
}

HttpResponse::StatusCode
HttpResponse::GetStatusCode() const noexcept {
    return statusCode_;
}

const HttpResponse::Headers&
HttpResponse::AllHeaders() const noexcept {
    return headers_;
}

const std::string&
HttpResponse::Body() const noexcept {
    return body_;
}

bool HttpResponse::IsKeepAlive() const noexcept {
    return keepAlive_;
}

std::string HttpResponse::Serialize() const {
    const auto numericStatus =
        static_cast<unsigned short>(statusCode_);

    std::string serialized;

    // 预留一个近似容量，减少字符串增长过程中的重复扩容。
    serialized.reserve(
        128U +
        body_.size() +
        headers_.size() * 32U);

    serialized.append("HTTP/1.1 ");
    serialized.append(
        std::to_string(numericStatus));
    serialized.push_back(' ');
    serialized.append(ReasonPhrase(statusCode_));
    serialized.append("\r\n");

    for (const auto& [name, value] : headers_) {
        serialized.append(name);
        serialized.append(": ");
        serialized.append(value);
        serialized.append("\r\n");
    }

    serialized.append("content-length: ");
    serialized.append(
        std::to_string(body_.size()));
    serialized.append("\r\n");

    serialized.append("connection: ");
    serialized.append(
        keepAlive_
            ? "keep-alive"
            : "close");
    serialized.append("\r\n");

    // 空行分隔响应头和响应正文。
    serialized.append("\r\n");

    // append使用明确长度，可以安全追加包含0x00的二进制数据。
    serialized.append(
        body_.data(),
        body_.size());

    return serialized;
}

std::string_view HttpResponse::ReasonPhrase(
    const StatusCode statusCode) {
    switch (statusCode) {
    case StatusCode::Ok:
        return "OK";

    case StatusCode::BadRequest:
        return "Bad Request";

    case StatusCode::NotFound:
        return "Not Found";

    case StatusCode::MethodNotAllowed:
        return "Method Not Allowed";

    case StatusCode::PayloadTooLarge:
        return "Payload Too Large";

    case StatusCode::InternalServerError:
        return "Internal Server Error";
    }

    throw std::logic_error(
        "Unsupported HTTP status code");
}

std::string HttpResponse::ToLowerAscii(
    const std::string_view text) {
    std::string result;
    result.reserve(text.size());

    for (const char character : text) {
        const auto unsignedCharacter =
            static_cast<unsigned char>(character);

        result.push_back(
            static_cast<char>(
                std::tolower(unsignedCharacter)));
    }

    return result;
}

bool HttpResponse::IsValidHeaderName(
    const std::string_view name) noexcept {
    if (name.empty()) {
        return false;
    }

    for (const char character : name) {
        if (!IsTokenCharacter(character)) {
            return false;
        }
    }

    return true;
}

bool HttpResponse::IsValidHeaderValue(
    const std::string_view value) noexcept {
    for (const char character : value) {
        const auto byte =
            static_cast<unsigned char>(character);

        // 允许水平制表符、可见ASCII和扩展字节，
        // 拒绝CR、LF、DEL及其他控制字符。
        if (character != '\t' &&
            (byte < 0x20U || byte == 0x7FU)) {
            return false;
        }
    }

    return true;
}

}  // namespace webserver::http
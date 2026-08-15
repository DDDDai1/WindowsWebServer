#include "http/HttpRequest.h"

#include <cctype>
#include <utility>

namespace webserver::http {

namespace {

// HTTP头值中的可选空白包括空格和水平制表符。
bool IsOptionalWhitespace(const char character) noexcept {
    return character == ' ' || character == '\t';
}

}  // namespace

void HttpRequest::SetMethod(
    const Method method) noexcept {
    method_ = method;
}

void HttpRequest::SetVersion(
    const Version version) noexcept {
    version_ = version;
}

void HttpRequest::SetPath(std::string path) {
    path_ = std::move(path);
}

void HttpRequest::SetQuery(std::string query) {
    query_ = std::move(query);
}

void HttpRequest::SetHeader(
    std::string name,
    std::string value) {
    headers_.insert_or_assign(
        ToLowerAscii(name),
        std::move(value));
}

void HttpRequest::SetBody(std::string body) {
    body_ = std::move(body);
}

HttpRequest::Method
HttpRequest::GetMethod() const noexcept {
    return method_;
}

HttpRequest::Version
HttpRequest::GetVersion() const noexcept {
    return version_;
}

const std::string&
HttpRequest::Path() const noexcept {
    return path_;
}

const std::string&
HttpRequest::Query() const noexcept {
    return query_;
}

const HttpRequest::Headers&
HttpRequest::AllHeaders() const noexcept {
    return headers_;
}

const std::string&
HttpRequest::Body() const noexcept {
    return body_;
}

std::optional<std::string_view>
HttpRequest::Header(
    const std::string_view name) const {
    const auto iterator =
        headers_.find(ToLowerAscii(name));

    if (iterator == headers_.end()) {
        return std::nullopt;
    }

    return std::string_view(iterator->second);
}

bool HttpRequest::ShouldKeepAlive() const {
    const auto connectionHeader =
        Header("connection");

    if (version_ == Version::Http11) {
        // HTTP/1.1默认使用持久连接，
        // 只有明确出现Connection: close才关闭。
        return !connectionHeader.has_value() ||
               !HeaderContainsToken(
                   *connectionHeader,
                   "close");
    }

    if (version_ == Version::Http10) {
        // HTTP/1.0默认关闭，
        // 只有明确请求keep-alive才保持连接。
        return connectionHeader.has_value() &&
               HeaderContainsToken(
                   *connectionHeader,
                   "keep-alive");
    }

    return false;
}

void HttpRequest::Reset() noexcept {
    method_ = Method::Unknown;
    version_ = Version::Unknown;

    path_.clear();
    query_.clear();
    headers_.clear();
    body_.clear();
}

std::string HttpRequest::ToLowerAscii(
    const std::string_view text) {
    std::string result;
    result.reserve(text.size());

    for (const char character : text) {
        // std::tolower要求参数可以表示为unsigned char或EOF。
        // 直接传入负值char会产生未定义行为。
        const auto unsignedCharacter =
            static_cast<unsigned char>(character);

        result.push_back(
            static_cast<char>(
                std::tolower(unsignedCharacter)));
    }

    return result;
}

bool HttpRequest::HeaderContainsToken(
    const std::string_view headerValue,
    const std::string_view expectedToken) {
    std::size_t tokenBegin = 0;

    while (tokenBegin <= headerValue.size()) {
        const std::size_t comma =
            headerValue.find(',', tokenBegin);

        const std::size_t tokenEnd =
            comma == std::string_view::npos
                ? headerValue.size()
                : comma;

        std::size_t trimmedBegin = tokenBegin;
        while (trimmedBegin < tokenEnd &&
               IsOptionalWhitespace(
                   headerValue[trimmedBegin])) {
            ++trimmedBegin;
        }

        std::size_t trimmedEnd = tokenEnd;
        while (trimmedEnd > trimmedBegin &&
               IsOptionalWhitespace(
                   headerValue[trimmedEnd - 1])) {
            --trimmedEnd;
        }

        const std::string_view token =
            headerValue.substr(
                trimmedBegin,
                trimmedEnd - trimmedBegin);

        if (ToLowerAscii(token) ==
            ToLowerAscii(expectedToken)) {
            return true;
        }

        if (comma == std::string_view::npos) {
            break;
        }

        tokenBegin = comma + 1;
    }

    return false;
}

}  // namespace webserver::http
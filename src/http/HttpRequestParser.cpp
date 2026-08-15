#include "http/HttpRequestParser.h"

#include <charconv>
#include <cctype>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include "server/Buffer.h"

namespace webserver::http {

namespace {

// 判断字符是否可以出现在HTTP Token中。
// HTTP方法名称属于Token，例如GET、POST、DELETE。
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

// 请求目标中不能出现控制字符、空格或DEL。
bool IsValidRequestTargetCharacter(
    const char character) noexcept {
    const auto value =
        static_cast<unsigned char>(character);

    return value > 0x20U && value != 0x7FU;
}

    // 只针对HTTP协议中的ASCII字符进行不区分大小写比较。
    bool EqualsIgnoreCaseAscii(
        const std::string_view left,
        const std::string_view right) noexcept {
    if (left.size() != right.size()) {
        return false;
    }

    for (std::size_t index = 0;
         index < left.size();
         ++index) {
        const auto leftCharacter =
            static_cast<unsigned char>(left[index]);

        const auto rightCharacter =
            static_cast<unsigned char>(right[index]);

        if (std::tolower(leftCharacter) !=
            std::tolower(rightCharacter)) {
            return false;
            }
         }

    return true;
}

    // 请求头值不能包含除水平制表符之外的控制字符。
    bool IsValidHeaderValueCharacter(
        const char character) noexcept {
    const auto value =
        static_cast<unsigned char>(character);

    return character == '\t' ||
           value >= 0x20U && value != 0x7FU;
}

}  // namespace

HttpRequestParser::HttpRequestParser(
    const std::size_t maximumRequestBytes)
    : maximumRequestBytes_(maximumRequestBytes) {
    if (maximumRequestBytes_ == 0) {
        throw std::invalid_argument(
            "maximumRequestBytes must be greater than zero");
    }
}

HttpRequestParser::LineResult
HttpRequestParser::ParseRequestLine(
    const std::string_view line) {
    if (line.empty()) {
        return LineResult::BadRequest;
    }

    const std::size_t firstSpace =
        line.find(' ');

    if (firstSpace == std::string_view::npos ||
        firstSpace == 0) {
        return LineResult::BadRequest;
    }

    const std::size_t secondSpace =
        line.find(' ', firstSpace + 1);

    if (secondSpace == std::string_view::npos ||
        secondSpace == firstSpace + 1) {
        return LineResult::BadRequest;
    }

    // 第二个空格之后不能再出现其他空格，
    // 否则请求行不是严格的三段结构。
    if (line.find(' ', secondSpace + 1) !=
        std::string_view::npos) {
        return LineResult::BadRequest;
    }

    const std::string_view methodText =
        line.substr(0, firstSpace);

    const std::string_view target =
        line.substr(
            firstSpace + 1,
            secondSpace - firstSpace - 1);

    const std::string_view versionText =
        line.substr(secondSpace + 1);

    if (versionText.empty()) {
        return LineResult::BadRequest;
    }

    // 必须先验证方法是否为合法Token，
    // 再区分“不支持的方法”和“语法错误的方法”。
    for (const char character : methodText) {
        if (!IsTokenCharacter(character)) {
            return LineResult::BadRequest;
        }
    }

    HttpRequest::Method method =
        HttpRequest::Method::Unknown;

    if (methodText == "GET") {
        method = HttpRequest::Method::Get;
    } else if (methodText == "POST") {
        method = HttpRequest::Method::Post;
    } else {
        return LineResult::MethodNotAllowed;
    }

    HttpRequest::Version version =
        HttpRequest::Version::Unknown;

    if (versionText == "HTTP/1.1") {
        version = HttpRequest::Version::Http11;
    } else if (versionText == "HTTP/1.0") {
        version = HttpRequest::Version::Http10;
    } else {
        return LineResult::BadRequest;
    }

    if (!ParseRequestTarget(target)) {
        return LineResult::BadRequest;
    }

    // 只有整条请求行全部验证成功后，
    // 才把方法和版本写入HttpRequest。
    request_.SetMethod(method);
    request_.SetVersion(version);

    return LineResult::Success;
}

bool HttpRequestParser::ParseRequestTarget(
    const std::string_view target) {
    if (target.empty() || target.front() != '/') {
        return false;
    }

    for (const char character : target) {
        if (!IsValidRequestTargetCharacter(character)) {
            return false;
        }
    }

    // URL fragment不应出现在发送给服务器的请求目标中。
    if (target.find('#') != std::string_view::npos) {
        return false;
    }

    const std::size_t queryPosition =
        target.find('?');

    const std::string_view path =
        queryPosition == std::string_view::npos
            ? target
            : target.substr(0, queryPosition);

    const std::string_view query =
        queryPosition == std::string_view::npos
            ? std::string_view{}
            : target.substr(queryPosition + 1);

    if (path.empty()) {
        return false;
    }

    // string_view只借用请求行内存，因此必须复制进HttpRequest。
    request_.SetPath(std::string(path));
    request_.SetQuery(std::string(query));

    return true;
}
    bool HttpRequestParser::ParseHeaderLine(
    const std::string_view line) {
    const std::size_t colonPosition =
        line.find(':');

    // 冒号必须存在，且字段名称不能为空。
    if (colonPosition == std::string_view::npos ||
        colonPosition == 0) {
        return false;
        }

    const std::string_view name =
        line.substr(0, colonPosition);

    if (!IsValidHeaderName(name)) {
        return false;
    }

    const std::string_view rawValue =
        line.substr(colonPosition + 1);

    for (const char character : rawValue) {
        if (!IsValidHeaderValueCharacter(character)) {
            return false;
        }
    }

    const std::string_view value =
        TrimOptionalWhitespace(rawValue);

    // ─── Host唯一性检查 ───

    // HTTP请求头名称不区分大小写。
    // 必须在写入HttpRequest的unordered_map之前检查，
    // 否则后一个Host会覆盖前一个Host，重复信息将永久丢失。
    if (EqualsIgnoreCaseAscii(name, "host")) {
        if (hasHost_) {
            return false;
        }

        hasHost_ = true;
    }

    // 当前版本不支持Transfer-Encoding，
    // 不能忽略它，否则无法可靠判断HTTP报文边界。
    if (EqualsIgnoreCaseAscii(
            name,
            "transfer-encoding")) {
        return false;
            }

    if (EqualsIgnoreCaseAscii(
            name,
            "content-length")) {
        if (!ParseContentLength(value)) {
            return false;
        }
            }

    // HttpRequest::SetHeader会将字段名称转换为小写，
    // Path等外部Buffer内容不能被长期借用，所以这里复制。
    request_.SetHeader(
        std::string(name),
        std::string(value));

    return true;
}

    bool HttpRequestParser::ParseContentLength(
        const std::string_view value) {
    if (hasContentLength_ || value.empty()) {
        return false;
    }

    std::size_t parsedLength = 0;

    const char* const begin = value.data();
    const char* const end =
        value.data() + value.size();

    const auto [parseEnd, error] =
        std::from_chars(
            begin,
            end,
            parsedLength,
            10);

    // 必须成功转换，并且消费完整个字符串。
    // 例如“5abc”虽然开头能解析出5，但仍然必须拒绝。
    if (error != std::errc{} ||
        parseEnd != end) {
        return false;
        }

    contentLength_ = parsedLength;
    hasContentLength_ = true;

    return true;
}
    bool HttpRequestParser::IsValidHeaderName(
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

    std::string_view
HttpRequestParser::TrimOptionalWhitespace(
    std::string_view text) noexcept {
    while (!text.empty() &&
           (text.front() == ' ' ||
            text.front() == '\t')) {
        text.remove_prefix(1);
            }

    while (!text.empty() &&
           (text.back() == ' ' ||
            text.back() == '\t')) {
        text.remove_suffix(1);
            }

    return text;
}

    bool HttpRequestParser::WouldExceedLimit(
    const std::size_t additionalBytes) const noexcept {
    if (parsedBytes_ > maximumRequestBytes_) {
        return true;
    }

    // 采用减法避免 parsedBytes_ + additionalBytes 整数溢出。
    return additionalBytes >
           maximumRequestBytes_ - parsedBytes_;
}

    void HttpRequestParser::EnterErrorState() noexcept {
    state_ = State::Error;
}

HttpRequestParser::ParseResult
HttpRequestParser::Parse(
    server::Buffer& inputBuffer) {
    if (state_ == State::Complete) {
        return ParseResult::Complete;
    }

    if (state_ == State::Error) {
        return ParseResult::BadRequest;
    }

    for (;;) {
        switch (state_) {
        case State::RequestLine: {
            const char* const lineEnd =
                inputBuffer.FindCRLF();

            if (lineEnd == nullptr) {
                // 没有找到CRLF时，当前可读内容全部属于
                // 尚未完成的请求行。
                if (WouldExceedLimit(
                        inputBuffer.ReadableBytes())) {
                    EnterErrorState();
                    return ParseResult::PayloadTooLarge;
                }

                return ParseResult::NeedMoreData;
            }

            const std::size_t lineLength =
                static_cast<std::size_t>(
                    lineEnd - inputBuffer.Peek());

            // 加上请求行结尾的\r\n。
            const std::size_t consumedBytes =
                lineLength + 2U;

            if (WouldExceedLimit(consumedBytes)) {
                EnterErrorState();
                return ParseResult::PayloadTooLarge;
            }

            const std::string_view line(
                inputBuffer.Peek(),
                lineLength);

            const LineResult lineResult =
                ParseRequestLine(line);

            if (lineResult ==
                LineResult::MethodNotAllowed) {
                EnterErrorState();
                return ParseResult::MethodNotAllowed;
            }

            if (lineResult ==
                LineResult::BadRequest) {
                EnterErrorState();
                return ParseResult::BadRequest;
            }

            // 只有成功解析后才从Buffer消费请求行。
            inputBuffer.Retrieve(consumedBytes);
            parsedBytes_ += consumedBytes;
            state_ = State::Headers;

            continue;
        }

        case State::Headers: {
            const char* const lineEnd =
                inputBuffer.FindCRLF();

            if (lineEnd == nullptr) {
                // 当前剩余内容是一条尚未结束的请求头。
                if (WouldExceedLimit(
                        inputBuffer.ReadableBytes())) {
                    EnterErrorState();
                    return ParseResult::PayloadTooLarge;
                }

                return ParseResult::NeedMoreData;
            }

            const std::size_t lineLength =
                static_cast<std::size_t>(
                    lineEnd - inputBuffer.Peek());

            const std::size_t consumedBytes =
                lineLength + 2U;

            if (WouldExceedLimit(consumedBytes)) {
                EnterErrorState();
                return ParseResult::PayloadTooLarge;
            }

            // 空行表示请求头结束。
            if (lineLength == 0) {
                inputBuffer.Retrieve(consumedBytes);
                parsedBytes_ += consumedBytes;

                // 请求行、请求头、空行和正文都计入大小限制。
                if (WouldExceedLimit(contentLength_)) {
                    EnterErrorState();
                    return ParseResult::PayloadTooLarge;
                }

                if (contentLength_ == 0) {
                    state_ = State::Complete;
                    return ParseResult::Complete;
                }

                state_ = State::Body;
                continue;
            }

            const std::string_view line(
                inputBuffer.Peek(),
                lineLength);

            if (!ParseHeaderLine(line)) {
                EnterErrorState();
                return ParseResult::BadRequest;
            }

            inputBuffer.Retrieve(consumedBytes);
            parsedBytes_ += consumedBytes;

            continue;
        }

        case State::Body: {
            if (inputBuffer.ReadableBytes() <
                contentLength_) {
                // Content-Length已经在请求头结束时进行过
                // 总大小检查，这里只等待正文完整到达。
                return ParseResult::NeedMoreData;
            }

            // 只复制当前请求所声明的正文长度。
            // Buffer后面可能已经存在下一份流水线请求。
            request_.SetBody(
                std::string(
                    inputBuffer.Peek(),
                    contentLength_));

            inputBuffer.Retrieve(contentLength_);
            parsedBytes_ += contentLength_;

            state_ = State::Complete;
            return ParseResult::Complete;
        }

        case State::Complete:
            return ParseResult::Complete;

        case State::Error:
            return ParseResult::BadRequest;
        }
    }
}

    HttpRequest HttpRequestParser::TakeRequest() {
    if (state_ != State::Complete) {
        throw std::logic_error(
            "TakeRequest requires Complete state");
    }

    // 移动取出请求中的字符串、正文和请求头容器，
    // 避免复制大量数据。
    HttpRequest completedRequest =
        std::move(request_);

    // 恢复解析器，准备处理keep-alive连接上的下一份请求。
    Reset();

    return completedRequest;
}

    HttpRequestParser::State
HttpRequestParser::GetState() const noexcept {
    return state_;
}

    std::size_t
    HttpRequestParser::ContentLength() const noexcept {
    return contentLength_;
}

    std::size_t
    HttpRequestParser::ParsedBytes() const noexcept {
    return parsedBytes_;
}

    void HttpRequestParser::Reset() noexcept {
    state_ = State::RequestLine;

    request_.Reset();

    parsedBytes_ = 0;
    contentLength_ = 0;
    hasContentLength_ = false;
    hasHost_ = false;
}

}  // namespace webserver::http
#include "http/StaticFileService.h"

#include <algorithm>
#include <cctype>
#include <cwctype>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <fstream>
#include <limits>

namespace webserver::http {

namespace {

int HexadecimalValue(
    const char character) noexcept {
    if (character >= '0' &&
        character <= '9') {
        return character - '0';
    }

    if (character >= 'a' &&
        character <= 'f') {
        return character - 'a' + 10;
    }

    if (character >= 'A' &&
        character <= 'F') {
        return character - 'A' + 10;
    }

    return -1;
}

bool IsForbiddenDecodedCharacter(
    const char character) noexcept {
    const auto value =
        static_cast<unsigned char>(character);

    // 拒绝控制字符、DEL及Windows特殊路径字符。
    if (value < 0x20U || value == 0x7FU) {
        return true;
    }

    switch (character) {
    case '\\':
    case ':':
    case '*':
    case '?':
    case '"':
    case '<':
    case '>':
    case '|':
    case '#':
        return true;

    default:
        return false;
    }
}

std::string ToUpperAscii(
    const std::string_view text) {
    std::string result;
    result.reserve(text.size());

    for (const char character : text) {
        const auto value =
            static_cast<unsigned char>(character);

        result.push_back(
            static_cast<char>(
                std::toupper(value)));
    }

    return result;
}

bool IsReservedWindowsDeviceName(
    const std::string_view segment) {
    // Windows会忽略设备名后的一些扩展形式。
    // 例如CON.txt仍可能代表CON设备。
    const std::size_t dot =
        segment.find('.');

    const std::string baseName =
        ToUpperAscii(
            dot == std::string_view::npos
                ? segment
                : segment.substr(0, dot));

    if (baseName == "CON" ||
        baseName == "PRN" ||
        baseName == "AUX" ||
        baseName == "NUL") {
        return true;
    }

    if (baseName.size() == 4) {
        const bool numberedDevice =
            baseName[3] >= '1' &&
            baseName[3] <= '9';

        if (numberedDevice &&
            (baseName.substr(0, 3) == "COM" ||
             baseName.substr(0, 3) == "LPT")) {
            return true;
        }
    }

    return false;
}

bool IsUnsafeWindowsPathSegment(
    const std::string_view segment) {
    if (segment.empty()) {
        return false;
    }

    // Windows会忽略文件名末尾的一些点和空格，
    // 容易造成检查名称和实际名称不一致。
    if (segment.back() == '.' ||
        segment.back() == ' ') {
        return true;
    }

    for (const char character : segment) {
        if (IsForbiddenDecodedCharacter(character)) {
            return true;
        }
    }

    return IsReservedWindowsDeviceName(segment);
}

bool PathComponentEquals(
    const std::filesystem::path& left,
    const std::filesystem::path& right) {
#ifdef _WIN32
    const std::wstring leftText =
        left.native();

    const std::wstring rightText =
        right.native();

    if (leftText.size() != rightText.size()) {
        return false;
    }

    return std::equal(
        leftText.begin(),
        leftText.end(),
        rightText.begin(),
        [](const wchar_t leftCharacter,
           const wchar_t rightCharacter) {
            return std::towlower(leftCharacter) ==
                   std::towlower(rightCharacter);
        });
#else
    return left == right;
#endif
}

}  // namespace

StaticFileService::StaticFileService(
    std::filesystem::path resourceRoot,
    const std::size_t maximumFileBytes)
    : maximumFileBytes_(maximumFileBytes) {
    if (resourceRoot.empty()) {
        throw std::invalid_argument(
            "Static resource root cannot be empty");
    }

    if (maximumFileBytes_ == 0) {
        throw std::invalid_argument(
            "maximumFileBytes must be greater than zero");
    }

    std::error_code error;

    const std::filesystem::path absoluteRoot =
        std::filesystem::absolute(
            std::move(resourceRoot),
            error);

    if (error) {
        throw std::runtime_error(
            "Failed to create absolute resource path: " +
            error.message());
    }

    resourceRoot_ =
        std::filesystem::weakly_canonical(
            absoluteRoot,
            error);

    if (error) {
        throw std::runtime_error(
            "Failed to canonicalize resource root: " +
            error.message());
    }

    const bool rootExists =
        std::filesystem::exists(
            resourceRoot_,
            error);

    if (error) {
        throw std::runtime_error(
            "Failed to inspect resource root: " +
            error.message());
    }

    if (!rootExists) {
        throw std::runtime_error(
            "Static resource root does not exist");
    }

    const bool rootIsDirectory =
        std::filesystem::is_directory(
            resourceRoot_,
            error);

    if (error) {
        throw std::runtime_error(
            "Failed to inspect resource root type: " +
            error.message());
    }

    if (!rootIsDirectory) {
        throw std::runtime_error(
            "Static resource root is not a directory");
    }
}

const std::filesystem::path&
StaticFileService::ResourceRoot() const noexcept {
    return resourceRoot_;
}

std::size_t
StaticFileService::MaximumFileBytes() const noexcept {
    return maximumFileBytes_;
}

std::optional<std::string>
StaticFileService::PercentDecodePath(
    const std::string_view path) {
    std::string decoded;
    decoded.reserve(path.size());

    for (std::size_t index = 0;
         index < path.size();
         ++index) {
        const char character = path[index];

        if (character != '%') {
            decoded.push_back(character);
            continue;
        }

        // 百分号后必须存在两个十六进制字符。
        if (index + 2 >= path.size()) {
            return std::nullopt;
        }

        const int high =
            HexadecimalValue(path[index + 1]);

        const int low =
            HexadecimalValue(path[index + 2]);

        if (high < 0 || low < 0) {
            return std::nullopt;
        }

        const auto decodedByte =
            static_cast<char>(
                (high << 4) | low);

        decoded.push_back(decodedByte);
        index += 2;
    }

    return decoded;
}

StaticFileService::PathResult
StaticFileService::ResolvePath(
    const std::string_view requestPath) const {
    if (requestPath.empty() ||
        requestPath.front() != '/') {
        return {
            PathStatus::BadRequest,
            {}
        };
    }

    const std::optional<std::string> decodedPath =
        PercentDecodePath(requestPath);

    if (!decodedPath.has_value() ||
        decodedPath->empty() ||
        decodedPath->front() != '/') {
        return {
            PathStatus::BadRequest,
            {}
        };
    }

    std::filesystem::path relativePath;

    try {
        std::size_t segmentBegin = 1;

        while (segmentBegin <= decodedPath->size()) {
            const std::size_t slash =
                decodedPath->find(
                    '/',
                    segmentBegin);

            const std::size_t segmentEnd =
                slash == std::string::npos
                    ? decodedPath->size()
                    : slash;

            const std::string_view segment(
                decodedPath->data() + segmentBegin,
                segmentEnd - segmentBegin);

            if (segment == "..") {
                return {
                    PathStatus::BadRequest,
                    {}
                };
            }

            // 空段和“.”不改变最终路径。
            if (!segment.empty() &&
                segment != ".") {
                if (IsUnsafeWindowsPathSegment(
                        segment)) {
                    return {
                        PathStatus::BadRequest,
                        {}
                    };
                }

                // URL使用UTF-8字节，u8path负责转换为
                // Windows文件系统使用的宽字符路径。
                relativePath /=
                    std::filesystem::u8path(
                        std::string(segment));
            }

            if (slash == std::string::npos) {
                break;
            }

            segmentBegin = slash + 1;
        }
    } catch (const std::filesystem::filesystem_error&) {
        return {
            PathStatus::BadRequest,
            {}
        };
    }

    // URL根路径映射到默认首页。
    if (relativePath.empty()) {
        relativePath = "index.html";
    }

    // 防御性检查：组合前的路径必须仍然是纯相对路径。
    if (relativePath.is_absolute() ||
        relativePath.has_root_name() ||
        relativePath.has_root_directory()) {
        return {
            PathStatus::BadRequest,
            {}
        };
    }

    std::error_code error;

    const std::filesystem::path candidate =
        std::filesystem::weakly_canonical(
            resourceRoot_ / relativePath,
            error);

    if (error) {
        return {
            PathStatus::InternalError,
            {}
        };
    }

    if (!IsWithinResourceRoot(candidate)) {
        return {
            PathStatus::BadRequest,
            {}
        };
    }

    const bool exists =
        std::filesystem::exists(
            candidate,
            error);

    if (error) {
        return {
            PathStatus::InternalError,
            {}
        };
    }

    if (!exists) {
        return {
            PathStatus::NotFound,
            {}
        };
    }

    const bool regularFile =
        std::filesystem::is_regular_file(
            candidate,
            error);

    if (error) {
        return {
            PathStatus::InternalError,
            {}
        };
    }

    if (!regularFile) {
        return {
            PathStatus::NotFound,
            {}
        };
    }

    return {
        PathStatus::Ok,
        candidate
    };
}

bool StaticFileService::IsWithinResourceRoot(
    const std::filesystem::path& candidate) const {
    auto rootIterator = resourceRoot_.begin();
    auto candidateIterator = candidate.begin();

    while (rootIterator != resourceRoot_.end()) {
        if (candidateIterator == candidate.end()) {
            return false;
        }

        if (!PathComponentEquals(
                *rootIterator,
                *candidateIterator)) {
            return false;
        }

        ++rootIterator;
        ++candidateIterator;
    }

    // 根目录的每个组件都匹配，候选路径位于根目录内，
    // 或恰好等于根目录本身。
    return true;
}
    HttpResponse StaticFileService::Serve(
        const HttpRequest& request) const {
    const bool keepAlive =
        request.ShouldKeepAlive();

    if (request.GetMethod() !=
        HttpRequest::Method::Get) {
        HttpResponse response =
            MakeErrorResponse(
                HttpResponse::StatusCode::
                    MethodNotAllowed,
                keepAlive);

        response.SetHeader("allow", "GET");
        return response;
        }

    const PathResult pathResult =
        ResolvePath(request.Path());

    switch (pathResult.status) {
    case PathStatus::BadRequest:
        return MakeErrorResponse(
            HttpResponse::StatusCode::BadRequest,
            keepAlive);

    case PathStatus::NotFound:
        return MakeErrorResponse(
            HttpResponse::StatusCode::NotFound,
            keepAlive);

    case PathStatus::InternalError:
        return MakeErrorResponse(
            HttpResponse::StatusCode::
                InternalServerError,
            keepAlive);

    case PathStatus::Ok:
        break;
    }

    std::optional<std::string> content =
        ReadFile(pathResult.filePath);

    if (!content.has_value()) {
        return MakeErrorResponse(
            HttpResponse::StatusCode::
                InternalServerError,
            keepAlive);
    }

    HttpResponse response(
        HttpResponse::StatusCode::Ok);

    response.SetContentType(
        std::string(
            MimeTypeForPath(
                pathResult.filePath)));

    response.SetHeader(
        "server",
        "WindowsWebServer");

    response.SetBody(std::move(*content));
    response.SetKeepAlive(keepAlive);

    return response;
}

    std::optional<std::string>
StaticFileService::ReadFile(
    const std::filesystem::path& filePath) const {
    std::error_code error;

    const std::uintmax_t fileSize =
        std::filesystem::file_size(
            filePath,
            error);

    if (error) {
        return std::nullopt;
    }

    if (fileSize >
        static_cast<std::uintmax_t>(
            maximumFileBytes_)) {
        return std::nullopt;
            }

    if (fileSize >
        static_cast<std::uintmax_t>(
            std::numeric_limits<
                std::streamsize>::max())) {
        return std::nullopt;
                }

    std::ifstream file(
        filePath,
        std::ios::binary);

    if (!file.is_open()) {
        return std::nullopt;
    }

    std::string content(
        static_cast<std::size_t>(fileSize),
        '\0');

    if (fileSize != 0) {
        const auto expectedBytes =
            static_cast<std::streamsize>(
                fileSize);

        file.read(
            content.data(),
            expectedBytes);

        if (file.gcount() != expectedBytes) {
            return std::nullopt;
        }
    }

    return content;
}

    std::string_view
StaticFileService::MimeTypeForPath(
    const std::filesystem::path& filePath) {
    std::string extension =
        filePath.extension().u8string();

    std::transform(
        extension.begin(),
        extension.end(),
        extension.begin(),
        [](const unsigned char character) {
            return static_cast<char>(
                std::tolower(character));
        });

    if (extension == ".html" ||
        extension == ".htm") {
        return "text/html; charset=utf-8";
        }

    if (extension == ".css") {
        return "text/css; charset=utf-8";
    }

    if (extension == ".js") {
        return "application/javascript; charset=utf-8";
    }

    if (extension == ".json") {
        return "application/json; charset=utf-8";
    }

    if (extension == ".txt") {
        return "text/plain; charset=utf-8";
    }

    if (extension == ".png") {
        return "image/png";
    }

    if (extension == ".jpg" ||
        extension == ".jpeg") {
        return "image/jpeg";
        }

    if (extension == ".gif") {
        return "image/gif";
    }

    if (extension == ".svg") {
        return "image/svg+xml";
    }

    if (extension == ".ico") {
        return "image/x-icon";
    }

    return "application/octet-stream";
}

    HttpResponse
StaticFileService::MakeErrorResponse(
    const HttpResponse::StatusCode statusCode,
    const bool keepAlive) {
    std::string_view title;

    switch (statusCode) {
    case HttpResponse::StatusCode::BadRequest:
        title = "400 Bad Request";
        break;

    case HttpResponse::StatusCode::NotFound:
        title = "404 Not Found";
        break;

    case HttpResponse::StatusCode::
            MethodNotAllowed:
        title = "405 Method Not Allowed";
        break;

    case HttpResponse::StatusCode::
            InternalServerError:
        title = "500 Internal Server Error";
        break;

    case HttpResponse::StatusCode::
            PayloadTooLarge:
        title = "413 Payload Too Large";
        break;

    case HttpResponse::StatusCode::Ok:
        title = "200 OK";
        break;
    }

    std::string body;

    body.reserve(title.size() + 96U);

    body.append(
        "<!doctype html>"
        "<html lang=\"en\">"
        "<head><meta charset=\"utf-8\">"
        "<title>");

    body.append(title);

    body.append(
        "</title></head>"
        "<body><h1>");

    body.append(title);

    body.append(
        "</h1></body>"
        "</html>");

    HttpResponse response(statusCode);

    response.SetContentType(
        "text/html; charset=utf-8");

    response.SetHeader(
        "server",
        "WindowsWebServer");

    response.SetBody(std::move(body));
    response.SetKeepAlive(keepAlive);

    return response;
}

}  // namespace webserver::http
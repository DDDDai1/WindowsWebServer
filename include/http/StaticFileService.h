#pragma once

#include "http/HttpRequest.h"
#include "http/HttpResponse.h"

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace webserver::http {

// 将GET请求映射为资源根目录中的静态文件。
// 负责安全路径解析、文件读取和响应生成，不负责Socket发送。
class StaticFileService final {
public:
    StaticFileService(
        std::filesystem::path resourceRoot,
        std::size_t maximumFileBytes);

    StaticFileService(
        const StaticFileService&) = delete;

    StaticFileService& operator=(
        const StaticFileService&) = delete;

    StaticFileService(
        StaticFileService&&) = delete;

    StaticFileService& operator=(
        StaticFileService&&) = delete;

    // 根据请求方法和路径生成HTTP响应。
    [[nodiscard]] HttpResponse Serve(
        const HttpRequest& request) const;

    [[nodiscard]] const std::filesystem::path&
    ResourceRoot() const noexcept;

    [[nodiscard]] std::size_t
    MaximumFileBytes() const noexcept;

private:
    enum class PathStatus {
        Ok,
        BadRequest,
        NotFound,
        InternalError
    };

    struct PathResult {
        PathStatus status{PathStatus::BadRequest};
        std::filesystem::path filePath;
    };

    // ─── URL与文件系统路径处理 ───

    [[nodiscard]] PathResult ResolvePath(
        std::string_view requestPath) const;

    // 只进行一次百分号解码。
    // 非法编码返回std::nullopt。
    [[nodiscard]] static std::optional<std::string>
    PercentDecodePath(std::string_view path);

    // 检查候选路径是否仍位于资源根目录内。
    [[nodiscard]] bool IsWithinResourceRoot(
        const std::filesystem::path& candidate) const;

    // ─── 文件读取与响应构造 ───

    // 以二进制模式读取完整文件。
    // 读取失败或文件超过限制时返回std::nullopt。
    [[nodiscard]] std::optional<std::string>
    ReadFile(
        const std::filesystem::path& filePath) const;

    [[nodiscard]] static std::string_view
    MimeTypeForPath(
        const std::filesystem::path& filePath);

    [[nodiscard]] static HttpResponse
    MakeErrorResponse(
        HttpResponse::StatusCode statusCode,
        bool keepAlive);

    // 构造时转换为规范化绝对路径，
    // 后续所有候选文件都必须位于此目录下。
    std::filesystem::path resourceRoot_;

    std::size_t maximumFileBytes_{0};
};

}  // namespace webserver::http
#pragma once

#include <string>
#include <string_view>
#include <unordered_map>

namespace webserver::http {

    // 保存并序列化一份HTTP/1.1响应。
    // 本类不负责Socket发送、静态文件读取或业务路由。
    class HttpResponse final {
    public:
        enum class StatusCode : unsigned short {
            Ok = 200,
            BadRequest = 400,
            NotFound = 404,
            MethodNotAllowed = 405,
            PayloadTooLarge = 413,
            InternalServerError = 500
        };

        using Headers =
            std::unordered_map<std::string, std::string>;

        explicit HttpResponse(
            StatusCode statusCode = StatusCode::Ok);

        // ─── 设置响应内容 ───

        void SetStatusCode(StatusCode statusCode) noexcept;

        // 设置普通响应头。
        // Content-Length和Connection由Serialize()统一生成，
        // 不允许通过该接口手动设置。
        void SetHeader(
            std::string name,
            std::string value);

        void SetContentType(std::string contentType);

        // std::string可以保存文本或任意二进制字节。
        void SetBody(std::string body);

        void SetKeepAlive(bool keepAlive) noexcept;

        // ─── 读取响应数据 ───

        [[nodiscard]] StatusCode
        GetStatusCode() const noexcept;

        [[nodiscard]] const Headers&
        AllHeaders() const noexcept;

        [[nodiscard]] const std::string&
        Body() const noexcept;

        [[nodiscard]] bool
        IsKeepAlive() const noexcept;

        // 按HTTP/1.1格式生成完整响应报文。
        [[nodiscard]] std::string Serialize() const;

    private:
        // 根据状态码返回标准原因短语。
        [[nodiscard]] static std::string_view
        ReasonPhrase(StatusCode statusCode);

        // 将响应头名称统一转换成ASCII小写。
        [[nodiscard]] static std::string
        ToLowerAscii(std::string_view text);

        // 验证响应头名称符合HTTP Token规则。
        [[nodiscard]] static bool
        IsValidHeaderName(std::string_view name) noexcept;

        // 防止响应头值中出现CR、LF等控制字符。
        [[nodiscard]] static bool
        IsValidHeaderValue(std::string_view value) noexcept;

        StatusCode statusCode_{StatusCode::Ok};
        Headers headers_;
        std::string body_;
        bool keepAlive_{false};
    };

}  // namespace webserver::http
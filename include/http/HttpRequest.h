#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace webserver::http {

    // 保存一份已经解析出的HTTP请求。
    // 本类只负责数据表达，不负责Socket读取和HTTP报文解析。
    class HttpRequest final {
    public:
        enum class Method {
            Unknown,
            Get,
            Post
        };

        enum class Version {
            Unknown,
            Http10,
            Http11
        };

        using Headers =
            std::unordered_map<std::string, std::string>;

        HttpRequest() = default;

        // ─── 写入解析结果 ───

        void SetMethod(Method method) noexcept;
        void SetVersion(Version version) noexcept;

        void SetPath(std::string path);
        void SetQuery(std::string query);

        // 请求头名称会被统一转换为小写后保存。
        // 同名请求头会覆盖旧值。
        void SetHeader(
            std::string name,
            std::string value);

        void SetBody(std::string body);

        // ─── 读取请求数据 ───

        [[nodiscard]] Method GetMethod() const noexcept;
        [[nodiscard]] Version GetVersion() const noexcept;

        [[nodiscard]] const std::string&
        Path() const noexcept;

        [[nodiscard]] const std::string&
        Query() const noexcept;

        [[nodiscard]] const Headers&
        AllHeaders() const noexcept;

        [[nodiscard]] const std::string&
        Body() const noexcept;

        // 请求头名称查询不区分大小写。
        // 返回的string_view借用HttpRequest内部字符串。
        [[nodiscard]] std::optional<std::string_view>
        Header(std::string_view name) const;

        // 根据HTTP版本和Connection头判断是否保持连接。
        [[nodiscard]] bool ShouldKeepAlive() const;

        // 清除上一份请求，恢复到尚未解析状态。
        void Reset() noexcept;

    private:
        // 将ASCII字符串转换为小写。
        [[nodiscard]] static std::string
        ToLowerAscii(std::string_view text);

        // 判断逗号分隔的请求头值中是否包含指定Token。
        [[nodiscard]] static bool HeaderContainsToken(
            std::string_view headerValue,
            std::string_view expectedToken);

        Method method_{Method::Unknown};
        Version version_{Version::Unknown};

        std::string path_;
        std::string query_;
        Headers headers_;
        std::string body_;
    };

}  // namespace webserver::http
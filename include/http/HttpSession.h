#pragma once

#include "http/HttpRequest.h"
#include "http/HttpRequestParser.h"
#include "http/HttpResponse.h"

#include <cstddef>
#include <memory>

namespace webserver::server {

    class Buffer;
    class TcpConnection;

}  // namespace webserver::server

namespace webserver::http {

    class StaticFileService;

    // 管理一条TCP连接上的HTTP解析状态和请求处理。
    // HttpSession不拥有TcpConnection，只在消息回调期间使用它。
    class HttpSession final {
    public:
        HttpSession(
            const StaticFileService& staticFileService,
            std::size_t maximumRequestBytes);

        HttpSession(const HttpSession&) = delete;
        HttpSession& operator=(const HttpSession&) = delete;
        HttpSession(HttpSession&&) = delete;
        HttpSession& operator=(HttpSession&&) = delete;

        // TcpConnection收到数据后调用。
        // 该函数会持续解析Buffer中所有已经完整的HTTP请求。
        void OnMessage(
            const std::shared_ptr<
                server::TcpConnection>& connection,
            server::Buffer& inputBuffer);

    private:
        // ─── 请求校验与路由 ───

        // HTTP/1.1必须包含非空Host请求头。
        [[nodiscard]] static bool
        HasRequiredHost(const HttpRequest& request);

        // 根据方法和路径生成业务响应。
        [[nodiscard]] HttpResponse
        BuildResponseForRequest(
            const HttpRequest& request) const;

        // 处理POST路由。目前只支持POST /echo。
        [[nodiscard]] static HttpResponse
        BuildPostResponse(
            const HttpRequest& request);

        // 构造400、404、405、413等错误响应。
        [[nodiscard]] static HttpResponse
        MakeErrorResponse(
            HttpResponse::StatusCode statusCode,
            bool keepAlive);

        // ─── 响应发送 ───

        // 将解析错误转换为HTTP响应，发送后关闭连接。
        void SendParseErrorAndClose(
            const std::shared_ptr<
                server::TcpConnection>& connection,
            HttpRequestParser::ParseResult result) const;

        // 借用服务器级静态资源服务，不负责销毁。
        const StaticFileService* staticFileService_{nullptr};

        // 每条HTTP连接独占一份增量解析状态。
        HttpRequestParser parser_;
    };

}  // namespace webserver::http
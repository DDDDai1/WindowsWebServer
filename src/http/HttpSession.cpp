#include "http/HttpSession.h"

#include "http/StaticFileService.h"
#include "server/Buffer.h"
#include "server/TcpConnection.h"

#include <stdexcept>
#include <string>
#include <utility>

namespace webserver::http {

HttpSession::HttpSession(
    const StaticFileService& staticFileService,
    std::size_t maximumRequestBytes)
    : staticFileService_(&staticFileService),
      parser_(maximumRequestBytes) {
}

// ─── 接收并处理HTTP请求 ───

void HttpSession::OnMessage(
    const std::shared_ptr<server::TcpConnection>& connection,
    server::Buffer& inputBuffer) {

    if (!connection) {
        throw std::invalid_argument(
            "HttpSession::OnMessage received null connection");
    }

    // 一个Buffer中可能同时存在多份完整HTTP请求，
    // 因此每处理完一份请求，都继续尝试解析下一份。
    while (connection->IsConnected()) {
        const auto parseResult = parser_.Parse(inputBuffer);

        if (parseResult ==
            HttpRequestParser::ParseResult::NeedMoreData) {
            // 当前请求还不完整，保留Parser状态，
            // 等下一次recv收到数据后继续解析。
            return;
        }

        if (parseResult !=
            HttpRequestParser::ParseResult::Complete) {
            // 解析错误意味着报文边界可能已经不可信，
            // 发送错误响应后不再复用该连接。
            SendParseErrorAndClose(connection, parseResult);
            return;
        }

        // TakeRequest()取出完整请求，同时将Parser重置，
        // 使其能够继续解析keep-alive连接上的下一份请求。
        HttpRequest request = parser_.TakeRequest();

        if (!HasRequiredHost(request)) {
            HttpResponse response = MakeErrorResponse(
                HttpResponse::StatusCode::BadRequest,
                false);

            std::string serialized = response.Serialize();
            connection->Send(serialized);

            if (connection->IsConnected()) {
                connection->Shutdown();
            }

            return;
        }

        HttpResponse response =
            BuildResponseForRequest(request);

        const bool keepAlive = response.IsKeepAlive();

        std::string serialized = response.Serialize();
        connection->Send(serialized);

        if (!connection->IsConnected()) {
            // Send过程中如果Socket发生不可恢复错误，
            // TcpConnection可能已经进入断开状态。
            return;
        }

        if (!keepAlive) {
            // Shutdown()不会丢弃outputBuffer_中的数据；
            // 如果仍有待发送内容，会等发送完成后再关闭写方向。
            connection->Shutdown();
            return;
        }

        // keep-alive连接继续循环。
        // 如果Buffer中没有下一份完整请求，
        // 下一轮Parse()会返回NeedMoreData。
    }
}

// ─── 请求校验与路由 ───

bool HttpSession::HasRequiredHost(
    const HttpRequest& request) {

    if (request.GetVersion() !=
        HttpRequest::Version::Http11) {
        // HTTP/1.0不强制要求Host。
        return true;
    }

    const auto host = request.Header("host");

    // Parser保存请求头之前已经去除了首尾可选空白，
    // 所以只含空格的Host在这里也会表现为空字符串。
    return host.has_value() && !host->empty();
}

HttpResponse HttpSession::BuildResponseForRequest(
    const HttpRequest& request) const {

    switch (request.GetMethod()) {
    case HttpRequest::Method::Get:
        return staticFileService_->Serve(request);

    case HttpRequest::Method::Post:
        return BuildPostResponse(request);

    case HttpRequest::Method::Unknown:
        return MakeErrorResponse(
            HttpResponse::StatusCode::MethodNotAllowed,
            false);
    }

    // 防止未来扩充枚举后漏处理某个分支。
    return MakeErrorResponse(
        HttpResponse::StatusCode::MethodNotAllowed,
        false);
}

HttpResponse HttpSession::BuildPostResponse(
    const HttpRequest& request) {

    if (request.Path() != "/echo") {
        return MakeErrorResponse(
            HttpResponse::StatusCode::NotFound,
            request.ShouldKeepAlive());
    }

    HttpResponse response(HttpResponse::StatusCode::Ok);

    response.SetContentType(
        "text/plain; charset=utf-8");

    response.SetHeader(
        "server",
        "WindowsWebServer");

    // POST /echo直接把客户端提交的正文作为响应正文。
    // SetBody按string的长度保存，正文中即使包含0x00也不会截断。
    response.SetBody(request.Body());

    response.SetKeepAlive(
        request.ShouldKeepAlive());

    return response;
}

// ─── 错误响应构造 ───

HttpResponse HttpSession::MakeErrorResponse(
    HttpResponse::StatusCode statusCode,
    bool keepAlive) {

    std::string title;

    switch (statusCode) {
    case HttpResponse::StatusCode::Ok:
        title = "OK";
        break;

    case HttpResponse::StatusCode::BadRequest:
        title = "Bad Request";
        break;

    case HttpResponse::StatusCode::NotFound:
        title = "Not Found";
        break;

    case HttpResponse::StatusCode::MethodNotAllowed:
        title = "Method Not Allowed";
        break;

    case HttpResponse::StatusCode::PayloadTooLarge:
        title = "Payload Too Large";
        break;

    case HttpResponse::StatusCode::InternalServerError:
        title = "Internal Server Error";
        break;
    }

    HttpResponse response(statusCode);

    response.SetContentType(
        "text/html; charset=utf-8");

    response.SetHeader(
        "server",
        "WindowsWebServer");

    if (statusCode ==
        HttpResponse::StatusCode::MethodNotAllowed) {
        response.SetHeader(
            "allow",
            "GET, POST");
    }

    response.SetBody(
        "<!doctype html>"
        "<html>"
        "<head><meta charset=\"utf-8\">"
        "<title>" + title + "</title></head>"
        "<body><h1>" + title + "</h1></body>"
        "</html>");

    response.SetKeepAlive(keepAlive);

    return response;
}

// ─── 解析错误处理 ───

void HttpSession::SendParseErrorAndClose(
    const std::shared_ptr<server::TcpConnection>& connection,
    HttpRequestParser::ParseResult result) const {

    HttpResponse::StatusCode statusCode{
        HttpResponse::StatusCode::BadRequest};

    switch (result) {
    case HttpRequestParser::ParseResult::BadRequest:
        statusCode =
            HttpResponse::StatusCode::BadRequest;
        break;

    case HttpRequestParser::ParseResult::MethodNotAllowed:
        statusCode =
            HttpResponse::StatusCode::MethodNotAllowed;
        break;

    case HttpRequestParser::ParseResult::PayloadTooLarge:
        statusCode =
            HttpResponse::StatusCode::PayloadTooLarge;
        break;

    case HttpRequestParser::ParseResult::NeedMoreData:
    case HttpRequestParser::ParseResult::Complete:
        // 这两个结果不应该传入错误处理函数，
        // 出现时说明HttpSession自身调用逻辑有错误。
        throw std::logic_error(
            "non-error parse result passed to "
            "SendParseErrorAndClose");

    default:
        //防止枚举对象中出现未定义的数值。
        throw std::logic_error(
            "unknown parse result passed to "
            "SendParseErrorAndClose");
    }

    HttpResponse response =
        MakeErrorResponse(statusCode, false);

    std::string serialized = response.Serialize();
    connection->Send(serialized);

    if (connection->IsConnected()) {
        connection->Shutdown();
    }
}

}  // namespace webserver::http
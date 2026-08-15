#include "http/HttpRequest.h"
#include "http/HttpRequestParser.h"
#include "server/Buffer.h"

#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {

using webserver::http::HttpRequest;
using webserver::http::HttpRequestParser;
using webserver::server::Buffer;

void Expect(
    const bool condition,
    const std::string_view message) {
    if (!condition) {
        throw std::runtime_error(
            std::string(message));
    }
}

void TestSplitGetRequest() {
    HttpRequestParser parser(64U * 1024U);
    Buffer buffer;

    buffer.Append(
        "GET /search?keyword=cpp HTTP/1.1\r\n"
        "Host: local");

    Expect(
        parser.Parse(buffer) ==
            HttpRequestParser::ParseResult::NeedMoreData,
        "split GET should initially need more data");

    buffer.Append(
        "host\r\n"
        "Connection: keep-alive\r\n"
        "\r\n");

    Expect(
        parser.Parse(buffer) ==
            HttpRequestParser::ParseResult::Complete,
        "split GET should become complete");

    HttpRequest request = parser.TakeRequest();

    Expect(
        request.GetMethod() ==
            HttpRequest::Method::Get,
        "GET method was not parsed");

    Expect(
        request.GetVersion() ==
            HttpRequest::Version::Http11,
        "HTTP/1.1 version was not parsed");

    Expect(
        request.Path() == "/search",
        "GET path was not parsed");

    Expect(
        request.Query() == "keyword=cpp",
        "GET query was not parsed");

    Expect(
        request.ShouldKeepAlive(),
        "HTTP/1.1 keep-alive was not detected");

    Expect(
        parser.GetState() ==
            HttpRequestParser::State::RequestLine,
        "TakeRequest did not reset parser");
}

void TestSplitPostBody() {
    HttpRequestParser parser(64U * 1024U);
    Buffer buffer;

    buffer.Append(
        "POST /echo HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Content-Length: 5\r\n"
        "\r\n"
        "he");

    Expect(
        parser.Parse(buffer) ==
            HttpRequestParser::ParseResult::NeedMoreData,
        "incomplete POST body should need more data");

    Expect(
        parser.GetState() ==
            HttpRequestParser::State::Body,
        "parser should wait in Body state");

    Expect(
        parser.ContentLength() == 5,
        "Content-Length should be 5");

    buffer.Append("llo");

    Expect(
        parser.Parse(buffer) ==
            HttpRequestParser::ParseResult::Complete,
        "POST body should become complete");

    HttpRequest request = parser.TakeRequest();

    Expect(
        request.GetMethod() ==
            HttpRequest::Method::Post,
        "POST method was not parsed");

    Expect(
        request.Body() == "hello",
        "POST body was not parsed");
}

void TestPipelinedRequests() {
    HttpRequestParser parser(64U * 1024U);
    Buffer buffer;

    buffer.Append(
        "GET /first HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n"
        "GET /second HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Connection: close\r\n"
        "\r\n");

    Expect(
        parser.Parse(buffer) ==
            HttpRequestParser::ParseResult::Complete,
        "first pipelined request should complete");

    const HttpRequest first =
        parser.TakeRequest();

    Expect(
        first.Path() == "/first",
        "first pipelined path was incorrect");

    Expect(
        buffer.ReadableBytes() > 0,
        "second request should remain in Buffer");

    Expect(
        parser.Parse(buffer) ==
            HttpRequestParser::ParseResult::Complete,
        "second pipelined request should complete");

    const HttpRequest second =
        parser.TakeRequest();

    Expect(
        second.Path() == "/second",
        "second pipelined path was incorrect");

    Expect(
        !second.ShouldKeepAlive(),
        "Connection: close was not detected");

    Expect(
        buffer.ReadableBytes() == 0,
        "Buffer should be empty after both requests");
}

void TestUnsupportedMethod() {
    HttpRequestParser parser(4096);
    Buffer buffer;

    buffer.Append(
        "DELETE /file HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n");

    Expect(
        parser.Parse(buffer) ==
            HttpRequestParser::ParseResult::
                MethodNotAllowed,
        "DELETE should return MethodNotAllowed");
}

void TestDuplicateContentLength() {
    HttpRequestParser parser(4096);
    Buffer buffer;

    buffer.Append(
        "POST /echo HTTP/1.1\r\n"
        "Content-Length: 5\r\n"
        "Content-Length: 5\r\n"
        "\r\n"
        "hello");

    Expect(
        parser.Parse(buffer) ==
            HttpRequestParser::ParseResult::BadRequest,
        "duplicate Content-Length should be rejected");
}

void TestTransferEncodingRejected() {
    HttpRequestParser parser(4096);
    Buffer buffer;

    buffer.Append(
        "POST /echo HTTP/1.1\r\n"
        "Transfer-Encoding: chunked\r\n"
        "\r\n"
        "5\r\nhello\r\n0\r\n\r\n");

    Expect(
        parser.Parse(buffer) ==
            HttpRequestParser::ParseResult::BadRequest,
        "Transfer-Encoding should be rejected");
}

void TestPayloadTooLarge() {
    HttpRequestParser parser(64);
    Buffer buffer;

    buffer.Append(
        "POST /echo HTTP/1.1\r\n"
        "Content-Length: 100\r\n"
        "\r\n");

    Expect(
        parser.Parse(buffer) ==
            HttpRequestParser::ParseResult::
                PayloadTooLarge,
        "oversized declared body should return 413 result");
}

    // ─── 重复Host必须被拒绝 ───

    void TestDuplicateHostRejected() {
    HttpRequestParser parser(4096);
    Buffer buffer;

    buffer.Append(
        "GET / HTTP/1.1\r\n"
        "Host: first.example\r\n"
        "HOST: second.example\r\n"
        "\r\n");

    Expect(
        parser.Parse(buffer) ==
            HttpRequestParser::ParseResult::BadRequest,
        "duplicate Host should be rejected");
}

    // ─── 完成一份请求后必须重置Host状态 ───

    void TestHostStateReset() {
    HttpRequestParser parser(4096);
    Buffer buffer;

    buffer.Append(
        "GET /first HTTP/1.1\r\n"
        "Host: first.example\r\n"
        "\r\n");

    Expect(
        parser.Parse(buffer) ==
            HttpRequestParser::ParseResult::Complete,
        "first request should complete");

    const HttpRequest firstRequest =
        parser.TakeRequest();

    Expect(
        firstRequest.Path() == "/first",
        "first request path was incorrect");

    buffer.Append(
        "GET /second HTTP/1.1\r\n"
        "Host: second.example\r\n"
        "\r\n");

    Expect(
        parser.Parse(buffer) ==
            HttpRequestParser::ParseResult::Complete,
        "Host state should reset for next request");

    const HttpRequest secondRequest =
        parser.TakeRequest();

    Expect(
        secondRequest.Path() == "/second",
        "second request path was incorrect");
}

}  // namespace

int main() {
    try {
        TestSplitGetRequest();
        TestSplitPostBody();
        TestPipelinedRequests();
        TestUnsupportedMethod();
        TestDuplicateContentLength();
        TestTransferEncodingRejected();
        TestPayloadTooLarge();
        TestDuplicateHostRejected();
        TestHostStateReset();

        std::cout
            << "[PASS] HttpRequestParser tests passed\n";

        return 0;
    } catch (const std::exception& error) {
        std::cerr
            << "[FAIL] "
            << error.what()
            << '\n';

        return 1;
    }
}
#include "http/HttpResponse.h"

#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

using webserver::http::HttpResponse;

void Expect(
    const bool condition,
    const std::string_view message) {
    if (!condition) {
        throw std::runtime_error(
            std::string(message));
    }
}

void ExpectContains(
    const std::string_view text,
    const std::string_view expected,
    const std::string_view message) {
    Expect(
        text.find(expected) !=
            std::string_view::npos,
        message);
}

void TestOkKeepAliveResponse() {
    HttpResponse response;

    response.SetContentType(
        "text/html; charset=utf-8");
    response.SetHeader(
        "Server",
        "WindowsWebServer");
    response.SetBody("<h1>Hello</h1>");
    response.SetKeepAlive(true);

    const std::string serialized =
        response.Serialize();

    Expect(
        serialized.rfind(
            "HTTP/1.1 200 OK\r\n",
            0) == 0,
        "200 status line was incorrect");

    ExpectContains(
        serialized,
        "content-type: text/html; charset=utf-8\r\n",
        "Content-Type was missing");

    ExpectContains(
        serialized,
        "server: WindowsWebServer\r\n",
        "Server header was missing");

    ExpectContains(
        serialized,
        "content-length: 14\r\n",
        "Content-Length was incorrect");

    ExpectContains(
        serialized,
        "connection: keep-alive\r\n",
        "keep-alive header was incorrect");

    ExpectContains(
        serialized,
        "\r\n\r\n<h1>Hello</h1>",
        "response body separator was incorrect");
}

void TestNotFoundResponse() {
    HttpResponse response(
        HttpResponse::StatusCode::NotFound);

    response.SetContentType(
        "text/plain; charset=utf-8");
    response.SetBody("not found");

    const std::string serialized =
        response.Serialize();

    Expect(
        serialized.rfind(
            "HTTP/1.1 404 Not Found\r\n",
            0) == 0,
        "404 status line was incorrect");

    ExpectContains(
        serialized,
        "content-length: 9\r\n",
        "404 Content-Length was incorrect");

    ExpectContains(
        serialized,
        "connection: close\r\n",
        "default connection should be close");
}

void TestBinaryBody() {
    HttpResponse response;

    std::string binaryBody;
    binaryBody.push_back('A');
    binaryBody.push_back('\0');
    binaryBody.push_back('B');

    response.SetContentType(
        "application/octet-stream");
    response.SetBody(binaryBody);

    const std::string serialized =
        response.Serialize();

    ExpectContains(
        serialized,
        "content-length: 3\r\n",
        "binary Content-Length was incorrect");

    Expect(
        serialized.size() >= binaryBody.size(),
        "serialized binary response was too small");

    Expect(
        serialized.compare(
            serialized.size() - binaryBody.size(),
            binaryBody.size(),
            binaryBody) == 0,
        "binary response body was truncated");
}

void TestReservedHeadersRejected() {
    HttpResponse response;

    bool contentLengthRejected = false;
    bool connectionRejected = false;
    bool transferEncodingRejected = false;

    try {
        response.SetHeader(
            "Content-Length",
            "100");
    } catch (const std::invalid_argument&) {
        contentLengthRejected = true;
    }

    try {
        response.SetHeader(
            "Connection",
            "keep-alive");
    } catch (const std::invalid_argument&) {
        connectionRejected = true;
    }

    try {
        response.SetHeader(
            "Transfer-Encoding",
            "chunked");
    } catch (const std::invalid_argument&) {
        transferEncodingRejected = true;
    }

    Expect(
        contentLengthRejected,
        "manual Content-Length should be rejected");

    Expect(
        connectionRejected,
        "manual Connection should be rejected");

    Expect(
        transferEncodingRejected,
        "Transfer-Encoding should be rejected");
}

void TestHeaderInjectionRejected() {
    HttpResponse response;

    bool rejected = false;

    try {
        response.SetHeader(
            "X-Test",
            "safe\r\nInjected: value");
    } catch (const std::invalid_argument&) {
        rejected = true;
    }

    Expect(
        rejected,
        "CRLF header injection should be rejected");
}

}  // namespace

int main() {
    try {
        TestOkKeepAliveResponse();
        TestNotFoundResponse();
        TestBinaryBody();
        TestReservedHeadersRejected();
        TestHeaderInjectionRejected();

        std::cout
            << "[PASS] HttpResponse tests passed\n";

        return 0;
    } catch (const std::exception& error) {
        std::cerr
            << "[FAIL] "
            << error.what()
            << '\n';

        return 1;
    }
}
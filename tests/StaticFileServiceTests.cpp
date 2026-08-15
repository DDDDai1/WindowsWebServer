#include "http/HttpRequest.h"
#include "http/HttpResponse.h"
#include "http/StaticFileService.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>

namespace {

using webserver::http::HttpRequest;
using webserver::http::HttpResponse;
using webserver::http::StaticFileService;

void Expect(
    const bool condition,
    const std::string_view message) {
    if (!condition) {
        throw std::runtime_error(
            std::string(message));
    }
}

class TemporaryDirectory final {
public:
    TemporaryDirectory() {
        const auto uniqueValue =
            std::chrono::steady_clock::now()
                .time_since_epoch()
                .count();

        path_ =
            std::filesystem::temp_directory_path() /
            ("webserver_static_test_" +
             std::to_string(uniqueValue));

        std::filesystem::create_directories(
            path_);
    }

    ~TemporaryDirectory() noexcept {
        std::error_code error;
        std::filesystem::remove_all(
            path_,
            error);
    }

    TemporaryDirectory(
        const TemporaryDirectory&) = delete;

    TemporaryDirectory& operator=(
        const TemporaryDirectory&) = delete;

    [[nodiscard]]
    const std::filesystem::path&
    Path() const noexcept {
        return path_;
    }

private:
    std::filesystem::path path_;
};

void WriteBinaryFile(
    const std::filesystem::path& path,
    const std::string_view content) {
    std::filesystem::create_directories(
        path.parent_path());

    std::ofstream file(
        path,
        std::ios::binary);

    if (!file.is_open()) {
        throw std::runtime_error(
            "Failed to create test file");
    }

    file.write(
        content.data(),
        static_cast<std::streamsize>(
            content.size()));

    if (!file) {
        throw std::runtime_error(
            "Failed to write test file");
    }
}

HttpRequest MakeRequest(
    const HttpRequest::Method method,
    std::string path,
    const bool keepAlive = true) {
    HttpRequest request;

    request.SetMethod(method);
    request.SetVersion(
        HttpRequest::Version::Http11);
    request.SetPath(std::move(path));

    if (!keepAlive) {
        request.SetHeader(
            "connection",
            "close");
    }

    return request;
}

void TestIndexAndMimeTypes(
    const std::filesystem::path& root) {
    WriteBinaryFile(
        root / "index.html",
        "<h1>index</h1>");

    WriteBinaryFile(
        root / "style.CSS",
        "body{}");

    StaticFileService service(
        root,
        1024U * 1024U);

    const HttpResponse indexResponse =
        service.Serve(
            MakeRequest(
                HttpRequest::Method::Get,
                "/"));

    Expect(
        indexResponse.GetStatusCode() ==
            HttpResponse::StatusCode::Ok,
        "root path should return 200");

    Expect(
        indexResponse.Body() ==
            "<h1>index</h1>",
        "index body was incorrect");

    Expect(
        indexResponse.IsKeepAlive(),
        "HTTP/1.1 response should keep alive");

    const auto indexType =
        indexResponse.AllHeaders().find(
            "content-type");

    Expect(
        indexType !=
            indexResponse.AllHeaders().end() &&
        indexType->second ==
            "text/html; charset=utf-8",
        "HTML MIME type was incorrect");

    const HttpResponse cssResponse =
        service.Serve(
            MakeRequest(
                HttpRequest::Method::Get,
                "/style.CSS"));

    const auto cssType =
        cssResponse.AllHeaders().find(
            "content-type");

    Expect(
        cssType !=
            cssResponse.AllHeaders().end() &&
        cssType->second ==
            "text/css; charset=utf-8",
        "CSS MIME type should ignore case");
}

void TestBinaryFile(
    const std::filesystem::path& root) {
    std::string binary;
    binary.push_back('A');
    binary.push_back('\0');
    binary.push_back('B');

    WriteBinaryFile(
        root / "image" / "file.bin",
        binary);

    StaticFileService service(
        root,
        1024U * 1024U);

    const HttpResponse response =
        service.Serve(
            MakeRequest(
                HttpRequest::Method::Get,
                "/image/file.bin"));

    Expect(
        response.GetStatusCode() ==
            HttpResponse::StatusCode::Ok,
        "binary file should return 200");

    Expect(
        response.Body() == binary,
        "binary file was truncated");

    const auto type =
        response.AllHeaders().find(
            "content-type");

    Expect(
        type != response.AllHeaders().end() &&
        type->second ==
            "application/octet-stream",
        "unknown extension MIME was incorrect");
}

void TestErrors(
    const std::filesystem::path& root) {
    WriteBinaryFile(
        root / "index.html",
        "index");

    WriteBinaryFile(
        root / "large.txt",
        "12345");

    StaticFileService service(
        root,
        4U);

    const HttpResponse missing =
        service.Serve(
            MakeRequest(
                HttpRequest::Method::Get,
                "/missing.html"));

    Expect(
        missing.GetStatusCode() ==
            HttpResponse::StatusCode::NotFound,
        "missing file should return 404");

    const HttpResponse traversal =
        service.Serve(
            MakeRequest(
                HttpRequest::Method::Get,
                "/%2e%2e/secret.txt"));

    Expect(
        traversal.GetStatusCode() ==
            HttpResponse::StatusCode::BadRequest,
        "encoded traversal should return 400");

    const HttpResponse backslash =
        service.Serve(
            MakeRequest(
                HttpRequest::Method::Get,
                "/safe%5c..%5csecret.txt"));

    Expect(
        backslash.GetStatusCode() ==
            HttpResponse::StatusCode::BadRequest,
        "encoded backslash should return 400");

    const HttpResponse malformedEncoding =
        service.Serve(
            MakeRequest(
                HttpRequest::Method::Get,
                "/file%2"));

    Expect(
        malformedEncoding.GetStatusCode() ==
            HttpResponse::StatusCode::BadRequest,
        "malformed percent encoding should return 400");

    const HttpResponse deviceName =
        service.Serve(
            MakeRequest(
                HttpRequest::Method::Get,
                "/CON.txt"));

    Expect(
        deviceName.GetStatusCode() ==
            HttpResponse::StatusCode::BadRequest,
        "Windows device name should return 400");

    const HttpResponse methodNotAllowed =
        service.Serve(
            MakeRequest(
                HttpRequest::Method::Post,
                "/index.html"));

    Expect(
        methodNotAllowed.GetStatusCode() ==
            HttpResponse::StatusCode::
                MethodNotAllowed,
        "POST static file should return 405");

    const HttpResponse oversized =
        service.Serve(
            MakeRequest(
                HttpRequest::Method::Get,
                "/large.txt"));

    Expect(
        oversized.GetStatusCode() ==
            HttpResponse::StatusCode::
                InternalServerError,
        "oversized response file should return 500");
}

}  // namespace

int main() {
    try {
        TemporaryDirectory temporaryDirectory;

        TestIndexAndMimeTypes(
            temporaryDirectory.Path());

        TestBinaryFile(
            temporaryDirectory.Path());

        TestErrors(
            temporaryDirectory.Path());

        std::cout
            << "[PASS] StaticFileService tests passed\n";

        return 0;
    } catch (const std::exception& error) {
        std::cerr
            << "[FAIL] "
            << error.what()
            << '\n';

        return 1;
    }
}
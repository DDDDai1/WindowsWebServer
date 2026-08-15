cmake_minimum_required(VERSION 3.22)

project(WindowsWebServer VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Visual Studio 属于多配置生成器。按配置分目录，避免 Debug/Release 互相覆盖。
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_SOURCE_DIR}/bin/Debug")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_SOURCE_DIR}/bin/Release")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_SOURCE_DIR}/bin/RelWithDebInfo")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_SOURCE_DIR}/bin/MinSizeRel")

add_library(wepoll STATIC
    third_party/wepoll/wepoll.c
)

target_include_directories(wepoll
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/wepoll"
)

target_compile_definitions(wepoll
    PRIVATE
        WIN32_LEAN_AND_MEAN
        NOMINMAX
)

add_executable(webserver
        src/main.cpp

        include/platform/EpollHandle.h
        include/platform/SocketHandle.h
        include/platform/SocketOperations.h
        include/platform/WinSockRuntime.h
        src/platform/EpollHandle.cpp
        src/platform/SocketOperations.cpp
        src/platform/WinSockRuntime.cpp

        include/server/Acceptor.h
        include/server/Buffer.h
        include/server/Channel.h
        include/server/EventLoop.h
        include/server/ServerConfig.h
        include/server/TcpConnection.h
        src/server/Acceptor.cpp
        src/server/Buffer.cpp
        src/server/Channel.cpp
        src/server/EventLoop.cpp
        src/server/TcpConnection.cpp

        include/http/HttpRequest.h
        include/http/HttpRequestParser.h
        include/http/HttpResponse.h
        include/http/StaticFileService.h
        include/http/HttpSession.h
        src/http/HttpRequest.cpp
        src/http/HttpRequestParser.cpp
        src/http/HttpResponse.cpp
        src/http/StaticFileService.cpp
        src/http/HttpSession.cpp

)

target_include_directories(webserver
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_compile_definitions(webserver
    PRIVATE
        WIN32_LEAN_AND_MEAN
        NOMINMAX
)

target_link_libraries(webserver
    PRIVATE
        wepoll
        Ws2_32
)

if(MSVC)
    target_compile_options(webserver PRIVATE /W4 /permissive- /utf-8 /EHsc)
endif()

include(CTest)

if(BUILD_TESTING)
    # ─── HTTP解析器独立测试程序 ───
    add_executable(http_request_parser_tests
            tests/HttpRequestParserTests.cpp

            include/http/HttpRequest.h
            include/http/HttpRequestParser.h
            include/server/Buffer.h

            src/http/HttpRequest.cpp
            src/http/HttpRequestParser.cpp
            src/server/Buffer.cpp
    )

    target_include_directories(http_request_parser_tests
            PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/include"
    )

    if(MSVC)
        target_compile_options(
                http_request_parser_tests
                PRIVATE
                /W4
                /permissive-
                /utf-8
                /EHsc
        )
    endif()

    add_test(
            NAME http_request_parser_tests
            COMMAND http_request_parser_tests
    )

    # ─── HttpResponse独立测试 ───

    add_executable(http_response_tests
            tests/HttpResponseTests.cpp
            include/http/HttpResponse.h
            src/http/HttpResponse.cpp
    )

    target_include_directories(http_response_tests
            PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/include"
    )

    if(MSVC)
        target_compile_options(
                http_response_tests
                PRIVATE
                /W4
                /permissive-
                /utf-8
                /EHsc
        )
    endif()

    add_test(
            NAME http_response_tests
            COMMAND http_response_tests
    )

    # ─── StaticFileService独立测试 ───

    add_executable(static_file_service_tests
            tests/StaticFileServiceTests.cpp

            include/http/HttpRequest.h
            include/http/HttpResponse.h
            include/http/StaticFileService.h

            src/http/HttpRequest.cpp
            src/http/HttpResponse.cpp
            src/http/StaticFileService.cpp
    )

    target_include_directories(static_file_service_tests
            PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/include"
    )

    if(MSVC)
        target_compile_options(
                static_file_service_tests
                PRIVATE
                /W4
                /permissive-
                /utf-8
                /EHsc
        )
    endif()

    add_test(
            NAME static_file_service_tests
            COMMAND static_file_service_tests
    )

endif()

# 将静态资源复制到可执行文件旁，后续阶段可直接使用运行目录定位资源。
add_custom_command(TARGET webserver POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/resources"
            "$<TARGET_FILE_DIR:webserver>/resources"
    COMMENT "Copying static resources"
)

set_property(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" PROPERTY VS_STARTUP_PROJECT webserver)

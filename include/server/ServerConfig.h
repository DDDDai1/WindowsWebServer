#pragma once

#include <winsock2.h>

#include <cstddef>
#include <cstdint>
#include <string>

namespace webserver::server {

// 所有可调参数集中管理，避免网络模块内散落魔法数字。
struct ServerConfig final {
    std::string listenAddress{"127.0.0.1"};
    std::uint16_t port{8080};
    int listenBacklog{SOMAXCONN};
    std::size_t initialBufferSize{4096};
    std::size_t maximumRequestBytes{64U * 1024U};
};

}  // namespace webserver::server

#pragma once

#include <winsock2.h>

#include <cstddef>
#include <cstdint>
#include <string>

namespace webserver::server {

// 所有可调参数集中管理，避免网络模块内散落魔法数字。
struct ServerConfig final {
    //监听地址
    std::string listenAddress{"127.0.0.1"};
    //监听端口
    std::uint16_t port{8080};
    //等待连接队列长度
    int listenBacklog{SOMAXCONN};
    //Buffer 初始大小
    std::size_t initialBufferSize{4096};
    //单个请求最大字节数
    std::size_t maximumRequestBytes{64U * 1024U};

    // 静态资源根目录。
    // 相对路径按照服务器运行时工作目录解释。
    std::string resourceDirectory{"resources"};

    // 当前阶段会将整个静态文件读入内存，
    // 因此限制单个文件大小，防止异常内存占用。
    std::size_t maximumStaticFileBytes{
        16U * 1024U * 1024U
    };
};

}  // namespace webserver::server

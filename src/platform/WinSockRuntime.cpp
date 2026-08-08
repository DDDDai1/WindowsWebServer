#include "platform/WinSockRuntime.h"

#include <sstream>
#include <stdexcept>

namespace webserver::platform {

WinSockRuntime::WinSockRuntime() {
    WSADATA data{};
    const int result = ::WSAStartup(MAKEWORD(2, 2), &data);
    if (result != 0) {
        std::ostringstream message;
        message << "WSAStartup failed, error=" << result;
        throw std::runtime_error(message.str());
    }

    if (LOBYTE(data.wVersion) != 2 || HIBYTE(data.wVersion) != 2) {
        ::WSACleanup();
        throw std::runtime_error("Winsock 2.2 is not available");
    }
}

WinSockRuntime::~WinSockRuntime() noexcept {
    ::WSACleanup();
}

}  // namespace webserver::platform

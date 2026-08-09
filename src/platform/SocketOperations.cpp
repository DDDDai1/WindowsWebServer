#include "platform/SocketOperations.h"

#include <string>
#include <system_error>

namespace webserver::platform {

    int GetLastSocketError() noexcept {
        return ::WSAGetLastError();
    }

    bool IsWouldBlock(const int errorCode) noexcept {
        return errorCode == WSAEWOULDBLOCK;
    }

    [[noreturn]] void ThrowSocketError(const std::string_view operation) {
        // 必须先保存错误码，避免后续函数调用覆盖线程错误状态。
        const int errorCode = GetLastSocketError();

        throw std::system_error(
            errorCode,
            std::system_category(),
            std::string(operation));
    }

    void SetNonBlocking(const SOCKET socket) {
        // FIONBIO 的参数为 1 时启用非阻塞，为 0 时恢复阻塞。
        u_long nonBlockingMode = 1UL;

        if (::ioctlsocket(socket, FIONBIO, &nonBlockingMode) == SOCKET_ERROR) {
            ThrowSocketError("ioctlsocket(FIONBIO) failed");
        }
    }

}  // namespace webserver::platform
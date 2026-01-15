#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <sys/socket.h>

namespace pulseproxy::net {

struct ConnectResult {
  int fd{-1};
  bool in_progress{false};
};

[[nodiscard]] std::string describeAddress(const sockaddr_storage& address, bool include_port = true);
[[nodiscard]] std::string endpointToString(std::string_view host, std::uint16_t port);
[[nodiscard]] std::string errnoMessage(int error_code);

void setNonBlocking(int fd);
void setCloseOnExec(int fd);
void setReuseAddr(int fd);
void setReusePort(int fd);
void setTcpNoDelay(int fd, bool enabled);
void setKeepAlive(int fd, bool enabled = true);

[[nodiscard]] int createListener(
    const std::string& host,
    std::uint16_t port,
    int backlog,
    bool reuse_port);

[[nodiscard]] int acceptNonBlocking(
    int listener_fd,
    sockaddr_storage* out_address,
    socklen_t* out_length);

[[nodiscard]] ConnectResult connectNonBlocking(const std::string& host, std::uint16_t port);
[[nodiscard]] int socketError(int fd);

}  // namespace pulseproxy::net

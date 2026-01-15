#include "pulseproxy/net/socket_ops.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/tcp.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <stdexcept>

namespace pulseproxy::net {
namespace {

void throwSystemError(const std::string& action) {
  throw std::runtime_error(action + ": " + errnoMessage(errno));
}

}  // namespace

std::string describeAddress(const sockaddr_storage& address, const bool include_port) {
  char host[NI_MAXHOST] = {};
  char service[NI_MAXSERV] = {};
  const auto* addr = reinterpret_cast<const sockaddr*>(&address);
  const auto flags = include_port ? 0 : NI_NUMERICSERV;
  const auto rc = ::getnameinfo(
      addr,
      address.ss_family == AF_INET ? sizeof(sockaddr_in) : sizeof(sockaddr_in6),
      host,
      sizeof(host),
      service,
      sizeof(service),
      NI_NUMERICHOST | flags);
  if (rc != 0) {
    return "unknown";
  }
  if (!include_port) {
    return std::string(host);
  }
  return endpointToString(host, static_cast<std::uint16_t>(std::stoi(service)));
}

std::string endpointToString(const std::string_view host, const std::uint16_t port) {
  return std::string(host) + ":" + std::to_string(port);
}

std::string errnoMessage(const int error_code) {
  return std::strerror(error_code);
}

void setNonBlocking(const int fd) {
  const auto flags = ::fcntl(fd, F_GETFL, 0);
  if (flags == -1) {
    throwSystemError("fcntl(F_GETFL)");
  }
  if (::fcntl(fd, F_SETFL, flags | O_NONBLOCK) == -1) {
    throwSystemError("fcntl(F_SETFL)");
  }
}

void setCloseOnExec(const int fd) {
  const auto flags = ::fcntl(fd, F_GETFD, 0);
  if (flags == -1) {
    throwSystemError("fcntl(F_GETFD)");
  }
  if (::fcntl(fd, F_SETFD, flags | FD_CLOEXEC) == -1) {
    throwSystemError("fcntl(F_SETFD)");
  }
}

void setReuseAddr(const int fd) {
  int enabled = 1;
  if (::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &enabled, sizeof(enabled)) == -1) {
    throwSystemError("setsockopt(SO_REUSEADDR)");
  }
}

void setReusePort(const int fd) {
  int enabled = 1;
  if (::setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &enabled, sizeof(enabled)) == -1) {
    throwSystemError("setsockopt(SO_REUSEPORT)");
  }
}

void setTcpNoDelay(const int fd, const bool enabled) {
  int value = enabled ? 1 : 0;
  if (::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &value, sizeof(value)) == -1) {
    throwSystemError("setsockopt(TCP_NODELAY)");
  }
}

void setKeepAlive(const int fd, const bool enabled) {
  int value = enabled ? 1 : 0;
  if (::setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &value, sizeof(value)) == -1) {
    throwSystemError("setsockopt(SO_KEEPALIVE)");
  }
}

int createListener(
    const std::string& host,
    const std::uint16_t port,
    const int backlog,
    const bool reuse_port) {
  addrinfo hints{};
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  hints.ai_flags = AI_PASSIVE;

  addrinfo* results = nullptr;
  const auto service = std::to_string(port);
  const auto rc = ::getaddrinfo(host.empty() ? nullptr : host.c_str(), service.c_str(), &hints, &results);
  if (rc != 0) {
    throw std::runtime_error("getaddrinfo(listen): " + std::string(::gai_strerror(rc)));
  }

  int listener = -1;
  for (auto* current = results; current != nullptr; current = current->ai_next) {
    listener = ::socket(
        current->ai_family,
        current->ai_socktype | SOCK_NONBLOCK | SOCK_CLOEXEC,
        current->ai_protocol);
    if (listener == -1) {
      continue;
    }

    try {
      setReuseAddr(listener);
      if (reuse_port) {
        setReusePort(listener);
      }
      if (::bind(listener, current->ai_addr, current->ai_addrlen) == -1) {
        ::close(listener);
        listener = -1;
        continue;
      }
      if (::listen(listener, backlog) == -1) {
        throwSystemError("listen");
      }
      break;
    } catch (...) {
      ::close(listener);
      listener = -1;
      ::freeaddrinfo(results);
      throw;
    }
  }

  ::freeaddrinfo(results);
  if (listener == -1) {
    throw std::runtime_error("unable to bind listener to " + endpointToString(host, port));
  }
  return listener;
}

int acceptNonBlocking(
    const int listener_fd,
    sockaddr_storage* const out_address,
    socklen_t* const out_length) {
  return ::accept4(listener_fd, reinterpret_cast<sockaddr*>(out_address), out_length, SOCK_NONBLOCK | SOCK_CLOEXEC);
}

ConnectResult connectNonBlocking(const std::string& host, const std::uint16_t port) {
  addrinfo hints{};
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;

  addrinfo* results = nullptr;
  const auto service = std::to_string(port);
  const auto rc = ::getaddrinfo(host.c_str(), service.c_str(), &hints, &results);
  if (rc != 0) {
    throw std::runtime_error("getaddrinfo(connect): " + std::string(::gai_strerror(rc)));
  }

  int last_error = ECONNREFUSED;
  for (auto* current = results; current != nullptr; current = current->ai_next) {
    const int fd = ::socket(
        current->ai_family,
        current->ai_socktype | SOCK_NONBLOCK | SOCK_CLOEXEC,
        current->ai_protocol);
    if (fd == -1) {
      last_error = errno;
      continue;
    }

    const int connect_rc = ::connect(fd, current->ai_addr, current->ai_addrlen);
    if (connect_rc == 0) {
      ::freeaddrinfo(results);
      return ConnectResult{.fd = fd, .in_progress = false};
    }
    if (errno == EINPROGRESS) {
      ::freeaddrinfo(results);
      return ConnectResult{.fd = fd, .in_progress = true};
    }

    last_error = errno;
    ::close(fd);
  }

  ::freeaddrinfo(results);
  throw std::runtime_error(
      "unable to connect to " + endpointToString(host, port) + ": " + errnoMessage(last_error));
}

int socketError(const int fd) {
  int error = 0;
  socklen_t length = sizeof(error);
  if (::getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &length) == -1) {
    return errno;
  }
  return error;
}

}  // namespace pulseproxy::net

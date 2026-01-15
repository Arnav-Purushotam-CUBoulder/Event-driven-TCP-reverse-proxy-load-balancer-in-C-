#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <cstring>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

namespace {

int createListener(const std::string& host, const std::string& port) {
  addrinfo hints{};
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  hints.ai_flags = AI_PASSIVE;

  addrinfo* results = nullptr;
  const auto rc = ::getaddrinfo(host.c_str(), port.c_str(), &hints, &results);
  if (rc != 0) {
    throw std::runtime_error(::gai_strerror(rc));
  }

  int fd = -1;
  for (auto* current = results; current != nullptr; current = current->ai_next) {
    fd = ::socket(current->ai_family, current->ai_socktype, current->ai_protocol);
    if (fd == -1) {
      continue;
    }

    int enabled = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &enabled, sizeof(enabled));
    if (::bind(fd, current->ai_addr, current->ai_addrlen) == 0 && ::listen(fd, 512) == 0) {
      break;
    }
    ::close(fd);
    fd = -1;
  }

  ::freeaddrinfo(results);
  if (fd == -1) {
    throw std::runtime_error("unable to bind echo backend");
  }
  return fd;
}

void handleClient(int fd, const std::string prefix) {
  std::vector<char> buffer(65536);
  while (true) {
    const auto bytes = ::recv(fd, buffer.data(), buffer.size(), 0);
    if (bytes <= 0) {
      break;
    }
    if (!prefix.empty()) {
      ::send(fd, prefix.data(), prefix.size(), MSG_NOSIGNAL);
    }
    std::size_t written = 0;
    while (written < static_cast<std::size_t>(bytes)) {
      const auto sent = ::send(
          fd,
          buffer.data() + static_cast<std::ptrdiff_t>(written),
          static_cast<std::size_t>(bytes) - written,
          MSG_NOSIGNAL);
      if (sent <= 0) {
        ::close(fd);
        return;
      }
      written += static_cast<std::size_t>(sent);
    }
  }
  ::close(fd);
}

}  // namespace

int main(int argc, char** argv) {
  std::string host = "0.0.0.0";
  std::string port = "9001";
  std::string prefix;

  for (int index = 1; index < argc; ++index) {
    const std::string arg = argv[index];
    if (arg == "--host" && index + 1 < argc) {
      host = argv[++index];
    } else if (arg == "--port" && index + 1 < argc) {
      port = argv[++index];
    } else if (arg == "--response-prefix" && index + 1 < argc) {
      prefix = argv[++index];
    } else {
      std::cerr << "Usage: echo_backend [--host HOST] [--port PORT] [--response-prefix TEXT]\n";
      return 1;
    }
  }

  try {
    const int listener = createListener(host, port);
    std::cout << "echo_backend listening on " << host << ":" << port << '\n';
    while (true) {
      sockaddr_storage address{};
      socklen_t length = sizeof(address);
      const int client = ::accept(listener, reinterpret_cast<sockaddr*>(&address), &length);
      if (client == -1) {
        continue;
      }
      std::thread(handleClient, client, prefix).detach();
    }
  } catch (const std::exception& ex) {
    std::cerr << "echo_backend fatal: " << ex.what() << '\n';
    return 1;
  }
}

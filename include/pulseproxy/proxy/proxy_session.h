#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>

#include <sys/epoll.h>

#include "pulseproxy/net/buffer.h"

namespace pulseproxy::proxy {

enum class SessionPhase {
  ConnectingBackend,
  Streaming,
  Closing,
  Closed,
};

class ProxySession {
 public:
  ProxySession(
      std::uint64_t id,
      int client_fd,
      std::string client_ip,
      int backend_fd,
      std::string backend_id,
      bool backend_connecting,
      std::size_t max_pending_bytes_per_direction);
  ~ProxySession();

  ProxySession(const ProxySession&) = delete;
  ProxySession& operator=(const ProxySession&) = delete;

  [[nodiscard]] std::uint64_t id() const;
  [[nodiscard]] int clientFd() const;
  [[nodiscard]] int backendFd() const;
  [[nodiscard]] const std::string& clientIp() const;
  [[nodiscard]] const std::string& backendId() const;
  [[nodiscard]] SessionPhase phase() const;
  [[nodiscard]] bool backendConnecting() const;
  [[nodiscard]] bool shouldTerminate() const;
  [[nodiscard]] std::chrono::steady_clock::time_point lastActivityAt() const;

  [[nodiscard]] std::uint32_t desiredClientEvents() const;
  [[nodiscard]] std::uint32_t desiredBackendEvents() const;

  [[nodiscard]] net::ByteBuffer& clientToBackendBuffer();
  [[nodiscard]] net::ByteBuffer& backendToClientBuffer();
  [[nodiscard]] const net::ByteBuffer& clientToBackendBuffer() const;
  [[nodiscard]] const net::ByteBuffer& backendToClientBuffer() const;

  void noteActivity();
  void markBackendConnected();
  void markClientReadClosed();
  void markBackendReadClosed();
  void driveHalfClose();
  void forceClose();

 private:
  void closeFd(int& fd);

  std::uint64_t id_{0};
  int client_fd_{-1};
  std::string client_ip_;
  int backend_fd_{-1};
  std::string backend_id_;
  bool backend_connecting_{false};
  bool client_read_closed_{false};
  bool backend_read_closed_{false};
  bool client_write_shutdown_{false};
  bool backend_write_shutdown_{false};
  SessionPhase phase_{SessionPhase::Streaming};
  std::size_t max_pending_bytes_per_direction_{0};
  net::ByteBuffer client_to_backend_;
  net::ByteBuffer backend_to_client_;
  std::chrono::steady_clock::time_point last_activity_at_;
};

}  // namespace pulseproxy::proxy

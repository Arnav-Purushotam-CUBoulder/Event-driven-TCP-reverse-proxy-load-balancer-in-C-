#include "pulseproxy/proxy/proxy_session.h"

#include <sys/socket.h>
#include <unistd.h>

namespace pulseproxy::proxy {
namespace {

constexpr std::uint32_t kBaseInterest = EPOLLERR | EPOLLHUP | EPOLLRDHUP;

}  // namespace

ProxySession::ProxySession(
    const std::uint64_t id,
    const int client_fd,
    std::string client_ip,
    const int backend_fd,
    std::string backend_id,
    const bool backend_connecting,
    const std::size_t max_pending_bytes_per_direction)
    : id_(id),
      client_fd_(client_fd),
      client_ip_(std::move(client_ip)),
      backend_fd_(backend_fd),
      backend_id_(std::move(backend_id)),
      backend_connecting_(backend_connecting),
      phase_(backend_connecting ? SessionPhase::ConnectingBackend : SessionPhase::Streaming),
      max_pending_bytes_per_direction_(max_pending_bytes_per_direction),
      last_activity_at_(std::chrono::steady_clock::now()) {}

ProxySession::~ProxySession() {
  forceClose();
}

std::uint64_t ProxySession::id() const {
  return id_;
}

int ProxySession::clientFd() const {
  return client_fd_;
}

int ProxySession::backendFd() const {
  return backend_fd_;
}

const std::string& ProxySession::clientIp() const {
  return client_ip_;
}

const std::string& ProxySession::backendId() const {
  return backend_id_;
}

SessionPhase ProxySession::phase() const {
  return phase_;
}

bool ProxySession::backendConnecting() const {
  return backend_connecting_;
}

bool ProxySession::shouldTerminate() const {
  if (phase_ == SessionPhase::Closed) {
    return true;
  }
  return phase_ == SessionPhase::Closing && client_to_backend_.empty() && backend_to_client_.empty();
}

std::chrono::steady_clock::time_point ProxySession::lastActivityAt() const {
  return last_activity_at_;
}

std::uint32_t ProxySession::desiredClientEvents() const {
  if (client_fd_ == -1) {
    return 0;
  }

  std::uint32_t events = kBaseInterest;
  if (!client_read_closed_ && backend_fd_ != -1 &&
      client_to_backend_.readableBytes() < max_pending_bytes_per_direction_) {
    events |= EPOLLIN;
  }
  if (!backend_to_client_.empty() && !client_write_shutdown_) {
    events |= EPOLLOUT;
  }
  return events;
}

std::uint32_t ProxySession::desiredBackendEvents() const {
  if (backend_fd_ == -1) {
    return 0;
  }

  std::uint32_t events = kBaseInterest;
  if (backend_connecting_) {
    events |= EPOLLOUT;
    return events;
  }
  if (!backend_read_closed_ && client_fd_ != -1 &&
      backend_to_client_.readableBytes() < max_pending_bytes_per_direction_) {
    events |= EPOLLIN;
  }
  if (!client_to_backend_.empty() && !backend_write_shutdown_) {
    events |= EPOLLOUT;
  }
  return events;
}

net::ByteBuffer& ProxySession::clientToBackendBuffer() {
  return client_to_backend_;
}

net::ByteBuffer& ProxySession::backendToClientBuffer() {
  return backend_to_client_;
}

const net::ByteBuffer& ProxySession::clientToBackendBuffer() const {
  return client_to_backend_;
}

const net::ByteBuffer& ProxySession::backendToClientBuffer() const {
  return backend_to_client_;
}

void ProxySession::noteActivity() {
  last_activity_at_ = std::chrono::steady_clock::now();
}

void ProxySession::markBackendConnected() {
  backend_connecting_ = false;
  phase_ = SessionPhase::Streaming;
}

void ProxySession::markClientReadClosed() {
  client_read_closed_ = true;
}

void ProxySession::markBackendReadClosed() {
  backend_read_closed_ = true;
}

void ProxySession::driveHalfClose() {
  if (!backend_connecting_ && client_read_closed_ && client_to_backend_.empty() && backend_fd_ != -1 &&
      !backend_write_shutdown_) {
    ::shutdown(backend_fd_, SHUT_WR);
    backend_write_shutdown_ = true;
  }
  if (backend_read_closed_ && backend_to_client_.empty() && client_fd_ != -1 && !client_write_shutdown_) {
    ::shutdown(client_fd_, SHUT_WR);
    client_write_shutdown_ = true;
  }
  if ((client_read_closed_ || client_fd_ == -1) && (backend_read_closed_ || backend_fd_ == -1) &&
      client_to_backend_.empty() && backend_to_client_.empty()) {
    phase_ = SessionPhase::Closing;
  }
}

void ProxySession::forceClose() {
  if (phase_ == SessionPhase::Closed) {
    return;
  }
  closeFd(client_fd_);
  closeFd(backend_fd_);
  phase_ = SessionPhase::Closed;
}

void ProxySession::closeFd(int& fd) {
  if (fd != -1) {
    ::close(fd);
    fd = -1;
  }
}

}  // namespace pulseproxy::proxy

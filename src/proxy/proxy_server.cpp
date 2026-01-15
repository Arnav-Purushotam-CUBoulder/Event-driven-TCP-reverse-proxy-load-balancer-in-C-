#include "pulseproxy/proxy/proxy_server.h"

#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <vector>

#include "pulseproxy/net/socket_ops.h"

namespace pulseproxy::proxy {
namespace {

constexpr std::size_t kReadChunkSize = 64U * 1024U;

bool isWouldBlock(const int error_code) {
  return error_code == EAGAIN || error_code == EWOULDBLOCK;
}

std::string timestamp() {
  using clock = std::chrono::system_clock;
  const auto now = clock::to_time_t(clock::now());
  std::array<char, 64> buffer{};
  std::tm tm{};
  localtime_r(&now, &tm);
  std::strftime(buffer.data(), buffer.size(), "%Y-%m-%d %H:%M:%S", &tm);
  return std::string(buffer.data());
}

void logLine(const std::string_view message) {
  std::cout << "[" << timestamp() << "] " << message << std::endl;
}

std::string peerIp(const sockaddr_storage& address) {
  return net::describeAddress(address, false);
}

}  // namespace

ProxyServer::ProxyServer(std::string config_path, ServerControlFlags& control_flags)
    : config_path_(std::move(config_path)),
      control_flags_(control_flags) {}

ProxyServer::~ProxyServer() {
  for (auto& [probe_id, probe] : health_probes_) {
    (void)probe_id;
    if (probe.fd != -1) {
      ::close(probe.fd);
    }
  }
  for (auto& [session_id, session] : sessions_) {
    (void)session_id;
    session->forceClose();
  }
  if (listener_fd_ != -1) {
    ::close(listener_fd_);
  }
}

void ProxyServer::run() {
  initialize();

  while (true) {
    processControlFlags();
    scheduleHealthChecks();
    sweepTimeouts();
    sweepRateLimiter();
    maybeLogMetrics(false);

    if (shutting_down_ && sessions_.empty()) {
      break;
    }

    const auto events = reactor_.wait(computePollTimeoutMs(), config_.max_events);
    for (const auto& event : events) {
      handleEvent(event);
    }
  }

  maybeLogMetrics(true);
  logLine("proxy exited cleanly");
}

void ProxyServer::initialize() {
  if (initialized_) {
    return;
  }

  config_ = config::parseConfigFile(config_path_);
  backend_pool_.replaceBackends(config_.backends);
  openListener();
  const auto now = std::chrono::steady_clock::now();
  next_health_check_at_ = now;
  next_metrics_log_at_ = config_.metrics_log_interval_ms > 0
                             ? now + std::chrono::milliseconds(config_.metrics_log_interval_ms)
                             : std::chrono::steady_clock::time_point::max();
  initialized_ = true;

  logLine("listening on " + net::endpointToString(config_.listen_host, config_.listen_port) +
          " strategy=" + config::toString(config_.strategy) +
          " backends=" + std::to_string(config_.backends.size()));
}

void ProxyServer::openListener() {
  listener_fd_ = net::createListener(
      config_.listen_host, config_.listen_port, config_.listen_backlog, config_.reuse_port);
  reactor_.add(listener_fd_, EPOLLIN | EPOLLERR | EPOLLHUP);
  descriptors_[listener_fd_] = DescriptorInfo{.kind = DescriptorKind::Listener, .token = 0};
}

void ProxyServer::startShutdown() {
  if (shutting_down_) {
    return;
  }

  shutting_down_ = true;
  shutdown_started_at_ = std::chrono::steady_clock::now();
  if (listener_fd_ != -1) {
    reactor_.remove(listener_fd_);
    descriptors_.erase(listener_fd_);
    ::close(listener_fd_);
    listener_fd_ = -1;
  }
  logLine("graceful shutdown started");
}

void ProxyServer::reloadConfig() {
  auto reloaded = config::parseConfigFile(config_path_);
  if (reloaded.listen_host != config_.listen_host || reloaded.listen_port != config_.listen_port ||
      reloaded.listen_backlog != config_.listen_backlog || reloaded.reuse_port != config_.reuse_port) {
    logLine("reload ignored listener changes; restart required to move the listening socket");
    reloaded.listen_host = config_.listen_host;
    reloaded.listen_port = config_.listen_port;
    reloaded.listen_backlog = config_.listen_backlog;
    reloaded.reuse_port = config_.reuse_port;
  }

  config_ = std::move(reloaded);
  backend_pool_.replaceBackends(config_.backends);
  next_health_check_at_ = std::chrono::steady_clock::now();
  next_metrics_log_at_ = config_.metrics_log_interval_ms > 0
                             ? next_health_check_at_ + std::chrono::milliseconds(config_.metrics_log_interval_ms)
                             : std::chrono::steady_clock::time_point::max();
  logLine("config reloaded");
}

void ProxyServer::handleEvent(const epoll_event& event) {
  const auto descriptor = descriptors_.find(event.data.fd);
  if (descriptor == descriptors_.end()) {
    return;
  }

  switch (descriptor->second.kind) {
    case DescriptorKind::Listener:
      handleListenerEvent();
      break;
    case DescriptorKind::SessionClient: {
      const auto session_it = sessions_.find(descriptor->second.token);
      if (session_it != sessions_.end()) {
        handleClientEvent(*session_it->second, event.events);
      }
      break;
    }
    case DescriptorKind::SessionBackend: {
      const auto session_it = sessions_.find(descriptor->second.token);
      if (session_it != sessions_.end()) {
        handleBackendEvent(*session_it->second, event.events);
      }
      break;
    }
    case DescriptorKind::HealthProbe: {
      const auto probe_it = health_probes_.find(descriptor->second.token);
      if (probe_it != health_probes_.end()) {
        handleHealthProbeEvent(probe_it->second, event.events);
      }
      break;
    }
  }
}

void ProxyServer::handleListenerEvent() {
  if (shutting_down_) {
    return;
  }

  while (true) {
    sockaddr_storage address{};
    socklen_t address_length = sizeof(address);
    const int client_fd = net::acceptNonBlocking(listener_fd_, &address, &address_length);
    if (client_fd == -1) {
      if (isWouldBlock(errno)) {
        break;
      }
      logLine(std::string("accept failed: ") + net::errnoMessage(errno));
      break;
    }

    try {
      net::setKeepAlive(client_fd, true);
      if (config_.tcp_nodelay) {
        net::setTcpNoDelay(client_fd, true);
      }
      createSession(client_fd, peerIp(address));
    } catch (const std::exception& ex) {
      logLine(std::string("failed to set up client socket: ") + ex.what());
      ::close(client_fd);
    }
  }
}

void ProxyServer::handleClientEvent(ProxySession& session, const std::uint32_t events) {
  if ((events & (EPOLLERR | EPOLLHUP)) != 0U) {
    const int error = net::socketError(session.clientFd());
    if (error != 0) {
      closeSession(session.id(), "client socket error: " + net::errnoMessage(error));
      return;
    }
  }

  if ((events & EPOLLIN) != 0U) {
    if (!drainReads(session, true)) {
      return;
    }
  }

  if ((events & EPOLLOUT) != 0U) {
    if (!drainWrites(session, true)) {
      return;
    }
  }

  if ((events & EPOLLRDHUP) != 0U) {
    session.markClientReadClosed();
    session.driveHalfClose();
  }

  if (session.shouldTerminate()) {
    closeSession(session.id(), "client side drained");
    return;
  }
  updateInterest(session);
}

void ProxyServer::handleBackendEvent(ProxySession& session, const std::uint32_t events) {
  if (session.backendConnecting()) {
    if ((events & (EPOLLOUT | EPOLLERR | EPOLLHUP)) == 0U) {
      return;
    }

    const int error = net::socketError(session.backendFd());
    if (error != 0) {
      backend_pool_.recordConnectFailure(session.backendId());
      closeSession(session.id(), "backend connect failed: " + net::errnoMessage(error));
      return;
    }

    session.markBackendConnected();
    backend_pool_.markHealthy(session.backendId(), true);
    session.driveHalfClose();
    updateInterest(session);
    return;
  }

  if ((events & (EPOLLERR | EPOLLHUP)) != 0U) {
    const int error = net::socketError(session.backendFd());
    if (error != 0) {
      backend_pool_.markHealthy(session.backendId(), false, net::errnoMessage(error));
      closeSession(session.id(), "backend socket error: " + net::errnoMessage(error));
      return;
    }
  }

  if ((events & EPOLLIN) != 0U) {
    if (!drainReads(session, false)) {
      return;
    }
  }

  if ((events & EPOLLOUT) != 0U) {
    if (!drainWrites(session, false)) {
      return;
    }
  }

  if ((events & EPOLLRDHUP) != 0U) {
    session.markBackendReadClosed();
    session.driveHalfClose();
  }

  if (session.shouldTerminate()) {
    closeSession(session.id(), "backend side drained");
    return;
  }
  updateInterest(session);
}

void ProxyServer::handleHealthProbeEvent(HealthProbe& probe, const std::uint32_t /*events*/) {
  const int error = net::socketError(probe.fd);
  if (error == 0) {
    backend_pool_.recordHealthProbe(probe.backend_id, true);
  } else {
    backend_pool_.recordHealthProbe(probe.backend_id, false, net::errnoMessage(error));
  }
  closeHealthProbe(probe.id);
}

void ProxyServer::createSession(int client_fd, const std::string& client_ip) {
  metrics_.onClientAccepted();

  if (!allowClient(client_ip)) {
    metrics_.onRateLimitedReject();
    metrics_.onSessionClosed();
    ::close(client_fd);
    logLine("rate limited client " + client_ip);
    return;
  }

  const auto backend = chooseBackend();
  if (!backend.has_value()) {
    metrics_.onNoBackendReject();
    metrics_.onSessionClosed();
    ::close(client_fd);
    logLine("no backend available for client " + client_ip);
    return;
  }

  net::ConnectResult connect_result;
  try {
    connect_result = net::connectNonBlocking(backend->host, backend->port);
    net::setKeepAlive(connect_result.fd, true);
    if (config_.tcp_nodelay) {
      net::setTcpNoDelay(connect_result.fd, true);
    }
  } catch (const std::exception& ex) {
    backend_pool_.recordConnectFailure(backend->id());
    metrics_.onSessionClosed();
    ::close(client_fd);
    logLine(std::string("backend bootstrap connect failed for ") + backend->id() + ": " + ex.what());
    return;
  }

  const auto session_id = next_session_id_++;
  auto session = std::make_unique<ProxySession>(
      session_id,
      client_fd,
      client_ip,
      connect_result.fd,
      backend->id(),
      connect_result.in_progress,
      config_.max_pending_bytes_per_direction);

  backend_pool_.reserveConnection(backend->id());
  reactor_.add(session->clientFd(), session->desiredClientEvents());
  descriptors_[session->clientFd()] = DescriptorInfo{.kind = DescriptorKind::SessionClient, .token = session_id};
  reactor_.add(session->backendFd(), session->desiredBackendEvents());
  descriptors_[session->backendFd()] = DescriptorInfo{.kind = DescriptorKind::SessionBackend, .token = session_id};
  sessions_.emplace(session_id, std::move(session));
}

void ProxyServer::closeSession(const std::uint64_t session_id, const std::string_view reason) {
  const auto it = sessions_.find(session_id);
  if (it == sessions_.end()) {
    return;
  }

  auto& session = *it->second;
  if (session.clientFd() != -1) {
    reactor_.remove(session.clientFd());
    descriptors_.erase(session.clientFd());
  }
  if (session.backendFd() != -1) {
    reactor_.remove(session.backendFd());
    descriptors_.erase(session.backendFd());
  }

  backend_pool_.releaseConnection(session.backendId());
  session.forceClose();
  sessions_.erase(it);
  metrics_.onSessionClosed();

  if (!reason.empty()) {
    logLine("session " + std::to_string(session_id) + " closed: " + std::string(reason));
  }
}

void ProxyServer::updateInterest(ProxySession& session) {
  if (session.clientFd() != -1) {
    reactor_.modify(session.clientFd(), session.desiredClientEvents());
  }
  if (session.backendFd() != -1) {
    reactor_.modify(session.backendFd(), session.desiredBackendEvents());
  }
}

bool ProxyServer::drainReads(ProxySession& session, const bool from_client) {
  const int fd = from_client ? session.clientFd() : session.backendFd();
  auto& buffer = from_client ? session.clientToBackendBuffer() : session.backendToClientBuffer();
  std::array<char, kReadChunkSize> scratch{};

  while (buffer.readableBytes() < config_.max_pending_bytes_per_direction) {
    const auto room =
        std::min<std::size_t>(scratch.size(), config_.max_pending_bytes_per_direction - buffer.readableBytes());
    const auto bytes = ::recv(fd, scratch.data(), room, 0);
    if (bytes > 0) {
      buffer.append(scratch.data(), static_cast<std::size_t>(bytes));
      session.noteActivity();
      continue;
    }
    if (bytes == 0) {
      if (from_client) {
        session.markClientReadClosed();
      } else {
        session.markBackendReadClosed();
      }
      session.driveHalfClose();
      if (session.shouldTerminate()) {
        closeSession(session.id(), "peer closed cleanly");
        return false;
      }
      return true;
    }

    if (isWouldBlock(errno)) {
      break;
    }

    if (!from_client) {
      backend_pool_.markHealthy(session.backendId(), false, net::errnoMessage(errno));
    }
    closeSession(session.id(), std::string(from_client ? "client read error: " : "backend read error: ") +
                                  net::errnoMessage(errno));
    return false;
  }

  session.driveHalfClose();
  if (session.shouldTerminate()) {
    closeSession(session.id(), "buffers drained after read");
    return false;
  }
  return true;
}

bool ProxyServer::drainWrites(ProxySession& session, const bool to_client) {
  const int fd = to_client ? session.clientFd() : session.backendFd();
  auto& buffer = to_client ? session.backendToClientBuffer() : session.clientToBackendBuffer();

  while (!buffer.empty()) {
    const auto bytes = ::send(fd, buffer.data(), buffer.readableBytes(), MSG_NOSIGNAL);
    if (bytes > 0) {
      const auto sent = static_cast<std::uint64_t>(bytes);
      buffer.consume(static_cast<std::size_t>(bytes));
      session.noteActivity();
      if (to_client) {
        metrics_.addBytesBackendToClient(sent);
        backend_pool_.recordBytesFromBackend(session.backendId(), sent);
      } else {
        metrics_.addBytesClientToBackend(sent);
        backend_pool_.recordBytesToBackend(session.backendId(), sent);
      }
      continue;
    }

    if (isWouldBlock(errno)) {
      break;
    }

    if (!to_client) {
      backend_pool_.markHealthy(session.backendId(), false, net::errnoMessage(errno));
    }
    closeSession(session.id(), std::string(to_client ? "client write error: " : "backend write error: ") +
                                  net::errnoMessage(errno));
    return false;
  }

  session.driveHalfClose();
  if (session.shouldTerminate()) {
    closeSession(session.id(), "buffers drained after write");
    return false;
  }
  return true;
}

void ProxyServer::scheduleHealthChecks() {
  if (config_.health_check_interval_ms <= 0) {
    return;
  }

  const auto now = std::chrono::steady_clock::now();
  if (now < next_health_check_at_) {
    return;
  }

  for (const auto& backend : backend_pool_.configuredBackends()) {
    if (!hasOutstandingProbe(backend.id())) {
      startHealthProbe(backend);
    }
  }

  next_health_check_at_ = now + std::chrono::milliseconds(config_.health_check_interval_ms);
}

void ProxyServer::startHealthProbe(const config::BackendConfig& backend) {
  try {
    const auto result = net::connectNonBlocking(backend.host, backend.port);
    if (!result.in_progress) {
      backend_pool_.recordHealthProbe(backend.id(), true);
      ::close(result.fd);
      return;
    }

    const auto probe_id = next_probe_id_++;
    reactor_.add(result.fd, EPOLLOUT | EPOLLERR | EPOLLHUP);
    descriptors_[result.fd] = DescriptorInfo{.kind = DescriptorKind::HealthProbe, .token = probe_id};
    health_probes_.emplace(
        probe_id,
        HealthProbe{
            .id = probe_id,
            .fd = result.fd,
            .backend_id = backend.id(),
            .started_at = std::chrono::steady_clock::now(),
        });
  } catch (const std::exception& ex) {
    backend_pool_.recordHealthProbe(backend.id(), false, ex.what());
  }
}

void ProxyServer::closeHealthProbe(const std::uint64_t probe_id) {
  const auto it = health_probes_.find(probe_id);
  if (it == health_probes_.end()) {
    return;
  }
  reactor_.remove(it->second.fd);
  descriptors_.erase(it->second.fd);
  ::close(it->second.fd);
  health_probes_.erase(it);
}

void ProxyServer::sweepTimeouts() {
  const auto now = std::chrono::steady_clock::now();

  std::vector<std::uint64_t> expired_sessions;
  for (const auto& [session_id, session] : sessions_) {
    const auto idle_for = std::chrono::duration_cast<std::chrono::milliseconds>(now - session->lastActivityAt());
    if (idle_for.count() >= config_.idle_timeout_ms) {
      expired_sessions.push_back(session_id);
    }
  }

  for (const auto session_id : expired_sessions) {
    closeSession(session_id, "idle timeout");
  }

  std::vector<std::uint64_t> expired_probes;
  for (const auto& [probe_id, probe] : health_probes_) {
    const auto age = std::chrono::duration_cast<std::chrono::milliseconds>(now - probe.started_at);
    if (age.count() >= config_.health_check_timeout_ms) {
      backend_pool_.recordHealthProbe(probe.backend_id, false, "health probe timeout");
      expired_probes.push_back(probe_id);
    }
  }

  for (const auto probe_id : expired_probes) {
    closeHealthProbe(probe_id);
  }

  if (shutting_down_) {
    const auto shutdown_age =
        std::chrono::duration_cast<std::chrono::milliseconds>(now - shutdown_started_at_).count();
    if (shutdown_age >= config_.shutdown_grace_period_ms) {
      std::vector<std::uint64_t> remaining;
      remaining.reserve(sessions_.size());
      for (const auto& [session_id, session] : sessions_) {
        (void)session;
        remaining.push_back(session_id);
      }
      for (const auto session_id : remaining) {
        closeSession(session_id, "shutdown grace period elapsed");
      }
    }
  }
}

void ProxyServer::sweepRateLimiter() {
  if (config_.max_new_connections_per_minute_per_ip == 0) {
    return;
  }

  const auto now = std::chrono::steady_clock::now();
  std::vector<std::string> expired;
  for (const auto& [client_ip, state] : rate_limiters_) {
    const auto age = std::chrono::duration_cast<std::chrono::seconds>(now - state.window_start).count();
    if (age >= 120) {
      expired.push_back(client_ip);
    }
  }
  for (const auto& client_ip : expired) {
    rate_limiters_.erase(client_ip);
  }
}

void ProxyServer::processControlFlags() {
  if (control_flags_.stop_requested.exchange(false)) {
    startShutdown();
  }
  if (control_flags_.reload_requested.exchange(false)) {
    reloadConfig();
  }
  if (control_flags_.metrics_requested.exchange(false)) {
    maybeLogMetrics(true);
  }
}

void ProxyServer::maybeLogMetrics(const bool force) {
  const auto now = std::chrono::steady_clock::now();
  if (!force) {
    if (config_.metrics_log_interval_ms <= 0 || now < next_metrics_log_at_) {
      return;
    }
  }

  std::cout << metrics_.formatReport(backend_pool_);
  if (config_.metrics_log_interval_ms > 0) {
    next_metrics_log_at_ = now + std::chrono::milliseconds(config_.metrics_log_interval_ms);
  }
}

bool ProxyServer::allowClient(const std::string& client_ip) {
  if (config_.max_new_connections_per_minute_per_ip == 0) {
    return true;
  }

  const auto now = std::chrono::steady_clock::now();
  auto& state = rate_limiters_[client_ip];
  if (state.count == 0 ||
      std::chrono::duration_cast<std::chrono::seconds>(now - state.window_start).count() >= 60) {
    state.window_start = now;
    state.count = 0;
  }

  if (state.count >= config_.max_new_connections_per_minute_per_ip) {
    return false;
  }
  ++state.count;
  return true;
}

bool ProxyServer::hasOutstandingProbe(const std::string& backend_id) const {
  return std::any_of(health_probes_.begin(), health_probes_.end(), [&](const auto& entry) {
    return entry.second.backend_id == backend_id;
  });
}

int ProxyServer::computePollTimeoutMs() const {
  return 250;
}

std::optional<config::BackendConfig> ProxyServer::chooseBackend() {
  return backend_pool_.selectBackend(config_.strategy);
}

}  // namespace pulseproxy::proxy

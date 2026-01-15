#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>

#include <sys/epoll.h>

#include "pulseproxy/config/config.h"
#include "pulseproxy/lb/backend_pool.h"
#include "pulseproxy/metrics/metrics.h"
#include "pulseproxy/proxy/proxy_session.h"
#include "pulseproxy/reactor/epoll_reactor.h"

namespace pulseproxy::proxy {

struct ServerControlFlags {
  std::atomic<bool> stop_requested{false};
  std::atomic<bool> reload_requested{false};
  std::atomic<bool> metrics_requested{false};
};

class ProxyServer {
 public:
  ProxyServer(std::string config_path, ServerControlFlags& control_flags);
  ~ProxyServer();

  void run();

 private:
  enum class DescriptorKind {
    Listener,
    SessionClient,
    SessionBackend,
    HealthProbe,
  };

  struct DescriptorInfo {
    DescriptorKind kind;
    std::uint64_t token;
  };

  struct HealthProbe {
    std::uint64_t id;
    int fd;
    std::string backend_id;
    std::chrono::steady_clock::time_point started_at;
  };

  struct RateLimitState {
    std::chrono::steady_clock::time_point window_start;
    std::uint32_t count{0};
  };

  void initialize();
  void openListener();
  void startShutdown();
  void reloadConfig();

  void handleEvent(const epoll_event& event);
  void handleListenerEvent();
  void handleClientEvent(ProxySession& session, std::uint32_t events);
  void handleBackendEvent(ProxySession& session, std::uint32_t events);
  void handleHealthProbeEvent(HealthProbe& probe, std::uint32_t events);

  void createSession(int client_fd, const std::string& client_ip);
  void closeSession(std::uint64_t session_id, std::string_view reason);
  void updateInterest(ProxySession& session);

  [[nodiscard]] bool drainReads(ProxySession& session, bool from_client);
  [[nodiscard]] bool drainWrites(ProxySession& session, bool to_client);

  void scheduleHealthChecks();
  void startHealthProbe(const config::BackendConfig& backend);
  void closeHealthProbe(std::uint64_t probe_id);

  void sweepTimeouts();
  void sweepRateLimiter();
  void processControlFlags();
  void maybeLogMetrics(bool force = false);

  [[nodiscard]] bool allowClient(const std::string& client_ip);
  [[nodiscard]] bool hasOutstandingProbe(const std::string& backend_id) const;
  [[nodiscard]] int computePollTimeoutMs() const;
  [[nodiscard]] std::optional<config::BackendConfig> chooseBackend();

  std::string config_path_;
  ServerControlFlags& control_flags_;
  config::ProxyConfig config_;
  reactor::EpollReactor reactor_;
  lb::BackendPool backend_pool_;
  metrics::MetricsRegistry metrics_;
  int listener_fd_{-1};
  bool initialized_{false};
  bool shutting_down_{false};
  std::chrono::steady_clock::time_point shutdown_started_at_{};
  std::chrono::steady_clock::time_point next_health_check_at_{};
  std::chrono::steady_clock::time_point next_metrics_log_at_{};
  std::uint64_t next_session_id_{1};
  std::uint64_t next_probe_id_{1};
  std::unordered_map<int, DescriptorInfo> descriptors_;
  std::unordered_map<std::uint64_t, std::unique_ptr<ProxySession>> sessions_;
  std::unordered_map<std::uint64_t, HealthProbe> health_probes_;
  std::unordered_map<std::string, RateLimitState> rate_limiters_;
};

}  // namespace pulseproxy::proxy

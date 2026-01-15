#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace pulseproxy::config {

enum class LoadBalancingStrategy {
  RoundRobin,
  LeastConnections,
};

struct BackendConfig {
  std::string host;
  std::uint16_t port{};

  [[nodiscard]] std::string id() const;
};

struct ProxyConfig {
  std::string listen_host{"0.0.0.0"};
  std::uint16_t listen_port{7000};
  int listen_backlog{1024};
  int max_events{256};
  std::size_t max_pending_bytes_per_direction{1U << 20U};
  int idle_timeout_ms{30000};
  int shutdown_grace_period_ms{5000};
  int health_check_interval_ms{5000};
  int health_check_timeout_ms{1000};
  int metrics_log_interval_ms{5000};
  std::uint32_t max_new_connections_per_minute_per_ip{0};
  bool reuse_port{false};
  bool tcp_nodelay{true};
  LoadBalancingStrategy strategy{LoadBalancingStrategy::RoundRobin};
  std::vector<BackendConfig> backends;
};

[[nodiscard]] LoadBalancingStrategy parseLoadBalancingStrategy(std::string_view value);
[[nodiscard]] std::string toString(LoadBalancingStrategy strategy);
[[nodiscard]] ProxyConfig parseConfigFile(const std::string& path);

}  // namespace pulseproxy::config

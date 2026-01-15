#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "pulseproxy/config/config.h"

namespace pulseproxy::lb {

struct BackendRuntimeStats {
  config::BackendConfig config;
  bool configured{true};
  bool healthy{true};
  std::string last_failure_reason;
  std::size_t active_connections{0};
  std::uint64_t total_connections{0};
  std::uint64_t bytes_to_backend{0};
  std::uint64_t bytes_from_backend{0};
  std::uint64_t connect_failures{0};
  std::uint64_t successful_health_checks{0};
  std::uint64_t failed_health_checks{0};
};

class BackendPool {
 public:
  BackendPool() = default;
  explicit BackendPool(const std::vector<config::BackendConfig>& backends);

  void replaceBackends(const std::vector<config::BackendConfig>& backends);

  [[nodiscard]] std::optional<config::BackendConfig> selectBackend(
      config::LoadBalancingStrategy strategy);

  void reserveConnection(const std::string& backend_id);
  void releaseConnection(const std::string& backend_id);
  void recordConnectFailure(const std::string& backend_id);
  void recordBytesToBackend(const std::string& backend_id, std::uint64_t bytes);
  void recordBytesFromBackend(const std::string& backend_id, std::uint64_t bytes);
  void recordHealthProbe(const std::string& backend_id, bool success, std::string_view reason = {});
  void markHealthy(const std::string& backend_id, bool healthy, std::string_view reason = {});

  [[nodiscard]] bool hasConfiguredBackends() const;
  [[nodiscard]] std::size_t healthyBackendCount() const;
  [[nodiscard]] std::vector<BackendRuntimeStats> snapshot() const;
  [[nodiscard]] std::vector<config::BackendConfig> configuredBackends() const;

 private:
  struct BackendState {
    BackendRuntimeStats stats;
  };

  [[nodiscard]] BackendState* findState(const std::string& backend_id);
  [[nodiscard]] const BackendState* findState(const std::string& backend_id) const;

  std::vector<std::string> order_;
  std::vector<std::string> draining_order_;
  std::size_t round_robin_cursor_{0};
  std::unordered_map<std::string, BackendState> states_;
};

}  // namespace pulseproxy::lb

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "pulseproxy/lb/backend_pool.h"

namespace pulseproxy::metrics {

struct MetricsSnapshot {
  std::uint64_t total_accepted_connections{0};
  std::uint64_t active_sessions{0};
  std::uint64_t rejected_rate_limited{0};
  std::uint64_t rejected_no_backend{0};
  std::uint64_t total_bytes_client_to_backend{0};
  std::uint64_t total_bytes_backend_to_client{0};
  std::vector<lb::BackendRuntimeStats> backends;
};

class MetricsRegistry {
 public:
  void onClientAccepted();
  void onSessionClosed();
  void onRateLimitedReject();
  void onNoBackendReject();
  void addBytesClientToBackend(std::uint64_t bytes);
  void addBytesBackendToClient(std::uint64_t bytes);

  [[nodiscard]] MetricsSnapshot snapshot(const lb::BackendPool& backend_pool) const;
  [[nodiscard]] std::string formatReport(const lb::BackendPool& backend_pool) const;

 private:
  std::uint64_t total_accepted_connections_{0};
  std::uint64_t active_sessions_{0};
  std::uint64_t rejected_rate_limited_{0};
  std::uint64_t rejected_no_backend_{0};
  std::uint64_t total_bytes_client_to_backend_{0};
  std::uint64_t total_bytes_backend_to_client_{0};
};

}  // namespace pulseproxy::metrics

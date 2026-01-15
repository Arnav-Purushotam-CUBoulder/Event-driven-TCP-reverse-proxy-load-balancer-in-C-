#include "pulseproxy/metrics/metrics.h"

#include <iomanip>
#include <sstream>

namespace pulseproxy::metrics {

void MetricsRegistry::onClientAccepted() {
  ++total_accepted_connections_;
  ++active_sessions_;
}

void MetricsRegistry::onSessionClosed() {
  if (active_sessions_ > 0) {
    --active_sessions_;
  }
}

void MetricsRegistry::onRateLimitedReject() {
  ++rejected_rate_limited_;
}

void MetricsRegistry::onNoBackendReject() {
  ++rejected_no_backend_;
}

void MetricsRegistry::addBytesClientToBackend(const std::uint64_t bytes) {
  total_bytes_client_to_backend_ += bytes;
}

void MetricsRegistry::addBytesBackendToClient(const std::uint64_t bytes) {
  total_bytes_backend_to_client_ += bytes;
}

MetricsSnapshot MetricsRegistry::snapshot(const lb::BackendPool& backend_pool) const {
  return MetricsSnapshot{
      .total_accepted_connections = total_accepted_connections_,
      .active_sessions = active_sessions_,
      .rejected_rate_limited = rejected_rate_limited_,
      .rejected_no_backend = rejected_no_backend_,
      .total_bytes_client_to_backend = total_bytes_client_to_backend_,
      .total_bytes_backend_to_client = total_bytes_backend_to_client_,
      .backends = backend_pool.snapshot(),
  };
}

std::string MetricsRegistry::formatReport(const lb::BackendPool& backend_pool) const {
  const auto snap = snapshot(backend_pool);
  std::ostringstream output;
  output << "=== PulseProxy metrics ===\n";
  output << "accepted=" << snap.total_accepted_connections << '\n';
  output << "active_sessions=" << snap.active_sessions << '\n';
  output << "rejected_rate_limited=" << snap.rejected_rate_limited << '\n';
  output << "rejected_no_backend=" << snap.rejected_no_backend << '\n';
  output << "bytes_client_to_backend=" << snap.total_bytes_client_to_backend << '\n';
  output << "bytes_backend_to_client=" << snap.total_bytes_backend_to_client << '\n';
  output << "backends:\n";
  for (const auto& backend : snap.backends) {
    output << "  - " << backend.config.id()
           << " healthy=" << (backend.healthy ? "true" : "false")
           << " configured=" << (backend.configured ? "true" : "false")
           << " active=" << backend.active_connections
           << " total=" << backend.total_connections
           << " c2b=" << backend.bytes_to_backend
           << " b2c=" << backend.bytes_from_backend
           << " connect_failures=" << backend.connect_failures
           << " hc_ok=" << backend.successful_health_checks
           << " hc_fail=" << backend.failed_health_checks;
    if (!backend.last_failure_reason.empty()) {
      output << " last_failure=\"" << backend.last_failure_reason << '"';
    }
    output << '\n';
  }
  return output.str();
}

}  // namespace pulseproxy::metrics

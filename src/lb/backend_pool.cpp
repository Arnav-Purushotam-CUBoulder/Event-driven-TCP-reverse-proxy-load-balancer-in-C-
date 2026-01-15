#include "pulseproxy/lb/backend_pool.h"

#include <algorithm>
#include <limits>
#include <utility>

namespace pulseproxy::lb {

BackendPool::BackendPool(const std::vector<config::BackendConfig>& backends) {
  replaceBackends(backends);
}

void BackendPool::replaceBackends(const std::vector<config::BackendConfig>& backends) {
  std::vector<std::string> new_order;
  new_order.reserve(backends.size());

  for (const auto& backend : backends) {
    const auto backend_id = backend.id();
    new_order.push_back(backend_id);
    auto& state = states_[backend_id];
    state.stats.config = backend;
    state.stats.configured = true;
  }

  std::vector<std::string> next_draining;
  std::vector<std::string> erase_ids;

  for (auto& [backend_id, state] : states_) {
    const auto configured =
        std::find(new_order.begin(), new_order.end(), backend_id) != new_order.end();
    state.stats.configured = configured;
    if (!configured) {
      if (state.stats.active_connections == 0) {
        erase_ids.push_back(backend_id);
      } else {
        next_draining.push_back(backend_id);
      }
    }
  }

  for (const auto& backend_id : erase_ids) {
    states_.erase(backend_id);
  }

  order_ = std::move(new_order);
  draining_order_ = std::move(next_draining);
  if (!order_.empty()) {
    round_robin_cursor_ %= order_.size();
  } else {
    round_robin_cursor_ = 0;
  }
}

std::optional<config::BackendConfig> BackendPool::selectBackend(
    const config::LoadBalancingStrategy strategy) {
  if (order_.empty()) {
    return std::nullopt;
  }

  std::vector<std::string> healthy_candidates;
  healthy_candidates.reserve(order_.size());
  for (const auto& backend_id : order_) {
    const auto* state = findState(backend_id);
    if (state != nullptr && state->stats.healthy) {
      healthy_candidates.push_back(backend_id);
    }
  }

  const auto& candidates = healthy_candidates.empty() ? order_ : healthy_candidates;
  if (candidates.empty()) {
    return std::nullopt;
  }

  if (strategy == config::LoadBalancingStrategy::RoundRobin) {
    const auto index = round_robin_cursor_ % candidates.size();
    round_robin_cursor_ = (round_robin_cursor_ + 1) % candidates.size();
    return states_.at(candidates[index]).stats.config;
  }

  const BackendState* best_state = nullptr;
  for (const auto& backend_id : candidates) {
    const auto* state = findState(backend_id);
    if (state == nullptr) {
      continue;
    }

    if (best_state == nullptr ||
        state->stats.active_connections < best_state->stats.active_connections ||
        (state->stats.active_connections == best_state->stats.active_connections &&
         state->stats.total_connections < best_state->stats.total_connections) ||
        (state->stats.active_connections == best_state->stats.active_connections &&
         state->stats.total_connections == best_state->stats.total_connections &&
         state->stats.config.id() < best_state->stats.config.id())) {
      best_state = state;
    }
  }

  if (best_state == nullptr) {
    return std::nullopt;
  }
  return best_state->stats.config;
}

void BackendPool::reserveConnection(const std::string& backend_id) {
  if (auto* state = findState(backend_id); state != nullptr) {
    ++state->stats.active_connections;
    ++state->stats.total_connections;
  }
}

void BackendPool::releaseConnection(const std::string& backend_id) {
  if (auto* state = findState(backend_id); state != nullptr) {
    if (state->stats.active_connections > 0) {
      --state->stats.active_connections;
    }
    if (!state->stats.configured && state->stats.active_connections == 0) {
      states_.erase(backend_id);
      draining_order_.erase(
          std::remove(draining_order_.begin(), draining_order_.end(), backend_id),
          draining_order_.end());
    }
  }
}

void BackendPool::recordConnectFailure(const std::string& backend_id) {
  if (auto* state = findState(backend_id); state != nullptr) {
    ++state->stats.connect_failures;
    state->stats.healthy = false;
    state->stats.last_failure_reason = "backend connect failed";
  }
}

void BackendPool::recordBytesToBackend(const std::string& backend_id, const std::uint64_t bytes) {
  if (auto* state = findState(backend_id); state != nullptr) {
    state->stats.bytes_to_backend += bytes;
  }
}

void BackendPool::recordBytesFromBackend(const std::string& backend_id, const std::uint64_t bytes) {
  if (auto* state = findState(backend_id); state != nullptr) {
    state->stats.bytes_from_backend += bytes;
  }
}

void BackendPool::recordHealthProbe(
    const std::string& backend_id,
    const bool success,
    const std::string_view reason) {
  if (auto* state = findState(backend_id); state != nullptr) {
    state->stats.healthy = success;
    if (success) {
      ++state->stats.successful_health_checks;
      state->stats.last_failure_reason.clear();
    } else {
      ++state->stats.failed_health_checks;
      state->stats.last_failure_reason = std::string(reason);
    }
  }
}

void BackendPool::markHealthy(
    const std::string& backend_id,
    const bool healthy,
    const std::string_view reason) {
  if (auto* state = findState(backend_id); state != nullptr) {
    state->stats.healthy = healthy;
    if (!healthy && !reason.empty()) {
      state->stats.last_failure_reason = std::string(reason);
    }
    if (healthy) {
      state->stats.last_failure_reason.clear();
    }
  }
}

bool BackendPool::hasConfiguredBackends() const {
  return !order_.empty();
}

std::size_t BackendPool::healthyBackendCount() const {
  std::size_t count = 0;
  for (const auto& backend_id : order_) {
    const auto* state = findState(backend_id);
    if (state != nullptr && state->stats.healthy) {
      ++count;
    }
  }
  return count;
}

std::vector<BackendRuntimeStats> BackendPool::snapshot() const {
  std::vector<BackendRuntimeStats> values;
  values.reserve(order_.size() + draining_order_.size());
  for (const auto& backend_id : order_) {
    if (const auto* state = findState(backend_id); state != nullptr) {
      values.push_back(state->stats);
    }
  }
  for (const auto& backend_id : draining_order_) {
    if (const auto* state = findState(backend_id); state != nullptr) {
      values.push_back(state->stats);
    }
  }
  return values;
}

std::vector<config::BackendConfig> BackendPool::configuredBackends() const {
  std::vector<config::BackendConfig> values;
  values.reserve(order_.size());
  for (const auto& backend_id : order_) {
    if (const auto* state = findState(backend_id); state != nullptr) {
      values.push_back(state->stats.config);
    }
  }
  return values;
}

BackendPool::BackendState* BackendPool::findState(const std::string& backend_id) {
  const auto it = states_.find(backend_id);
  return it == states_.end() ? nullptr : &it->second;
}

const BackendPool::BackendState* BackendPool::findState(const std::string& backend_id) const {
  const auto it = states_.find(backend_id);
  return it == states_.end() ? nullptr : &it->second;
}

}  // namespace pulseproxy::lb

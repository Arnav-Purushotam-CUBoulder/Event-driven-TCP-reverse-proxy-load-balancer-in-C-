#include "pulseproxy/config/config.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace pulseproxy::config {
namespace {

std::string trim(std::string value) {
  const auto begin = std::find_if_not(value.begin(), value.end(), [](unsigned char ch) {
    return std::isspace(ch) != 0;
  });
  const auto end = std::find_if_not(value.rbegin(), value.rend(), [](unsigned char ch) {
    return std::isspace(ch) != 0;
  }).base();
  if (begin >= end) {
    return {};
  }
  return std::string(begin, end);
}

std::string lowercase(std::string value) {
  std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
    return static_cast<char>(std::tolower(ch));
  });
  return value;
}

bool parseBool(std::string value) {
  value = lowercase(trim(std::move(value)));
  if (value == "true" || value == "yes" || value == "on" || value == "1") {
    return true;
  }
  if (value == "false" || value == "no" || value == "off" || value == "0") {
    return false;
  }
  throw std::runtime_error("invalid boolean value");
}

template <typename Integer>
Integer parseInteger(const std::string& value, const char* name, Integer min_value, Integer max_value) {
  std::size_t consumed = 0;
  const auto parsed = std::stoll(value, &consumed, 10);
  if (consumed != value.size()) {
    throw std::runtime_error(std::string("invalid integer for ") + name);
  }
  if (parsed < static_cast<long long>(min_value) || parsed > static_cast<long long>(max_value)) {
    throw std::runtime_error(std::string("value out of range for ") + name);
  }
  return static_cast<Integer>(parsed);
}

BackendConfig parseBackend(const std::string& value) {
  const auto trimmed = trim(value);
  if (trimmed.empty()) {
    throw std::runtime_error("backend entry cannot be empty");
  }

  std::string host;
  std::string port_text;
  if (trimmed.front() == '[') {
    const auto closing = trimmed.find(']');
    if (closing == std::string::npos || closing + 2 >= trimmed.size() || trimmed[closing + 1] != ':') {
      throw std::runtime_error("invalid IPv6 backend format; expected [addr]:port");
    }
    host = trimmed.substr(1, closing - 1);
    port_text = trimmed.substr(closing + 2);
  } else {
    const auto separator = trimmed.rfind(':');
    if (separator == std::string::npos || separator == 0 || separator + 1 >= trimmed.size()) {
      throw std::runtime_error("invalid backend format; expected host:port");
    }
    host = trim(trimmed.substr(0, separator));
    port_text = trim(trimmed.substr(separator + 1));
  }

  return BackendConfig{
      .host = host,
      .port = parseInteger<std::uint16_t>(port_text, "backend port", 1, 65535),
  };
}

void appendBackendList(std::vector<BackendConfig>& backends, const std::string& value) {
  std::size_t start = 0;
  while (start < value.size()) {
    const auto comma = value.find(',', start);
    const auto token = value.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
    if (!trim(token).empty()) {
      backends.push_back(parseBackend(token));
    }
    if (comma == std::string::npos) {
      break;
    }
    start = comma + 1;
  }
}

}  // namespace

std::string BackendConfig::id() const {
  return host + ":" + std::to_string(port);
}

LoadBalancingStrategy parseLoadBalancingStrategy(std::string_view value) {
  const auto normalized = lowercase(trim(std::string(value)));
  if (normalized == "round_robin" || normalized == "round-robin" || normalized == "rr") {
    return LoadBalancingStrategy::RoundRobin;
  }
  if (normalized == "least_connections" || normalized == "least-connections" ||
      normalized == "least_conn" || normalized == "lc") {
    return LoadBalancingStrategy::LeastConnections;
  }
  throw std::runtime_error("unknown load balancing strategy: " + std::string(value));
}

std::string toString(const LoadBalancingStrategy strategy) {
  switch (strategy) {
    case LoadBalancingStrategy::RoundRobin:
      return "round_robin";
    case LoadBalancingStrategy::LeastConnections:
      return "least_connections";
  }
  return "unknown";
}

ProxyConfig parseConfigFile(const std::string& path) {
  std::ifstream input(path);
  if (!input) {
    throw std::runtime_error("unable to open config file: " + path);
  }

  ProxyConfig config;
  std::string line;
  int line_number = 0;
  while (std::getline(input, line)) {
    ++line_number;
    const auto comment = line.find('#');
    if (comment != std::string::npos) {
      line.erase(comment);
    }
    const auto trimmed = trim(line);
    if (trimmed.empty()) {
      continue;
    }

    const auto separator = trimmed.find('=');
    if (separator == std::string::npos) {
      throw std::runtime_error("config parse error on line " + std::to_string(line_number) +
                               ": expected key = value");
    }

    const auto key = lowercase(trim(trimmed.substr(0, separator)));
    const auto value = trim(trimmed.substr(separator + 1));

    try {
      if (key == "listen_host") {
        config.listen_host = value;
      } else if (key == "listen_port") {
        config.listen_port = parseInteger<std::uint16_t>(value, "listen_port", 1, 65535);
      } else if (key == "listen_backlog") {
        config.listen_backlog = parseInteger<int>(value, "listen_backlog", 16, 65535);
      } else if (key == "max_events") {
        config.max_events = parseInteger<int>(value, "max_events", 16, 4096);
      } else if (key == "max_pending_bytes_per_direction") {
        config.max_pending_bytes_per_direction =
            parseInteger<std::size_t>(value, "max_pending_bytes_per_direction", 4096, 64U << 20U);
      } else if (key == "idle_timeout_ms") {
        config.idle_timeout_ms = parseInteger<int>(value, "idle_timeout_ms", 1000, 3600000);
      } else if (key == "shutdown_grace_period_ms") {
        config.shutdown_grace_period_ms =
            parseInteger<int>(value, "shutdown_grace_period_ms", 100, 300000);
      } else if (key == "health_check_interval_ms") {
        config.health_check_interval_ms =
            parseInteger<int>(value, "health_check_interval_ms", 250, 300000);
      } else if (key == "health_check_timeout_ms") {
        config.health_check_timeout_ms =
            parseInteger<int>(value, "health_check_timeout_ms", 100, 30000);
      } else if (key == "metrics_log_interval_ms") {
        config.metrics_log_interval_ms =
            parseInteger<int>(value, "metrics_log_interval_ms", 0, 300000);
      } else if (key == "max_new_connections_per_minute_per_ip") {
        config.max_new_connections_per_minute_per_ip =
            parseInteger<std::uint32_t>(value, "max_new_connections_per_minute_per_ip", 0, 1000000);
      } else if (key == "reuse_port") {
        config.reuse_port = parseBool(value);
      } else if (key == "tcp_nodelay") {
        config.tcp_nodelay = parseBool(value);
      } else if (key == "strategy") {
        config.strategy = parseLoadBalancingStrategy(value);
      } else if (key == "backend") {
        config.backends.push_back(parseBackend(value));
      } else if (key == "backends") {
        appendBackendList(config.backends, value);
      } else {
        throw std::runtime_error("unknown key: " + key);
      }
    } catch (const std::exception& ex) {
      throw std::runtime_error(
          "config parse error on line " + std::to_string(line_number) + ": " + ex.what());
    }
  }

  if (config.backends.empty()) {
    throw std::runtime_error("config must contain at least one backend");
  }

  return config;
}

}  // namespace pulseproxy::config

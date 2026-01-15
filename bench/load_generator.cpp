#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <future>
#include <iostream>
#include <numeric>
#include <string>
#include <thread>
#include <vector>

namespace {

struct Options {
  std::string host{"127.0.0.1"};
  std::string port{"7000"};
  int threads{4};
  int requests{1000};
  int payload_bytes{256};
};

int connectTo(const std::string& host, const std::string& port) {
  addrinfo hints{};
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;

  addrinfo* results = nullptr;
  const auto rc = ::getaddrinfo(host.c_str(), port.c_str(), &hints, &results);
  if (rc != 0) {
    throw std::runtime_error(::gai_strerror(rc));
  }

  int fd = -1;
  for (auto* current = results; current != nullptr; current = current->ai_next) {
    fd = ::socket(current->ai_family, current->ai_socktype, current->ai_protocol);
    if (fd == -1) {
      continue;
    }
    if (::connect(fd, current->ai_addr, current->ai_addrlen) == 0) {
      break;
    }
    ::close(fd);
    fd = -1;
  }

  ::freeaddrinfo(results);
  if (fd == -1) {
    throw std::runtime_error("unable to connect to target");
  }
  return fd;
}

std::vector<double> runWorker(const Options& options, const int request_count, const int worker_index) {
  std::vector<double> latencies_ms;
  latencies_ms.reserve(static_cast<std::size_t>(request_count));
  const std::string payload(
      static_cast<std::size_t>(options.payload_bytes),
      static_cast<char>('a' + (worker_index % 26)));
  std::vector<char> response(static_cast<std::size_t>(options.payload_bytes));

  for (int iteration = 0; iteration < request_count; ++iteration) {
    const auto start = std::chrono::steady_clock::now();
    const int fd = connectTo(options.host, options.port);

    std::size_t written = 0;
    while (written < payload.size()) {
      const auto sent = ::send(
          fd,
          payload.data() + static_cast<std::ptrdiff_t>(written),
          payload.size() - written,
          MSG_NOSIGNAL);
      if (sent <= 0) {
        ::close(fd);
        throw std::runtime_error("send failed");
      }
      written += static_cast<std::size_t>(sent);
    }

    std::size_t received = 0;
    while (received < payload.size()) {
      const auto bytes = ::recv(
          fd,
          response.data() + static_cast<std::ptrdiff_t>(received),
          response.size() - received,
          0);
      if (bytes <= 0) {
        ::close(fd);
        throw std::runtime_error("recv failed");
      }
      received += static_cast<std::size_t>(bytes);
    }

    ::close(fd);
    const auto elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start);
    latencies_ms.push_back(elapsed.count());
  }

  return latencies_ms;
}

double percentile(std::vector<double> values, const double p) {
  if (values.empty()) {
    return 0.0;
  }
  std::sort(values.begin(), values.end());
  const auto index = static_cast<std::size_t>(p * static_cast<double>(values.size() - 1));
  return values[index];
}

}  // namespace

int main(int argc, char** argv) {
  Options options;

  for (int index = 1; index < argc; ++index) {
    const std::string arg = argv[index];
    if (arg == "--host" && index + 1 < argc) {
      options.host = argv[++index];
    } else if (arg == "--port" && index + 1 < argc) {
      options.port = argv[++index];
    } else if (arg == "--threads" && index + 1 < argc) {
      options.threads = std::stoi(argv[++index]);
    } else if (arg == "--requests" && index + 1 < argc) {
      options.requests = std::stoi(argv[++index]);
    } else if (arg == "--payload-bytes" && index + 1 < argc) {
      options.payload_bytes = std::stoi(argv[++index]);
    } else {
      std::cerr << "Usage: load_generator [--host HOST] [--port PORT] [--threads N] "
                   "[--requests N] [--payload-bytes N]\n";
      return 1;
    }
  }

  const int base_requests = options.requests / options.threads;
  const int extra_requests = options.requests % options.threads;

  try {
    const auto start = std::chrono::steady_clock::now();
    std::vector<std::future<std::vector<double>>> workers;
    workers.reserve(static_cast<std::size_t>(options.threads));

    for (int worker = 0; worker < options.threads; ++worker) {
      const int request_count = base_requests + (worker < extra_requests ? 1 : 0);
      workers.push_back(std::async(std::launch::async, runWorker, options, request_count, worker));
    }

    std::vector<double> latencies;
    for (auto& worker : workers) {
      auto local = worker.get();
      latencies.insert(latencies.end(), local.begin(), local.end());
    }

    const auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - start);
    const auto p50 = percentile(latencies, 0.50);
    const auto p99 = percentile(latencies, 0.99);
    const auto rps = static_cast<double>(latencies.size()) / elapsed.count();

    std::cout << "requests=" << latencies.size() << '\n';
    std::cout << "threads=" << options.threads << '\n';
    std::cout << "elapsed_s=" << elapsed.count() << '\n';
    std::cout << "req_per_sec=" << rps << '\n';
    std::cout << "p50_ms=" << p50 << '\n';
    std::cout << "p99_ms=" << p99 << '\n';
  } catch (const std::exception& ex) {
    std::cerr << "load_generator fatal: " << ex.what() << '\n';
    return 1;
  }
}

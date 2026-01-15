#include "pulseproxy/reactor/epoll_reactor.h"

#include <unistd.h>

#include <cerrno>
#include <cstdint>
#include <cstring>
#include <stdexcept>

namespace pulseproxy::reactor {
namespace {

void applyControl(const int epoll_fd, const int operation, const int fd, const std::uint32_t events) {
  epoll_event event{};
  event.events = events;
  event.data.fd = fd;
  if (::epoll_ctl(epoll_fd, operation, fd, &event) == -1) {
    throw std::runtime_error(std::string("epoll_ctl failed: ") + std::strerror(errno));
  }
}

}  // namespace

EpollReactor::EpollReactor() {
  epoll_fd_ = ::epoll_create1(EPOLL_CLOEXEC);
  if (epoll_fd_ == -1) {
    throw std::runtime_error(std::string("epoll_create1 failed: ") + std::strerror(errno));
  }
}

EpollReactor::~EpollReactor() {
  if (epoll_fd_ != -1) {
    ::close(epoll_fd_);
  }
}

void EpollReactor::add(const int fd, const std::uint32_t events) {
  applyControl(epoll_fd_, EPOLL_CTL_ADD, fd, events);
}

void EpollReactor::modify(const int fd, const std::uint32_t events) {
  applyControl(epoll_fd_, EPOLL_CTL_MOD, fd, events);
}

void EpollReactor::remove(const int fd) {
  if (::epoll_ctl(epoll_fd_, EPOLL_CTL_DEL, fd, nullptr) == -1 && errno != ENOENT) {
    throw std::runtime_error(std::string("epoll_ctl delete failed: ") + std::strerror(errno));
  }
}

std::vector<epoll_event> EpollReactor::wait(const int timeout_ms, const int max_events) const {
  std::vector<epoll_event> events(static_cast<std::size_t>(max_events));
  const int ready = ::epoll_wait(epoll_fd_, events.data(), max_events, timeout_ms);
  if (ready == -1) {
    if (errno == EINTR) {
      return {};
    }
    throw std::runtime_error(std::string("epoll_wait failed: ") + std::strerror(errno));
  }
  events.resize(static_cast<std::size_t>(ready));
  return events;
}

}  // namespace pulseproxy::reactor

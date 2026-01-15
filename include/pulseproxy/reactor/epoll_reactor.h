#pragma once

#include <cstdint>
#include <vector>

#include <sys/epoll.h>

namespace pulseproxy::reactor {

class EpollReactor {
 public:
  EpollReactor();
  ~EpollReactor();

  EpollReactor(const EpollReactor&) = delete;
  EpollReactor& operator=(const EpollReactor&) = delete;

  void add(int fd, std::uint32_t events);
  void modify(int fd, std::uint32_t events);
  void remove(int fd);

  [[nodiscard]] std::vector<epoll_event> wait(int timeout_ms, int max_events) const;

 private:
  int epoll_fd_{-1};
};

}  // namespace pulseproxy::reactor

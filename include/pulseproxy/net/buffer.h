#pragma once

#include <cstddef>
#include <string_view>
#include <vector>

namespace pulseproxy::net {

class ByteBuffer {
 public:
  ByteBuffer() = default;

  [[nodiscard]] bool empty() const;
  [[nodiscard]] std::size_t readableBytes() const;
  [[nodiscard]] const char* data() const;

  void append(const char* data, std::size_t size);
  void append(std::string_view data);
  void consume(std::size_t size);
  void clear();

 private:
  void compact();

  std::vector<char> storage_;
  std::size_t read_offset_{0};
};

}  // namespace pulseproxy::net

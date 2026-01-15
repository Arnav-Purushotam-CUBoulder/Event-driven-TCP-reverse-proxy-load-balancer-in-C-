#include "pulseproxy/net/buffer.h"

#include <algorithm>

namespace pulseproxy::net {

bool ByteBuffer::empty() const {
  return readableBytes() == 0;
}

std::size_t ByteBuffer::readableBytes() const {
  return storage_.size() - read_offset_;
}

const char* ByteBuffer::data() const {
  return empty() ? nullptr : storage_.data() + static_cast<std::ptrdiff_t>(read_offset_);
}

void ByteBuffer::append(const char* data, const std::size_t size) {
  if (size == 0) {
    return;
  }
  compact();
  storage_.insert(storage_.end(), data, data + static_cast<std::ptrdiff_t>(size));
}

void ByteBuffer::append(const std::string_view data) {
  append(data.data(), data.size());
}

void ByteBuffer::consume(const std::size_t size) {
  if (size >= readableBytes()) {
    clear();
    return;
  }
  read_offset_ += size;
  compact();
}

void ByteBuffer::clear() {
  storage_.clear();
  read_offset_ = 0;
}

void ByteBuffer::compact() {
  if (read_offset_ == 0) {
    return;
  }
  if (read_offset_ >= storage_.size()) {
    clear();
    return;
  }
  if (read_offset_ >= 65536 || read_offset_ * 2 >= storage_.size()) {
    storage_.erase(storage_.begin(), storage_.begin() + static_cast<std::ptrdiff_t>(read_offset_));
    read_offset_ = 0;
  }
}

}  // namespace pulseproxy::net

#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>
class File {
 public:
  File() = default;
  explicit File(std::vector<uint8_t> bytes) : bytes_(std::move(bytes)), valid_(true) {}
  explicit operator bool() const { return valid_; }
  uint32_t size() const { return static_cast<uint32_t>(bytes_.size()); }
  bool seek(uint32_t position) {
    if (!valid_ || position > bytes_.size()) return false;
    position_ = position;
    return true;
  }
  size_t read(uint8_t* out, size_t length) {
    if (!valid_ || position_ > bytes_.size()) return 0;
    const size_t count = std::min(length, bytes_.size() - position_);
    std::copy_n(bytes_.data() + position_, count, out);
    position_ += count;
    return count;
  }
 private:
  std::vector<uint8_t> bytes_;
  size_t position_ = 0;
  bool valid_ = false;
};

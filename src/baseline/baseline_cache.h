#ifndef __BASELINE_CACHE_H__
#define __BASELINE_CACHE_H__

#include <cstdint>

#include "baseline/baseline_index.h"
#include "common/config.h"

namespace cache {

class BaselineCache {
 public:
  BaselineCache();

  void init(uint64_t cache_size_bytes, uint32_t chunk_size);
  void set_write_mode(CacheModeEnum mode);
  void read(uint64_t addr, void *buf, uint32_t len);
  void write(uint64_t addr, void *buf, uint32_t len);
  bool is_enabled() const { return enabled_; }

 private:
  void validate_request(uint64_t addr, uint32_t len);

  BaselineIndex index_;
  uint64_t cache_size_bytes_;
  uint32_t chunk_size_;
  uint64_t capacity_;
  CacheModeEnum mode_;
  bool enabled_;
};

} // namespace cache

#endif // __BASELINE_CACHE_H__

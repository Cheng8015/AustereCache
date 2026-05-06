#include "baseline/baseline_cache.h"

#include <cstdlib>
#include <iostream>

#include "common/common.h"
#include "common/config.h"
#include "common/stats.h"
#include "io/io_module.h"
#include "manage/dirtylist.h"
#include "utils/utils.h"

namespace cache {

namespace {
inline Chunk make_write_not_dup_stat()
{
  Chunk c;
  c.dedupResult_ = NOT_DUP;
  c.hitFPIndex_ = false;
  c.verficationResult_ = BOTH_LBA_AND_FP_NOT_VALID;
  return c;
}

inline Chunk make_read_lookup_stat(bool hit)
{
  Chunk c;
  c.lookupResult_ = hit ? HIT : NOT_HIT;
  c.hitLBAIndex_ = hit;
  c.hitFPIndex_ = hit;
  c.verficationResult_ = hit ? ONLY_LBA_VALID : BOTH_LBA_AND_FP_NOT_VALID;
  return c;
}

inline Chunk make_read_post_not_dup_stat()
{
  Chunk c;
  c.dedupResult_ = NOT_DUP;
  c.hitFPIndex_ = false;
  c.verficationResult_ = BOTH_LBA_AND_FP_NOT_VALID;
  return c;
}
} // namespace

BaselineCache::BaselineCache()
  : cache_size_bytes_(0),
    chunk_size_(0),
    capacity_(0),
    mode_(CacheModeEnum::tWriteThrough),
    enabled_(false)
{}

void BaselineCache::init(uint64_t cache_size_bytes, uint32_t chunk_size)
{
  cache_size_bytes_ = cache_size_bytes;
  chunk_size_ = chunk_size;
  capacity_ = (chunk_size_ == 0) ? 0 : (cache_size_bytes_ / chunk_size_);
  enabled_ = capacity_ > 0;
  if (enabled_) {
    index_.init(capacity_);
  }
}

void BaselineCache::set_write_mode(CacheModeEnum mode)
{
  mode_ = mode;
}

void BaselineCache::validate_request(uint64_t addr, uint32_t len)
{
  if (chunk_size_ == 0) {
    std::cerr << "[BL] chunk_size is 0\n";
    std::exit(1);
  }
  if (addr % chunk_size_ != 0 || len != chunk_size_) {
    std::cerr << "[BL] request not aligned to chunk size or length mismatch\n";
    std::exit(1);
  }
  if (Config::getInstance().isDirectIOEnabled()) {
    if (addr % 512 != 0 || len % 512 != 0) {
      std::cerr << "[BL] directIO requires 512-byte alignment\n";
      std::exit(1);
    }
  }
}

void BaselineCache::read(uint64_t addr, void *buf, uint32_t len)
{
  validate_request(addr, len);

  if (!enabled_) {
    Chunk lookupMiss = make_read_lookup_stat(false);
    Stats::getInstance().addReadLookupStatistics(lookupMiss);
    Chunk postMiss = make_read_post_not_dup_stat();
    Stats::getInstance().add_read_post_dedup_stat(postMiss);
    IOModule::getInstance().read(PRIMARY_DEVICE, addr, buf, len);
    return;
  }

  uint64_t slot_id = 0;
  bool hit = false;
  BEGIN_TIMER();
  hit = index_.lookup(addr, slot_id);
  END_TIMER(lookup);

  if (hit) {
    Chunk lookupHit = make_read_lookup_stat(true);
    Stats::getInstance().addReadLookupStatistics(lookupHit);
    BEGIN_TIMER();
    index_.touch(addr);
    END_TIMER(update_index);
    uint64_t offset = slot_id * chunk_size_;
    IOModule::getInstance().read(CACHE_DEVICE, offset, buf, len);
    return;
  }

  Chunk lookupMiss = make_read_lookup_stat(false);
  Stats::getInstance().addReadLookupStatistics(lookupMiss);
  IOModule::getInstance().read(PRIMARY_DEVICE, addr, buf, len);

  bool evicted = false;
  uint64_t evicted_addr = 0;
  BEGIN_TIMER();
  index_.insert_or_update(addr, slot_id, evicted, evicted_addr);
  END_TIMER(update_index);

  uint64_t offset = slot_id * chunk_size_;
  Stats::getInstance().add_total_bytes_written_to_ssd(len);
  if (mode_ == CacheModeEnum::tWriteBack && evicted) {
    DirtyList::getInstance().addEvictedChunk(offset, len);
  }
  IOModule::getInstance().write(CACHE_DEVICE, offset, buf, len);

  Chunk postMiss = make_read_post_not_dup_stat();
  Stats::getInstance().add_read_post_dedup_stat(postMiss);
}

void BaselineCache::write(uint64_t addr, void *buf, uint32_t len)
{
  validate_request(addr, len);

  Chunk writeNotDup = make_write_not_dup_stat();
  Stats::getInstance().add_write_stat(writeNotDup);

  if (!enabled_) {
    IOModule::getInstance().write(PRIMARY_DEVICE, addr, buf, len);
    return;
  }

  if (mode_ == CacheModeEnum::tWriteThrough) {
    IOModule::getInstance().write(PRIMARY_DEVICE, addr, buf, len);
  }

  uint64_t slot_id = 0;
  bool hit = false;
  bool evicted = false;
  uint64_t evicted_addr = 0;
  BEGIN_TIMER();
  hit = index_.lookup(addr, slot_id);
  if (hit) {
    index_.touch(addr);
  } else {
    index_.insert_or_update(addr, slot_id, evicted, evicted_addr);
  }
  END_TIMER(update_index);

  uint64_t offset = slot_id * chunk_size_;
  Stats::getInstance().add_total_bytes_written_to_ssd(len);
  if (mode_ == CacheModeEnum::tWriteBack && evicted) {
    DirtyList::getInstance().addEvictedChunk(offset, len);
  }

  IOModule::getInstance().write(CACHE_DEVICE, offset, buf, len);
  if (mode_ == CacheModeEnum::tWriteBack) {
    DirtyList::getInstance().addLatestUpdate(addr, offset, len);
  }
}

} // namespace cache

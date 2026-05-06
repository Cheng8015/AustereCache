#if defined(BLDC)

#include "dirtylist.h"

#include <cstring>
#include <tuple>
#include <vector>

namespace cache {

namespace {
inline uint32_t get_cache_io_len(uint32_t compressedLen, uint32_t chunkSize)
{
  if (compressedLen == 0) {
    return chunkSize;
  }
  return ((compressedLen + 511) / 512) * 512;
}

inline void flush_dirty_entry(uint64_t lba, uint64_t cachedataLocation, uint32_t compressedLen)
{
  const uint32_t chunkSize = Config::getInstance().getChunkSize();

  alignas(512) uint8_t compressedData[Config::getInstance().getChunkSize()];
  alignas(512) uint8_t uncompressedData[Config::getInstance().getChunkSize()];

  if (compressedLen == 0) {
    IOModule::getInstance().read(CACHE_DEVICE, cachedataLocation, uncompressedData, chunkSize);
  } else {
    uint32_t ioLen = get_cache_io_len(compressedLen, chunkSize);
    IOModule::getInstance().read(CACHE_DEVICE, cachedataLocation, compressedData, ioLen);
    memset(uncompressedData, 0, chunkSize);
    CompressionModule::decompress(compressedData, uncompressedData, compressedLen, chunkSize);
  }

  IOModule::getInstance().write(PRIMARY_DEVICE, lba, uncompressedData, chunkSize, WriteIOType::FLUSH);
}
} // namespace

void DirtyList::flush()
{
  std::vector<std::tuple<uint64_t, uint64_t, uint32_t>> toFlush;
  {
    std::lock_guard<std::mutex> l(listMutex_);
    for (auto &pr : latestUpdates_) {
      toFlush.emplace_back(pr.first, pr.second.first, pr.second.second);
    }
  }
  if (toFlush.empty()) {
    return;
  }

  for (auto &entry : toFlush) {
    flush_dirty_entry(std::get<0>(entry), std::get<1>(entry), std::get<2>(entry));
  }

  {
    std::lock_guard<std::mutex> l(listMutex_);
    for (auto &entry : toFlush) {
      uint64_t lba = std::get<0>(entry);
      uint64_t cachedataLocation = std::get<1>(entry);
      uint32_t compressedLen = std::get<2>(entry);
      auto it = latestUpdates_.find(lba);
      if (it != latestUpdates_.end()
          && it->second.first == cachedataLocation
          && it->second.second == compressedLen) {
        latestUpdates_.erase(it);
      }
    }
  }
}

void DirtyList::flushOneLba(uint64_t lba, uint64_t cachedataLocation, Metadata &/*metadata*/)
{
  uint32_t compressedLen = 0;
  {
    std::lock_guard<std::mutex> l(listMutex_);
    auto it = latestUpdates_.find(lba);
    if (it == latestUpdates_.end() || it->second.first != cachedataLocation) {
      return;
    }
    compressedLen = it->second.second;
  }

  flush_dirty_entry(lba, cachedataLocation, compressedLen);

  {
    std::lock_guard<std::mutex> l(listMutex_);
    auto it = latestUpdates_.find(lba);
    if (it != latestUpdates_.end()
        && it->second.first == cachedataLocation
        && it->second.second == compressedLen) {
      latestUpdates_.erase(it);
    }
  }
}

void DirtyList::flushOneBlock(uint64_t cachedataLocation, uint32_t len)
{
  std::vector<std::pair<uint64_t, uint32_t>> lbasToFlush;
  {
    std::lock_guard<std::mutex> l(listMutex_);
    for (auto &pr : latestUpdates_) {
      if (pr.second.first == cachedataLocation &&
          (len == 0 || pr.second.second == len)) {
        lbasToFlush.emplace_back(pr.first, pr.second.second);
      }
    }
  }
  if (lbasToFlush.empty()) {
    return;
  }

  for (auto &entry : lbasToFlush) {
    uint64_t lba = entry.first;
    uint32_t compressedLen = entry.second;
    flush_dirty_entry(lba, cachedataLocation, compressedLen);
  }

  {
    std::lock_guard<std::mutex> l(listMutex_);
    for (auto &entry : lbasToFlush) {
      uint64_t lba = entry.first;
      auto it = latestUpdates_.find(lba);
      if (it != latestUpdates_.end() && it->second.first == cachedataLocation) {
        latestUpdates_.erase(it);
      }
    }
  }
}

} // namespace cache

#endif

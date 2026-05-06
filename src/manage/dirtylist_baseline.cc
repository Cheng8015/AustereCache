#if defined(BL)
#include "dirtylist.h"

#include <tuple>
#include <vector>

namespace cache {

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

  alignas(512) uint8_t data[Config::getInstance().getChunkSize()];
  const uint32_t chunkSize = Config::getInstance().getChunkSize();
  for (auto &entry : toFlush) {
    uint64_t lba = std::get<0>(entry);
    uint64_t cachedataLocation = std::get<1>(entry);
    uint32_t len = std::get<2>(entry);
    if (len != chunkSize) {
      len = chunkSize;
    }
    IOModule::getInstance().read(CACHE_DEVICE, cachedataLocation, data, len);
    IOModule::getInstance().write(PRIMARY_DEVICE, lba, data, chunkSize, WriteIOType::FLUSH);
  }

  {
    std::lock_guard<std::mutex> l(listMutex_);
    for (auto &entry : toFlush) {
      uint64_t lba = std::get<0>(entry);
      uint64_t cachedataLocation = std::get<1>(entry);
      uint32_t len = std::get<2>(entry);
      auto it = latestUpdates_.find(lba);
      if (it != latestUpdates_.end()
          && it->second.first == cachedataLocation
          && it->second.second == len) {
        latestUpdates_.erase(it);
      }
    }
  }
}

void DirtyList::flushOneLba(uint64_t lba, uint64_t cachedataLocation, Metadata &/*metadata*/)
{
  uint32_t len = 0;
  {
    std::lock_guard<std::mutex> l(listMutex_);
    auto it = latestUpdates_.find(lba);
    if (it == latestUpdates_.end() || it->second.first != cachedataLocation) {
      return;
    }
    len = it->second.second;
  }

  alignas(512) uint8_t data[Config::getInstance().getChunkSize()];
  const uint32_t chunkSize = Config::getInstance().getChunkSize();
  if (len != chunkSize) {
    len = chunkSize;
  }
  IOModule::getInstance().read(CACHE_DEVICE, cachedataLocation, data, len);
  IOModule::getInstance().write(PRIMARY_DEVICE, lba, data, chunkSize, WriteIOType::FLUSH);

  {
    std::lock_guard<std::mutex> l(listMutex_);
    auto it = latestUpdates_.find(lba);
    if (it != latestUpdates_.end()
        && it->second.first == cachedataLocation
        && it->second.second == len) {
      latestUpdates_.erase(it);
    }
  }
}

void DirtyList::flushOneBlock(uint64_t cachedataLocation, uint32_t len)
{
  std::vector<uint64_t> lbasToFlush;
  {
    std::lock_guard<std::mutex> l(listMutex_);
    for (auto &pr : latestUpdates_) {
      if (pr.second.first == cachedataLocation) {
        if (len == 0 || pr.second.second == len) {
          lbasToFlush.push_back(pr.first);
        }
      }
    }
  }
  if (lbasToFlush.empty()) {
    return;
  }

  alignas(512) uint8_t data[Config::getInstance().getChunkSize()];
  const uint32_t chunkSize = Config::getInstance().getChunkSize();
  uint32_t ioLen = (len == 0) ? chunkSize : len;
  if (ioLen != chunkSize) {
    ioLen = chunkSize;
  }
  IOModule::getInstance().read(CACHE_DEVICE, cachedataLocation, data, ioLen);
  for (uint64_t lba : lbasToFlush) {
    IOModule::getInstance().write(PRIMARY_DEVICE, lba, data, chunkSize, WriteIOType::FLUSH);
  }

  {
    std::lock_guard<std::mutex> l(listMutex_);
    for (uint64_t lba : lbasToFlush) {
      auto it = latestUpdates_.find(lba);
      if (it != latestUpdates_.end() && it->second.first == cachedataLocation) {
        latestUpdates_.erase(it);
      }
    }
  }
}

}
#endif

#include "common/config.h"
#include "dirtylist.h"

#include <algorithm>
#include <csignal>
#include <mutex>


namespace cache {

  namespace {
    uint64_t computeDirtyFlushThreshold()
    {
      const uint32_t chunkSize = Config::getInstance().getChunkSize();
      const uint64_t cacheDeviceSize = Config::getInstance().getCacheDeviceSize();
      if (chunkSize == 0 || cacheDeviceSize < chunkSize) {
        return 512;
      }

      const uint64_t cacheChunks = cacheDeviceSize / chunkSize;
      const uint64_t proportionalThreshold = std::max<uint64_t>(1, cacheChunks / 64);
      return std::max<uint64_t>(512, std::min<uint64_t>(8192, proportionalThreshold));
    }
  }

  DirtyList::DirtyList() : shutdown_(false)
  {
    std::thread flushThread([this] {
        while (true) {
          {
            std::unique_lock<std::mutex> l(mutex_);
            condVar_.wait(l);
            flush();
            if (shutdown_ == true) {
              break;
            }
          }
        }
        });
    flushThread.detach();
    size_ = computeDirtyFlushThreshold();
  }

  void DirtyList::shutdown() {
    shutdown_ = true;
    flush();
    condVar_.notify_all();
  }

  void DirtyList::setCompressionModule(std::shared_ptr<CompressionModule> compressionModule)
  {
    compressionModule_ = std::move(compressionModule);
  }

  DirtyList& DirtyList::getInstance() {
    static DirtyList instance;
    return instance;
  }

  void DirtyList::addLatestUpdate(uint64_t lba, uint64_t cachedataLocation, uint32_t len)
  {
    std::lock_guard<std::mutex> l(listMutex_);
    latestUpdates_[lba] = std::make_pair(cachedataLocation, len);
    if (latestUpdates_.size() >= size_) {
      condVar_.notify_all();
    }
  }

  /*
   * Description:
   *   Add a newly evicted block into the dirty list
   */
  void DirtyList::addEvictedChunk(uint64_t cachedataLocation, uint32_t len)
  {
    flushOneBlock(cachedataLocation, len);
  }
}

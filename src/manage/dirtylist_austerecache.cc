#ifdef ACDC
#include "dirtylist.h"
 

namespace cache {
    namespace {
      bool is_valid_cachedata_location(uint64_t cachedataLocation) {
        const uint64_t metadataRegionSize =
            1ull * Config::getInstance().getnFpBuckets() *
            Config::getInstance().getnFPSlotsPerBucket() *
            Config::getInstance().getMetadataSize();
        const uint32_t subchunkSize = Config::getInstance().getSubchunkSize();
        if (subchunkSize == 0) {
          return false;
        }
        if (cachedataLocation < metadataRegionSize) {
          return false;
        }
        return ((cachedataLocation - metadataRegionSize) % subchunkSize) == 0;
      }
    } // namespace

    void DirtyList::flush() {
      alignas(512) uint8_t compressedData[Config::getInstance().getChunkSize()];
      alignas(512) uint8_t uncompressedData[Config::getInstance().getChunkSize()];
      alignas(512) Metadata metadata{};

      if (latestUpdates_.size() >= size_ || shutdown_) {
        std::vector<std::pair<std::pair<uint64_t, uint64_t>, std::pair<uint64_t, uint32_t>>> toFlush;
        std::vector<uint64_t> invalidLbas;
        {
          std::lock_guard<std::mutex> l(listMutex_);
          for (auto pr : latestUpdates_) {
            uint64_t lba = pr.first;
            uint64_t cachedataLocation = pr.second.first;
            if (!is_valid_cachedata_location(cachedataLocation)) {
              std::cerr << "[ACDC] DirtyList::flush skip invalid cachedataLocation="
                        << cachedataLocation << std::endl;
              invalidLbas.push_back(lba);
              continue;
            }
            uint64_t metadataLocation = FPIndex::cachedataLocationToMetadataLocation(cachedataLocation);
            uint32_t len = pr.second.second;
            toFlush.emplace_back(std::make_pair(lba, cachedataLocation), std::make_pair(metadataLocation, len));
          }
        }

        for (auto pr : toFlush) {
            uint64_t lba = pr.first.first;
            uint64_t cachedataLocation = pr.first.second;
            uint64_t metadataLocation = pr.second.first;
            uint32_t len = pr.second.second;

          // Read chunk metadata (compressed length)
          IOModule::getInstance().read(
              CACHE_DEVICE,
              metadataLocation,
              &metadata,
              Config::getInstance().getMetadataSize(),
              ReadIOType::METADATA);
          // Read cached data
          if (len == Config::getInstance().getChunkSize()) {
            IOModule::getInstance().read(CACHE_DEVICE, cachedataLocation, uncompressedData, len);
          } else {
            IOModule::getInstance().read(CACHE_DEVICE, cachedataLocation, compressedData, len);
            // Decompress cached data
            memset(uncompressedData, 0, Config::getInstance().getChunkSize());
            CompressionModule::decompress(compressedData, uncompressedData,
                                         metadata.compressedLen_, Config::getInstance().getChunkSize());
          }
          IOModule::getInstance().write(PRIMARY_DEVICE, lba, uncompressedData,
              Config::getInstance().getChunkSize(), WriteIOType::FLUSH);
        }

        {
          std::lock_guard<std::mutex> l(listMutex_);
          for (auto lba : invalidLbas) {
            latestUpdates_.erase(lba);
          }
          for (auto pr : toFlush) {
            uint64_t lba = pr.first.first;
            uint64_t cachedataLocation = pr.first.second;
            uint32_t len = pr.second.second;
            if (latestUpdates_.find(lba) != latestUpdates_.end()) {
              if (latestUpdates_[lba].first == cachedataLocation &&
                  latestUpdates_[lba].second == len) {
                latestUpdates_.erase(lba);
              }
            }
          }
        }
      }
    }

    void DirtyList::flushOneLba(uint64_t lba, uint64_t cachedataLocation, Metadata &metadata) {
      alignas(512) uint8_t compressedData[Config::getInstance().getChunkSize()];
      alignas(512) uint8_t uncompressedData[Config::getInstance().getChunkSize()];
      bool isDirty = false;
      {
        std::lock_guard<std::mutex> l(listMutex_);
        if (latestUpdates_.find(lba) != latestUpdates_.end()) {
          if (latestUpdates_[lba].first == cachedataLocation) {
            isDirty = true;
          }
        }
      }
      if (isDirty) {
        uint32_t len = metadata.compressedLen_;
        len = (len + 511) / 512 * 512;
        if (len == 0) len = Config::getInstance().getChunkSize();
        if (len == Config::getInstance().getChunkSize()) {
          IOModule::getInstance().read(CACHE_DEVICE, cachedataLocation, uncompressedData, len);
        } else {
          IOModule::getInstance().read(CACHE_DEVICE, cachedataLocation, compressedData, len);
          // Decompress cached data
          memset(uncompressedData, 0, Config::getInstance().getChunkSize());
          CompressionModule::decompress(compressedData, uncompressedData,
              metadata.compressedLen_, Config::getInstance().getChunkSize());
        }
        IOModule::getInstance().write(PRIMARY_DEVICE, lba, uncompressedData,
            Config::getInstance().getChunkSize(), WriteIOType::FLUSH);
      }
    }

    void DirtyList::flushOneBlock(uint64_t cachedataLocation, uint32_t len) {
      alignas(512) uint8_t compressedData[Config::getInstance().getChunkSize()];
      alignas(512) uint8_t uncompressedData[Config::getInstance().getChunkSize()];
      alignas(512) Metadata metadata{};

      std::vector<uint64_t> lbasToFlush;
      // Case 1: We have a newly evicted block.
      if (!is_valid_cachedata_location(cachedataLocation)) {
        std::cerr << "[ACDC] DirtyList::flushOneBlock skip invalid cachedataLocation="
                  << cachedataLocation << std::endl;
        return;
      }
      uint64_t metadataLocation = FPIndex::cachedataLocationToMetadataLocation(cachedataLocation);

      lbasToFlush.clear();

      // Read chunk metadata (compressed length)
      IOModule::getInstance().read(
          CACHE_DEVICE,
          metadataLocation,
          &metadata,
          Config::getInstance().getMetadataSize(),
          ReadIOType::METADATA);
      std::set<uint64_t> lbas;
      for (int i = 0; i < metadata.numLBAs_; ++i) {
        uint64_t lba = metadata.LBAs_[i];
        lbas.insert(lba);
      }
      for (auto lba : lbas) {
        {
          std::lock_guard<std::mutex> l(listMutex_);
          if (latestUpdates_.find(lba) != latestUpdates_.end()) {
            if (latestUpdates_[lba].first == cachedataLocation) {
              if (latestUpdates_[lba].second != len) {
                std::cout << "Not match!" << std::endl;
                std::cout << lbas.size() << metadata.numLBAs_ << std::endl;
                std::cout << lba << std::endl;
                std::cout << latestUpdates_[lba].second << " " << len << std::endl;
                assert(0);
              }
              lbasToFlush.push_back(lba);
            }
          }
        }
      }

      if (lbasToFlush.empty()) {
        return;
      }

      // Read cached data
      if (len == Config::getInstance().getChunkSize()) {
        IOModule::getInstance().read(CACHE_DEVICE, cachedataLocation, uncompressedData, len);
      } else {
        IOModule::getInstance().read(CACHE_DEVICE, cachedataLocation, compressedData, len);
        // Decompress cached data
        memset(uncompressedData, 0, Config::getInstance().getChunkSize());
        CompressionModule::decompress(compressedData, uncompressedData,
            metadata.compressedLen_, Config::getInstance().getChunkSize());
      }
      for (auto lba : lbasToFlush) {
        IOModule::getInstance().write(PRIMARY_DEVICE, lba, uncompressedData,
            Config::getInstance().getChunkSize(), WriteIOType::FLUSH);
      }
      {
        // Hold the lock to avoid race
        std::lock_guard<std::mutex> l(listMutex_);
        for (auto lba : lbasToFlush) {
          if (latestUpdates_[lba].first == cachedataLocation) {
            latestUpdates_.erase(lba);
          }
        }
      }
    }
}
#endif

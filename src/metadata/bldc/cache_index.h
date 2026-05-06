#ifndef AUSTERECACHE_BLDC_CACHE_INDEX_H
#define AUSTERECACHE_BLDC_CACHE_INDEX_H

#include "common/config.h"

#include <cstdint>
#include <list>
#include <map>
#include <vector>

namespace cache {

class BLDCCacheIndex {
 public:
  struct Entry {
    uint64_t cachedataLocation_{};
    uint32_t nSubchunks_{};
    uint32_t compressedLen_{};
    uint32_t referenceCount_{};
    std::list<Fingerprint>::iterator recencyIter_;
    std::list<Fingerprint>::iterator zeroReferenceIter_;
  };

  struct PreparedInsert {
    Fingerprint fingerprint_{};
    uint64_t cachedataLocation_{};
    uint32_t nSubchunks_{};
    uint32_t compressedLen_{};
    uint32_t startSlot_{};
    bool valid_{false};
  };

  BLDCCacheIndex();

  static BLDCCacheIndex &getInstance();

  void init();
  bool lookup(const uint8_t *fp, uint64_t &cachedataLocation, uint32_t &compressedLen, uint32_t &nSubchunks);
  uint64_t getEntryCount() const;
  uint64_t getSlotStateBytes() const;
  uint64_t getContainerOverheadBytes() const;
  void promote(const uint8_t *fp);
  void reference(const uint8_t *fp);
  void dereference(const uint8_t *fp);
  void setReferenceCount(const uint8_t *fp, uint32_t referenceCount);
  void prepareInsert(const uint8_t *fp, uint32_t nSubchunks, uint32_t compressedLen, PreparedInsert &prepared);
  void commitPrepared(const PreparedInsert &prepared);

 private:
  bool findContiguousSlots(uint32_t nSubchunks, uint32_t &startSlot);
  void freeEntry(const Fingerprint &fp);
  bool evictOne();

  uint32_t capacitySlots_{};
  uint32_t nextSearchStart_{};
  std::vector<uint8_t> slotUsed_;
  std::map<Fingerprint, Entry> entries_;
  std::list<Fingerprint> recencyList_;
  std::list<Fingerprint> zeroReferenceList_;
};

} // namespace cache

#endif // AUSTERECACHE_BLDC_CACHE_INDEX_H

#ifndef AUSTERECACHE_BLDC_SOURCE_INDEX_H
#define AUSTERECACHE_BLDC_SOURCE_INDEX_H

#include "common/config.h"

#include <cstdint>
#include <map>
#include <unordered_map>
#include <vector>

namespace cache {

class BLDCSourceIndex {
 public:
  struct PreparedUpdate {
    uint64_t lba_{};
    Fingerprint newFingerprint_{};
    Fingerprint oldFingerprint_{};
    bool hadMapping_{false};
    bool changed_{false};
    std::unordered_map<uint64_t, Fingerprint>::iterator iterator_{};
  };

  BLDCSourceIndex();

  static BLDCSourceIndex &getInstance();

  void init();
  bool lookup(uint64_t lba, uint8_t *fp);
  void prepareUpdate(uint64_t lba, uint8_t *fp, PreparedUpdate &prepared);
  void applyPrepared(const PreparedUpdate &prepared);
  uint32_t getReferenceCount(const uint8_t *fp) const;
  uint64_t getEntryCount() const;
  uint64_t getReferenceCountEntryCount() const;
  uint64_t getContainerOverheadBytes() const;
  uint64_t getEntryContainerOverheadBytes() const;
  uint64_t getRefcountContainerOverheadBytes() const;

  uint32_t capacityHint_{};

 private:
  void incrementReferenceCount(const Fingerprint &fingerprint);
  void decrementReferenceCount(const Fingerprint &fingerprint);

  std::unordered_map<uint64_t, Fingerprint> entries_;
  std::map<Fingerprint, uint32_t> referenceCounts_;
};

} // namespace cache

#endif // AUSTERECACHE_BLDC_SOURCE_INDEX_H

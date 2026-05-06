#include "source_index.h"

#include <cstring>
#include <algorithm>
#include <limits>
#include "common/stats.h"

namespace cache {

namespace {
inline uint64_t bldc_source_entry_bytes()
{
  return 8 + Config::getInstance().getFingerprintLength();
}

inline uint64_t bldc_refcount_entry_bytes()
{
  return Config::getInstance().getFingerprintLength() + 4;
}
} // namespace

BLDCSourceIndex::BLDCSourceIndex() = default;

BLDCSourceIndex &BLDCSourceIndex::getInstance()
{
  static BLDCSourceIndex instance;
  return instance;
}

void BLDCSourceIndex::init()
{
  const uint32_t chunkSize = Config::getInstance().getChunkSize();
  const uint32_t subchunkSize = Config::getInstance().getSubchunkSize();
  const uint64_t workingSetSize = Config::getInstance().getWorkingSetSize();
  const uint64_t cacheDeviceSize = Config::getInstance().getCacheDeviceSize();
  const float lbaAmplifier = Config::getInstance().getLBAAmplifier();

  uint64_t sourceByWorkingSet = 0;
  if (chunkSize != 0) {
    sourceByWorkingSet = (workingSetSize + chunkSize - 1) / chunkSize;
  }

  uint64_t sourceByFpIndex = sourceByWorkingSet;
  if (subchunkSize != 0 && lbaAmplifier > 0) {
    const uint64_t fpCapacityEntries = cacheDeviceSize / subchunkSize;
    sourceByFpIndex = static_cast<uint64_t>(fpCapacityEntries * lbaAmplifier);
  }

  const uint64_t finalCapacity =
      (sourceByFpIndex == 0)
          ? sourceByWorkingSet
          : std::min(sourceByWorkingSet, sourceByFpIndex);
  capacityHint_ = static_cast<uint32_t>(
      std::min<uint64_t>(finalCapacity, std::numeric_limits<uint32_t>::max()));

  entries_.clear();
  referenceCounts_.clear();
  if (capacityHint_ != 0) {
    entries_.reserve(capacityHint_);
  }
}

bool BLDCSourceIndex::lookup(uint64_t lba, uint8_t *fp)
{
  Stats::getInstance().add_metadata_logical_bytes_read(bldc_source_entry_bytes());
  auto it = entries_.find(lba);
  if (it == entries_.end()) {
    return false;
  }
  memcpy(fp, it->second.v_, Config::getInstance().getFingerprintLength());
  return true;
}

void BLDCSourceIndex::prepareUpdate(uint64_t lba, uint8_t *fp, PreparedUpdate &prepared)
{
  Stats::getInstance().add_metadata_logical_bytes_read(bldc_source_entry_bytes());
  prepared = PreparedUpdate{};
  prepared.lba_ = lba;
  memcpy(prepared.newFingerprint_.v_, fp, Config::getInstance().getFingerprintLength());

  auto it = entries_.find(lba);
  prepared.iterator_ = it;
  prepared.hadMapping_ = it != entries_.end();
  if (!prepared.hadMapping_) {
    prepared.changed_ = true;
    return;
  }

  memcpy(prepared.oldFingerprint_.v_, it->second.v_, Config::getInstance().getFingerprintLength());
  prepared.changed_ = memcmp(
      prepared.oldFingerprint_.v_,
      prepared.newFingerprint_.v_,
      Config::getInstance().getFingerprintLength()) != 0;
}

void BLDCSourceIndex::applyPrepared(const PreparedUpdate &prepared)
{
  if (!prepared.changed_) {
    return;
  }

  if (prepared.hadMapping_) {
    decrementReferenceCount(prepared.oldFingerprint_);
  }
  incrementReferenceCount(prepared.newFingerprint_);

  if (prepared.hadMapping_) {
    prepared.iterator_->second = prepared.newFingerprint_;
  } else {
    if (capacityHint_ != 0 && entries_.size() >= capacityHint_) {
      // Keep BLDC LBA index capacity bounded to make it comparable to the
      // configured LBA/FP ratio used in other modes.
      auto victimIt = entries_.begin();
      if (victimIt != entries_.end()) {
        Stats::getInstance().add_metadata_logical_bytes_read(bldc_source_entry_bytes());
        const Fingerprint victimFingerprint = victimIt->second;
        entries_.erase(victimIt);
        decrementReferenceCount(victimFingerprint);
        Stats::getInstance().add_metadata_logical_bytes_written(bldc_source_entry_bytes());
      }
    }
    entries_.emplace(prepared.lba_, prepared.newFingerprint_);
  }
  Stats::getInstance().add_metadata_logical_bytes_written(bldc_source_entry_bytes());
}

uint32_t BLDCSourceIndex::getReferenceCount(const uint8_t *fp) const
{
  Stats::getInstance().add_metadata_logical_bytes_read(bldc_refcount_entry_bytes());
  Fingerprint fingerprint(fp);
  auto it = referenceCounts_.find(fingerprint);
  if (it == referenceCounts_.end()) {
    return 0;
  }
  return it->second;
}

uint64_t BLDCSourceIndex::getEntryCount() const
{
  return static_cast<uint64_t>(entries_.size());
}

uint64_t BLDCSourceIndex::getReferenceCountEntryCount() const
{
  return static_cast<uint64_t>(referenceCounts_.size());
}

uint64_t BLDCSourceIndex::getContainerOverheadBytes() const
{
  return getEntryContainerOverheadBytes() + getRefcountContainerOverheadBytes();
}

uint64_t BLDCSourceIndex::getEntryContainerOverheadBytes() const
{
  const uint64_t pointerBytes = sizeof(void *);
  const uint64_t unorderedBucketOverhead =
      static_cast<uint64_t>(entries_.bucket_count()) * pointerBytes;
  const uint64_t unorderedNodeOverhead =
      static_cast<uint64_t>(entries_.size()) * (2 * pointerBytes + sizeof(std::size_t));
  return unorderedBucketOverhead + unorderedNodeOverhead;
}

uint64_t BLDCSourceIndex::getRefcountContainerOverheadBytes() const
{
  const uint64_t pointerBytes = sizeof(void *);
  return static_cast<uint64_t>(referenceCounts_.size()) * (3 * pointerBytes + sizeof(uint8_t));
}

void BLDCSourceIndex::incrementReferenceCount(const Fingerprint &fingerprint)
{
  Stats::getInstance().add_metadata_logical_bytes_read(bldc_refcount_entry_bytes());
  auto it = referenceCounts_.find(fingerprint);
  if (it == referenceCounts_.end()) {
    referenceCounts_.emplace(fingerprint, 1);
    Stats::getInstance().add_metadata_logical_bytes_written(bldc_refcount_entry_bytes());
    return;
  }
  it->second += 1;
  Stats::getInstance().add_metadata_logical_bytes_written(bldc_refcount_entry_bytes());
}

void BLDCSourceIndex::decrementReferenceCount(const Fingerprint &fingerprint)
{
  Stats::getInstance().add_metadata_logical_bytes_read(bldc_refcount_entry_bytes());
  auto it = referenceCounts_.find(fingerprint);
  if (it == referenceCounts_.end()) {
    return;
  }
  if (it->second <= 1) {
    referenceCounts_.erase(it);
    Stats::getInstance().add_metadata_logical_bytes_written(bldc_refcount_entry_bytes());
    return;
  }
  it->second -= 1;
  Stats::getInstance().add_metadata_logical_bytes_written(bldc_refcount_entry_bytes());
}

} // namespace cache

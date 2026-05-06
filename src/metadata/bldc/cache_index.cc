#include "cache_index.h"

#include "manage/dirtylist.h"
#include "common/stats.h"

#include <cstdlib>
#include <cstring>
#include <iostream>

namespace cache {

namespace {
inline uint64_t bldc_cache_entry_bytes()
{
  return Config::getInstance().getFingerprintLength() + 8 + 4 + 4 + 4;
}
} // namespace

BLDCCacheIndex::BLDCCacheIndex() = default;

BLDCCacheIndex &BLDCCacheIndex::getInstance()
{
  static BLDCCacheIndex instance;
  return instance;
}

void BLDCCacheIndex::init()
{
  capacitySlots_ = Config::getInstance().getCacheDeviceSize() / Config::getInstance().getSubchunkSize();
  if (capacitySlots_ == 0) {
    std::cerr << "[BL-DC] cache capacity in subchunks is 0\n";
    std::exit(1);
  }
  slotUsed_.assign(capacitySlots_, 0);
  nextSearchStart_ = 0;
  entries_.clear();
  recencyList_.clear();
  zeroReferenceList_.clear();
}

bool BLDCCacheIndex::lookup(
    const uint8_t *fp, uint64_t &cachedataLocation, uint32_t &compressedLen, uint32_t &nSubchunks)
{
  Stats::getInstance().add_metadata_logical_bytes_read(bldc_cache_entry_bytes());
  Fingerprint fingerprint(fp);
  auto it = entries_.find(fingerprint);
  if (it == entries_.end()) {
    return false;
  }
  cachedataLocation = it->second.cachedataLocation_;
  compressedLen = it->second.compressedLen_;
  nSubchunks = it->second.nSubchunks_;
  return true;
}

uint64_t BLDCCacheIndex::getEntryCount() const
{
  return static_cast<uint64_t>(entries_.size());
}

uint64_t BLDCCacheIndex::getSlotStateBytes() const
{
  return static_cast<uint64_t>(slotUsed_.size()) * sizeof(uint8_t);
}

uint64_t BLDCCacheIndex::getContainerOverheadBytes() const
{
  const uint64_t pointerBytes = sizeof(void *);
  const uint64_t mapNodeOverhead =
      static_cast<uint64_t>(entries_.size()) * (3 * pointerBytes + sizeof(uint8_t));
  const uint64_t recencyListNodeBytes =
      static_cast<uint64_t>(recencyList_.size()) * (sizeof(Fingerprint) + 2 * pointerBytes);
  const uint64_t zeroReferenceListNodeBytes =
      static_cast<uint64_t>(zeroReferenceList_.size()) * (sizeof(Fingerprint) + 2 * pointerBytes);
  return mapNodeOverhead + recencyListNodeBytes + zeroReferenceListNodeBytes;
}

void BLDCCacheIndex::promote(const uint8_t *fp)
{
  Stats::getInstance().add_metadata_logical_bytes_read(bldc_cache_entry_bytes());
  Fingerprint fingerprint(fp);
  auto it = entries_.find(fingerprint);
  if (it == entries_.end()) {
    return;
  }
  Stats::getInstance().add_metadata_logical_bytes_written(bldc_cache_entry_bytes());
  recencyList_.erase(it->second.recencyIter_);
  recencyList_.push_front(fingerprint);
  it->second.recencyIter_ = recencyList_.begin();
}

void BLDCCacheIndex::reference(const uint8_t *fp)
{
  Stats::getInstance().add_metadata_logical_bytes_read(bldc_cache_entry_bytes());
  Fingerprint fingerprint(fp);
  auto it = entries_.find(fingerprint);
  if (it == entries_.end()) {
    return;
  }
  Stats::getInstance().add_metadata_logical_bytes_written(bldc_cache_entry_bytes());
  it->second.referenceCount_ += 1;
  if (it->second.referenceCount_ == 1 &&
      it->second.zeroReferenceIter_ != zeroReferenceList_.end()) {
    zeroReferenceList_.erase(it->second.zeroReferenceIter_);
    it->second.zeroReferenceIter_ = zeroReferenceList_.end();
  }
}

void BLDCCacheIndex::dereference(const uint8_t *fp)
{
  Stats::getInstance().add_metadata_logical_bytes_read(bldc_cache_entry_bytes());
  Fingerprint fingerprint(fp);
  auto it = entries_.find(fingerprint);
  if (it == entries_.end() || it->second.referenceCount_ == 0) {
    return;
  }
  Stats::getInstance().add_metadata_logical_bytes_written(bldc_cache_entry_bytes());

  it->second.referenceCount_ -= 1;
  if (it->second.referenceCount_ == 0) {
    zeroReferenceList_.push_front(fingerprint);
    it->second.zeroReferenceIter_ = zeroReferenceList_.begin();
  }
}

void BLDCCacheIndex::setReferenceCount(const uint8_t *fp, uint32_t referenceCount)
{
  Stats::getInstance().add_metadata_logical_bytes_read(bldc_cache_entry_bytes());
  Fingerprint fingerprint(fp);
  auto it = entries_.find(fingerprint);
  if (it == entries_.end()) {
    return;
  }
  Stats::getInstance().add_metadata_logical_bytes_written(bldc_cache_entry_bytes());

  if (it->second.zeroReferenceIter_ != zeroReferenceList_.end()) {
    zeroReferenceList_.erase(it->second.zeroReferenceIter_);
    it->second.zeroReferenceIter_ = zeroReferenceList_.end();
  }

  it->second.referenceCount_ = referenceCount;
  if (referenceCount == 0) {
    zeroReferenceList_.push_front(fingerprint);
    it->second.zeroReferenceIter_ = zeroReferenceList_.begin();
  }
}

bool BLDCCacheIndex::findContiguousSlots(uint32_t nSubchunks, uint32_t &startSlot)
{
  if (nSubchunks == 0 || nSubchunks > capacitySlots_) {
    return false;
  }

  uint64_t scannedSlotBytes = 0;
  const uint32_t searchStart = nextSearchStart_ % capacitySlots_;
  auto scanRange = [&](uint32_t begin, uint32_t end) {
    uint32_t runLength = 0;
    for (uint32_t i = begin; i < end; ++i) {
      scannedSlotBytes += sizeof(uint8_t);
      if (!slotUsed_[i]) {
        runLength += 1;
        if (runLength == nSubchunks) {
          startSlot = i + 1 - nSubchunks;
          nextSearchStart_ = (startSlot + nSubchunks) % capacitySlots_;
          return true;
        }
      } else {
        runLength = 0;
      }
    }
    return false;
  };

  const bool found = scanRange(searchStart, capacitySlots_) ||
                     scanRange(0, searchStart);
  if (scannedSlotBytes != 0) {
    Stats::getInstance().add_metadata_logical_bytes_read(scannedSlotBytes);
  }
  return found;
}

void BLDCCacheIndex::freeEntry(const Fingerprint &fp)
{
  auto it = entries_.find(fp);
  if (it == entries_.end()) {
    return;
  }
  Stats::getInstance().add_metadata_logical_bytes_written(
      it->second.nSubchunks_ + bldc_cache_entry_bytes());
  for (uint32_t i = 0; i < it->second.nSubchunks_; ++i) {
    slotUsed_[it->second.cachedataLocation_ / Config::getInstance().getSubchunkSize() + i] = 0;
  }
  recencyList_.erase(it->second.recencyIter_);
  if (it->second.zeroReferenceIter_ != zeroReferenceList_.end()) {
    zeroReferenceList_.erase(it->second.zeroReferenceIter_);
  }
  entries_.erase(it);
}

bool BLDCCacheIndex::evictOne()
{
  Fingerprint victim;

  while (!zeroReferenceList_.empty()) {
    victim = zeroReferenceList_.back();
    zeroReferenceList_.pop_back();
    auto it = entries_.find(victim);
    if (it == entries_.end()) {
      continue;
    }
    Stats::getInstance().add_metadata_logical_bytes_read(bldc_cache_entry_bytes());
    if (it->second.referenceCount_ != 0) {
      it->second.zeroReferenceIter_ = zeroReferenceList_.end();
      continue;
    }
    it->second.zeroReferenceIter_ = zeroReferenceList_.end();
    if (Config::getInstance().getCacheMode() == tWriteBack) {
      DirtyList::getInstance().addEvictedChunk(it->second.cachedataLocation_, it->second.compressedLen_);
    }
    freeEntry(victim);
    return true;
  }

  while (!recencyList_.empty()) {
    victim = recencyList_.back();
    auto it = entries_.find(victim);
    if (it == entries_.end()) {
      recencyList_.pop_back();
      continue;
    }
    Stats::getInstance().add_metadata_logical_bytes_read(bldc_cache_entry_bytes());
    if (Config::getInstance().getCacheMode() == tWriteBack) {
      DirtyList::getInstance().addEvictedChunk(it->second.cachedataLocation_, it->second.compressedLen_);
    }
    freeEntry(victim);
    return true;
  }

  return false;
}

void BLDCCacheIndex::prepareInsert(
    const uint8_t *fp, uint32_t nSubchunks, uint32_t compressedLen, PreparedInsert &prepared)
{
  if (nSubchunks == 0 || nSubchunks > capacitySlots_) {
    std::cerr << "[BL-DC] invalid nSubchunks for allocation\n";
    std::exit(1);
  }

  uint32_t startSlot = 0;
  while (!findContiguousSlots(nSubchunks, startSlot)) {
    if (!evictOne()) {
      std::cerr << "[BL-DC] cannot allocate cache space\n";
      std::exit(1);
    }
  }

  for (uint32_t i = 0; i < nSubchunks; ++i) {
    slotUsed_[startSlot + i] = 2;
  }
  Stats::getInstance().add_metadata_logical_bytes_written(nSubchunks);

  prepared.fingerprint_ = Fingerprint(fp);
  prepared.cachedataLocation_ = 1ull * startSlot * Config::getInstance().getSubchunkSize();
  prepared.nSubchunks_ = nSubchunks;
  prepared.compressedLen_ = compressedLen;
  prepared.startSlot_ = startSlot;
  prepared.valid_ = true;
}

void BLDCCacheIndex::commitPrepared(const PreparedInsert &prepared)
{
  if (!prepared.valid_) {
    return;
  }
  for (uint32_t i = 0; i < prepared.nSubchunks_; ++i) {
    slotUsed_[prepared.startSlot_ + i] = 1;
  }

  Entry entry;
  entry.cachedataLocation_ = prepared.cachedataLocation_;
  entry.nSubchunks_ = prepared.nSubchunks_;
  entry.compressedLen_ = prepared.compressedLen_;
  entry.referenceCount_ = 0;
  recencyList_.push_front(prepared.fingerprint_);
  entry.recencyIter_ = recencyList_.begin();
  entry.zeroReferenceIter_ = zeroReferenceList_.end();
  entries_[prepared.fingerprint_] = entry;
  Stats::getInstance().add_metadata_logical_bytes_written(
      prepared.nSubchunks_ + bldc_cache_entry_bytes());
}

} // namespace cache

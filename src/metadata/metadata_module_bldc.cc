#ifdef BLDC

#include "metadata_module.h"

#include "bldc/cache_index.h"
#include "bldc/source_index.h"
#include "common/config.h"
#include "common/stats.h"
#include "manage/dirtylist.h"
#include "utils/utils.h"

#include <cstring>
#include <iostream>

namespace cache {

namespace {
template <typename Func>
uint64_t measure_us(Func &&func)
{
  const uint64_t begin = get_time_us();
  func();
  return get_time_us() - begin;
}
} // namespace

MetadataModule &MetadataModule::getInstance() {
  static MetadataModule instance;
  return instance;
}

MetadataModule::MetadataModule() {
  BLDCSourceIndex::getInstance().init();
  BLDCCacheIndex::getInstance().init();
  std::cout << "SourceIndex capacity: " << BLDCSourceIndex::getInstance().capacityHint_ << std::endl;
}

MetadataModule::~MetadataModule() = default;

void MetadataModule::dedup(Chunk &c)
{
  uint8_t fp[20];
  const uint64_t lbaElapsed = measure_us([&]() {
    c.hitLBAIndex_ = BLDCSourceIndex::getInstance().lookup(c.addr_, fp) &&
                     memcmp(fp, c.fingerprint_, Config::getInstance().getFingerprintLength()) == 0;
  });
  Stats::getInstance().add_time_elapsed_lookup_dedup_lba(lbaElapsed);

  const uint64_t fpElapsed = measure_us([&]() {
    c.hitFPIndex_ = BLDCCacheIndex::getInstance().lookup(
        c.fingerprint_, c.cachedataLocation_, c.compressedLen_, c.nSubchunks_);
  });
  Stats::getInstance().add_time_elapsed_lookup_dedup_fp(fpElapsed);

  c.dedupResult_ = c.hitFPIndex_ ? DUP_CONTENT : NOT_DUP;

  if (c.hitLBAIndex_ && c.hitFPIndex_) {
    c.verficationResult_ = BOTH_LBA_AND_FP_VALID;
  } else if (c.hitLBAIndex_) {
    c.verficationResult_ = ONLY_LBA_VALID;
  } else if (c.hitFPIndex_) {
    c.verficationResult_ = ONLY_FP_VALID;
  } else {
    c.verficationResult_ = BOTH_LBA_AND_FP_NOT_VALID;
  }
}

void MetadataModule::lookup(Chunk &c)
{
  uint8_t fp[20];
  const uint64_t lbaElapsed = measure_us([&]() {
    c.hitLBAIndex_ = BLDCSourceIndex::getInstance().lookup(c.addr_, fp);
  });
  Stats::getInstance().add_time_elapsed_lookup_read_front_lba(lbaElapsed);

  c.hitFPIndex_ = false;
  if (c.hitLBAIndex_) {
    memcpy(c.fingerprint_, fp, Config::getInstance().getFingerprintLength());
    c.hasFingerprint_ = true;
    const uint64_t fpElapsed = measure_us([&]() {
      c.hitFPIndex_ = BLDCCacheIndex::getInstance().lookup(
          c.fingerprint_, c.cachedataLocation_, c.compressedLen_, c.nSubchunks_);
    });
    Stats::getInstance().add_time_elapsed_lookup_read_front_fp(fpElapsed);
  }

  if (c.hitLBAIndex_ && c.hitFPIndex_) {
    c.lookupResult_ = HIT;
    c.verficationResult_ = ONLY_LBA_VALID;
  } else {
    c.lookupResult_ = NOT_HIT;
    c.verficationResult_ = BOTH_LBA_AND_FP_NOT_VALID;
  }
}

void MetadataModule::update(Chunk &c)
{
  uint64_t updateTotalElapsed = 0;
  if (c.lookupResult_ == HIT) {
    const uint64_t maintenanceElapsed = measure_us([&]() {
      BLDCCacheIndex::getInstance().promote(c.fingerprint_);
    });
    Stats::getInstance().add_time_elapsed_lookup_update_promote(maintenanceElapsed);
    updateTotalElapsed += maintenanceElapsed;
  } else if (c.dedupResult_ == DUP_CONTENT) {
    BLDCSourceIndex::PreparedUpdate preparedSource;
    const uint64_t lbaLookupElapsed = measure_us([&]() {
      BLDCSourceIndex::getInstance().prepareUpdate(c.addr_, c.fingerprint_, preparedSource);
    });
    Stats::getInstance().add_time_elapsed_lookup_update_lba(lbaLookupElapsed);
    updateTotalElapsed += lbaLookupElapsed;

    if (preparedSource.changed_) {
      updateTotalElapsed += measure_us([&]() {
        BLDCSourceIndex::getInstance().applyPrepared(preparedSource);
      });
    }

    if (preparedSource.hadMapping_) {
      const uint64_t dereferenceElapsed = measure_us([&]() {
        BLDCCacheIndex::getInstance().dereference(preparedSource.oldFingerprint_.v_);
      });
      Stats::getInstance().add_time_elapsed_lookup_update_dereference(dereferenceElapsed);
      updateTotalElapsed += dereferenceElapsed;
    }

    if (c.dedupResult_ == DUP_CONTENT) {
      const uint64_t referenceElapsed = measure_us([&]() {
        BLDCCacheIndex::getInstance().reference(c.fingerprint_);
      });
      Stats::getInstance().add_time_elapsed_lookup_update_reference(referenceElapsed);
      updateTotalElapsed += referenceElapsed;

      const uint64_t promoteElapsed = measure_us([&]() {
        BLDCCacheIndex::getInstance().promote(c.fingerprint_);
      });
      Stats::getInstance().add_time_elapsed_lookup_update_promote(promoteElapsed);
      updateTotalElapsed += promoteElapsed;
    }
  } else {
    BLDCPreparedUpdate prepared;
    prepareNotDupUpdate(c, prepared);
    commitPreparedUpdate(c, prepared);
    return;
  }

  if (c.dedupResult_ != NOT_DUP &&
      Config::getInstance().getCacheMode() == tWriteBack &&
      Stats::getInstance().get_current_request_type() == 1) {
    const uint64_t dirtylistElapsed = measure_us([&]() {
      DirtyList::getInstance().addLatestUpdate(c.addr_, c.cachedataLocation_, c.compressedLen_);
    });
    Stats::getInstance().add_time_elapsed_lookup_update_dirtylist_enqueue(dirtylistElapsed);
    updateTotalElapsed += dirtylistElapsed;
  }
  Stats::getInstance().add_time_elapsed_update_index(updateTotalElapsed);
}

void MetadataModule::prepareNotDupUpdate(Chunk &c, BLDCPreparedUpdate &prepared)
{
  uint64_t updateElapsed = 0;
  const uint64_t lbaLookupElapsed = measure_us([&]() {
    BLDCSourceIndex::getInstance().prepareUpdate(c.addr_, c.fingerprint_, prepared.sourceUpdate_);
  });
  Stats::getInstance().add_time_elapsed_lookup_update_lba(lbaLookupElapsed);
  updateElapsed += lbaLookupElapsed;

  const uint64_t fpLookupElapsed = measure_us([&]() {
    BLDCCacheIndex::getInstance().prepareInsert(
        c.fingerprint_, c.nSubchunks_, c.compressedLen_, prepared.cacheInsert_);
  });
  Stats::getInstance().add_time_elapsed_lookup_update_fp(fpLookupElapsed);
  updateElapsed += fpLookupElapsed;
  c.cachedataLocation_ = prepared.cacheInsert_.cachedataLocation_;
  Stats::getInstance().add_time_elapsed_update_index(updateElapsed);
}

void MetadataModule::commitPreparedUpdate(Chunk &c, const BLDCPreparedUpdate &prepared)
{
  uint64_t updateElapsed = 0;

  if (prepared.sourceUpdate_.hadMapping_) {
    const uint64_t dereferenceElapsed = measure_us([&]() {
      BLDCCacheIndex::getInstance().dereference(prepared.sourceUpdate_.oldFingerprint_.v_);
    });
    Stats::getInstance().add_time_elapsed_lookup_update_dereference(dereferenceElapsed);
    updateElapsed += dereferenceElapsed;
  }

  updateElapsed += measure_us([&]() {
    BLDCCacheIndex::getInstance().commitPrepared(prepared.cacheInsert_);
  });

  if (prepared.sourceUpdate_.changed_) {
    updateElapsed += measure_us([&]() {
      BLDCSourceIndex::getInstance().applyPrepared(prepared.sourceUpdate_);
    });
  }

  const uint64_t refcountSyncElapsed = measure_us([&]() {
    BLDCCacheIndex::getInstance().setReferenceCount(
        prepared.cacheInsert_.fingerprint_.v_,
        BLDCSourceIndex::getInstance().getReferenceCount(prepared.cacheInsert_.fingerprint_.v_));
  });
  updateElapsed += refcountSyncElapsed;
  Stats::getInstance().add_time_elapsed_lookup_update_refcount_sync(refcountSyncElapsed);

  if (Config::getInstance().getCacheMode() == tWriteBack &&
      Stats::getInstance().get_current_request_type() == 1) {
    const uint64_t dirtylistElapsed = measure_us([&]() {
      DirtyList::getInstance().addLatestUpdate(c.addr_, c.cachedataLocation_, c.compressedLen_);
    });
    Stats::getInstance().add_time_elapsed_lookup_update_dirtylist_enqueue(dirtylistElapsed);
    updateElapsed += dirtylistElapsed;
  }
  Stats::getInstance().add_time_elapsed_update_index(updateElapsed);
}

void MetadataModule::dumpStats() {}

} // namespace cache

#endif

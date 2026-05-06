#include "common/env.h"
#include "metadata_module.h"
#include "meta_verification.h"
#include "meta_journal.h"

#include "common/config.h"
#include "common/stats.h"
#include "utils/utils.h"
#include "manage/dirtylist.h"
#include <cassert>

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

  MetadataModule& MetadataModule::getInstance() {
    static MetadataModule instance;
    return instance;
  }

  MetadataModule::MetadataModule() {
    fpIndex_ = std::make_shared<FPIndex>();
    lbaIndex_ = std::make_shared<LBAIndex>(fpIndex_);
    metaVerification_ = std::make_unique<MetaVerification>();
    metaJournal_ = std::make_unique<MetaJournal>();
    std::cout << "Number of LBA buckets: " << Config::getInstance().getnLbaBuckets() << std::endl;
    std::cout << "Number of Fingerprint buckets: " << Config::getInstance().getnFpBuckets() << std::endl;
  }

  MetadataModule::~MetadataModule() {
    dumpStats();
  }

  void MetadataModule::dumpStats() {
    std::set<uint64_t> fpSetLbaIndex;
    std::set<uint64_t> fpSetFpIndex;
    lbaIndex_->getFingerprints(fpSetLbaIndex);
    fpIndex_->getFingerprints(fpSetFpIndex);
    uint32_t nTotalFingerprints = 0, nInvalidFingerprints = 0;
    for (uint64_t fingerprint : fpSetFpIndex) {
      nTotalFingerprints += 1;
      if (fpSetLbaIndex.find(fingerprint) == fpSetLbaIndex.end()) {
        nInvalidFingerprints += 1;
      }
    }
    //printf("Zero Referenced Fingerprints: %u, Total Fingerprints: %u\n", nInvalidFingerprints, nTotalFingerprints);
  }

  // Note:
  // For read request, the chunk should already obtain the lba
  // lock in the lookup procedure. If the chunk didn't hit a
  // cached data (NOT HIT), it goes into the dedup to check the
  // deduplication of the fetched data where lba need not be
  // checked.

  void MetadataModule::dedup(Chunk &chunk)
  {
    uint64_t fpHash = ~0ull;
    const uint64_t lbaElapsed = measure_us([&]() {
      if (chunk.lbaBucketLock_ == nullptr) {
        chunk.lbaBucketLock_ = std::move(lbaIndex_->lock(chunk.lbaHash_));
      }
      chunk.hitLBAIndex_ =
          lbaIndex_->lookup(chunk.lbaHash_, fpHash) &&
          (fpHash == chunk.fingerprintHash_);
    });
    Stats::getInstance().add_time_elapsed_lookup_dedup_lba(lbaElapsed);

    const uint64_t fpElapsed = measure_us([&]() {
      if (chunk.fpBucketLock_ == nullptr) {
        chunk.fpBucketLock_ = std::move(fpIndex_->lock(chunk.fingerprintHash_));
      }
      chunk.hitFPIndex_ = fpIndex_->lookup(
          chunk.fingerprintHash_,
          chunk.nSubchunks_,
          chunk.cachedataLocation_,
          chunk.metadataLocation_);

      if (chunk.hitFPIndex_) {
        chunk.verficationResult_ = metaVerification_->verify(chunk);
      }
    });
    Stats::getInstance().add_time_elapsed_lookup_dedup_fp(fpElapsed);

    if (chunk.hitFPIndex_ &&
        (chunk.verficationResult_ == ONLY_FP_VALID ||
         chunk.verficationResult_ == BOTH_LBA_AND_FP_VALID)){
      // duplicate content
      chunk.dedupResult_ = DUP_CONTENT;
    } else {
      // not duplicate
      chunk.dedupResult_ = NOT_DUP;
    }
  }

  void MetadataModule::lookup(Chunk &chunk)
  {
    // Obtain LBA bucket lock
    const uint64_t lbaElapsed = measure_us([&]() {
      chunk.lbaBucketLock_ = std::move(lbaIndex_->lock(chunk.lbaHash_));
      chunk.hitLBAIndex_ = lbaIndex_->lookup(chunk.lbaHash_, chunk.fingerprintHash_);
    });
    Stats::getInstance().add_time_elapsed_lookup_read_front_lba(lbaElapsed);

    if (chunk.hitLBAIndex_) {
      const uint64_t fpElapsed = measure_us([&]() {
        chunk.fpBucketLock_ = std::move(fpIndex_->lock(chunk.fingerprintHash_));
        chunk.hitFPIndex_ = fpIndex_->lookup(
            chunk.fingerprintHash_,
            chunk.nSubchunks_,
            chunk.cachedataLocation_,
            chunk.metadataLocation_);
        if (chunk.hitFPIndex_) {
          chunk.verficationResult_ = metaVerification_->verify(chunk);
        }
      });
      Stats::getInstance().add_time_elapsed_lookup_read_front_fp(fpElapsed);
    }

    if (chunk.verficationResult_ == VerificationResult::ONLY_LBA_VALID) {
      chunk.compressedLen_ = chunk.metadata_.compressedLen_;
      chunk.lookupResult_ = HIT;
    } else {
      chunk.fpBucketLock_.reset();
      assert(chunk.fpBucketLock_.get() == nullptr);
      chunk.lookupResult_ = NOT_HIT;
    }
  }

  void MetadataModule::update(Chunk &chunk)
  {
    uint64_t removedFingerprintHash = ~0ull;
    // BEGIN_TIMER();

    if (chunk.lookupResult_ == HIT) {
      const uint64_t promoteElapsed = measure_us([&]() {
        fpIndex_->promote(chunk.fingerprintHash_);
        lbaIndex_->promote(chunk.lbaHash_);
      });
      Stats::getInstance().add_time_elapsed_lookup_update_promote(promoteElapsed);
    } else {
      // Note that for a cache-candidate chunk, hitLBAIndex indicates both hit in the LBA index and fpHash match
      // deduplication focus on the fingerprint part
      if (chunk.hitLBAIndex_) {
        const uint64_t lbaElapsed = measure_us([&]() {
          lbaIndex_->promote(chunk.lbaHash_);
        });
        Stats::getInstance().add_time_elapsed_lookup_update_lba(lbaElapsed);
      } else {
        const uint64_t lbaElapsed = measure_us([&]() {
          removedFingerprintHash =
              lbaIndex_->update(chunk.lbaHash_, chunk.fingerprintHash_);
        });
        Stats::getInstance().add_time_elapsed_lookup_update_lba(lbaElapsed);

        const uint64_t referenceElapsed = measure_us([&]() {
          fpIndex_->reference(chunk.fingerprintHash_);
        });
        Stats::getInstance().add_time_elapsed_lookup_update_reference(referenceElapsed);
      }
      if (chunk.dedupResult_ == DUP_CONTENT) {
        const uint64_t promoteElapsed = measure_us([&]() {
          fpIndex_->promote(chunk.fingerprintHash_);
        });
        Stats::getInstance().add_time_elapsed_lookup_update_promote(promoteElapsed);
      } else {
        const uint64_t fpElapsed = measure_us([&]() {
          fpIndex_->update(
              chunk.fingerprintHash_,
              chunk.nSubchunks_,
              chunk.cachedataLocation_,
              chunk.metadataLocation_);
        });
        Stats::getInstance().add_time_elapsed_lookup_update_fp(fpElapsed);
      }
    }

    // MetaJournal is currently a no-op; avoid charging synthetic time into
    // lookup_update_journal before real journal IO/accounting is implemented.
    metaJournal_->addUpdate(chunk);

    // END_TIMER(update_index);

    // Cases when an on-ssd metadata update is needed
    // 1. DUP_CONTENT (update lba lists in the on-ssd metadata if the lba is not in the list)
    // 2. NOT_DUP (write a new metadata and a new cached data)
    if ((chunk.dedupResult_ == DUP_CONTENT && chunk.verficationResult_ != BOTH_LBA_AND_FP_VALID) ||
        chunk.dedupResult_ == NOT_DUP) {
      const uint64_t verifyElapsed = measure_us([&]() {
        metaVerification_->update(chunk);
      });
      Stats::getInstance().add_time_elapsed_lookup_update_verify(verifyElapsed);
    }

#ifdef ACDC
    if (Config::getInstance().getCacheMode() == tWriteBack) {
      const bool isWriteReq = (Stats::getInstance().get_current_request_type() == 1);
      const uint32_t dirtyLen = (chunk.nSubchunks_) * Config::getInstance().getSubchunkSize();
      if (isWriteReq && chunk.cachedataLocation_ != 0 && dirtyLen != 0) {
        const uint64_t dirtylistElapsed = measure_us([&]() {
          DirtyList::getInstance().addLatestUpdate(
              chunk.addr_, chunk.cachedataLocation_, dirtyLen);
        });
        Stats::getInstance().add_time_elapsed_lookup_update_dirtylist_enqueue(dirtylistElapsed);
      }
    }
#endif
    if (removedFingerprintHash != ~0ull && removedFingerprintHash != chunk.fingerprintHash_) {
      const uint64_t dereferenceElapsed = measure_us([&]() {
        fpIndex_->dereference(removedFingerprintHash);
      });
      Stats::getInstance().add_time_elapsed_lookup_update_dereference(dereferenceElapsed);
    }
  }
}

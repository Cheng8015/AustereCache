#include "deduplication_module.h"
#include "common/stats.h"
#include "utils/utils.h"

namespace cache {

  DeduplicationModule::DeduplicationModule() = default;

  void DeduplicationModule::dedup(Chunk &chunk)
  {
#ifdef BLDC
    BEGIN_TIMER();
    MetadataModule::getInstance().dedup(chunk);
    END_TIMER(dedup);
    Stats::getInstance().add_dedup_processed_input_bytes(chunk.len_);
    if (chunk.dedupResult_ != DUP_CONTENT) {
      Stats::getInstance().add_dedup_processed_output_bytes(chunk.len_);
    }
#else
    BEGIN_TIMER();
    MetadataModule::getInstance().dedup(chunk);
    END_TIMER(dedup);
    Stats::getInstance().add_dedup_processed_input_bytes(chunk.len_);
    if (chunk.dedupResult_ != DUP_CONTENT) {
      Stats::getInstance().add_dedup_processed_output_bytes(chunk.len_);
    }
#endif
  }

  void DeduplicationModule::lookup(Chunk &chunk)
  {
#if defined(BLDC) || defined(ACDC)
    MetadataModule::getInstance().lookup(chunk);
#else
    BEGIN_TIMER();
    MetadataModule::getInstance().lookup(chunk);
    END_TIMER(lookup);
#endif
  }

}

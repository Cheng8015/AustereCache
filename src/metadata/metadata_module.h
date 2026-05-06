#ifndef __METADATAMODULE_H__
#define __METADATAMODULE_H__
#include "common/common.h"
#include "chunking/chunk_module.h"
#include "index.h"
#include "meta_verification.h"
#include "meta_journal.h"
#ifdef BLDC
#include "metadata/bldc/cache_index.h"
#include "metadata/bldc/source_index.h"
#endif

namespace cache {

class MetadataModule {
 public:
  static MetadataModule& getInstance();
  ~MetadataModule();
  void dedup(Chunk &chunk);
  void lookup(Chunk &chunk);
  void update(Chunk &chunk);
#ifdef BLDC
  struct BLDCPreparedUpdate {
    BLDCSourceIndex::PreparedUpdate sourceUpdate_{};
    BLDCCacheIndex::PreparedInsert cacheInsert_{};
  };

  void prepareNotDupUpdate(Chunk &chunk, BLDCPreparedUpdate &prepared);
  void commitPreparedUpdate(Chunk &chunk, const BLDCPreparedUpdate &prepared);
#endif
  void dumpStats();

  std::shared_ptr<LBAIndex> lbaIndex_;
  std::shared_ptr<FPIndex> fpIndex_;
  std::unique_ptr<MetaVerification> metaVerification_;
  std::unique_ptr<MetaJournal> metaJournal_;
 private:
  MetadataModule();
};

}

#endif

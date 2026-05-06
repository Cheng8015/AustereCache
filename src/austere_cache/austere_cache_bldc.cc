#ifdef BLDC

#include "austere_cache.h"
#include "common/stats.h"

namespace cache {

void AustereCache::internalRead(Chunk &chunk)
{
  alignas(512) uint8_t compressedBuf[Config::getInstance().getChunkSize()];
  chunk.compressedBuf_ = compressedBuf;

  DeduplicationModule::lookup(chunk);
  Stats::getInstance().addReadLookupStatistics(chunk);

  ManageModule::getInstance().read(chunk);

  if (chunk.lookupResult_ == HIT) {
    CompressionModule::decompress(chunk);
    ManageModule::getInstance().updateMetadata(chunk);
    return;
  }

  Stats::getInstance().add_total_bytes_written_to_ssd(chunk.len_);
  chunk.computeFingerprint();
  DeduplicationModule::dedup(chunk);

  if (chunk.dedupResult_ == NOT_DUP) {
    CompressionModule::compress(chunk);
    MetadataModule::BLDCPreparedUpdate preparedUpdate;
    MetadataModule::getInstance().prepareNotDupUpdate(chunk, preparedUpdate);
    ManageModule::getInstance().writeCache(chunk);
    MetadataModule::getInstance().commitPreparedUpdate(chunk, preparedUpdate);
  } else {
    ManageModule::getInstance().updateMetadata(chunk);
  }
  Stats::getInstance().add_read_post_dedup_stat(chunk);
}

void AustereCache::internalWrite(Chunk &chunk)
{
  chunk.lookupResult_ = LOOKUP_UNKNOWN;
  alignas(512) uint8_t compressedBuf[Config::getInstance().getChunkSize()];
  chunk.compressedBuf_ = compressedBuf;

  Stats::getInstance().add_total_bytes_written_to_ssd(chunk.len_);
  chunk.computeFingerprint();
  DeduplicationModule::dedup(chunk);
  if (chunk.dedupResult_ == NOT_DUP) {
    CompressionModule::compress(chunk);
    MetadataModule::BLDCPreparedUpdate preparedUpdate;
    MetadataModule::getInstance().prepareNotDupUpdate(chunk, preparedUpdate);
    ManageModule::getInstance().writeCache(chunk);
    MetadataModule::getInstance().commitPreparedUpdate(chunk, preparedUpdate);
    ManageModule::getInstance().writePrimary(chunk);
  } else {
    ManageModule::getInstance().updateMetadata(chunk);
    ManageModule::getInstance().writePrimary(chunk);
  }
  Stats::getInstance().add_write_stat(chunk);
}

} // namespace cache

#endif

#include "austere_cache.h"

#include "baseline/baseline_cache.h"
#include "common/config.h"

namespace cache {

namespace {
BaselineCache &get_baseline_cache()
{
  static BaselineCache cache;
  static bool initialized = false;
  if (!initialized) {
    cache.init(Config::getInstance().getCacheDeviceSize(), Config::getInstance().getChunkSize());
    cache.set_write_mode(Config::getInstance().getCacheMode());
    initialized = true;
  }
  return cache;
}
} // namespace

void AustereCache::internalRead(Chunk &chunk)
{
  BaselineCache &cache = get_baseline_cache();
  cache.read(chunk.addr_, chunk.buf_, chunk.len_);
}

void AustereCache::internalWrite(Chunk &chunk)
{
  BaselineCache &cache = get_baseline_cache();
  cache.write(chunk.addr_, chunk.buf_, chunk.len_);
}

} // namespace cache

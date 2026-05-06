#ifdef BLDC

#include "manage_module.h"

#include "common/stats.h"
#include "utils/utils.h"

namespace cache {

namespace {
uint32_t get_cache_io_len(const Chunk &chunk)
{
  if (chunk.compressedLen_ == 0) {
    return chunk.nSubchunks_ * Config::getInstance().getSubchunkSize();
  }
  return ((chunk.compressedLen_ + 511) / 512) * 512;
}
} // namespace

ManageModule &ManageModule::getInstance()
{
  static ManageModule instance;
  return instance;
}

ManageModule::ManageModule() = default;

void ManageModule::generateReadRequest(
    cache::Chunk &chunk, cache::DeviceType &deviceType,
    uint64_t &addr, uint8_t *&buf, uint32_t &len)
{
  if (chunk.lookupResult_ == HIT) {
    deviceType = CACHE_DEVICE;
    buf = (chunk.compressedLen_ != 0) ? chunk.compressedBuf_ : chunk.buf_;
    addr = chunk.cachedataLocation_;
    len = get_cache_io_len(chunk);
  } else {
    deviceType = PRIMARY_DEVICE;
    addr = chunk.addr_;
    buf = chunk.buf_;
    len = chunk.len_;
  }
}

int ManageModule::read(Chunk &chunk)
{
  DeviceType deviceType;
  uint64_t addr;
  uint8_t *buf;
  uint32_t len;
  generateReadRequest(chunk, deviceType, addr, buf, len);
  IOModule::getInstance().read(deviceType, addr, buf, len);
  return 0;
}

bool ManageModule::generatePrimaryWriteRequest(
    Chunk &chunk, DeviceType &deviceType,
    uint64_t &addr, uint8_t *&buf, uint32_t &len)
{
  if (Config::getInstance().getCacheMode() == CacheModeEnum::tWriteThrough &&
      chunk.lookupResult_ == LOOKUP_UNKNOWN) {
    deviceType = PRIMARY_DEVICE;
    addr = chunk.addr_;
    buf = chunk.buf_;
    len = chunk.len_;
    return true;
  }
  return false;
}

bool ManageModule::generateCacheWriteRequest(
    Chunk &chunk, DeviceType &deviceType,
    uint64_t &addr, uint8_t *&buf, uint32_t &len)
{
  if (chunk.dedupResult_ != NOT_DUP) {
    return false;
  }

  deviceType = CACHE_DEVICE;
  addr = chunk.cachedataLocation_;
  buf = chunk.compressedBuf_;
  len = get_cache_io_len(chunk);
  return true;
}

int ManageModule::write(Chunk &chunk)
{
  writeCache(chunk);
  writePrimary(chunk);
  return 0;
}

int ManageModule::writePrimary(Chunk &chunk)
{
  DeviceType deviceType;
  uint64_t addr;
  uint8_t *buf;
  uint32_t len;

  if (generatePrimaryWriteRequest(chunk, deviceType, addr, buf, len)) {
    IOModule::getInstance().write(deviceType, addr, buf, len);
    return 0;
  }
  return 0;
}

int ManageModule::writeCache(Chunk &chunk)
{
  DeviceType deviceType;
  uint64_t addr;
  uint8_t *buf;
  uint32_t len;

  if (generateCacheWriteRequest(chunk, deviceType, addr, buf, len)) {
    IOModule::getInstance().write(deviceType, addr, buf, len);
    return 0;
  }
  return 0;
}

void ManageModule::updateMetadata(Chunk &chunk)
{
  MetadataModule::getInstance().update(chunk);
}

} // namespace cache

#endif

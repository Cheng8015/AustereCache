#include "io_module.h"
#include "device/device.h"
#include "common/config.h"
#include "utils/utils.h"
#include <csignal>
#include <memory>

namespace cache {

IOModule::IOModule()
{
  if (Config::getInstance().getWeuSize() != 0) {
    std::cout << "WEU init" << std::endl;
    int tmp = posix_memalign(reinterpret_cast<void **>(&inMemBuffer_.buf_), 512, Config::getInstance().getWeuSize());
    if (tmp < 0) { 
      std::cout << "Cannot allocate memory!" << std::endl;
      exit(-1);
    }
    inMemBuffer_.len_ = Config::getInstance().getWeuSize();
  } else {
    inMemBuffer_.len_ = 0;
  }
}

IOModule::~IOModule() = default;

IOModule &IOModule::getInstance() {
  static IOModule ioModule;
  return ioModule;
}


uint32_t IOModule::addCacheDevice(char *filename)
{
  // a temporary size for cache device
  // 32 MiB cache device
  uint64_t size = Config::getInstance().getCacheDeviceSize();
  cacheDevice_ = std::make_unique<BlockDevice>();
  cacheDevice_->_direct_io = Config::getInstance().isDirectIOEnabled();
#if defined(BL) || defined(BLDC)
  if (cacheDevice_->open(filename, size) != 0) {
    std::cerr << "IOModule::addCacheDevice failed to open " << filename << std::endl;
    exit(-1);
  }
#else
  if (cacheDevice_->open(filename, size + 1ull * Config::getInstance().getnFpBuckets() * Config::getInstance().getnFPSlotsPerBucket() * Config::getInstance().getMetadataSize()) != 0) {
    std::cerr << "IOModule::addCacheDevice failed to open " << filename << std::endl;
    exit(-1);
  }
#endif
  return 0;
}

uint32_t IOModule::addPrimaryDevice(char *filename)
{
  // a temporary size for primary device
  // 128 MiB primary device
  uint64_t size = Config::getInstance().getPrimaryDeviceSize();
  primaryDevice_ = std::make_unique<BlockDevice>();
  primaryDevice_->_direct_io = Config::getInstance().isDirectIOEnabled();
  if (primaryDevice_->open(filename, size) != 0) {
    std::cerr << "IOModule::addPrimaryDevice failed to open " << filename << std::endl;
    exit(-1);
  }
  return 0;
}

uint32_t IOModule::read(DeviceType deviceType, uint64_t addr, void *buf, uint32_t len, ReadIOType readType)
{
  uint32_t ret = 0;
  if (deviceType == PRIMARY_DEVICE) {
    const uint64_t readBegin = get_time_us();
    ret = primaryDevice_->read(addr, static_cast<uint8_t *>(buf), len);
    const uint64_t readElapsed = get_time_us() - readBegin;
    Stats::getInstance().add_time_elapsed_io_hdd(readElapsed);
    Stats::getInstance().add_time_elapsed_io_hdd_read(readElapsed);
    Stats::getInstance().add_bytes_read_from_hdd(len);
    Stats::getInstance().add_time_elapsed_lookup_io_hdd(readElapsed);
  } else if (deviceType == CACHE_DEVICE) {
    const uint64_t readBegin = get_time_us();
    ret = cacheDevice_->read(addr, static_cast<uint8_t *>(buf), len);
    const uint64_t readElapsed = get_time_us() - readBegin;
    Stats::getInstance().add_time_elapsed_io_ssd(readElapsed);
    Stats::getInstance().add_time_elapsed_io_ssd_read(readElapsed);
    if (readType == ReadIOType::METADATA) {
      Stats::getInstance().add_metadata_bytes_read_from_ssd(len);
    } else {
      Stats::getInstance().add_bytes_read_from_ssd(len);
    }
    Stats::getInstance().add_time_elapsed_lookup_io_ssd(readElapsed);
  } else if (deviceType == IN_MEM_BUFFER) {
    inMemBuffer_.read(addr, static_cast<uint8_t *>(buf), len);
    Stats::getInstance().add_bytes_read_from_write_buffer(len);
  }
  return ret;
}

uint32_t IOModule::write(DeviceType deviceType, uint64_t addr, void *buf, uint32_t len, WriteIOType writeType)
{
  if (deviceType == PRIMARY_DEVICE) {
    const uint64_t writeBegin = get_time_us();
    primaryDevice_->write(addr, (uint8_t*)buf, len);
    const uint64_t writeElapsed = get_time_us() - writeBegin;
    Stats::getInstance().add_time_elapsed_io_hdd(writeElapsed);
    Stats::getInstance().add_time_elapsed_io_hdd_write(writeElapsed);
    Stats::getInstance().add_bytes_written_to_hdd(len);
    Stats::getInstance().add_time_elapsed_lookup_io_hdd_write(writeElapsed);
    if (writeType == WriteIOType::FLUSH) {
      Stats::getInstance().add_time_elapsed_lookup_io_hdd_write_flush(writeElapsed);
    } else {
      Stats::getInstance().add_time_elapsed_lookup_io_hdd_write_data(writeElapsed);
    }
  } else if (deviceType == CACHE_DEVICE) {
    const uint64_t writeBegin = get_time_us();
    cacheDevice_->write(addr, (uint8_t *) buf, len);
    const uint64_t writeElapsed = get_time_us() - writeBegin;
    Stats::getInstance().add_time_elapsed_io_ssd(writeElapsed);
    Stats::getInstance().add_time_elapsed_io_ssd_write(writeElapsed);
    if (writeType == WriteIOType::METADATA) {
      Stats::getInstance().add_metadata_bytes_written_to_ssd(len);
    } else {
      Stats::getInstance().add_bytes_written_to_ssd(len);
      Stats::getInstance().add_pure_data_bytes_written_to_ssd(len);
    }

    Stats::getInstance().add_time_elapsed_lookup_io_ssd_write(writeElapsed);
    if (writeType == WriteIOType::METADATA) {
      Stats::getInstance().add_time_elapsed_lookup_io_ssd_write_metadata(writeElapsed);
    } else if (writeType == WriteIOType::FLUSH) {
      Stats::getInstance().add_time_elapsed_lookup_io_ssd_write_flush(writeElapsed);
    } else {
      Stats::getInstance().add_time_elapsed_lookup_io_ssd_write_data(writeElapsed);
    }
  } else if (deviceType == IN_MEM_BUFFER) {
    inMemBuffer_.write(addr, (uint8_t*)buf, len);
    Stats::getInstance().add_bytes_written_to_write_buffer(len);
  } else if (deviceType == JOURNAL) {
    std::lock_guard<std::mutex> l(mutex_);
    if (journalOffset_ + len >= 512) {
      journalOffset_ = 8;
      journal_[0] = journalId_++;
      // Route journal device IO through CACHE_DEVICE path to keep SSD stats complete.
      write(CACHE_DEVICE, journalDiskOffset_ + journalDiskStart_, journal_, 512, WriteIOType::METADATA);
      journalDiskOffset_ += 512;
      if (journalDiskOffset_ >= journalSize_) {
        journalDiskOffset_ = 0;
      }
    }
    memcpy(journal_ + journalOffset_, buf, len);
    journalOffset_ += len;
  }
  return 0;
}

void IOModule::flush(uint64_t addr, uint64_t bufferOffset, uint32_t len)
{
  write(CACHE_DEVICE, addr, inMemBuffer_.buf_ + bufferOffset, len, WriteIOType::FLUSH);
}

}

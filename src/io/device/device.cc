#include <assert.h>
#include <sys/types.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <cstdint>
#include <cstring>
#include <csignal>
#include <cstdlib>
#include <atomic>

#include "common/env.h"
#include "common/config.h"
#include "utils/utils.h"
#include "device.h"

namespace cache {
  namespace {
    constexpr uint32_t kDirectIOAlign = 512u;
    std::atomic<uint32_t> g_unalignedIoWarnCount{0};

    inline bool is_aligned_512(uint64_t value) {
      return (value % kDirectIOAlign) == 0;
    }

    inline bool is_ptr_aligned_512(const void *ptr) {
      return (reinterpret_cast<uintptr_t>(ptr) % kDirectIOAlign) == 0;
    }

    inline uint64_t align_down_512(uint64_t value) {
      return value & ~(uint64_t(kDirectIOAlign) - 1u);
    }

    inline uint64_t align_up_512(uint64_t value) {
      return (value + kDirectIOAlign - 1u) & ~(uint64_t(kDirectIOAlign) - 1u);
    }

    void warn_unaligned_direct_io(const char *op,
                                  uint64_t addr,
                                  uint32_t len,
                                  const void *buf,
                                  uint64_t alignedAddr,
                                  uint64_t alignedLen)
    {
      const uint32_t count = g_unalignedIoWarnCount.fetch_add(1, std::memory_order_relaxed);
      if (count < 16) {
        std::cout << "[DirectIO-Fallback] " << op
                  << " addr=" << addr
                  << " len=" << len
                  << " buf=" << (uintptr_t)buf
                  << " -> aligned_addr=" << alignedAddr
                  << " aligned_len=" << alignedLen << std::endl;
      } else if (count == 16) {
        std::cout << "[DirectIO-Fallback] further unaligned-io warnings suppressed" << std::endl;
      }
    }

    int pread_all(int fd, uint64_t addr, uint8_t *buf, uint32_t len) {
      uint64_t ioAddr = addr;
      uint8_t *ioBuf = buf;
      uint32_t ioLen = len;
      int nReadBytes = 0;
      while (ioLen > 0) {
        int n = ::pread(fd, ioBuf, ioLen, ioAddr);
        if (n < 0) {
          if (errno == EINTR) {
            continue;
          }
          std::cout << (long)ioBuf << " " << ioAddr << " " << ioLen << std::endl;
          std::cout << "BlockDevice::read " << std::strerror(errno) << std::endl;
          return -1;
        }
        if (n == 0) {
          // EOF on regular file: zero-fill remaining bytes to avoid dead loop.
          memset(ioBuf, 0, ioLen);
          nReadBytes += ioLen;
          break;
        }
        nReadBytes += n;
        ioAddr += n;
        ioBuf += n;
        ioLen -= n;
      }
      return nReadBytes;
    }

    int pwrite_all(int fd, uint64_t addr, uint8_t *buf, uint32_t len) {
      uint64_t ioAddr = addr;
      uint8_t *ioBuf = buf;
      uint32_t ioLen = len;
      int nWrittenBytes = 0;
      while (ioLen > 0) {
        int n = ::pwrite(fd, ioBuf, ioLen, ioAddr);
        if (n < 0) {
          if (errno == EINTR) {
            continue;
          }
          std::cout << "addr: " << ioAddr << " len: " << ioLen << std::endl;
          std::cout << "BlockDevice::write " << std::strerror(errno) << std::endl;
          return -1;
        }
        if (n == 0) {
          std::cout << "BlockDevice::write unexpected short write (0 byte), "
                    << "addr: " << ioAddr << " len: " << ioLen << std::endl;
          return -1;
        }
        nWrittenBytes += n;
        ioAddr += n;
        ioBuf += n;
        ioLen -= n;
      }
      return nWrittenBytes;
    }
  } // namespace

  Device::~Device() {
    if (_fd >= 0) {
      close(_fd);
    }
  }

  BlockDevice::BlockDevice() {
    _fd = -1;
    _size = 0;
    _device_buffer = nullptr;
  }

  int BlockDevice::open(char *filename, uint64_t size)
  {
    struct stat stat_buf;
    int handle = ::stat(filename, &stat_buf);
    if (handle == -1) {
      if (errno == ENOENT) {
        return open_new_device(filename, size);
      } else {
        // unexpected error
        return -1;
      }
    } else {
      return open_existing_device(filename, size, &stat_buf);
    }
  }

  int BlockDevice::write(uint64_t addr, uint8_t* buf, uint32_t len)
  {
    if (_size == 0) {
      std::cout << "BlockDevice::write invalid device size 0" << std::endl;
      exit(-1);
    }

    /* remap addresses that fall outside the device range rather than silently drop them
       so that long-running workloads with large LBA values can still execute without
       crashing.  The cost of modulo arithmetic is negligible compared to I/O. */
    if (addr >= _size) {
      addr %= _size;  // remap
    }
    if (len > _size) 
      len = _size;
    if (addr + uint64_t(len) > _size) 
      len = _size - addr;
    if (len == 0)
      return 0;

    // if (addr + len > _size) {
    //   len -= addr + len - _size;
    // }

    if (Config::getInstance().isFakeIOEnabled()) {
      if (len != 512)
        return len;
    }

    const bool directIO = Config::getInstance().isDirectIOEnabled();
    if (directIO &&
        (!is_aligned_512(addr) || !is_aligned_512(len) || !is_ptr_aligned_512(buf))) {
      const uint64_t alignedAddr = align_down_512(addr);
      const uint64_t prefix = addr - alignedAddr;
      uint64_t alignedLen64 = align_up_512(prefix + len);
      if (alignedAddr + alignedLen64 > _size) {
        alignedLen64 = _size - alignedAddr;
      }
      alignedLen64 = align_down_512(alignedLen64);
      if (alignedLen64 == 0) {
        return 0;
      }
      warn_unaligned_direct_io("write", addr, len, buf, alignedAddr, alignedLen64);
      if (alignedLen64 > 0xffffffffull) {
        std::cout << "BlockDevice::write alignedLen overflow: " << alignedLen64 << std::endl;
        exit(-1);
      }

      void *bounceRaw = nullptr;
      if (posix_memalign(&bounceRaw, kDirectIOAlign, alignedLen64) != 0 || bounceRaw == nullptr) {
        std::cout << "BlockDevice::write cannot allocate bounce buffer" << std::endl;
        exit(-1);
      }
      uint8_t *bounce = static_cast<uint8_t *>(bounceRaw);

      const bool needsReadModifyWrite =
          (prefix != 0) || ((len % kDirectIOAlign) != 0) || (alignedLen64 != len);
      if (needsReadModifyWrite) {
        int nRead = pread_all(_fd, alignedAddr, bounce, static_cast<uint32_t>(alignedLen64));
        if (nRead < 0) {
          free(bounceRaw);
          exit(-1);
        }
      }

      uint32_t copyLen = len;
      if (prefix + copyLen > alignedLen64) {
        copyLen = (alignedLen64 > prefix) ? static_cast<uint32_t>(alignedLen64 - prefix) : 0;
      }
      if (copyLen > 0) {
        memcpy(bounce + prefix, buf, copyLen);
      }

      int nWritten = pwrite_all(_fd, alignedAddr, bounce, static_cast<uint32_t>(alignedLen64));
      free(bounceRaw);
      if (nWritten < 0) {
        exit(-1);
      }
      return copyLen;
    }

    int nWritten = pwrite_all(_fd, addr, buf, len);
    if (nWritten < 0) {
      exit(-1);
    }
    return nWritten;
  }

  int BlockDevice::read(uint64_t addr, uint8_t* buf, uint32_t len)
  {
    if (_size == 0) {
      std::cout << "BlockDevice::read invalid device size 0" << std::endl;
      exit(-1);
    }

    /* remap addresses that fall outside the device range rather than silently drop them
       so that long-running workloads with large LBA values can still execute without
       crashing. */
    if (addr >= _size) {
      addr %= _size;
    }

    if (len > _size)
      len = _size;
    if (addr + uint64_t(len) > _size)
      len = _size - addr;
    if (len == 0)
      return 0;

    if (Config::getInstance().isFakeIOEnabled()) {
      if (len != 512)
        return len;
    }

    const bool directIO = Config::getInstance().isDirectIOEnabled();
    if (directIO &&
        (!is_aligned_512(addr) || !is_aligned_512(len) || !is_ptr_aligned_512(buf))) {
      const uint64_t alignedAddr = align_down_512(addr);
      const uint64_t prefix = addr - alignedAddr;
      uint64_t alignedLen64 = align_up_512(prefix + len);
      if (alignedAddr + alignedLen64 > _size) {
        alignedLen64 = _size - alignedAddr;
      }
      alignedLen64 = align_down_512(alignedLen64);
      if (alignedLen64 == 0) {
        return 0;
      }
      warn_unaligned_direct_io("read", addr, len, buf, alignedAddr, alignedLen64);
      if (alignedLen64 > 0xffffffffull) {
        std::cout << "BlockDevice::read alignedLen overflow: " << alignedLen64 << std::endl;
        exit(-1);
      }

      void *bounceRaw = nullptr;
      if (posix_memalign(&bounceRaw, kDirectIOAlign, alignedLen64) != 0 || bounceRaw == nullptr) {
        std::cout << "BlockDevice::read cannot allocate bounce buffer" << std::endl;
        exit(-1);
      }
      uint8_t *bounce = static_cast<uint8_t *>(bounceRaw);
      int nRead = pread_all(_fd, alignedAddr, bounce, static_cast<uint32_t>(alignedLen64));
      if (nRead < 0) {
        free(bounceRaw);
        exit(-1);
      }

      uint32_t copyLen = len;
      if (prefix + copyLen > alignedLen64) {
        copyLen = (alignedLen64 > prefix) ? static_cast<uint32_t>(alignedLen64 - prefix) : 0;
      }
      if (copyLen > 0) {
        memcpy(buf, bounce + prefix, copyLen);
      }
      free(bounceRaw);
      return copyLen;
    }

    int nRead = pread_all(_fd, addr, buf, len);
    if (nRead < 0) {
      exit(-1);
    }
    return nRead;
  }

  BlockDevice::~BlockDevice()
  {
    if (_fd >= 0) {
      close(_fd);
      _fd = -1;
    }
  }

  void BlockDevice::sync()
  {
    ::syncfs(_fd);
  }

  int BlockDevice::open_new_device(char *filename, uint64_t size)
  {
    std::cout << "BlockDevice::Open new device!" << std::endl;
    int fd = 0;
    if (size == 0) {
      // error: new file needs to be created, however the size given is 0.
      return -1;
    }
    if (Config::getInstance().isDirectIOEnabled())
      fd = ::open(filename, O_RDWR | O_DIRECT | O_CREAT, 0666);
    else
      fd = ::open(filename, O_RDWR | O_CREAT, 0666);
    if (fd < 0) {
      // cannot create device with O_DIRECT
      fd = ::open(filename, O_RDWR | O_CREAT, 0666);
      if (fd < 0) {
        // cannot open the file
        return -1;
      }
    }
    if (::ftruncate(fd, size) < 0) {
      // cannot truncate the file into the given size
      close(fd);
      return -1;
    }
    _fd = fd;
    _size = size;
    return 0;
  }

  int BlockDevice::open_existing_device(char *filename, uint64_t size, struct stat *statbuf)
  {
    int fd = 0;
    std::cout << "BlockDevice::Open existing device!" << std::endl;
    if (Config::getInstance().isDirectIOEnabled())
      fd = ::open(filename, O_RDWR | O_DIRECT);
    else
      fd = ::open(filename, O_RDWR);

    if (fd < 0) {
      std::cout << "No O_DIRECT!" << std::endl;
     // cannot open device with O_DIRECT;
      fd = ::open(filename, O_RDWR);
      if (fd < 0) {
        // cannot open file
        return -1;
      }
    }

    if (size == 0) {
      if (S_ISREG(statbuf->st_mode))
        size = statbuf->st_size;
      else
        size = get_size(fd);
    }
    _size = size;
    _fd = fd;
    return 0;
  }

  int BlockDevice::get_size(int fd)
  {
    uint32_t offset = 1024;
    uint32_t prev_offset = 0;
    char buffer[1024];
    char *read_buffer = (char*)(((long)buffer + 511) & ~511);

    while (1) {
      if (::lseek(fd, offset, SEEK_SET) == -1) {
        offset -= (offset - prev_offset) / 2;
        continue;
      }
      int nr = 0;
      if ( (nr = ::read(fd, read_buffer, 512)) != 512 ) {
        if (nr >= 0) {
          offset += nr;
          return offset;
        } else {
          if (prev_offset == offset)
            return offset;
          else
            offset -= (offset - prev_offset) / 2;
        }
      } else {
        prev_offset = offset;
        offset *= 2;
      }
    }
  }

}

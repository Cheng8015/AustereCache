#include <fstream>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include "utils/utils.h"
#include "utils/gen_zipf.h"
#include "utils/cJSON.h"
#include "austere_cache/austere_cache.h"
#include "common/stats.h"
#include "metadata/cachededup/cdarc_fpindex.h"
#include "metadata/cachededup/darc_fpindex.h"

// For compression tests
#include "lz4.h"
#include <random>
#include <climits>
#include <algorithm>
#include <functional>
#include <inttypes.h>

#include <vector>
#include <set>
#include <thread>
#include <atomic>

#include <malloc.h>

struct Request {
  Request() { 
    address_ = 0;
    length_ = 0;
    isRead_ = 0;
    compressionLength_ = 0;
  }

  uint64_t address_;
  int length_;
  bool isRead_;
  uint32_t compressionLength_;
  char sha1_[42];
};

namespace cache {

  class RunSystem {
    public:
      RunSystem() {
        genzipf::rand_val(2);
        compressedChunks_ = nullptr;
        originalChunks_ = nullptr;
      }

      void clear() {
        reqs_.clear();
        reqs_.shrink_to_fit();
        uint32_t chunkSize = Config::getInstance().getChunkSize();
        if (compressedChunks_ != nullptr) {
          for (int i = 0; i <= Config::getInstance().getChunkSize(); ++i) {
            if (compressedChunks_[i] != nullptr) {
              free(compressedChunks_[i]);
              compressedChunks_[i] = nullptr;
            }
            if (originalChunks_[i] != nullptr) {
              free(originalChunks_[i]);
              originalChunks_[i] = nullptr;
            }
          }
          free(compressedChunks_);
          compressedChunks_ = nullptr;
          free(originalChunks_);
          originalChunks_ = nullptr;
        }
      }

      ~RunSystem() {
      }


      void parse_argument(int argc, char **argv)
      {
        Config::getInstance().setCacheDeviceSize(16LL * 1024 * 1024 * 1024);
        Config::getInstance().setPrimaryDeviceSize(300LL * 1024 * 1024 * 1024);
        chunkSize_ = 32768;
#if defined(BLDC)
        bool nThreadsConfigured = false;
#endif

        char source[2000 + 1];
        FILE *fp = fopen(argv[1], "r");
        if (fp != NULL) {
          size_t newLen = fread(source, sizeof(char), 1501, fp);
          if ( ferror( fp ) != 0 ) {
            fputs("Error reading file", stderr);
          } else {
            source[newLen++] = '\0'; /* Just to be safe. */
          }

          fclose(fp);
        }

        cJSON *config = cJSON_Parse(source);
        if (!config) {
          printf("JSON Parse Error before: [%s]\n", cJSON_GetErrorPtr());
          return; //  exit(1)
        }

        for (cJSON *param = config->child->next->child; param != nullptr; param = param->next) {
          char *name = param->string;
          char *valuestring = param->valuestring;
          uint64_t valuell = (uint64_t)param->valuedouble;

          // 1. Disk related configurations
          if (strcmp(name, "primaryDeviceName") == 0) {
            Config::getInstance().setPrimaryDeviceName(valuestring);
          } else if (strcmp(name, "cacheDeviceName") == 0) {
            Config::getInstance().setCacheDeviceName(valuestring);
          } else if (strcmp(name, "primaryDeviceSize") == 0) {
            Config::getInstance().setPrimaryDeviceSize(valuell);
          } else if (strcmp(name, "cacheDeviceSize") == 0) {
            Config::getInstance().setCacheDeviceSize(valuell);
          } else if (strcmp(name, "workingSetSize") == 0) {
            Config::getInstance().setWorkingSetSize(valuell);
          } else if (strcmp(name, "chunkSize") == 0) {
            Config::getInstance().setChunkSize(valuell);
            chunkSize_ = valuell;
          } else if (strcmp(name, "subchunkSize") == 0) {
            Config::getInstance().setSubchunkSize(valuell);
          // 2. Index related configurations
          } else if (strcmp(name, "nSlotsPerFpBucket") == 0) {
            Config::getInstance().setnSlotsPerFpBucket(valuell);
          } else if (strcmp(name, "nSlotsPerLbaBucket") == 0) {
            Config::getInstance().setnSlotsPerLbaBucket(valuell);
          } else if (strcmp(name, "nBitsPerFpSignature") == 0) {
            Config::getInstance().setnBitsPerFpSignature(valuell);
          } else if (strcmp(name, "nBitsPerLbaSignature") == 0) {
            Config::getInstance().setnBitsPerLbaSignature(valuell);
          } else if (strcmp(name, "lbaAmplifier") == 0) {
            Config::getInstance().setLBAAmplifier(valuell);
          // Configurations for Techniques (Design)
          } else if (strcmp(name, "syntheticCompression") == 0) { // Compression
            Config::getInstance().enableSynthenticCompression(valuell);
          } else if (strcmp(name, "compactCachePolicy") == 0) { // CompactCache Replacement Policies
            Config::getInstance().enableCompactCachePolicy(valuell);
          } else if (strcmp(name, "sketchBasedReferenceCounter") == 0) { // Sketch
            Config::getInstance().enableSketchRF(valuell);
          // Configurations for Techniques (Implementation)
          } else if (strcmp(name, "multiThreading") == 0) { // Concurrency
            Config::getInstance().enableMultiThreading(valuell);
          } else if (strcmp(name, "nThreads") == 0) {
            Config::getInstance().setnThreads(valuell);
#if defined(BLDC)
            nThreadsConfigured = true;
#endif
          } else if (strcmp(name, "weuSize") == 0) { // Write Buffer
            Config::getInstance().setWeuSize(valuell);
          } else if (strcmp(name, "cacheMode") == 0) { // Write Back and Write Through
            if (strcmp(valuestring, "WriteThrough") == 0) {
              Config::getInstance().setCacheMode(CacheModeEnum::tWriteThrough);
            } else if (strcmp(valuestring, "WriteBack") == 0) {
              Config::getInstance().setCacheMode(CacheModeEnum::tWriteBack);
            }
          // Configurations related to trace replay
          } else if (strcmp(name, "directIO") == 0) {
            Config::getInstance().enableDirectIO(valuell);
          } else if (strcmp(name, "traceReplay") == 0) {
            Config::getInstance().enableTraceReplay(valuell);
          } else if (strcmp(name, "fakeIO") == 0) {
            Config::getInstance().enableFakeIO(valuell);
          }
        }

#if defined(BL)
        uint32_t chunkSize = Config::getInstance().getChunkSize();
        uint32_t subchunkSize = Config::getInstance().getSubchunkSize();
        if (chunkSize != 32768 || subchunkSize != 32768 || chunkSize != subchunkSize) {
          std::cerr << "[BL] chunkSize/subchunkSize must both be 32768\n";
          exit(1);
        }
        if (Config::getInstance().isMultiThreadingEnabled() ||
            Config::getInstance().getMaxNumGlobalThreads() != 1) {
          std::cerr << "[BL] multithreading is not supported\n";
          exit(1);
        }
        if (Config::getInstance().getCacheDeviceSize() < chunkSize) {
          std::cerr << "[BL] cacheDeviceSize < chunkSize, cache disabled\n";
        }
#endif

#if defined(BLDC)
        uint32_t chunkSize = Config::getInstance().getChunkSize();
        uint32_t subchunkSize = Config::getInstance().getSubchunkSize();
        if (chunkSize == 0 || subchunkSize == 0) {
          std::cerr << "[BL-DC] chunkSize/subchunkSize must be non-zero\n";
          exit(1);
        }
        if (chunkSize % subchunkSize != 0) {
          std::cerr << "[BL-DC] chunkSize must be a multiple of subchunkSize\n";
          exit(1);
        }
        if (Config::getInstance().getCacheDeviceSize() < subchunkSize) {
          std::cerr << "[BL-DC] cacheDeviceSize must be >= subchunkSize\n";
          exit(1);
        }
        if (Config::getInstance().isDirectIOEnabled()) {
          if ((chunkSize % 512) != 0 || (subchunkSize % 512) != 0) {
            std::cerr << "[BL-DC] directIO requires chunkSize/subchunkSize aligned to 512\n";
            exit(1);
          }
        }
        if (Config::getInstance().isMultiThreadingEnabled()) {
          std::cerr << "[BL-DC] multithreading is not supported; keep multiThreading=0\n";
          exit(1);
        }
        if (nThreadsConfigured && Config::getInstance().getMaxNumGlobalThreads() > 1) {
          std::cerr << "[BL-DC] nThreads>1 is not supported; keep nThreads=1\n";
          exit(1);
        }
        Config::getInstance().setnThreads(1);
#endif

        if (Config::getInstance().isSynthenticCompressionEnabled()) {
          generateCompression();
        }

        const char *cacheModeName =
            (Config::getInstance().getCacheMode() == CacheModeEnum::tWriteBack)
                ? "WriteBack"
                : "WriteThrough";
        printf("[DEBUG] Runtime Config: cacheMode=%s, directIO=%d, fakeIO=%d, multiThreading=%d, nThreads=%u\n",
               cacheModeName,
               Config::getInstance().isDirectIOEnabled() ? 1 : 0,
               Config::getInstance().isFakeIOEnabled() ? 1 : 0,
               Config::getInstance().isMultiThreadingEnabled() ? 1 : 0,
               Config::getInstance().getMaxNumGlobalThreads());

        printf("cache device size: %" PRId64 " MiB\n", Config::getInstance().getCacheDeviceSize() / 1024 / 1024);
        printf("primary device size: %" PRId64 " GiB\n", Config::getInstance().getPrimaryDeviceSize() / 1024 / 1024 / 1024);
        printf("woring set size: %" PRId64 " MiB\n", Config::getInstance().getWorkingSetSize() / 1024 / 1024);
        printf("[DEBUG] Attempting to create AustereCache object...\n");
        
        AustereCache_ = std::make_unique<AustereCache>();
        if (AustereCache_ == nullptr) {
          printf("[DEBUG] AustereCache_ is NULL!\n");
        } else {
          printf("[DEBUG] AustereCache_ created at address: %p\n", (void*)AustereCache_.get());
        }

        printf("[DEBUG] Configured ChunkSize: %d, SubchunkSize: %d\n", 
          Config::getInstance().getChunkSize(), 
          Config::getInstance().getSubchunkSize());
        //std::cout << (config->child->valuestring) << std::endl;
        assert(readFIUTrace(config->child->valuestring) == 0);
        cJSON_Delete(config);
      }


      /**
       * Duplicate 40 bytes to chunkSize_ 
       */
      void memoryRepeat(char* chunkData, char* fingerprint) {
        int offset = 40;
        int size = 40;
        memcpy(chunkData, fingerprint, 40);
        for ( ; offset + size < chunkSize_; size <<= 1, offset <<= 1) {
          memcpy(chunkData + offset, chunkData, size);
        } 
        memcpy(chunkData + offset, chunkData, chunkSize_ - offset);
      }

      void fillSyntheticChunkPattern(char *buf, int len, uint32_t compressionLength) {
        char *src = originalChunks_[compressionLength];
        if (src == nullptr) {
          std::cerr << "[Replay] synthetic source chunk is null for compressionLength="
                    << compressionLength << std::endl;
          exit(1);
        }
        for (int offset = 0; offset < len; offset += (int)chunkSize_) {
          int copyLen = std::min((int)chunkSize_, len - offset);
          memcpy(buf + offset, src, copyLen);
        }
      }

      static uint8_t hexNibble(char c) {
        if (c >= '0' && c <= '9') return static_cast<uint8_t>(c - '0');
        if (c >= 'A' && c <= 'F') return static_cast<uint8_t>(c - 'A' + 10);
        if (c >= 'a' && c <= 'f') return static_cast<uint8_t>(c - 'a' + 10);
        return 0;
      }

      static char nibbleHex(uint8_t v) {
        return (v < 10) ? static_cast<char>('0' + v) : static_cast<char>('a' + (v - 10));
      }

      static uint64_t mix64(uint64_t x) {
        x += 0x9e3779b97f4a7c15ull;
        x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
        x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
        return x ^ (x >> 31);
      }

      static void parseSha1Hex(const char *hex40, uint8_t *out20) {
        for (int i = 0; i < 20; ++i) {
          out20[i] = static_cast<uint8_t>((hexNibble(hex40[2 * i]) << 4) |
                                          hexNibble(hex40[2 * i + 1]));
        }
      }

      static void formatSha1Hex(const uint8_t *in20, char *out41) {
        for (int i = 0; i < 20; ++i) {
          out41[2 * i] = nibbleHex(static_cast<uint8_t>(in20[i] >> 4));
          out41[2 * i + 1] = nibbleHex(static_cast<uint8_t>(in20[i] & 0x0f));
        }
        out41[40] = '\0';
      }

      void deriveChunkSha1(const char *baseSha1Hex, uint64_t chunkAddr, char *outSha1Hex) {
        uint8_t fp[20];
        parseSha1Hex(baseSha1Hex, fp);

        uint64_t m1 = mix64(chunkAddr ^ 0x243f6a8885a308d3ull);
        uint64_t m2 = mix64(chunkAddr ^ 0x13198a2e03707344ull);
        uint32_t m3 = static_cast<uint32_t>(mix64(chunkAddr ^ 0xa4093822299f31d0ull));

        for (int i = 0; i < 8; ++i) {
          fp[i] ^= static_cast<uint8_t>((m1 >> (8 * i)) & 0xffu);
          fp[8 + i] ^= static_cast<uint8_t>((m2 >> (8 * i)) & 0xffu);
        }
        for (int i = 0; i < 4; ++i) {
          fp[16 + i] ^= static_cast<uint8_t>((m3 >> (8 * i)) & 0xffu);
        }

        formatSha1Hex(fp, outSha1Hex);
      }

      /**
       * Read the access pattern file in the FIU traces
       */
      int readFIUTrace(char* fileName) {
        FILE *f = fopen(fileName, "r");
        char op[2];
        const int chunkSize = Config::getInstance().getChunkSize();

        int chunk_id, length;
        assert(f != nullptr);
        Request req;
        static uint64_t cnt = 0;

        double compressibility;

        while (fscanf(f, "%lu %d %s %s %lf", &req.address_, &req.length_, op, req.sha1_, &compressibility) != -1) {
          cnt++;

#if defined(BL)
          if (req.address_ % chunkSize != 0 || req.length_ != (int)chunkSize) {
            std::cerr << "[BL] request not aligned to chunk size or length mismatch\n";
            exit(1);
          }
          if (Config::getInstance().isDirectIOEnabled()) {
            if ((req.address_ % 512) != 0 || (req.length_ % 512) != 0) {
              std::cerr << "[BL] directIO requires 512-byte alignment\n";
              exit(1);
            }
          }
#endif

#if defined(BLDC)
          if (req.address_ % chunkSize != 0 || req.length_ % chunkSize != 0) {
            std::cerr << "[BL-DC] request must be chunk-aligned and chunk-sized multiple\n";
            exit(1);
          }
          if (Config::getInstance().isDirectIOEnabled()) {
            if ((req.address_ % 512) != 0 || (req.length_ % 512) != 0) {
              std::cerr << "[BL-DC] directIO requires 512-byte alignment\n";
              exit(1);
            }
          }
#endif

          if (Config::getInstance().isSynthenticCompressionEnabled()) {
            int clen = (double)chunkSize / compressibility; 
            if (clen >= chunkSize) clen = chunkSize;
            req.compressionLength_ = clen;
            while (req.compressionLength_ < chunkSize) {
              if (compressedChunks_[req.compressionLength_] != nullptr) {
                // Compression length matched
                break;
              }
              req.compressionLength_ += 1;  // Find the next compression length
            }
          }

          req.isRead_ = (op[0] == 'r' || op[0] == 'R');

#if defined(BLDC)
          const int nChunks = req.length_ / chunkSize;
          for (int chunkIdx = 0; chunkIdx < nChunks; ++chunkIdx) {
            Request chunkReq = req;
            chunkReq.address_ = req.address_ + 1ull * chunkIdx * chunkSize;
            chunkReq.length_ = chunkSize;
            if (chunkIdx != 0) {
              deriveChunkSha1(req.sha1_, chunkReq.address_, chunkReq.sha1_);
            }
            reqs_.emplace_back(chunkReq);
          }
#else
          reqs_.emplace_back(req);
#endif
        }
        printf("%s: Go through %lu operations, selected %lu\n", fileName, cnt, reqs_.size());
        printf("[DEBUG] Finished while loop, closing file...\n");
        fclose(f);

        printf("[DEBUG] About to exit readFIUTrace. reqs_ size: %lu\n", reqs_.size());
        return 0; // 确保函数有明确的返回值
      }

      void sendRequest(Request &req) {
        uint64_t begin;
        int len;
        char sha1[20];
        char *rwdata = nullptr;
        begin = req.address_;
        len = req.length_;

        int ret = posix_memalign(reinterpret_cast<void **>(&rwdata), 512, len);
        if (ret != 0 || rwdata == nullptr) {
          std::cerr << "[Replay] failed to allocate aligned request buffer, len="
                    << len << std::endl;
          exit(1);
        }

        convertStr2Sha1(req.sha1_, sha1);
        Config::getInstance().setFingerprint(begin, sha1);

        if (Config::getInstance().isSynthenticCompressionEnabled()) {
          if (Config::getInstance().isFakeIOEnabled() || !req.isRead_) {
            fillSyntheticChunkPattern(rwdata, len, req.compressionLength_);
          }
        } else {
          if (Config::getInstance().isFakeIOEnabled() || !req.isRead_) {
            const uint32_t chunkSize = Config::getInstance().getChunkSize();
            for (int offset = 0; offset < len; offset += (int)chunkSize) {
              memoryRepeat(rwdata + offset, req.sha1_);
            }
          }
        }

        if (req.isRead_) {
          AustereCache_->read(begin, rwdata, len);
        } else {
          AustereCache_->write(begin, rwdata, len);
        }
        free(rwdata);
      }

      /**
       * Start replaying the traces
       */

      void convertStr2Sha1(char* s, char* sha1) {
        assert(strlen(s) >= 40);
        for (int i = 0; i < 40; i += 2) {
          sha1[i/2] = 0;
          if (s[i] <= '9') sha1[i/2] += ((s[i] - '0') << 4);
          else if (s[i] <= 'F') sha1[i/2] += ((s[i] - 'A' + 10) << 4);
          else if (s[i] <= 'f') sha1[i/2] += ((s[i] - 'a' + 10) << 4);
          if (s[i+1] <= '9') sha1[i/2] += s[i+1] - '0'; 
          else if (s[i+1] <= 'F') sha1[i/2] += s[i+1] - 'A' + 10; 
          else if (s[i+1] <= 'f') sha1[i/2] += s[i+1] - 'a' + 10; 
        }
      }

      void work(std::atomic<uint64_t> &total_bytes)
      {
        int nThreads = 1;
        if (Config::getInstance().isMultiThreadingEnabled()) {
          nThreads = Config::getInstance().getMaxNumGlobalThreads();
        }
        
        AThreadPool *threadPool = new AThreadPool(nThreads);
        for (uint32_t i = 0; i < reqs_.size(); ++i) {
          threadPool->doJob([this, i]() {
              {
                std::unique_lock<std::mutex> l(mutex_);
                while (accessSet_.find(reqs_[i].address_) != accessSet_.end()) {
                  condVar_.wait(l);
                }
                accessSet_.insert(reqs_[i].address_);
              }
              if (i % 100000 == 0) printf("req %u\n", i); // , num of unique fingerprint = %d\n", i, sets.size());
              sendRequest(reqs_[i]);
              {
                std::unique_lock<std::mutex> l(mutex_);
                accessSet_.erase(reqs_[i].address_);
                condVar_.notify_all();
              }
          });
          total_bytes += reqs_[i].length_;
        }
        
        condVar_.notify_all();
        delete threadPool;
        sync();
      }

    void generateCompression() {
      uint32_t chunkSize = Config::getInstance().getChunkSize();
      int tmp = posix_memalign(reinterpret_cast<void **>(&compressedChunks_), 512, sizeof(char*) * (1 + chunkSize));
      if (tmp < 0) {
        std::cout << "Cannot allocate memory!" << std::endl;
        exit(-1);
      }
      tmp = posix_memalign(reinterpret_cast<void **>(&originalChunks_), 512, sizeof(char*) * (1 + chunkSize));
      if (tmp < 0) {
        std::cout << "Cannot allocate memory!" << std::endl;
        exit(-1);
      }
      char originalChunk[chunkSize], compressedChunk[chunkSize];
      memset(originalChunk, 1, sizeof(char) * chunkSize);
      memset(compressedChunk, 1, sizeof(char) * chunkSize);
      for (uint32_t i = 0; i <= chunkSize; ++i) {
        compressedChunks_[i] = nullptr;
        originalChunks_[i] = nullptr;
      }

      using random_bytes_engine = std::independent_bits_engine<
        std::default_random_engine, CHAR_BIT, unsigned char>;
      random_bytes_engine rbe(107u);

      for (uint32_t i = 0; i < chunkSize; i+=8) {

        if (i) std::generate(originalChunk, originalChunk + i, std::ref(rbe));
        int clen = LZ4_compress_default(originalChunk, compressedChunk, chunkSize, chunkSize-1);
        if (clen == 0) clen = chunkSize;

        if (compressedChunks_[clen] == nullptr) {
          int tmp = posix_memalign(reinterpret_cast<void **>(&compressedChunks_[clen]), 512, chunkSize);
          if (tmp < 0) {
            std::cout << "Cannot allocate memory!" << std::endl;
            exit(-1);
          }
          tmp = posix_memalign(reinterpret_cast<void **>(&originalChunks_[clen]), 512, chunkSize);
          if (tmp < 0) {
            std::cout << "Cannot allocate memory!" << std::endl;
            exit(-1);
          }

          memcpy(compressedChunks_[clen], compressedChunk, sizeof(char) * clen);
          memcpy(originalChunks_[clen], originalChunk, sizeof(char) * chunkSize);
        }
      }
    }

    private: 
      uint64_t workingSetSize_;
      uint32_t chunkSize_;

      // for compression
      char** compressedChunks_;
      char** originalChunks_;
      std::unique_ptr<AustereCache> AustereCache_;
      std::vector<Request> reqs_;
      std::set<uint64_t> accessSet_;
      std::mutex mutex_;
      std::condition_variable condVar_;
  };

}

int main(int argc, char **argv)
{
  // debug
  setbuf(stdout, NULL);
  setbuf(stderr, NULL);

  if (cache::Config::getInstance().isTraceReplayEnabled()) {
    printf("defined: REPLAY_FIU\n");
  }

#if defined(BL)
  printf("defined: MODE_BL\n");
#elif defined(BLDC)
  printf("defined: MODE_BLDC\n");
#elif defined(DLRU)
  printf("defined: MODE_DLRU\n");
#elif defined(DARC)
  printf("defined: MODE_DARC\n");
#elif defined(CDARC)
  printf("defined: MODE_CDARC\n");
#elif defined(BUCKETDLRU)
  printf("defined: MODE_BUCKETDLRU\n");
#elif defined(ACDC)
  printf("defined: MODE_ACDC\n");
#else
  printf("defined: MODE_UNKNOWN\n");
#endif

#if defined(CACHE_DEDUP) && (defined(DLRU) || defined(DARC))
  printf("defined: CACHE_DEDUP\n");
#if defined(DLRU)
  printf(" -- DLRU\n");
#endif
#if defined(DARC)
  printf(" -- DARC\n");
#endif
#endif
  srand(0);
  cache::RunSystem run_system;

  run_system.parse_argument(argc, argv);

  std::atomic<uint64_t> total_bytes(0);
  long long elapsed = 0;
  
  printf("[DEBUG] Back in main. Preparing to call work...\n");
  PERF_FUNCTION(elapsed, run_system.work, total_bytes);
  cache::Stats::getInstance().set_total_elapsed(elapsed);
  printf("[DEBUG] Work finished successfully.\n");

  std::cout << "Replay finished, statistics: \n";
  std::cout << "total MBs: " << (double)total_bytes / (1024 * 1024) << std::endl;
  std::cout << "elapsed: " << elapsed << " us" << std::endl;
  std::cout << "Throughput: " << (double)total_bytes / elapsed << " MBytes/s" << std::endl;

  run_system.clear();
  return 0;
}

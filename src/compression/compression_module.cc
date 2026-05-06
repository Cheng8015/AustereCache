#include "compression_module.h"
#include "common/config.h"
#include "lz4.h"

#include "common/stats.h"
#include "utils/utils.h"

#include <iostream>
#include <cstring>
#include <csignal>

namespace cache {
CompressionModule& CompressionModule::getInstance() {
  static CompressionModule instance;
  return instance;
}

void CompressionModule::compress(Chunk &chunk)
{
  const uint64_t lookupCompressionBegin = get_time_us();
  BEGIN_TIMER();

#ifdef CDARC
  chunk.compressedLen_ = LZ4_compress_default(
      (const char*)chunk.buf_, (char*)chunk.compressedBuf_,
      chunk.len_, chunk.len_ - 1);
#elif defined(BLDC)
  chunk.compressedLen_ = LZ4_compress_default(
      (const char*)chunk.buf_, (char*)chunk.compressedBuf_,
      chunk.len_, chunk.len_ - 1);
#else
  chunk.compressedLen_ = LZ4_compress_default(
      (const char*)chunk.buf_, (char*)chunk.compressedBuf_,
      chunk.len_, chunk.len_ * 0.75);
#endif

  if (!Config::getInstance().isSynthenticCompressionEnabled()) {
    chunk.compressedLen_ = 0;
  }

#ifdef CDARC
  if (chunk.compressedLen_ == 0) {
    chunk.compressedLen_ = chunk.len_;
    chunk.compressedBuf_ = chunk.buf_;
  }
#elif defined(BLDC)
  uint32_t numMaxSubchunks = Config::getInstance().getMaxSubchunks();
  if (chunk.compressedLen_ == 0) {
    chunk.nSubchunks_ = numMaxSubchunks;
    chunk.compressedBuf_ = chunk.buf_;
  } else {
    chunk.nSubchunks_ = (chunk.compressedLen_ +
        Config::getInstance().getSubchunkSize() - 1) /
      Config::getInstance().getSubchunkSize();
  }
#else
  uint32_t numMaxSubchunks = Config::getInstance().getMaxSubchunks();
  if (chunk.compressedLen_ == 0) {
    chunk.nSubchunks_ = numMaxSubchunks;
  } else {
    chunk.nSubchunks_ = (chunk.compressedLen_ +
        Config::getInstance().getSubchunkSize() - 1) /
      Config::getInstance().getSubchunkSize();
  }
  if (chunk.nSubchunks_ == numMaxSubchunks) {
    chunk.compressedBuf_ = chunk.buf_;
  }
#endif
  Stats::getInstance().add_compress_processed_input_bytes(chunk.len_);
  uint32_t compressedOutputBytes = chunk.compressedLen_;
  if (compressedOutputBytes == 0) {
    compressedOutputBytes = chunk.len_;
  }
  Stats::getInstance().add_compress_processed_output_bytes(compressedOutputBytes);
  END_TIMER(compression);
  if (Stats::getInstance().in_request_path()) {
    Stats::getInstance().add_time_elapsed_lookup_compression(
        get_time_us() - lookupCompressionBegin);
  }
}

void CompressionModule::decompress(Chunk &chunk)
{
  const uint64_t lookupCompressionBegin = get_time_us();
  BEGIN_TIMER();

#if defined(CDARC)
  if (chunk.compressedLen_ != chunk.len_) {
#else // ACDC
  if (chunk.compressedLen_ != 0) {
#endif
    if (!Config::getInstance().isFakeIOEnabled()) {
      LZ4_decompress_safe((const char*)chunk.compressedBuf_, (char*)chunk.buf_,
                          chunk.compressedLen_, chunk.len_);
    }
  }
  END_TIMER(decompression);
  if (Stats::getInstance().in_request_path()) {
    Stats::getInstance().add_time_elapsed_lookup_compression(
        get_time_us() - lookupCompressionBegin);
  }
}

// Not used now
void CompressionModule::decompress(uint8_t *compressedBuf, uint8_t *buf, uint32_t compressedLen, uint32_t originalLen)
{
  const uint64_t lookupCompressionBegin = get_time_us();
  BEGIN_TIMER();
#if defined(CDARC)
  if (compressedLen != originalLen) {
#else
  if (compressedLen != 0) {
#endif
    if (!Config::getInstance().isFakeIOEnabled()) {
      int res = LZ4_decompress_safe((const char*)compressedBuf, (char*)buf,
                                    compressedLen, originalLen);
    }
  } else {
    if (!Config::getInstance().isFakeIOEnabled()) {
      memcpy(buf, compressedBuf, originalLen);
    }
  }
  END_TIMER(decompression);
  if (Stats::getInstance().in_request_path()) {
    Stats::getInstance().add_time_elapsed_lookup_compression(
        get_time_us() - lookupCompressionBegin);
  }
}

}

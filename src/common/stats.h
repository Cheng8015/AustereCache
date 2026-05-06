#ifndef __STATS_H__
#define __STATS_H__
#include <atomic>
#include "common/common.h"
#include "common/config.h"
#include <iomanip>
#include <map>
#include <cassert>
#include <vector>
#include <string>
#include <sstream>
#include "metadata/cachededup/common.h"
#include "metadata/reference_counter.h"
#ifdef BLDC
#include "metadata/bldc/source_index.h"
#include "metadata/bldc/cache_index.h"
#endif
namespace cache {
#define LOOKUP_BREAKDOWN_FIELDS(_) \
    _(lookup_read_front_lba) \
    _(lookup_read_front_fp) \
    _(lookup_dedup_lba) \
    _(lookup_dedup_fp) \
    _(lookup_compression) \
    _(lookup_update_lba) \
    _(lookup_update_fp) \
    _(lookup_update_maintenance) \
    _(lookup_io_ssd) \
    _(lookup_io_hdd) \
    _(lookup_io_ssd_write) \
    _(lookup_io_hdd_write)

#define LOOKUP_UPDATE_SUBFIELDS(_) \
    _(lookup_update_promote) \
    _(lookup_update_reference) \
    _(lookup_update_dereference) \
    _(lookup_update_journal) \
    _(lookup_update_verify) \
    _(lookup_update_dirtylist_enqueue) \
    _(lookup_update_refcount_sync)
  /*
   * class Stats is used to statistic in the data path.
   * It is a singleton class with std::atomic to ensure
   * thread-safety.
   */
struct Stats {
  public:
    static Stats& getInstance() {
      static Stats instance;
      return instance;
    }

    void release() {}

    void dump()
    {
      auto format_percent = [&](uint64_t value, uint64_t total) -> std::string {
        if (total == 0) {
          return "N/A";
        }
        std::ostringstream oss;
        oss << std::fixed << std::setprecision(2)
            << (value * 100.0 / total);
        return oss.str();
      };

      auto print_lookup_breakdown_line = [&](const char *name, uint64_t value) {
        const uint64_t total = get_lookup_breakdown_total();
        std::cout << "    Time elapsed for " << name << ": " << value
                  << " (" << format_percent(value, total) << "%)"
                  << std::endl;
      };

      auto print_write_breakdown_line = [&](const char *name, uint64_t value, uint64_t total) {
        std::cout << "    Time elapsed for " << name << ": " << value
                  << " (" << format_percent(value, total) << "%)"
                  << std::endl;
      };

      auto print_update_breakdown_line = [&](const char *name, uint64_t value, uint64_t total) {
        std::cout << "    Time elapsed for " << name << ": " << value
                  << " (" << format_percent(value, total) << "%)"
                  << std::endl;
      };

      auto print_ratio = [&](const char *name, uint64_t numerator, uint64_t denominator) {
        std::cout << "    " << name << ": ";
        if (denominator == 0) {
          std::cout << "N/A" << std::endl;
        } else {
          std::cout << std::setprecision(4) << std::fixed
                    << (1.0 * numerator / denominator)
                    << std::setprecision(0) << std::fixed
                    << std::endl;
        }
      };

      std::vector<std::string> warnings;
      auto add_eq_warning = [&](const char *name, uint64_t lhs, uint64_t rhs) {
        if (lhs == rhs) {
          return;
        }
        std::ostringstream oss;
        if (lhs > rhs) {
          oss << name << " mismatch (lhs=" << lhs << ", rhs=" << rhs
              << ", diff=+" << (lhs - rhs) << ")";
        } else {
          oss << name << " mismatch (lhs=" << lhs << ", rhs=" << rhs
              << ", diff=-" << (rhs - lhs) << ")";
        }
        warnings.push_back(oss.str());
      };

      std::cout << "Write: " << std::endl;
      std::cout << "    Num total write: " << _n_write << std::endl
                << "    Num write dup content: " << _n_write_dup_content << std::endl
                << "    Num write not dup: " << _n_write_not_dup << std::endl
                << "        Num write not dup caused by ca not hit: " << _n_write_not_dup_ca_not_hit << std::endl
                << "        Num write not dup caused by ca not match: " << _n_write_not_dup_ca_not_match << std::endl
                << std::endl;

      std::cout << "Read: " << std::endl;
      std::cout << "    Num total read: " << _n_read_hit + _n_read_not_hit << std::endl
                << "    Num read hit: " << _n_read_hit << std::endl
                << "    Num read not hit: " << _n_read_not_hit << std::endl
                << "        Num read not hit caused by lba not hit: " << _n_read_not_hit_lba_not_hit << std::endl
                << "        Num read not hit caused by ca not hit: " << _n_read_not_hit_ca_not_hit << std::endl
                << "        Num read not hit caused by lba not match: " << _n_read_not_hit_lba_not_match << std::endl
                << "            Num read not hit dup content: " << _n_read_not_hit_dup_content << std::endl
                << "            Num read not hit not dup: " << _n_read_not_hit_not_dup << std::endl
                << "                Num read not hit not dup caused by ca not hit: " << _n_read_not_hit_not_dup_ca_not_hit << std::endl
                << "                Num read not hit not dup caused by ca not match: " << _n_read_not_hit_not_dup_ca_not_match << std::endl
                << std::endl;

      std::cout << "IO statistics: " << std::endl
                << "    Num bytes metadata written to ssd: " <<          _n_metadata_bytes_written_to_ssd << std::endl
                << "    Num bytes metadata read from ssd: " << _n_metadata_bytes_read_from_ssd << std::endl
                << "    Num total bytes data should written to ssd: " << _n_total_bytes_written_to_ssd << std::endl
                << "    Num bytes data written to ssd: " << _n_data_bytes_written_to_ssd << std::endl
                << "    Num bytes pure data written to ssd: " << _n_pure_data_bytes_written_to_ssd << std::endl
                << "    Num bytes data read from ssd: " << _n_data_bytes_read_from_ssd << std::endl
                << "    Num bytes data written to write buffer: " << _n_bytes_written_to_write_buffer << std::endl
                << "    Num bytes data read from write buffer: " << _n_bytes_read_from_write_buffer << std::endl
                << "    Num bytes written to hdd: " << _n_bytes_written_to_hdd << std::endl
                << "    Num bytes read from hdd: " << _n_bytes_read_from_hdd << std::endl
                << std::endl;

      std::cout << std::fixed << std::setprecision(0) << "Time Elapsed: " << std::endl
                << "    Time elapsed for compression: " << _time_elapsed_compression << std::endl
                << "    Time elapsed for decompression: " << _time_elapsed_decompression << std::endl
                << "    Time elapsed for computeFingerprint: " << _time_elapsed_fingerprinting << std::endl
                << "    Time elapsed for dedup: " << _time_elapsed_dedup << std::endl
                << "    Time elapsed for lookup: " << _time_elapsed_lookup << std::endl
                << "    Time elapsed for update_index: " << _time_elapsed_update_index << std::endl
                << "    Time elapsed for io_ssd: " << _time_elapsed_io_ssd << std::endl
                << "    Time elapsed for io_ssd_read: " << _time_elapsed_io_ssd_read << std::endl
                << "    Time elapsed for io_ssd_write: " << _time_elapsed_io_ssd_write << std::endl
                << "    Time elapsed for io_hdd: " << _time_elapsed_io_hdd << std::endl
                << "    Time elapsed for io_hdd_read: " << _time_elapsed_io_hdd_read << std::endl
                << "    Time elapsed for io_hdd_write: " << _time_elapsed_io_hdd_write << std::endl
                << std::endl;

      const uint64_t lookup_io_ssd_read = _time_elapsed_lookup_io_ssd;
      const uint64_t lookup_io_hdd_read = _time_elapsed_lookup_io_hdd;
      const uint64_t lookup_io_ssd_write = _time_elapsed_lookup_io_ssd_write;
      const uint64_t lookup_io_hdd_write = _time_elapsed_lookup_io_hdd_write;
      const uint64_t lookup_io_read_total =
          lookup_io_ssd_read + lookup_io_hdd_read;
      const uint64_t lookup_io_write_total =
          lookup_io_ssd_write + lookup_io_hdd_write;
      const uint64_t lookup_io_total =
          lookup_io_read_total + lookup_io_write_total;
      const uint64_t lookup_total =
          _time_elapsed_lookup_read_front_lba +
          _time_elapsed_lookup_read_front_fp +
          _time_elapsed_lookup_dedup_lba +
          _time_elapsed_lookup_dedup_fp +
          _time_elapsed_lookup_compression +
          _time_elapsed_lookup_update_lba +
          _time_elapsed_lookup_update_fp +
          _time_elapsed_lookup_update_maintenance +
          lookup_io_total;
      const uint64_t lookup_non_io_total =
          lookup_total >= lookup_io_total ? (lookup_total - lookup_io_total) : 0;
      const uint64_t dedup_fp_update_total =
          _time_elapsed_lookup_update_fp +
          _time_elapsed_lookup_update_reference +
          _time_elapsed_lookup_update_dereference +
          _time_elapsed_lookup_update_refcount_sync;
      const uint64_t dedup_stage_total =
          _time_elapsed_fingerprinting +
          _time_elapsed_lookup_dedup_lba +
          _time_elapsed_lookup_dedup_fp +
          dedup_fp_update_total;
      const uint64_t metadata_manage_total =
          _time_elapsed_lookup_update_lba +
          _time_elapsed_lookup_update_fp +
          _time_elapsed_lookup_update_maintenance;
      const uint64_t io_ssd_write = _time_elapsed_io_ssd_write;
      const uint64_t io_hdd_write = _time_elapsed_io_hdd_write;
      const uint64_t io_ssd_total =
          _time_elapsed_io_ssd_read + io_ssd_write;
      const uint64_t io_hdd_total =
          _time_elapsed_io_hdd_read + io_hdd_write;
      const uint64_t storage_device_total = io_ssd_total + io_hdd_total;
      const uint64_t storage_access_total = storage_device_total;
      const uint64_t read_hit_total =
          _time_elapsed_lookup_read_front_lba +
          _time_elapsed_lookup_read_front_fp +
          lookup_io_ssd_read +
          _time_elapsed_decompression +
          _time_elapsed_lookup_update_promote;
      const uint64_t read_miss_refill_total =
          _time_elapsed_lookup_read_front_lba +
          _time_elapsed_lookup_read_front_fp +
          lookup_io_hdd_read +
          _time_elapsed_fingerprinting +
          _time_elapsed_lookup_dedup_lba +
          _time_elapsed_lookup_dedup_fp +
          _time_elapsed_compression +
          _time_elapsed_lookup_update_lba +
          _time_elapsed_lookup_update_fp +
          _time_elapsed_lookup_update_maintenance +
          lookup_io_ssd_write;
      const uint64_t write_not_dup_total =
          _time_elapsed_fingerprinting +
          _time_elapsed_lookup_dedup_lba +
          _time_elapsed_lookup_dedup_fp +
          _time_elapsed_compression +
          _time_elapsed_lookup_update_lba +
          _time_elapsed_lookup_update_fp +
          _time_elapsed_lookup_update_maintenance +
          lookup_io_ssd_write +
          lookup_io_hdd_write;
      const uint64_t write_dup_total =
          _time_elapsed_fingerprinting +
          _time_elapsed_lookup_dedup_lba +
          _time_elapsed_lookup_dedup_fp +
          _time_elapsed_lookup_update_lba +
          _time_elapsed_lookup_update_maintenance +
          lookup_io_hdd_write;
      const uint64_t lookup_update_subfields_total =
          get_lookup_update_breakdown_total();
      const uint64_t ssd_access_total = io_ssd_total;
      const uint64_t hdd_access_total = io_hdd_total;

      std::cout << "Derived Time Stats: " << std::endl
                << "    elapsed_total: " << _time_elapsed_total << std::endl
                << "    lookup_update_maintenance: " << _time_elapsed_lookup_update_maintenance << std::endl
                << "    lookup_update_subfields_total: " << lookup_update_subfields_total << std::endl
                << "    lookup_io_ssd: " << lookup_io_ssd_read << std::endl
                << "    lookup_io_hdd: " << lookup_io_hdd_read << std::endl
                << "    lookup_io_ssd_read: " << lookup_io_ssd_read << std::endl
                << "    lookup_io_hdd_read: " << lookup_io_hdd_read << std::endl
                << "    lookup_io_ssd_write: " << lookup_io_ssd_write << std::endl
                << "    lookup_io_hdd_write: " << lookup_io_hdd_write << std::endl
                << "    lookup_io_read_total: " << lookup_io_read_total << std::endl
                << "    lookup_io_write_total: " << lookup_io_write_total << std::endl
                << "    lookup_io_total: " << lookup_io_total << std::endl
                << "    lookup_total: " << lookup_total << std::endl
                << "    lookup_non_io_total: " << lookup_non_io_total << std::endl
                << "    dedup_fp_update_total: " << dedup_fp_update_total << std::endl
                << "    dedup_stage_total: " << dedup_stage_total << std::endl
                << "    metadata_manage_total: " << metadata_manage_total << std::endl
                << "    io_ssd_write: " << io_ssd_write << std::endl
                << "    io_hdd_write: " << io_hdd_write << std::endl
                << "    io_ssd_total: " << io_ssd_total << std::endl
                << "    io_hdd_total: " << io_hdd_total << std::endl
                << "    ssd_access_total: " << ssd_access_total << std::endl
                << "    hdd_access_total: " << hdd_access_total << std::endl
                << "    storage_device_total: " << storage_device_total << std::endl
                << "    storage_access_total: " << storage_access_total << std::endl
                << "    read_hit_total: " << read_hit_total << std::endl
                << "    read_miss_refill_total: " << read_miss_refill_total << std::endl
                << "    write_not_dup_total: " << write_not_dup_total << std::endl
                << "    write_dup_total: " << write_dup_total << std::endl
                << std::endl;

      add_eq_warning("lookup_update_maintenance == lookup_update_subfields_total",
                     _time_elapsed_lookup_update_maintenance,
                     lookup_update_subfields_total);
      add_eq_warning("n_write == n_write_dup_content+n_write_not_dup",
                     _n_write,
                     _n_write_dup_content + _n_write_not_dup);
      add_eq_warning("lookup_io_ssd_write == data+metadata+flush",
                     lookup_io_ssd_write,
                     _time_elapsed_lookup_io_ssd_write_data +
                     _time_elapsed_lookup_io_ssd_write_metadata +
                     _time_elapsed_lookup_io_ssd_write_flush);
      add_eq_warning("lookup_io_hdd_write == data+flush",
                     lookup_io_hdd_write,
                     _time_elapsed_lookup_io_hdd_write_data +
                     _time_elapsed_lookup_io_hdd_write_flush);
      add_eq_warning("lookup_io_total == read_total+write_total",
                     lookup_io_total,
                     lookup_io_read_total + lookup_io_write_total);
      add_eq_warning("io_ssd_total == io_ssd_read+io_ssd_write",
                     io_ssd_total,
                     _time_elapsed_io_ssd_read + io_ssd_write);
      add_eq_warning("io_hdd_total == io_hdd_read+io_hdd_write",
                     io_hdd_total,
                     _time_elapsed_io_hdd_read + io_hdd_write);
      add_eq_warning("storage_access_total == io_ssd_total+io_hdd_total",
                     storage_access_total,
                     io_ssd_total + io_hdd_total);
      add_eq_warning("lookup_total == lookup_counter_total",
                     lookup_total,
                     _time_elapsed_lookup);
      add_eq_warning("io_ssd_counter_total == io_ssd_total",
                     _time_elapsed_io_ssd,
                     io_ssd_total);
      add_eq_warning("io_hdd_counter_total == io_hdd_total",
                     _time_elapsed_io_hdd,
                     io_hdd_total);

      std::cout << "Lookup Breakdown: " << std::endl;
      print_lookup_breakdown_line("lookup_read_front_lba", _time_elapsed_lookup_read_front_lba);
      print_lookup_breakdown_line("lookup_read_front_fp", _time_elapsed_lookup_read_front_fp);
      print_lookup_breakdown_line("lookup_dedup_lba", _time_elapsed_lookup_dedup_lba);
      print_lookup_breakdown_line("lookup_dedup_fp", _time_elapsed_lookup_dedup_fp);
      print_lookup_breakdown_line("lookup_compression", _time_elapsed_lookup_compression);
      print_lookup_breakdown_line("lookup_update_lba", _time_elapsed_lookup_update_lba);
      print_lookup_breakdown_line("lookup_update_fp", _time_elapsed_lookup_update_fp);
      print_lookup_breakdown_line("lookup_update_maintenance", _time_elapsed_lookup_update_maintenance);
      print_lookup_breakdown_line("lookup_io_ssd_read", _time_elapsed_lookup_io_ssd);
      print_lookup_breakdown_line("lookup_io_hdd_read", _time_elapsed_lookup_io_hdd);
      print_lookup_breakdown_line("lookup_io_ssd_write", _time_elapsed_lookup_io_ssd_write);
      print_lookup_breakdown_line("lookup_io_hdd_write", _time_elapsed_lookup_io_hdd_write);
      std::cout << std::endl;

      const uint64_t lookup_ssd_write_total = _time_elapsed_lookup_io_ssd_write;
      const uint64_t lookup_hdd_write_total = _time_elapsed_lookup_io_hdd_write;

      std::cout << "Lookup Write Breakdown: " << std::endl;
      print_write_breakdown_line("lookup_io_ssd_write_data", _time_elapsed_lookup_io_ssd_write_data, lookup_ssd_write_total);
      print_write_breakdown_line("lookup_io_ssd_write_metadata", _time_elapsed_lookup_io_ssd_write_metadata, lookup_ssd_write_total);
      print_write_breakdown_line("lookup_io_ssd_write_flush", _time_elapsed_lookup_io_ssd_write_flush, lookup_ssd_write_total);
      print_write_breakdown_line("lookup_io_hdd_write_data", _time_elapsed_lookup_io_hdd_write_data, lookup_hdd_write_total);
      print_write_breakdown_line("lookup_io_hdd_write_flush", _time_elapsed_lookup_io_hdd_write_flush, lookup_hdd_write_total);
      std::cout << std::endl;

      const uint64_t lookup_update_total = get_lookup_update_breakdown_total();
      std::cout << "Lookup Update Breakdown: " << std::endl;
      print_update_breakdown_line("lookup_update_promote", _time_elapsed_lookup_update_promote, lookup_update_total);
      print_update_breakdown_line("lookup_update_reference", _time_elapsed_lookup_update_reference, lookup_update_total);
      print_update_breakdown_line("lookup_update_dereference", _time_elapsed_lookup_update_dereference, lookup_update_total);
      print_update_breakdown_line("lookup_update_journal", _time_elapsed_lookup_update_journal, lookup_update_total);
      print_update_breakdown_line("lookup_update_verify", _time_elapsed_lookup_update_verify, lookup_update_total);
      print_update_breakdown_line("lookup_update_dirtylist_enqueue", _time_elapsed_lookup_update_dirtylist_enqueue, lookup_update_total);
      print_update_breakdown_line("lookup_update_refcount_sync", _time_elapsed_lookup_update_refcount_sync, lookup_update_total);
      std::cout << std::endl;

      const uint64_t total_read_count = _n_read_hit + _n_read_not_hit;
      const uint64_t total_request_count = _n_write + _n_read_not_hit;
      std::cout << std::setprecision(2) << "Overall Stats: " << std::endl;
      std::cout << "    Hit ratio: ";
      if (total_read_count == 0) {
        std::cout << "N/A" << std::endl;
      } else {
        std::cout << _n_read_hit * 1.0 / total_read_count * 100.0 << "%" << std::endl;
      }
      std::cout << "    Dup ratio: ";
      if (total_request_count == 0) {
        std::cout << "N/A" << std::endl;
      } else {
        std::cout << 1.0 * (_n_write_dup_content + _n_read_not_hit_dup_content) / total_request_count * 100.0 << "%" << std::endl;
      }
      std::cout << "    Dup ratio (not include read): ";
      if (_n_write == 0) {
        std::cout << "N/A" << std::endl;
      } else {
        std::cout << 1.0 * _n_write_dup_content / _n_write * 100.0 << "%" << std::endl;
      }

      const uint64_t logical_write_bytes_total = _n_total_bytes_written_to_ssd.load(std::memory_order_relaxed);
      const uint64_t dedup_processed_input_bytes = _n_dedup_processed_input_bytes.load(std::memory_order_relaxed);
      const uint64_t dedup_processed_output_bytes = _n_dedup_processed_output_bytes.load(std::memory_order_relaxed);
      const uint64_t dedup_bypass_bytes =
          logical_write_bytes_total >= dedup_processed_input_bytes
              ? (logical_write_bytes_total - dedup_processed_input_bytes)
              : 0;
      const uint64_t dedup_before_bytes_total = dedup_processed_input_bytes + dedup_bypass_bytes;
      const uint64_t dedup_after_bytes_total = dedup_processed_output_bytes + dedup_bypass_bytes;

      const uint64_t compress_processed_input_bytes = _n_compress_processed_input_bytes.load(std::memory_order_relaxed);
      const uint64_t compress_processed_output_bytes = _n_compress_processed_output_bytes.load(std::memory_order_relaxed);
      const uint64_t compress_bypass_bytes =
          _n_compress_bypass_bytes.load(std::memory_order_relaxed) + dedup_bypass_bytes;
      const uint64_t compress_before_bytes_total = compress_processed_input_bytes + compress_bypass_bytes;
      const uint64_t compress_after_bytes_total = compress_processed_output_bytes + compress_bypass_bytes;

      const uint64_t ssd_actual_data_write_bytes = _n_pure_data_bytes_written_to_ssd.load(std::memory_order_relaxed);
      const uint64_t hdd_actual_data_write_bytes = _n_bytes_written_to_hdd.load(std::memory_order_relaxed);
      const uint64_t system_actual_data_write_bytes = ssd_actual_data_write_bytes + hdd_actual_data_write_bytes;

      std::cout << std::setprecision(0) << std::fixed << "Data Reduction Stats: " << std::endl
                << "    logical_write_bytes_total: " << logical_write_bytes_total << std::endl
                << "    dedup_processed_input_bytes: " << dedup_processed_input_bytes << std::endl
                << "    dedup_processed_output_bytes: " << dedup_processed_output_bytes << std::endl
                << "    dedup_before_bytes_total: " << dedup_before_bytes_total << std::endl
                << "    dedup_after_bytes_total: " << dedup_after_bytes_total << std::endl
                << "    compress_processed_input_bytes: " << compress_processed_input_bytes << std::endl
                << "    compress_processed_output_bytes: " << compress_processed_output_bytes << std::endl
                << "    compress_before_bytes_total: " << compress_before_bytes_total << std::endl
                << "    compress_after_bytes_total: " << compress_after_bytes_total << std::endl
                << "    ssd_actual_data_write_bytes: " << ssd_actual_data_write_bytes << std::endl
                << "    hdd_actual_data_write_bytes: " << hdd_actual_data_write_bytes << std::endl
                << "    system_actual_data_write_bytes: " << system_actual_data_write_bytes << std::endl;

      print_ratio("dedup_ratio_bytes", dedup_before_bytes_total, dedup_after_bytes_total);
      print_ratio("compression_ratio_bytes", compress_before_bytes_total, compress_after_bytes_total);
      print_ratio("reduction_ratio_ssd", logical_write_bytes_total, ssd_actual_data_write_bytes);
      print_ratio("reduction_ratio_system", logical_write_bytes_total, system_actual_data_write_bytes);

      add_eq_warning("system_actual_data_write_bytes == ssd_actual_data_write_bytes+hdd_actual_data_write_bytes",
                     system_actual_data_write_bytes,
                     ssd_actual_data_write_bytes + hdd_actual_data_write_bytes);
      add_eq_warning("dedup_before_bytes_total == dedup_processed_input_bytes+dedup_bypass_bytes",
                     dedup_before_bytes_total,
                     dedup_processed_input_bytes + dedup_bypass_bytes);
      add_eq_warning("dedup_after_bytes_total == dedup_processed_output_bytes+dedup_bypass_bytes",
                     dedup_after_bytes_total,
                     dedup_processed_output_bytes + dedup_bypass_bytes);
      add_eq_warning("compress_before_bytes_total == compress_processed_input_bytes+compress_bypass_bytes",
                     compress_before_bytes_total,
                     compress_processed_input_bytes + compress_bypass_bytes);
      add_eq_warning("compress_after_bytes_total == compress_processed_output_bytes+compress_bypass_bytes",
                     compress_after_bytes_total,
                     compress_processed_output_bytes + compress_bypass_bytes);
      add_eq_warning("dedup_after_bytes_total == compress_before_bytes_total",
                     dedup_after_bytes_total,
                     compress_before_bytes_total);
      std::cout << std::endl;

      const uint64_t cache_device_size_bytes = Config::getInstance().getCacheDeviceSize();
      const uint64_t primary_device_size_bytes = Config::getInstance().getPrimaryDeviceSize();
      const uint64_t working_set_size_bytes = Config::getInstance().getWorkingSetSize();
      const uint64_t chunk_size_bytes = Config::getInstance().getChunkSize();
      const uint64_t subchunk_size_bytes = Config::getInstance().getSubchunkSize();
      const uint64_t fingerprint_length_bytes = Config::getInstance().getFingerprintLength();
      const uint64_t lba_bucket_count = Config::getInstance().getnLbaBuckets();
      const uint64_t lba_slots_per_bucket = Config::getInstance().getnLBASlotsPerBucket();
      const uint64_t fp_bucket_count = Config::getInstance().getnFpBuckets();
      const uint64_t fp_slots_per_bucket = Config::getInstance().getnFPSlotsPerBucket();
      const uint64_t lba_signature_bits = Config::getInstance().getnBitsPerLbaSignature();
      const uint64_t fp_signature_bits = Config::getInstance().getnBitsPerFpSignature();
      const uint64_t fp_bucket_id_bits = Config::getInstance().getnBitsPerFpBucketId();
      const uint64_t metadata_size_bytes = Config::getInstance().getMetadataSize();

#ifdef BLDC
      const uint64_t ssd_metadata_region_reserved_bytes = 0;
#else
      const uint64_t ssd_metadata_region_reserved_bytes =
          fp_bucket_count * fp_slots_per_bucket * metadata_size_bytes;
#endif
      const uint64_t ssd_data_region_capacity_bytes =
          cache_device_size_bytes >= ssd_metadata_region_reserved_bytes
              ? (cache_device_size_bytes - ssd_metadata_region_reserved_bytes)
              : 0;
      const uint64_t hdd_metadata_region_reserved_bytes = 0;

      const uint64_t n_data_bytes_written_to_ssd = _n_data_bytes_written_to_ssd.load(std::memory_order_relaxed);
      const uint64_t n_data_bytes_read_from_ssd = _n_data_bytes_read_from_ssd.load(std::memory_order_relaxed);
      const uint64_t n_metadata_bytes_written_to_ssd = _n_metadata_bytes_written_to_ssd.load(std::memory_order_relaxed);
      const uint64_t n_metadata_bytes_read_from_ssd = _n_metadata_bytes_read_from_ssd.load(std::memory_order_relaxed);
      const uint64_t n_metadata_logical_bytes_read = _n_metadata_logical_bytes_read.load(std::memory_order_relaxed);
      const uint64_t n_metadata_logical_bytes_written = _n_metadata_logical_bytes_written.load(std::memory_order_relaxed);
      const uint64_t n_bytes_written_to_hdd = _n_bytes_written_to_hdd.load(std::memory_order_relaxed);
      const uint64_t n_bytes_read_from_hdd = _n_bytes_read_from_hdd.load(std::memory_order_relaxed);
      const uint64_t metadata_ssd_traffic_bytes_total =
          n_metadata_bytes_written_to_ssd + n_metadata_bytes_read_from_ssd;
      const uint64_t ssd_total_traffic_bytes =
          n_data_bytes_written_to_ssd + n_data_bytes_read_from_ssd +
          n_metadata_bytes_written_to_ssd + n_metadata_bytes_read_from_ssd;
      const uint64_t hdd_total_traffic_bytes =
          n_bytes_written_to_hdd + n_bytes_read_from_hdd;
      const uint64_t storage_total_traffic_bytes =
          ssd_total_traffic_bytes + hdd_total_traffic_bytes;

      uint64_t mode_index_core_persistent_bytes_end = 0;
      uint64_t mode_refcount_persistent_bytes_end = 0;
      uint64_t mode_index_core_runtime_memory_bytes_end = 0;
      uint64_t mode_refcount_runtime_memory_bytes_end = 0;

#ifdef BLDC
      uint64_t source_index_capacity_hint_entries = 0;
      uint64_t bldc_lba_index_entries_final = 0;
      uint64_t bldc_fp_index_entries_final = 0;
      uint64_t bldc_refcount_index_entries_final = 0;
      uint64_t bldc_lba_index_payload_bytes = 0;
      uint64_t bldc_fp_index_payload_bytes = 0;
      uint64_t bldc_refcount_index_payload_bytes = 0;
      uint64_t bldc_slot_state_bytes = 0;
      uint64_t bldc_index_table_payload_bytes_total = 0;
      uint64_t bldc_source_entry_container_overhead_bytes = 0;
      uint64_t bldc_refcount_container_overhead_bytes = 0;
      uint64_t bldc_cache_container_overhead_bytes = 0;
      uint64_t bldc_index_container_overhead_bytes_total = 0;
      uint64_t bldc_index_table_total_bytes = 0;
      uint64_t bldc_index_core_payload_bytes = 0;
      uint64_t bldc_index_core_total_bytes = 0;

      auto &source_index = BLDCSourceIndex::getInstance();
      auto &cache_index = BLDCCacheIndex::getInstance();
      source_index_capacity_hint_entries = source_index.capacityHint_;
      bldc_lba_index_entries_final = source_index.getEntryCount();
      bldc_fp_index_entries_final = cache_index.getEntryCount();
      bldc_refcount_index_entries_final = source_index.getReferenceCountEntryCount();
      bldc_lba_index_payload_bytes =
          bldc_lba_index_entries_final * (8 + fingerprint_length_bytes);
      bldc_fp_index_payload_bytes =
          bldc_fp_index_entries_final * (fingerprint_length_bytes + 8 + 4 + 4 + 4);
      bldc_refcount_index_payload_bytes =
          bldc_refcount_index_entries_final * (fingerprint_length_bytes + 4);
      bldc_slot_state_bytes = cache_index.getSlotStateBytes();
      bldc_index_table_payload_bytes_total =
          bldc_lba_index_payload_bytes +
          bldc_fp_index_payload_bytes +
          bldc_refcount_index_payload_bytes +
          bldc_slot_state_bytes;
      bldc_source_entry_container_overhead_bytes =
          source_index.getEntryContainerOverheadBytes();
      bldc_refcount_container_overhead_bytes =
          source_index.getRefcountContainerOverheadBytes();
      bldc_cache_container_overhead_bytes =
          cache_index.getContainerOverheadBytes();
      bldc_index_container_overhead_bytes_total =
          bldc_source_entry_container_overhead_bytes +
          bldc_refcount_container_overhead_bytes +
          bldc_cache_container_overhead_bytes;
      bldc_index_table_total_bytes =
          bldc_index_table_payload_bytes_total + bldc_index_container_overhead_bytes_total;
      bldc_index_core_payload_bytes =
          bldc_lba_index_payload_bytes +
          bldc_fp_index_payload_bytes +
          bldc_slot_state_bytes;
      bldc_index_core_total_bytes =
          bldc_index_core_payload_bytes +
          bldc_source_entry_container_overhead_bytes +
          bldc_cache_container_overhead_bytes;

      mode_index_core_persistent_bytes_end = bldc_index_core_payload_bytes;
      mode_refcount_persistent_bytes_end = bldc_refcount_index_payload_bytes;
      mode_index_core_runtime_memory_bytes_end = bldc_index_core_total_bytes;
      mode_refcount_runtime_memory_bytes_end =
          bldc_refcount_index_payload_bytes + bldc_refcount_container_overhead_bytes;
#endif

#if defined(ACDC)
      bool has_acdc_map_refcount_fields = false;
      bool has_acdc_sketch_refcount_fields = false;
      const char *acdc_refcount_mode = "N/A";
      uint64_t acdc_lba_index_data_bytes = 0;
      uint64_t acdc_lba_index_valid_bytes = 0;
      uint64_t acdc_fp_index_data_bytes = 0;
      uint64_t acdc_fp_index_valid_bytes = 0;
      uint64_t acdc_index_table_total_bytes = 0;
      uint64_t acdc_refcount_payload_bytes_total = 0;
      uint64_t acdc_refcount_container_overhead_bytes = 0;
      uint64_t acdc_refcount_entries_final = 0;
      uint64_t acdc_refcount_sketch_bytes = 0;
      uint64_t acdc_refcount_overflow_entries_final = 0;
      uint64_t acdc_refcount_overflow_payload_bytes = 0;

      const uint64_t acdc_lba_index_slot_bits =
          lba_signature_bits + fp_signature_bits + fp_bucket_id_bits;
      acdc_lba_index_data_bytes =
          ((acdc_lba_index_slot_bits * lba_slots_per_bucket + 7) / 8) * lba_bucket_count;
      acdc_lba_index_valid_bytes =
          ((lba_slots_per_bucket + 7) / 8) * lba_bucket_count;
      const uint64_t acdc_fp_index_slot_bits = fp_signature_bits + 4;
      acdc_fp_index_data_bytes =
          ((acdc_fp_index_slot_bits * fp_slots_per_bucket + 7) / 8) * fp_bucket_count;
      acdc_fp_index_valid_bytes =
          ((fp_slots_per_bucket + 7) / 8) * fp_bucket_count;
      acdc_index_table_total_bytes =
          acdc_lba_index_data_bytes + acdc_lba_index_valid_bytes +
          acdc_fp_index_data_bytes + acdc_fp_index_valid_bytes;

      const bool sketch_mode = Config::getInstance().isSketchRFEnabled();
      acdc_refcount_mode = sketch_mode ? "sketch" : "map";
      if (sketch_mode) {
        has_acdc_sketch_refcount_fields = true;
        acdc_refcount_sketch_bytes = ReferenceCounter::getInstance().getSketchBytes();
        acdc_refcount_container_overhead_bytes =
            ReferenceCounter::getInstance().getSketchOverflowContainerOverheadBytes();
        acdc_refcount_overflow_entries_final =
            ReferenceCounter::getInstance().getSketchOverflowEntryCount();
        acdc_refcount_overflow_payload_bytes =
            acdc_refcount_overflow_entries_final * (4 + 2);
        acdc_refcount_payload_bytes_total =
            acdc_refcount_sketch_bytes + acdc_refcount_overflow_payload_bytes;
      } else {
        has_acdc_map_refcount_fields = true;
        acdc_refcount_entries_final = ReferenceCounter::getInstance().getMapEntryCount();
        acdc_refcount_container_overhead_bytes =
            ReferenceCounter::getInstance().getMapContainerOverheadBytes();
        acdc_refcount_payload_bytes_total =
            acdc_refcount_entries_final * (8 + 4);
      }

      mode_index_core_persistent_bytes_end = acdc_index_table_total_bytes;
      mode_refcount_persistent_bytes_end = acdc_refcount_payload_bytes_total;
      mode_index_core_runtime_memory_bytes_end = acdc_index_table_total_bytes;
      mode_refcount_runtime_memory_bytes_end =
          acdc_refcount_payload_bytes_total + acdc_refcount_container_overhead_bytes;
#endif

      const uint64_t metadata_region_reserved_bytes_end =
          ssd_metadata_region_reserved_bytes + hdd_metadata_region_reserved_bytes;
      const uint64_t index_and_refcount_persistent_bytes_end =
          mode_index_core_persistent_bytes_end + mode_refcount_persistent_bytes_end;
      const uint64_t index_and_refcount_runtime_memory_bytes_end =
          mode_index_core_runtime_memory_bytes_end + mode_refcount_runtime_memory_bytes_end;
      const uint64_t metadata_persistent_bytes_end =
          index_and_refcount_persistent_bytes_end + metadata_region_reserved_bytes_end;
      const uint64_t metadata_runtime_memory_bytes_end =
          index_and_refcount_runtime_memory_bytes_end;
      const uint64_t metadata_device_io_read_bytes = n_metadata_bytes_read_from_ssd;
      const uint64_t metadata_device_io_write_bytes = n_metadata_bytes_written_to_ssd;
      const uint64_t metadata_logical_io_read_bytes = n_metadata_logical_bytes_read;
      const uint64_t metadata_logical_io_write_bytes = n_metadata_logical_bytes_written;
      const uint64_t metadata_io_read_bytes =
          metadata_device_io_read_bytes + metadata_logical_io_read_bytes;
      const uint64_t metadata_io_write_bytes =
          metadata_device_io_write_bytes + metadata_logical_io_write_bytes;

      std::cout << "Capacity Context: " << std::endl
                << "    cache_device_size_bytes: " << cache_device_size_bytes << std::endl
                << "    primary_device_size_bytes: " << primary_device_size_bytes << std::endl
                << "    working_set_size_bytes: " << working_set_size_bytes << std::endl
                << "    chunk_size_bytes: " << chunk_size_bytes << std::endl
                << "    subchunk_size_bytes: " << subchunk_size_bytes << std::endl
                << "    fingerprint_length_bytes: " << fingerprint_length_bytes << std::endl
                << "    metadata_size_bytes: " << metadata_size_bytes << std::endl
                << "    ssd_metadata_region_reserved_bytes: " << ssd_metadata_region_reserved_bytes << std::endl
                << "    ssd_data_region_capacity_bytes: " << ssd_data_region_capacity_bytes << std::endl
                << "    hdd_metadata_region_reserved_bytes: " << hdd_metadata_region_reserved_bytes << std::endl
                << std::endl;

      std::cout << "Storage Traffic Stats: " << std::endl
                << "    n_data_bytes_written_to_ssd: " << n_data_bytes_written_to_ssd << std::endl
                << "    n_data_bytes_read_from_ssd: " << n_data_bytes_read_from_ssd << std::endl
                << "    n_metadata_bytes_written_to_ssd: " << n_metadata_bytes_written_to_ssd << std::endl
                << "    n_metadata_bytes_read_from_ssd: " << n_metadata_bytes_read_from_ssd << std::endl
                << "    n_bytes_written_to_hdd: " << n_bytes_written_to_hdd << std::endl
                << "    n_bytes_read_from_hdd: " << n_bytes_read_from_hdd << std::endl
                << "    metadata_ssd_traffic_bytes_total: " << metadata_ssd_traffic_bytes_total << std::endl
                << "    ssd_total_traffic_bytes: " << ssd_total_traffic_bytes << std::endl
                << "    hdd_total_traffic_bytes: " << hdd_total_traffic_bytes << std::endl
                << "    storage_total_traffic_bytes: " << storage_total_traffic_bytes << std::endl;
      std::cout << std::endl;

      std::cout << "Storage Overhead Analysis Breakdown: " << std::endl;
      std::cout << "  Totals:" << std::endl;
      std::cout << "    total_storage_overhead_bytes_end: " << metadata_persistent_bytes_end << std::endl;
      std::cout << "    index_and_refcount_persistent_bytes_end: "
                << index_and_refcount_persistent_bytes_end
                << " (" << format_percent(index_and_refcount_persistent_bytes_end, metadata_persistent_bytes_end) << "%)"
                << std::endl;
      std::cout << "    metadata_region_reserved_bytes_end: "
                << metadata_region_reserved_bytes_end
                << " (" << format_percent(metadata_region_reserved_bytes_end, metadata_persistent_bytes_end) << "%)"
                << std::endl;
      std::cout << "    index_core_persistent_bytes_end: "
                << mode_index_core_persistent_bytes_end
                << " (" << format_percent(mode_index_core_persistent_bytes_end, metadata_persistent_bytes_end) << "%)"
                << std::endl;
      std::cout << "    refcount_persistent_bytes_end: "
                << mode_refcount_persistent_bytes_end
                << " (" << format_percent(mode_refcount_persistent_bytes_end, metadata_persistent_bytes_end) << "%)"
                << std::endl;

      std::cout << "  Metadata Stats:" << std::endl
                << "    metadata_device_io_read_bytes: " << metadata_device_io_read_bytes << std::endl
                << "    metadata_device_io_write_bytes: " << metadata_device_io_write_bytes << std::endl
                << "    metadata_logical_io_read_bytes: " << metadata_logical_io_read_bytes << std::endl
                << "    metadata_logical_io_write_bytes: " << metadata_logical_io_write_bytes << std::endl
                << "    metadata_io_read_bytes: " << metadata_io_read_bytes << std::endl
                << "    metadata_io_write_bytes: " << metadata_io_write_bytes << std::endl
                << "    index_and_refcount_runtime_memory_bytes_end: " << index_and_refcount_runtime_memory_bytes_end << std::endl
                << "    index_core_runtime_memory_bytes_end: " << mode_index_core_runtime_memory_bytes_end << std::endl
                << "    refcount_runtime_memory_bytes_end: " << mode_refcount_runtime_memory_bytes_end << std::endl
                << "    metadata_runtime_memory_bytes_end: " << metadata_runtime_memory_bytes_end << std::endl
                << "    metadata_persistent_bytes_end: " << metadata_persistent_bytes_end << std::endl;
      std::cout << "    metadata_write_amp: ";
      if (logical_write_bytes_total == 0) {
        std::cout << "N/A" << std::endl;
      } else {
        std::cout << std::setprecision(4) << std::fixed
                  << (1.0 * metadata_io_write_bytes / logical_write_bytes_total)
                  << std::setprecision(0) << std::fixed << std::endl;
      }

      std::cout << "  Mode-Specific Index Breakdown:" << std::endl;
#ifdef ACDC
      std::cout << "    For ACDC:" << std::endl
                << "      lba_bucket_count: " << lba_bucket_count << std::endl
                << "      lba_slots_per_bucket: " << lba_slots_per_bucket << std::endl
                << "      fp_bucket_count: " << fp_bucket_count << std::endl
                << "      fp_slots_per_bucket: " << fp_slots_per_bucket << std::endl
                << "      lba_signature_bits: " << lba_signature_bits << std::endl
                << "      fp_signature_bits: " << fp_signature_bits << std::endl
                << "      fp_bucket_id_bits: " << fp_bucket_id_bits << std::endl
                << "      acdc_lba_index_data_bytes: " << acdc_lba_index_data_bytes << std::endl
                << "      acdc_lba_index_valid_bytes: " << acdc_lba_index_valid_bytes << std::endl
                << "      acdc_fp_index_data_bytes: " << acdc_fp_index_data_bytes << std::endl
                << "      acdc_fp_index_valid_bytes: " << acdc_fp_index_valid_bytes << std::endl
                << "      acdc_index_table_total_bytes: " << acdc_index_table_total_bytes << std::endl
                << "      acdc_refcount_mode: " << acdc_refcount_mode << std::endl
                << "      acdc_refcount_container_overhead_bytes: " << acdc_refcount_container_overhead_bytes << std::endl
                << "      acdc_refcount_payload_bytes_total: " << acdc_refcount_payload_bytes_total << std::endl;
      if (has_acdc_map_refcount_fields) {
        std::cout << "      acdc_refcount_entries_final: " << acdc_refcount_entries_final << std::endl;
      }
      if (has_acdc_sketch_refcount_fields) {
        std::cout << "      acdc_refcount_sketch_bytes: " << acdc_refcount_sketch_bytes << std::endl
                  << "      acdc_refcount_overflow_entries_final: " << acdc_refcount_overflow_entries_final << std::endl
                  << "      acdc_refcount_overflow_payload_bytes: " << acdc_refcount_overflow_payload_bytes << std::endl;
      }
#elif defined(BLDC)
      std::cout << "    For BLDC:" << std::endl
                << "      source_index_capacity_hint_entries: " << source_index_capacity_hint_entries << std::endl
                << "      bldc_lba_index_entries_final: " << bldc_lba_index_entries_final << std::endl
                << "      bldc_fp_index_entries_final: " << bldc_fp_index_entries_final << std::endl
                << "      bldc_refcount_index_entries_final: " << bldc_refcount_index_entries_final << std::endl
                << "      bldc_lba_index_payload_bytes: " << bldc_lba_index_payload_bytes << std::endl
                << "      bldc_fp_index_payload_bytes: " << bldc_fp_index_payload_bytes << std::endl
                << "      bldc_refcount_index_payload_bytes: " << bldc_refcount_index_payload_bytes << std::endl
                << "      bldc_slot_state_bytes: " << bldc_slot_state_bytes << std::endl
                << "      bldc_index_core_payload_bytes: " << bldc_index_core_payload_bytes << std::endl
                << "      bldc_index_table_payload_bytes_total: " << bldc_index_table_payload_bytes_total << std::endl
                << "      bldc_source_entry_container_overhead_bytes: " << bldc_source_entry_container_overhead_bytes << std::endl
                << "      bldc_refcount_container_overhead_bytes: " << bldc_refcount_container_overhead_bytes << std::endl
                << "      bldc_cache_container_overhead_bytes: " << bldc_cache_container_overhead_bytes << std::endl
                << "      bldc_index_container_overhead_bytes_total: " << bldc_index_container_overhead_bytes_total << std::endl
                << "      bldc_index_core_total_bytes: " << bldc_index_core_total_bytes << std::endl
                << "      bldc_index_table_total_bytes: " << bldc_index_table_total_bytes << std::endl;
#endif
      std::cout << std::endl;

      add_eq_warning("ssd_data_region_capacity_bytes+ssd_metadata_region_reserved_bytes == cache_device_size_bytes",
                     ssd_data_region_capacity_bytes + ssd_metadata_region_reserved_bytes,
                     cache_device_size_bytes);
      add_eq_warning("storage_total_traffic_bytes == ssd_total_traffic_bytes+hdd_total_traffic_bytes",
                     storage_total_traffic_bytes,
                     ssd_total_traffic_bytes + hdd_total_traffic_bytes);
#ifdef BLDC
      add_eq_warning("bldc_index_table_payload_bytes_total == lba+fp+refcount+slot_state",
                     bldc_index_table_payload_bytes_total,
                     bldc_lba_index_payload_bytes +
                     bldc_fp_index_payload_bytes +
                     bldc_refcount_index_payload_bytes +
                     bldc_slot_state_bytes);
      add_eq_warning("bldc_index_table_total_bytes == payload+overhead",
                     bldc_index_table_total_bytes,
                     bldc_index_table_payload_bytes_total + bldc_index_container_overhead_bytes_total);
      add_eq_warning("bldc_index_table_total_bytes == index_core+refcount+refcount_overhead",
                     bldc_index_table_total_bytes,
                     bldc_index_core_total_bytes +
                     bldc_refcount_index_payload_bytes +
                     bldc_refcount_container_overhead_bytes);
#endif
#ifdef ACDC
      add_eq_warning("acdc_index_table_total_bytes == lba_data+lba_valid+fp_data+fp_valid",
                     acdc_index_table_total_bytes,
                     acdc_lba_index_data_bytes +
                     acdc_lba_index_valid_bytes +
                     acdc_fp_index_data_bytes +
                     acdc_fp_index_valid_bytes);
      if (has_acdc_map_refcount_fields) {
        add_eq_warning("acdc_refcount_payload_bytes_total == map_entries*(8+4)",
                       acdc_refcount_payload_bytes_total,
                       acdc_refcount_entries_final * (8 + 4));
      }
      if (has_acdc_sketch_refcount_fields) {
        add_eq_warning("acdc_refcount_payload_bytes_total == sketch_bytes+overflow_payload",
                       acdc_refcount_payload_bytes_total,
                       acdc_refcount_sketch_bytes + acdc_refcount_overflow_payload_bytes);
      }
#endif

      if (!warnings.empty()) {
        std::cout << "Warnings: " << std::endl;
        for (const auto &warning : warnings) {
          std::cout << "    " << warning << std::endl;
        }
        std::cout << std::endl;
      }

      std::cout << std::defaultfloat;

    }

    inline void setCurrentRequestType(bool is_write) {
      if (is_write) _current_request_type = 1;
      else _current_request_type = 0;
    }

    inline void set_request_path(bool in_request_path) {
      request_path_tls() = in_request_path;
    }

    inline bool in_request_path() const {
      return request_path_tls();
    }

    inline void set_total_elapsed(uint64_t v) { _time_elapsed_total = v; }
    inline void add_read_hit() { _n_read_hit.fetch_add(1, std::memory_order_relaxed); }
    inline void add_read_miss() { _n_read_not_hit.fetch_add(1, std::memory_order_relaxed); }

    inline void addReadLookupStatistics(Chunk &c) {
      if (c.lookupResult_ == HIT) {
        _n_read_hit.fetch_add(1, std::memory_order_relaxed);
      } else if (c.lookupResult_ == NOT_HIT) {
        _n_read_not_hit.fetch_add(1, std::memory_order_relaxed);

        if (c.hitLBAIndex_ == false) {
          _n_read_not_hit_lba_not_hit.fetch_add(1, std::memory_order_relaxed);
        } else {
          if (c.hitFPIndex_ == false) {
            _n_read_not_hit_ca_not_hit.fetch_add(1, std::memory_order_relaxed);
          } else {
            // read request only match LBA
            if (c.verficationResult_ == BOTH_LBA_AND_FP_NOT_VALID) {
              _n_read_not_hit_lba_not_match.fetch_add(1, std::memory_order_relaxed);
            } else {
              std::cout << c.hasFingerprint_ << std::endl;
              std::cout << c.verficationResult_ << std::endl;
              assert(0);
            }
          }
        }
      }
    }

    inline void add_read_post_dedup_stat(Chunk &c) {
      if (c.dedupResult_ == DUP_CONTENT) {
        _n_read_not_hit_dup_content.fetch_add(1, std::memory_order_relaxed);
      } else {
        _n_read_not_hit_not_dup.fetch_add(1, std::memory_order_relaxed);
        if (c.hitFPIndex_ == false) {
          _n_read_not_hit_not_dup_ca_not_hit.fetch_add(1, std::memory_order_relaxed);
        } else {
          if (c.verficationResult_ == BOTH_LBA_AND_FP_NOT_VALID
              || c.verficationResult_ == ONLY_LBA_VALID) {
            _n_read_not_hit_not_dup_ca_not_match.fetch_add(1, std::memory_order_relaxed);
          }
        }
      }
    }

    inline void add_write_stat(Chunk &c) {
      _n_write.fetch_add(1, std::memory_order_relaxed);
      if (c.dedupResult_ == DUP_CONTENT) {
        _n_write_dup_content.fetch_add(1, std::memory_order_relaxed);
      } else if (c.dedupResult_ == NOT_DUP) {
        _n_write_not_dup.fetch_add(1, std::memory_order_relaxed);
        if (!c.hitFPIndex_) {
          _n_write_not_dup_ca_not_hit.fetch_add(1, std::memory_order_relaxed);
        } else {
          if (c.verficationResult_ == BOTH_LBA_AND_FP_NOT_VALID
              || c.verficationResult_ == ONLY_LBA_VALID) {
            _n_write_not_dup_ca_not_match.fetch_add(1, std::memory_order_relaxed);
          }
        }
      }
    }


    int _current_request_type;

    inline int get_current_request_type() {
      return _current_request_type;
    }
    /*
     * Write - consist -- dup_Write   - cause - ca hit and ca match, lba hit and match
     *                 |
     *                 -- dup_content - cause - ca hit and ca match, lba not hit or match
     *                 |
     *                 -- not_dup     - cause - ca not hit
     *                                        |
     *                                        - ca hit but not match
     */
    std::atomic<uint64_t> _n_write;
    std::atomic<uint64_t> _n_write_dup_content;
    std::atomic<uint64_t> _n_write_not_dup;

    // write and lba index information
    // ca not hit - the entry has never shown before or been evicted already
    // ca not match - reflect the number of collision
    std::atomic<uint64_t> _n_write_not_dup_ca_not_hit;
    std::atomic<uint64_t> _n_write_not_dup_ca_not_match;

    /*
     * Read - consist of +-- hit     - cause - lba hit, ca hit, and lba match
     *                   |
     *                   +-- not hit - cause - lba not hit (lba never shown or evicted already)
     *                                       |
     *                                       - lba hit but ca not hit (ca must be evicted already)
     *                                       |
     *                                       - lba hit, ca hit but lba not match (lba sig collision)
     *                               - produce           - dup
     *                               (the same as write) |
     *                                                   - not dup
     */
    // n_read_hit + n_read_not_hit = n_read
    // n_read_not_hit_dup_content + n_read_not_hit_not_dup = n_read_not_hit
    std::atomic<uint64_t> _n_read_hit;
    std::atomic<uint64_t> _n_read_not_hit;
    std::atomic<uint64_t> _n_read_not_hit_dup_content;
    std::atomic<uint64_t> _n_read_not_hit_not_dup;

    // read and index information
    // lba not hit - the entry has never shown before or been evicted already
    // ca not hit - the entry must be evicted already (ca -> dp is the most critical one that affects hit ratio)
    // lba not match - lba collision happens (lba sig collision may cause eviction or cause 
    std::atomic<uint64_t> _n_read_not_hit_lba_not_hit;
    std::atomic<uint64_t> _n_read_not_hit_ca_not_hit;
    std::atomic<uint64_t> _n_read_not_hit_lba_not_match;

    // ca not hit - the entry has never shown before or been evicted already
    // ca not match - reflect the number of collision
    // Note: ca not match causes a invalidation of the corresponding entry
    std::atomic<uint64_t> _n_read_not_hit_not_dup_ca_not_hit;
    std::atomic<uint64_t> _n_read_not_hit_not_dup_ca_not_match;

    /*
     * Time Elapsed. Time consumed by each part of the system
     */
#define _(str) \
    uint64_t _time_elapsed_##str; \
    inline void add_time_elapsed_##str(uint64_t v) {\
      _time_elapsed_##str += v; \
    }
    //std::atomic<double> _time_elapsed_##str;
    //_time_elapsed_##str.fetch_add(v, std::memory_order_relaxed);
    _(compression);
    _(decompression);
    _(fingerprinting);
    _(dedup);
    _(lookup);
    _(update_index);
    _(io_ssd);
    _(io_ssd_read);
    _(io_ssd_write);
    _(io_hdd);
    _(io_hdd_read);
    _(io_hdd_write);
    _(debug);
#undef _

#define _(str) \
    uint64_t _time_elapsed_##str; \
    inline void add_time_elapsed_##str(uint64_t v) { \
      _time_elapsed_##str += v; \
      _time_elapsed_lookup += v; \
    }
    LOOKUP_BREAKDOWN_FIELDS(_);
#undef _

#define _(str) \
    uint64_t _time_elapsed_##str; \
    inline void add_time_elapsed_##str(uint64_t v) { \
      _time_elapsed_##str += v; \
    }
    _(lookup_io_ssd_write_data);
    _(lookup_io_ssd_write_metadata);
    _(lookup_io_ssd_write_flush);
    _(lookup_io_hdd_write_data);
    _(lookup_io_hdd_write_flush);
#undef _

#define _(str) \
    uint64_t _time_elapsed_##str; \
    inline void add_time_elapsed_##str(uint64_t v) { \
      _time_elapsed_##str += v; \
      _time_elapsed_lookup_update_maintenance += v; \
      _time_elapsed_lookup += v; \
    }
    LOOKUP_UPDATE_SUBFIELDS(_);
#undef _

    inline uint64_t get_lookup_breakdown_total() const {
      return _time_elapsed_lookup_read_front_lba +
             _time_elapsed_lookup_read_front_fp +
             _time_elapsed_lookup_dedup_lba +
             _time_elapsed_lookup_dedup_fp +
             _time_elapsed_lookup_compression +
             _time_elapsed_lookup_update_lba +
             _time_elapsed_lookup_update_fp +
             _time_elapsed_lookup_update_maintenance +
             _time_elapsed_lookup_io_ssd +
             _time_elapsed_lookup_io_hdd +
             _time_elapsed_lookup_io_ssd_write +
             _time_elapsed_lookup_io_hdd_write;
    }

    inline uint64_t get_lookup_non_io_total() const {
      const uint64_t lookup_io_total =
          _time_elapsed_lookup_io_ssd + _time_elapsed_lookup_io_hdd +
          _time_elapsed_lookup_io_ssd_write + _time_elapsed_lookup_io_hdd_write;
      if (_time_elapsed_lookup >= lookup_io_total) {
        return _time_elapsed_lookup - lookup_io_total;
      }
      return 0;
    }

    inline uint64_t get_lookup_update_breakdown_total() const {
      return _time_elapsed_lookup_update_promote +
             _time_elapsed_lookup_update_reference +
             _time_elapsed_lookup_update_dereference +
             _time_elapsed_lookup_update_journal +
             _time_elapsed_lookup_update_verify +
             _time_elapsed_lookup_update_dirtylist_enqueue +
             _time_elapsed_lookup_update_refcount_sync;
    }

    inline bool has_lookup_breakdown() const {
      return get_lookup_breakdown_total() != 0;
    }

    uint64_t _time_elapsed_total;

    // compression level
    std::atomic<int> _compress_level[4];

    // stats in write buffer
    std::atomic<uint64_t> _n_bytes_written_to_write_buffer;
    std::atomic<uint64_t> _n_bytes_read_from_write_buffer;

    // describe the total number of bytes should be written without dedup and compression
    std::atomic<uint64_t> _n_total_bytes_written_to_ssd; 
    std::atomic<uint64_t> _n_data_bytes_written_to_ssd;
    std::atomic<uint64_t> _n_pure_data_bytes_written_to_ssd;
    std::atomic<uint64_t> _n_data_bytes_read_from_ssd;

    std::atomic<uint64_t> _n_metadata_bytes_written_to_ssd;
    std::atomic<uint64_t> _n_metadata_bytes_read_from_ssd;
    std::atomic<uint64_t> _n_metadata_logical_bytes_read;
    std::atomic<uint64_t> _n_metadata_logical_bytes_written;

    std::atomic<uint64_t> _n_bytes_written_to_hdd;
    std::atomic<uint64_t> _n_bytes_read_from_hdd;

    std::atomic<uint64_t> _n_dedup_processed_input_bytes;
    std::atomic<uint64_t> _n_dedup_processed_output_bytes;
    std::atomic<uint64_t> _n_compress_processed_input_bytes;
    std::atomic<uint64_t> _n_compress_processed_output_bytes;
    std::atomic<uint64_t> _n_compress_bypass_bytes;

    inline void add_bytes_written_to_write_buffer(uint64_t v) { _n_bytes_written_to_write_buffer.fetch_add(v, std::memory_order_relaxed); }
    inline void add_bytes_read_from_write_buffer(uint64_t v) {  _n_bytes_read_from_write_buffer .fetch_add(v, std::memory_order_relaxed); }

    inline void add_total_bytes_written_to_ssd(uint64_t v) { _n_total_bytes_written_to_ssd.fetch_add(v, std::memory_order_relaxed); }
    inline void add_bytes_written_to_ssd(uint64_t v) {   _n_data_bytes_written_to_ssd  .fetch_add(v, std::memory_order_relaxed); }
    inline void add_pure_data_bytes_written_to_ssd(uint64_t v) { _n_pure_data_bytes_written_to_ssd.fetch_add(v, std::memory_order_relaxed); }
    inline void add_bytes_read_from_ssd(uint64_t v) {    _n_data_bytes_read_from_ssd   .fetch_add(v, std::memory_order_relaxed); }

    inline void add_metadata_bytes_written_to_ssd(uint64_t v) {   _n_metadata_bytes_written_to_ssd  .fetch_add(v, std::memory_order_relaxed); }
    inline void add_metadata_bytes_read_from_ssd(uint64_t v) {    _n_metadata_bytes_read_from_ssd   .fetch_add(v, std::memory_order_relaxed); }
    inline void add_metadata_logical_bytes_read(uint64_t v) {     _n_metadata_logical_bytes_read    .fetch_add(v, std::memory_order_relaxed); }
    inline void add_metadata_logical_bytes_written(uint64_t v) {  _n_metadata_logical_bytes_written .fetch_add(v, std::memory_order_relaxed); }

    inline void add_bytes_written_to_hdd(uint64_t v) { _n_bytes_written_to_hdd.fetch_add(v, std::memory_order_relaxed); }
    inline void add_bytes_read_from_hdd(uint64_t v) {  _n_bytes_read_from_hdd .fetch_add(v, std::memory_order_relaxed); }

    inline void add_dedup_processed_input_bytes(uint64_t v) { _n_dedup_processed_input_bytes.fetch_add(v, std::memory_order_relaxed); }
    inline void add_dedup_processed_output_bytes(uint64_t v) { _n_dedup_processed_output_bytes.fetch_add(v, std::memory_order_relaxed); }
    inline void add_compress_processed_input_bytes(uint64_t v) { _n_compress_processed_input_bytes.fetch_add(v, std::memory_order_relaxed); }
    inline void add_compress_processed_output_bytes(uint64_t v) { _n_compress_processed_output_bytes.fetch_add(v, std::memory_order_relaxed); }
    inline void add_compress_bypass_bytes(uint64_t v) { _n_compress_bypass_bytes.fetch_add(v, std::memory_order_relaxed); }

    inline void add_compress_level(int compress_level) 
    {
      _compress_level[compress_level].fetch_add(1, std::memory_order_relaxed);
    }

    void reset() {
      _n_write.store(0, std::memory_order_relaxed);
      _n_write_dup_content.store(0, std::memory_order_relaxed);
      _n_write_not_dup.store(0, std::memory_order_relaxed);
      _n_write_not_dup_ca_not_hit.store(0, std::memory_order_relaxed);
      _n_write_not_dup_ca_not_match.store(0, std::memory_order_relaxed);
      _n_read_hit.store(0, std::memory_order_relaxed);
      _n_read_not_hit.store(0, std::memory_order_relaxed);
      _n_read_not_hit_dup_content.store(0, std::memory_order_relaxed);
      _n_read_not_hit_not_dup.store(0, std::memory_order_relaxed);
      _n_read_not_hit_lba_not_hit.store(0, std::memory_order_relaxed);
      _n_read_not_hit_ca_not_hit.store(0, std::memory_order_relaxed);
      _n_read_not_hit_lba_not_match.store(0, std::memory_order_relaxed);
      _n_read_not_hit_not_dup_ca_not_hit.store(0, std::memory_order_relaxed);
      _n_read_not_hit_not_dup_ca_not_match.store(0, std::memory_order_relaxed);

      _n_total_bytes_written_to_ssd.store(0, std::memory_order_relaxed);
      _n_metadata_bytes_written_to_ssd.store(0, std::memory_order_relaxed);
      _n_metadata_bytes_read_from_ssd.store(0, std::memory_order_relaxed);
      _n_metadata_logical_bytes_read.store(0, std::memory_order_relaxed);
      _n_metadata_logical_bytes_written.store(0, std::memory_order_relaxed);
      _n_data_bytes_written_to_ssd.store(0, std::memory_order_relaxed);
      _n_pure_data_bytes_written_to_ssd.store(0, std::memory_order_relaxed);
      _n_data_bytes_read_from_ssd.store(0, std::memory_order_relaxed);
      _n_bytes_written_to_hdd.store(0, std::memory_order_relaxed);
      _n_bytes_read_from_hdd.store(0, std::memory_order_relaxed);
      _n_dedup_processed_input_bytes.store(0, std::memory_order_relaxed);
      _n_dedup_processed_output_bytes.store(0, std::memory_order_relaxed);
      _n_compress_processed_input_bytes.store(0, std::memory_order_relaxed);
      _n_compress_processed_output_bytes.store(0, std::memory_order_relaxed);
      _n_compress_bypass_bytes.store(0, std::memory_order_relaxed);
      _n_bytes_written_to_write_buffer.store(0, std::memory_order_relaxed);
      _n_bytes_read_from_write_buffer.store(0, std::memory_order_relaxed);

#define _(str) \
      _time_elapsed_##str = 0;
      _(compression);
      _(decompression);
      _(fingerprinting);
      _(dedup);
      _(lookup);
      _(update_index);
      _(io_ssd);
      _(io_ssd_read);
      _(io_ssd_write);
      _(io_hdd);
      _(io_hdd_read);
      _(io_hdd_write);
      _(debug);
#undef _

#define _(str) \
      _time_elapsed_##str = 0;
      LOOKUP_BREAKDOWN_FIELDS(_);
#undef _

#define _(str) \
      _time_elapsed_##str = 0;
      _(lookup_io_ssd_write_data);
      _(lookup_io_ssd_write_metadata);
      _(lookup_io_ssd_write_flush);
      _(lookup_io_hdd_write_data);
      _(lookup_io_hdd_write_flush);
#undef _

#define _(str) \
      _time_elapsed_##str = 0;
      LOOKUP_UPDATE_SUBFIELDS(_);
#undef _
      _time_elapsed_total = 0;
      set_request_path(false);
    }
  private:
      static bool &request_path_tls() {
        static thread_local bool in_request_path = false;
        return in_request_path;
      }
      Stats() {
        reset();
      }
  };
}

#undef LOOKUP_BREAKDOWN_FIELDS
#undef LOOKUP_UPDATE_SUBFIELDS

#endif

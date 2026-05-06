#ifndef __BASELINE_INDEX_H__
#define __BASELINE_INDEX_H__

#include <cstdint>
#include <list>
#include <unordered_map>
#include <vector>

namespace cache {

class BaselineIndex {
 public:
  BaselineIndex();

  void init(uint64_t capacity_chunks);
  bool lookup(uint64_t addr, uint64_t &slot_id);
  void insert_or_update(uint64_t addr, uint64_t &slot_id, bool &evicted, uint64_t &evicted_addr);
  void touch(uint64_t addr);
  void erase(uint64_t addr);
  void clear();
  uint64_t capacity() const { return capacity_; }

 private:
  struct Entry {
    uint64_t slot_id;
    std::list<uint64_t>::iterator lru_it;
  };

  uint64_t capacity_;
  std::unordered_map<uint64_t, Entry> map_;
  std::list<uint64_t> lru_;
  std::vector<uint64_t> free_slots_;
};

} // namespace cache

#endif // __BASELINE_INDEX_H__

#include "baseline/baseline_index.h"

namespace cache {

BaselineIndex::BaselineIndex() : capacity_(0) {}

void BaselineIndex::init(uint64_t capacity_chunks)
{
  capacity_ = capacity_chunks;
  map_.clear();
  lru_.clear();
  free_slots_.clear();
  free_slots_.reserve(capacity_);
  for (uint64_t i = 0; i < capacity_; ++i) {
    free_slots_.push_back(i);
  }
}

bool BaselineIndex::lookup(uint64_t addr, uint64_t &slot_id)
{
  auto it = map_.find(addr);
  if (it == map_.end()) {
    return false;
  }
  slot_id = it->second.slot_id;
  return true;
}

void BaselineIndex::touch(uint64_t addr)
{
  auto it = map_.find(addr);
  if (it == map_.end()) {
    return;
  }
  lru_.erase(it->second.lru_it);
  lru_.push_front(addr);
  it->second.lru_it = lru_.begin();
}

void BaselineIndex::insert_or_update(uint64_t addr, uint64_t &slot_id, bool &evicted, uint64_t &evicted_addr)
{
  evicted = false;
  evicted_addr = 0;

  auto it = map_.find(addr);
  if (it != map_.end()) {
    slot_id = it->second.slot_id;
    touch(addr);
    return;
  }

  if (capacity_ == 0) {
    slot_id = 0;
    return;
  }

  if (!free_slots_.empty()) {
    slot_id = free_slots_.back();
    free_slots_.pop_back();
  } else {
    uint64_t victim_addr = lru_.back();
    lru_.pop_back();
    auto vit = map_.find(victim_addr);
    slot_id = vit->second.slot_id;
    map_.erase(vit);
    evicted = true;
    evicted_addr = victim_addr;
  }

  lru_.push_front(addr);
  map_[addr] = Entry{slot_id, lru_.begin()};
}

void BaselineIndex::erase(uint64_t addr)
{
  auto it = map_.find(addr);
  if (it == map_.end()) {
    return;
  }
  lru_.erase(it->second.lru_it);
  free_slots_.push_back(it->second.slot_id);
  map_.erase(it);
}

void BaselineIndex::clear()
{
  init(capacity_);
}

} // namespace cache

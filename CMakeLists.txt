cmake_minimum_required (VERSION 3.14)
project (AustereCache)
 
set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_FLAGS_RELEASE "-O3 -march=native")

option(BL "Enable baseline mode" OFF)
option(BLDC "Enable BL-DC mode" OFF)
option(DLRU "Enable CacheDedup D-LRU mode" OFF)
option(DARC "Enable CacheDedup D-ARC mode" OFF)
option(CDARC "Enable CacheDedup CD-ARC mode" OFF)
option(BUCKETDLRU "Enable CacheDedup Bucket D-LRU mode" OFF)
option(ACDC "Enable AustereCache ACDC mode" OFF)

set(AUSTERE_LAST_MODE "" CACHE STRING "Internal: previously selected cache mode")
mark_as_advanced(AUSTERE_LAST_MODE)

set(_austere_modes BL BLDC DLRU DARC CDARC BUCKETDLRU ACDC)
set(_enabled_modes "")
foreach(_mode IN LISTS _austere_modes)
  if(${_mode})
    list(APPEND _enabled_modes "${_mode}")
  endif()
endforeach()

list(LENGTH _enabled_modes _enabled_modes_count)
set(AUSTERE_SELECTED_MODE "")
if(_enabled_modes_count EQUAL 0)
  # Keep historical default behavior: no explicit mode means ACDC.
  set(AUSTERE_SELECTED_MODE "ACDC")
elseif(_enabled_modes_count EQUAL 1)
  list(GET _enabled_modes 0 AUSTERE_SELECTED_MODE)
else()
  # Support mode switching without clearing build/: if exactly one enabled mode
  # differs from last selected mode, treat it as the newly requested mode.
  set(_switch_candidates "")
  foreach(_mode IN LISTS _enabled_modes)
    if(NOT _mode STREQUAL "${AUSTERE_LAST_MODE}")
      list(APPEND _switch_candidates "${_mode}")
    endif()
  endforeach()

  list(LENGTH _switch_candidates _switch_candidates_count)
  if(_switch_candidates_count EQUAL 1)
    list(GET _switch_candidates 0 AUSTERE_SELECTED_MODE)
  else()
    message(FATAL_ERROR
      "Ambiguous cache mode selection from cache flags: ${_enabled_modes}. "
      "Please enable exactly one mode with -D<MODE>=1 "
      "(BL, BLDC, DLRU, DARC, CDARC, BUCKETDLRU, ACDC).")
  endif()
endif()

# Canonicalize cache flags so the current build dir always has one active mode.
foreach(_mode IN LISTS _austere_modes)
  if(_mode STREQUAL "${AUSTERE_SELECTED_MODE}")
    set(${_mode} ON CACHE BOOL "Enable ${_mode} mode" FORCE)
  else()
    set(${_mode} OFF CACHE BOOL "Enable ${_mode} mode" FORCE)
  endif()
endforeach()
set(AUSTERE_LAST_MODE "${AUSTERE_SELECTED_MODE}" CACHE STRING "Internal: previously selected cache mode" FORCE)
message(STATUS "Selected cache mode: ${AUSTERE_SELECTED_MODE}")

# add the binary tree to the search path for include files
# so that we will find TutorialConfig.h
include_directories(include)
include_directories(src)

list(APPEND CacheLibSources
        src/metadata/bucket.cc
        src/metadata/index.cc
        src/metadata/meta_verification.cc
        src/metadata/meta_journal.cc
        src/metadata/cachededup/common.cc

        src/chunking/chunk_module.cc

        src/deduplication/deduplication_module.cc

        src/compression/compression_module.cc

        src/austere_cache/austere_cache.cc

        src/io/device/device.cc
        src/io/io_module.cc

        src/manage/dirtylist.cc

        src/utils/xxhash.c
        src/metadata/reference_counter.cc
        src/metadata/cachededup/dlru_lbaindex.cc
        src/metadata/cachededup/dlru_fpindex.cc
        src/metadata/cachededup/darc_lbaindex.cc
        src/metadata/cachededup/darc_fpindex.cc
        src/metadata/cachededup/bucketdlru_lbaindex.cc
        src/metadata/cachededup/bucketdlru_fpindex.cc
        src/metadata/cache_policies/lru.cc
        src/metadata/cache_policies/bucket_aware_lru.cc
        src/metadata/cache_policies/least_reference_count.cc
        src/metadata/cache_policies/cache_policy.cc
        )

if (BL)
  add_definitions(-DBL)
  list(APPEND CacheLibSources src/austere_cache/austere_cache_baseline.cc
                               src/baseline/baseline_cache.cc
                               src/baseline/baseline_index.cc
                               src/manage/dirtylist_baseline.cc)
elseif (BLDC)
  add_definitions(-DBLDC)
  list(APPEND CacheLibSources src/metadata/metadata_module_bldc.cc
                                src/austere_cache/austere_cache_bldc.cc
                                src/manage/manage_module_bldc.cc
                                src/manage/dirtylist_bldc.cc
                                src/metadata/bldc/source_index.cc
                                src/metadata/bldc/cache_index.cc)
elseif (DLRU)
  add_definitions(-DCACHE_DEDUP)
  add_definitions(-DDLRU)
  list(APPEND CacheLibSources src/metadata/metadata_module_dlru.cc src/austere_cache/austere_cache_no_compression.cc src/manage/manage_module.cc src/manage/dirtylist_cachededup.cc)
elseif (DARC)
  add_definitions(-DCACHE_DEDUP)
  add_definitions(-DDARC)
  list(APPEND CacheLibSources src/metadata/metadata_module_darc.cc src/austere_cache/austere_cache_no_compression.cc src/manage/manage_module.cc src/manage/dirtylist_cachededup.cc)
elseif (CDARC)
  add_definitions(-DCACHE_DEDUP)
  add_definitions(-DCDARC)
  list(APPEND CacheLibSources src/metadata/metadata_module_cdarc.cc src/austere_cache/austere_cache_compression.cc src/manage/manage_module.cc src/metadata/cachededup/cdarc_fpindex.cc src/manage/dirtylist_cdarc.cc)
elseif (BUCKETDLRU)
  add_definitions(-DCACHE_DEDUP)
  add_definitions(-DBUCKETDLRU)
  list(APPEND CacheLibSources src/metadata/metadata_module_bucket_dlru.cc src/austere_cache/austere_cache_no_compression.cc src/manage/manage_module.cc src/manage/dirtylist_cachededup.cc)
else ()
  add_definitions(-DACDC)
  list(APPEND CacheLibSources src/metadata/metadata_module.cc src/austere_cache/austere_cache_compression.cc src/manage/manage_module.cc src/manage/dirtylist_austerecache.cc)
endif()

add_library(cache ${CacheLibSources})

include_directories(${CMAKE_SOURCE_DIR}/third_party/lz4-1.9.1/lib)
link_directories(${CMAKE_SOURCE_DIR}/third_party/lz4-1.9.1/lib)
include_directories(${CMAKE_SOURCE_DIR}/third_party/isa-l_crypto/include)
link_directories(${CMAKE_SOURCE_DIR}/third_party/isa-l_crypto/lib)

target_link_libraries(cache lz4 pthread isal_crypto)

################################
# Micro Benchmarks
################################
add_executable(run src/benchmark/run.cc src/utils/cJSON.c)
target_link_libraries(run cache)

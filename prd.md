**Austere Baseline Cache PRD**

**概述**
baseline 模式：SSD 作为 HDD 的最简单块缓存，不启用 ACDC / D-LRU / D-ARC / CD-ARC，不做重删与压缩。baseline 同时支持真实与模拟 IO，均由 `fakeIO` 控制；`directIO` 仅决定是否使用 `O_DIRECT`。统计口径只保留 `lookup`、`io_ssd`、`io_hdd`，并新增 `other` 补足总耗时。

**目标**
1. 提供可复现实验的最小化 SSD 缓存实现，固定 32KB 块。
2. 默认 write-through，并保留可扩展的策略接口。
3. 以 `BASELINE` 构建开关集成，完全不影响现有模式。
4. 输出简洁且一致的耗时与命中统计。

**非目标**
1. 不实现重删、压缩或任何元数据索引结构。
2. 不引入额外的模拟逻辑，真实/模拟仅由 `fakeIO` 控制。
3. 不支持多线程数据路径。

**配置与约束**
配置文件格式必须与 `conf/example_comp.json` 完全一致，baseline 使用 `conf/example_baseline.json`。
1. `config.chunkSize=32768`，`config.subchunkSize=32768`，两者必须相等。
2. `config.cacheMode="WriteThrough"`，默认写穿透。
3. `config.weuSize=0`。
4. `config.syntheticCompression=0`，`config.compactCachePolicy=0`，`config.sketchBasedReferenceCounter=0`。
5. `config.fakeIO=0` 表示真实设备 IO，`config.fakeIO=1` 表示模拟 IO。
6. `config.directIO=0` 或 `1`，仅决定是否启用 `O_DIRECT`。
7. `config.multiThreading=0` 且 `config.nThreads=1`，baseline 强制单线程。
8. `config.cacheDeviceSize >= config.chunkSize`，否则视为无缓存。
9. baseline 不依赖分桶相关字段（`nSlotsPerLbaBucket`、`nBitsPerLbaSignature`、`nSlotsPerFpBucket`、`nBitsPerFpSignature`、`lbaAmplifier`），可为 0。

**校验与失败策略**
1. 若 `chunkSize != subchunkSize`，启动即失败并输出明确错误。
2. 所有读写请求必须满足地址对齐 `chunkSize` 且长度等于 `chunkSize`。只要 trace 中出现不满足该条件的请求，立即失败退出并提示预处理 trace。
3. 若 `directIO=1` 且请求未满足 512B 对齐（地址或长度），立即失败退出，不允许自动降级。
4. 若 `cacheDeviceSize < chunkSize`，baseline 禁用缓存，所有请求直达 HDD。
5. 若 `multiThreading=1` 或 `nThreads != 1`，baseline 立即失败并提示不支持。

**运行行为**
读请求：
1. 执行 `lookup`。
2. 命中：从 SSD 读取。
3. 未命中：从 HDD 读取，再写入 SSD 回填。

写请求（write-through + write-allocate）：
1. 执行 `lookup`。
2. 始终写 HDD。
3. 写 SSD，必要时分配槽位并驱逐 LRU。

**缓存映射与 LRU**
1. 缓存容量 `capacity = floor(cacheDeviceSize / chunkSize)`，尾部空间不使用。
2. 槽位范围 `[0, capacity-1]`，SSD 偏移 `slot_id * chunkSize`。
3. BaselineIndex 仅维护内存哈希与 LRU，不写入任何 SSD 元数据。
4. 新写入优先使用空闲槽位，空槽耗尽后按严格 LRU 驱逐。
5. LRU 在读命中、写命中、插入时都必须更新。
6. write-through 模式下驱逐不触发额外写回。

**统计口径**
1. 读命中/未命中复用 `_n_read_hit` 与 `_n_read_not_hit`，仅统计已通过对齐校验的读请求。
2. `lookup` 仅统计 BaselineIndex 查找、更新、驱逐时间。
3. `io_ssd` 与 `io_hdd` 继续由 `IOModule` 统计。
4. `other = total_elapsed - (lookup + io_ssd + io_hdd)`，若为负则置 0。
5. `total_elapsed` 由 `src/benchmark/run.cc` 统计并写入 `Stats`，必须发生在 `AustereCache` 析构前。

**总耗时处理**
1. `total_elapsed` 由 `PERF_FUNCTION` 得到。
2. 新增 `Stats::set_total_elapsed(uint64_t)` 记录总耗时。
3. 在 `work` 结束后调用 `Stats::set_total_elapsed(elapsed)`，确保 `Stats::dump()` 输出 `other`。

**构建与模式**
1. 新增构建开关 `-DBASELINE=1`。
2. `BASELINE` 模式下只编译 baseline 相关实现，不启用 ACDC / DLRU / DARC / CDARC。
3. Baseline 复用 `IOModule`、`ChunkModule`、`Stats` 基础设施。

**文件变更清单（新增/修改/删除）**
1. 新增 `src/baseline/baseline_cache.h`：声明 `BaselineCache`，公开接口 `init(uint64_t, uint32_t)`、`set_write_mode(CacheModeEnum)`、`read(uint64_t, void*, uint32_t)`、`write(uint64_t, void*, uint32_t)`，默认 write-through。
2. 新增 `src/baseline/baseline_cache.cc`：实现 baseline 读写路径，负责 `lookup` 计时与 `_n_read_hit/_n_read_not_hit` 统计，所有 IO 通过 `IOModule`。
3. 新增 `src/baseline/baseline_index.h`：声明 `BaselineIndex`，提供 `init(capacity)`、`lookup(addr, slot_id)`、`insert_or_update(addr, slot_id, evicted, evicted_addr)`、`touch(addr)`、`erase(addr)`、`clear()`。
4. 新增 `src/baseline/baseline_index.cc`：实现内存哈希 + LRU + 空闲槽管理，LRU 驱逐仅在满容量插入时发生。
5. 新增 `src/austere_cache/austere_cache_baseline.cc`：实现 baseline 的 `internalRead/internalWrite`，只调用 `BaselineCache`。
6. 修改 `src/austere_cache/austere_cache.cc`：当 `BASELINE` 定义时路由到 baseline 实现，其余模式不变。
7. 修改 `src/benchmark/run.cc`：新增配置与对齐校验；在 `work` 结束后调用 `Stats::set_total_elapsed(elapsed)`。
8. 修改 `src/common/stats.h`：新增 `set_total_elapsed(uint64_t)` 与 `_time_elapsed_other`，在 `dump()` 输出 `other`。
9. 修改 `src/io/io_module.cc`：`BASELINE` 下缓存设备大小仅使用 `cacheDeviceSize`，不追加元数据区域。
10. 修改 `CMakeLists.txt`：加入 `BASELINE` 分支与新增源文件列表，避免与其他模式宏冲突。
11. 新增 `conf/example_baseline.json`：基线运行配置，格式与 `conf/example_comp.json` 完全一致。
12. 修改 `prd.md`：本文件为最终实现依据。
13. 删除项：无。

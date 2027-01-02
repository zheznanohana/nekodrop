// SPDX-License-Identifier: GPL-2.0-only
/* Exact physical-alignment AWE DMA pool (< 4 GiB / < 64 GiB) for WCN7850.
 * Unlike radiocommon::DmaPool (whose align cap is 4 KiB and therefore forces
 * blind +60 KiB over-allocation for 64 KiB-aligned segments), this pool scans
 * sorted PFNs directly for naturally aligned contiguous runs with zero waste
 * and supports returning tentative allocations on `target_mem_delayed` retries. */
#pragma once

#include "qca_bringup.h"
#include "qca_mem_plan.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace qca {

struct DmaScanStats {
  // Cumulative work and concurrently locked memory are independent limits.
  static constexpr uint64_t kLargePageWindowBytes = 128ull << 20;
  // Large-page LIFO recovery and the 4 KiB fallback share the same hard cap.
  static constexpr uint64_t kMaxLockedBytes = 512ull << 20;
  static constexpr uint64_t kBasePageWindowBytes = kMaxLockedBytes;
  uint64_t budget_bytes = 0;
  uint64_t reserve_bytes = 0;
  uint64_t min_available = 0;
  size_t acquired = 0; // in 4 KiB pages, cumulative across both paths
  size_t released = 0;
  size_t peak_pages = 0;
  size_t large_batches = 0;
  size_t high_blocks = 0;
  size_t small_batches = 0;
  bool recycled_large = false;
  bool recycled_small = false;
  bool release_failed = false;

  size_t held_pages() const { return acquired - released; }
  void record_acquisition(size_t pages);
};

struct AlignedPoolStats {
  bool backed_by_large_pages = false;
  size_t pages_locked = 0;
  size_t longest_run_pages = 0;
  size_t runs_512k_4k_aligned = 0;
  size_t runs_512k_64k_aligned = 0;
  size_t runs_512k_512k_aligned = 0;
  size_t runs_256k_64k_aligned = 0;
  size_t runs_64k_aligned = 0;
  size_t top_runs_pages[4] = {};
};

// The allocator and --probe-dma use the same bounded sweep. On success
// the caller owns only the returned low blocks, including a partial result.
DmaScanStats begin_dma_scan();
bool scan_large_blocks(size_t want_blocks, uint64_t below, std::vector<uintptr_t> &low,
                       DmaScanStats &scan);
bool free_large_block_pfns(const uintptr_t *bases, size_t block_count, DmaScanStats &scan);

/* Pure helpers exposed for offline unit tests (zero SeLockMemoryPrivilege dependency). */
void expand_large_block_pfns(const uintptr_t *bases, size_t block_count, size_t pages_per_large,
                             std::vector<uintptr_t> &out);
uint64_t compute_os_reserve_bytes(uint64_t avail_bytes, bool large_sweep);
size_t compute_large_sweep_passes(uint64_t avail_bytes, uint64_t reserve_bytes,
                                  size_t batch_blocks, size_t large_bytes);
std::vector<std::pair<size_t, size_t>>
collect_unused_page_runs(const std::vector<uintptr_t> &frames, const std::vector<uint8_t> &used);

class AlignedDmaPool final : public IDmaHost, public IContigAllocator {
public:
  AlignedDmaPool() = default;
  ~AlignedDmaPool() override;
  AlignedDmaPool(const AlignedDmaPool &) = delete;
  AlignedDmaPool &operator=(const AlignedDmaPool &) = delete;

  static constexpr size_t kPageBytes = 4096u;
  static constexpr size_t kLargeBytes = 2u * 1024u * 1024u;
  static constexpr size_t kPagesPerLarge = kLargeBytes / kPageBytes; /* 512 */

  bool init(size_t max_pages, size_t min_pages, uint64_t below, std::string &error);
  void reset();
  AlignedPoolStats stats() const;
  const DmaScanStats &scan() const { return _scan; }
  bool release_failed() const { return _scan.release_failed; }

  /* IDmaHost */
  bool alloc(size_t bytes, size_t align, uint64_t dma_limit, DmaRegion &out) override;
  void free(const DmaRegion &reg) override;
  size_t trim_unused() override;
  void barrier() override;

  /* IContigAllocator (tracks allocations in a tentative transaction until commit) */
  bool alloc(size_t bytes, size_t align, uint64_t &pa_out) override;
  void release_all() override;
  void commit_allocations();

private:
  struct Span {
    size_t start_idx = 0;
    size_t page_count = 0;
  };

  bool alloc_internal(size_t bytes, size_t align, uint64_t dma_limit, bool track_tentative,
                      DmaRegion &out);

  DmaScanStats _scan{};
  bool _is_large_blocks = false;
  uint8_t *_view = nullptr;
  std::vector<uintptr_t> _frames;
  std::vector<uint8_t> _used;
  std::vector<Span> _tentative;
};

} // namespace qca

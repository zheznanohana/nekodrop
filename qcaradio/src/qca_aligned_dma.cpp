// SPDX-License-Identifier: GPL-2.0-only
#include "qca_aligned_dma.h"

#include "dma.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <cstdio>
#include <unordered_set>

namespace qca {

namespace {

static_assert(sizeof(uintptr_t) == sizeof(ULONG_PTR), "PFN width mismatch");
constexpr size_t kMaxScanCalls = 2048u;

// On a partial free the API reports a count, not which PFNs were released.
// Quarantine the entire ambiguous batch until process exit. Never resubmit it.
bool free_4k_pfns(const ULONG_PTR *pfns, size_t count, DmaScanStats &scan) {
  for (size_t off = 0; off < count;) {
    const size_t chunk = (std::min)(count - off, size_t{65536u});
    ULONG_PTR n = chunk;
    const BOOL ok = FreeUserPhysicalPages(GetCurrentProcess(), &n,
                                           const_cast<ULONG_PTR *>(pfns + off));
    // A failing call that leaves the input value unchanged confirms nothing.
    if (n < chunk || (ok && n == chunk)) scan.released += n;
    if (!ok || n != chunk) {
      const DWORD gle = ok ? ERROR_PARTIAL_COPY : GetLastError();
      std::fprintf(stderr, "radio: AWE release failed: returned=%zu/%zu gle=%lu, stopping\n",
                   static_cast<size_t>(n), chunk, gle);
      scan.release_failed = true;
      return false;
    }
    off += chunk;
  }
  return true;
}

} // namespace

/* Windows 11 AllocateUserPhysicalPages2(..., MEM_EXTENDED_PARAMETER_NONPAGED_LARGE)
 * returns one base PFN per 2 MiB block, while FreeUserPhysicalPages ALWAYS frees
 * individual 4 KiB PFNs: passing the raw base PFN array returns TRUE/n_out==n_in
 * while freeing only base+0 (4 KiB) and silently leaking 511/512 pages (2044 KiB)
 * per block until process exit. Expand every block into all 512 4 KiB PFNs in
 * bounded chunks before freeing. */
bool free_large_block_pfns(const uintptr_t *bases, size_t block_count, DmaScanStats &scan) {
  constexpr size_t kChunkBlocks = 128u; /* 128 * 512 = 65536 PFNs = 512 KiB scratch */
  std::vector<uintptr_t> expanded;
  expanded.reserve((std::min)(block_count, kChunkBlocks) * AlignedDmaPool::kPagesPerLarge);
  size_t off = 0;
  while (off < block_count) {
    const size_t take = (std::min)(block_count - off, kChunkBlocks);
    expanded.clear();
    expand_large_block_pfns(reinterpret_cast<const uintptr_t *>(bases + off), take,
                            AlignedDmaPool::kPagesPerLarge, expanded);
    if (!expanded.empty() &&
        !free_4k_pfns(reinterpret_cast<const ULONG_PTR *>(expanded.data()), expanded.size(), scan)) {
      return false;
    }
    off += take;
  }
  return true;
}

void expand_large_block_pfns(const uintptr_t *bases, size_t block_count, size_t pages_per_large,
                             std::vector<uintptr_t> &out) {
  if (!bases || block_count == 0u || pages_per_large == 0u) return;
  out.reserve(out.size() + block_count * pages_per_large);
  for (size_t i = 0; i < block_count; ++i) {
    const uintptr_t base = bases[i];
    if (!base) continue;
    for (size_t k = 0; k < pages_per_large; ++k) {
      out.push_back(base + k);
    }
  }
}

uint64_t compute_os_reserve_bytes(uint64_t avail_bytes, bool large_sweep) {
  if (large_sweep) {
    if (avail_bytes > (8ULL << 30)) return 1024ULL << 20; /* 1 GiB reserve on large-RAM hosts */
    if (avail_bytes > (2ULL << 30)) return 512ULL << 20;
    return 256ULL << 20;
  }
  if (avail_bytes > (4ULL << 30)) return 512ULL << 20;
  return 256ULL << 20;
}

size_t compute_large_sweep_passes(uint64_t avail_bytes, uint64_t reserve_bytes,
                                  size_t batch_blocks, size_t large_bytes) {
  const uint64_t batch_bytes =
      static_cast<uint64_t>(batch_blocks) * static_cast<uint64_t>(large_bytes);
  if (batch_bytes == 0u || avail_bytes <= reserve_bytes) return 0u;
  // Allow the same amount of cumulative scanning with smaller batches.
  // The call limit also bounds the cost of repeatedly receiving short batches.
  const uint64_t last_batch = (avail_bytes - reserve_bytes - 1u) / batch_bytes;
  if (last_batch >= kMaxScanCalls - 5u) return kMaxScanCalls;
  return (std::max)(size_t{40}, static_cast<size_t>(last_batch) + 5u);
}

DmaScanStats begin_dma_scan() {
  DmaScanStats scan{};
  scan.min_available = DmaPool::available_bytes();
  scan.reserve_bytes = compute_os_reserve_bytes(scan.min_available, true);
  if (scan.min_available > scan.reserve_bytes)
    scan.budget_bytes = (std::min)(scan.min_available - scan.reserve_bytes, uint64_t{256} << 30);
  return scan;
}

void DmaScanStats::record_acquisition(size_t pages) {
  acquired += pages;
  peak_pages = (std::max)(peak_pages, held_pages());
  min_available = (std::min)(min_available, DmaPool::available_bytes());
}

namespace {

// The OS may report stale free memory. Subtract everything still held, including
// useful low PFNs from earlier requests, before issuing either kind of request.
// Releasing rejected pages restores window space but never replenishes work.
uint64_t remaining_bytes(DmaScanStats &scan, uint64_t window) {
  window = (std::min)(window, DmaScanStats::kMaxLockedBytes);
  const uint64_t available = DmaPool::available_bytes();
  scan.min_available = (std::min)(scan.min_available, available);
  const uint64_t scanned = scan.acquired * AlignedDmaPool::kPageBytes;
  const uint64_t held = scan.held_pages() * AlignedDmaPool::kPageBytes;
  if (scan.release_failed || available <= scan.reserve_bytes ||
      scanned >= scan.budget_bytes || held >= window) return 0;
  return (std::min)({available - scan.reserve_bytes, scan.budget_bytes - scanned, window - held});
}

// Some allocators return previously freed pages (LIFO, per-CPU, or multi-batch FIFO).
// Sample rejected PFNs until useful pages appear. Ignore their return order.
class RecycledBatch {
public:
  bool repeated(const std::vector<ULONG_PTR> &rejected, bool progressed) {
    if (progressed || rejected.empty()) {
      seen.clear();
      repeats = 0;
      return false;
    }
    size_t overlap = 0;
    for (ULONG_PTR pfn : rejected) {
      if (seen.find(pfn) != seen.end()) ++overlap;
    }
    const size_t denom = (std::min)(rejected.size(), seen.size());
    if (overlap > 0u && overlap * 4u >= denom) {
      ++repeats;
    } else {
      repeats = 0;
    }
    if (seen.size() < 4096u) {
      for (ULONG_PTR pfn : rejected) {
        seen.insert(pfn);
        if (seen.size() >= 4096u) break;
      }
    }
    return repeats >= 2u;
  }

private:
  std::unordered_set<ULONG_PTR> seen;
  unsigned repeats = 0;
};

} // namespace

bool scan_large_blocks(size_t want_blocks, uint64_t below, std::vector<uintptr_t> &low,
                       DmaScanStats &scan) {
  constexpr size_t kLargeBytes = AlignedDmaPool::kLargeBytes;
  constexpr size_t kPagesPerLarge = AlignedDmaPool::kPagesPerLarge;
  constexpr size_t kBatchBlocks = DmaScanStats::kLargePageWindowBytes / kLargeBytes;
  if (!want_blocks || !scan.budget_bytes) return true;
  const ULONG_PTR limit = below ? static_cast<ULONG_PTR>(below / AlignedDmaPool::kPageBytes)
                                : UINTPTR_MAX;
  using Alloc2Fn = BOOL(WINAPI *)(HANDLE, PULONG_PTR, PULONG_PTR, PMEM_EXTENDED_PARAMETER, ULONG);
  auto alloc2 = reinterpret_cast<Alloc2Fn>(
      GetModuleHandleW(L"kernelbase.dll")
          ? GetProcAddress(GetModuleHandleW(L"kernelbase.dll"), "AllocateUserPhysicalPages2")
          : nullptr);
  if (!alloc2 || GetLargePageMinimum() != kLargeBytes) return true;

  MEM_EXTENDED_PARAMETER attr{};
  attr.Type = MemExtendedParameterAttributeFlags;
  attr.ULong64 = MEM_EXTENDED_PARAMETER_NONPAGED_LARGE;
  const size_t target = (std::min)(size_t{32}, want_blocks);
  // Up to target - 1 low blocks can occupy the window while we search.
  // Size the call budget for the smallest remaining batch in that case.
  static_assert(kBatchBlocks >= 32u);
  const size_t max_passes =
      compute_large_sweep_passes(scan.budget_bytes, 0, kBatchBlocks - target + 1u, kLargeBytes);
  std::vector<ULONG_PTR> batch(kBatchBlocks), rejected;
  low.reserve(kBatchBlocks);
  // On release failure, quarantine only the ambiguous PFNs. The separate
  // low list was never submitted for release and can be returned safely.
  auto discard = [&]() {
    if (free_large_block_pfns(rejected.data(), rejected.size(), scan)) return true;
    free_large_block_pfns(low.data(), low.size(), scan);
    low.clear();
    return false;
  };
  RecycledBatch recycle;
  // A short sequence of recycled high blocks can hide usable low ones.
  // Normally release every rejected batch. If the same blocks return twice,
  // retain subsequent rejects only until the shared 512 MiB window fills.
  // Unique high blocks can otherwise consume the entire scan budget, even
  // though low 4 KiB pages are available. Reserve up to one fallback window.
  const uint64_t fallback = (std::min)(scan.budget_bytes / 4u, DmaScanStats::kBasePageWindowBytes);
  const uint64_t large_limit = scan.budget_bytes - fallback;
  size_t ask = kBatchBlocks;
  for (size_t pass = 0; pass < max_passes && low.size() < target; ++pass) {
    const uint64_t window = scan.recycled_large ? DmaScanStats::kMaxLockedBytes
                                                : DmaScanStats::kLargePageWindowBytes;
    const uint64_t scanned = scan.acquired * AlignedDmaPool::kPageBytes;
    if (scanned >= large_limit) break;
    const size_t room = (std::min)(remaining_bytes(scan, window), large_limit - scanned) / kLargeBytes;
    const ULONG_PTR requested = (std::min)(ask, room);
    if (!requested) break;
    ULONG_PTR got = requested;
    if (!alloc2(GetCurrentProcess(), &got, batch.data(), &attr, 1u) || !got) {
      ask = requested / 2u;
      if (!ask) break;
      continue;
    }
    ++scan.large_batches;
    scan.record_acquisition(got * kPagesPerLarge);
    const size_t before = low.size();
    for (size_t j = 0; j < got; ++j) {
      const auto pfn = batch[j];
      if (pfn && pfn < limit && limit - pfn >= kPagesPerLarge) {
        low.push_back(pfn);
      } else {
        rejected.push_back(pfn);
        ++scan.high_blocks;
      }
    }
    if (!scan.recycled_large) {
      scan.recycled_large = recycle.repeated(rejected, low.size() != before);
      if (!discard()) return false;
      rejected.clear();
    }
  }
  if (!discard()) return false;

  /* Only reorder the low blocks already returned by the last batch and earlier batches.
   * Prefer long contiguous runs for WLFW and RX without increasing the final pool cap. */
  if (low.size() > target) {
    rejected.clear();
    std::sort(low.begin(), low.end());
    struct BlockRun {
      size_t start;
      size_t len;
    };
    std::vector<BlockRun> runs;
    runs.reserve(low.size());
    for (size_t i = 0; i < low.size();) {
      size_t j = i + 1u;
      while (j < low.size() &&
             low[j] - low[j - 1u] == kPagesPerLarge) ++j;
      runs.push_back({i, j - i});
      i = j;
    }
    std::sort(runs.begin(), runs.end(), [](const BlockRun &a, const BlockRun &b) {
      return a.len != b.len ? a.len > b.len : a.start < b.start;
    });
    std::vector<ULONG_PTR> selected;
    selected.reserve(target);
    for (const auto &run : runs) {
      for (size_t j = 0; j < run.len; ++j) {
        auto &dest = (selected.size() < target) ? selected : rejected;
        dest.push_back(low[run.start + j]);
      }
    }
    low.swap(selected);
    if (!discard()) return false;
  }
  return true;
}

std::vector<std::pair<size_t, size_t>>
collect_unused_page_runs(const std::vector<uintptr_t> &frames, const std::vector<uint8_t> &used) {
  std::vector<std::pair<size_t, size_t>> runs;
  const size_t n = (std::min)(frames.size(), used.size());
  size_t i = 0;
  while (i < n) {
    if (used[i] || !frames[i]) {
      ++i;
      continue;
    }
    size_t j = i + 1u;
    while (j < n && !used[j] && frames[j]) ++j;
    runs.emplace_back(i, j - i);
    i = j;
  }
  return runs;
}

AlignedDmaPool::~AlignedDmaPool() { reset(); }

void AlignedDmaPool::reset() {
  if (_view) {
    if (!_frames.empty()) {
      if (!MapUserPhysicalPages(_view, _frames.size(), nullptr)) _scan.release_failed = true;
    }
    if (!VirtualFree(_view, 0, MEM_RELEASE)) _scan.release_failed = true;
    _view = nullptr;
  }
  /* `_frames` always holds expanded individual 4 KiB PFNs (for both 2M-large and 4K-scan
   * modes). Never retry an ambiguous release from trim_unused(). */
  std::vector<ULONG_PTR> held;
  held.reserve(_frames.size());
  for (uintptr_t f : _frames) {
    if (f) held.push_back(static_cast<ULONG_PTR>(f));
  }
  if (!held.empty()) {
    free_4k_pfns(held.data(), held.size(), _scan);
  }
  _frames.clear();
  _used.clear();
  _tentative.clear();
  _is_large_blocks = false;
}

bool AlignedDmaPool::init(size_t max_pages, size_t min_pages, uint64_t below, std::string &error) {
  reset();
  if (release_failed()) {
    error = "AWE release failed previously, restart required";
    return false;
  }
  _scan = {};
  if (!enable_lock_memory_privilege()) {
    error = "SeLockMemoryPrivilege is not available: run as SYSTEM, or elevated with "
            "'Lock pages in memory' granted";
    return false;
  }

  const ULONG_PTR limit_pfn = below ? static_cast<ULONG_PTR>(below / kPageBytes) : UINTPTR_MAX;
  _scan = begin_dma_scan();
  if (!min_pages || min_pages > max_pages ||
      min_pages > DmaScanStats::kBasePageWindowBytes / kPageBytes ||
      _scan.budget_bytes / kPageBytes < min_pages) {
    error = "insufficient or unknown available RAM for bounded AWE scan";
    return false;
  }
  auto release_error = [&]() {
    error = "AWE page release failed, restart required";
    return false;
  };

  size_t low_2m_found = 0u;
  if (max_pages >= kPagesPerLarge) {
    const size_t min_blocks =
        (std::max)(size_t{12}, (min_pages + kPagesPerLarge - 1u) / kPagesPerLarge);
    std::vector<ULONG_PTR> low_blk;
    if (!scan_large_blocks(max_pages / kPagesPerLarge, below, low_blk, _scan))
      return release_error();
    low_2m_found = low_blk.size();
    if (low_blk.size() >= min_blocks) {
      std::sort(low_blk.begin(), low_blk.end());
      _is_large_blocks = true;
      expand_large_block_pfns(reinterpret_cast<const uintptr_t *>(low_blk.data()), low_blk.size(),
                              kPagesPerLarge, _frames);
      _used.assign(_frames.size(), 0u);
      _view = static_cast<uint8_t *>(
          VirtualAlloc(nullptr, _frames.size() * kPageBytes, MEM_RESERVE | MEM_PHYSICAL,
                       PAGE_READWRITE));
      if (!_view || !MapUserPhysicalPages(_view, _frames.size(),
                                          reinterpret_cast<PULONG_PTR>(_frames.data()))) {
        const DWORD gle = GetLastError();
        reset();
        error = "mapping 2 MiB-backed AlignedDmaPool failed (" + std::to_string(gle) + ")";
        return false;
      }
      return true;
    }
    if (!low_blk.empty()) {
      if (!free_large_block_pfns(low_blk.data(), low_blk.size(), _scan)) return release_error();
      low_blk.clear();
    }
  }

  constexpr size_t kMaxBatch = 65536u; /* 256 MiB */
  constexpr size_t kMinBatch = 1024u;  /* 4 MiB */

  constexpr size_t kBasePageLimit = DmaScanStats::kBasePageWindowBytes / kPageBytes;
  const size_t target = (std::min)(max_pages, kBasePageLimit);
  std::vector<ULONG_PTR> low, rejected, batch(kMaxBatch);
  low.reserve(target);
  RecycledBatch recycle;
  auto discard = [&]() {
    if (!free_4k_pfns(rejected.data(), rejected.size(), _scan)) {
      // Release only the disjoint low list if the rejected batch is ambiguous.
      free_4k_pfns(low.data(), low.size(), _scan);
      return release_error();
    }
    rejected.clear();
    return true;
  };
  size_t ask = kMaxBatch;
  for (size_t pass = 0; pass < kMaxScanCalls && low.size() < target; ++pass) {
    const size_t room = remaining_bytes(_scan, DmaScanStats::kBasePageWindowBytes) / kPageBytes;
    ULONG_PTR got = (std::min)(ask, room);
    if (!got) break;
    if (!AllocateUserPhysicalPages(GetCurrentProcess(), &got, batch.data()) || !got) {
      ask = (std::min)(ask, room);
      if (ask <= kMinBatch) break;
      ask /= 2;
      continue;
    }
    ++_scan.small_batches;
    _scan.record_acquisition(got);
    const size_t before = low.size();
    for (ULONG_PTR j = 0; j < got; ++j) {
      if (batch[j] && batch[j] < limit_pfn && low.size() < target) low.push_back(batch[j]);
      else rejected.push_back(batch[j]);
    }
    // A LIFO allocator can keep handing back the same high PFNs. Keep
    // rejects once repetition is confirmed, or if all remaining work fits
    // in the window and there is no budget for a separate detection pass.
    const size_t work_left = _scan.budget_bytes / kPageBytes - _scan.acquired;
    const size_t room_left = kBasePageLimit - _scan.held_pages();
    if (_scan.recycled_small || work_left <= room_left) continue;
    _scan.recycled_small = recycle.repeated(rejected, low.size() != before);
    if (!_scan.recycled_small && !discard()) return false;
  }
  if (!discard()) return false;

  if (low.size() < min_pages) {
    char diag[192];
    std::snprintf(diag, sizeof(diag),
                  " [low2m=%zu b2m=%zu b4k=%zu r2m=%d r4k=%d peak=%zuM cap=%lluM min=%lluM scan=%zuM/%lluM]",
                  low_2m_found, _scan.large_batches, _scan.small_batches,
                  _scan.recycled_large ? 1 : 0, _scan.recycled_small ? 1 : 0,
                  _scan.peak_pages / 256u, DmaScanStats::kMaxLockedBytes >> 20, _scan.min_available >> 20,
                  _scan.acquired / 256u, _scan.budget_bytes >> 20);
    error = "only " + std::to_string(low.size()) + " lockable 4 KiB pages below limit (" +
            std::to_string(min_pages) + " needed)" + diag;
    if (!low.empty()) {
      if (!free_4k_pfns(low.data(), low.size(), _scan)) return release_error();
    }
    return false;
  }

  std::sort(low.begin(), low.end());
  _frames.assign(low.begin(), low.end());
  _used.assign(_frames.size(), 0u);
  _view = static_cast<uint8_t *>(
      VirtualAlloc(nullptr, _frames.size() * kPageBytes, MEM_RESERVE | MEM_PHYSICAL, PAGE_READWRITE));
  if (!_view ||
      !MapUserPhysicalPages(_view, _frames.size(), reinterpret_cast<PULONG_PTR>(_frames.data()))) {
    const DWORD gle = GetLastError();
    reset();
    error = "mapping AlignedDmaPool failed (" + std::to_string(gle) + ")";
    return false;
  }
  return true;
}

AlignedPoolStats AlignedDmaPool::stats() const {
  AlignedPoolStats s;
  s.backed_by_large_pages = _is_large_blocks;
  for (uintptr_t f : _frames) {
    if (f) ++s.pages_locked;
  }
  size_t i = 0;
  while (i < _frames.size()) {
    if (_used[i] || !_frames[i]) {
      ++i;
      continue;
    }
    size_t j = i + 1;
    while (j < _frames.size() && !_used[j] && _frames[j] == _frames[j - 1] + 1u) ++j;
    const size_t run = j - i;
    s.longest_run_pages = (std::max)(s.longest_run_pages, run);
    for (int t = 0; t < 4; ++t) {
      if (run > s.top_runs_pages[t]) {
        for (int m = 3; m > t; --m) s.top_runs_pages[m] = s.top_runs_pages[m - 1];
        s.top_runs_pages[t] = run;
        break;
      }
    }
    /* Count non-overlapping aligned chunks of each size inside this contiguous run. */
    auto count_aligned = [&](size_t need, size_t align_pages) -> size_t {
      size_t cnt = 0;
      size_t k = i;
      while (k + need <= j) {
        if ((_frames[k] & (align_pages - 1u)) == 0u) {
          ++cnt;
          k += need;
        } else {
          ++k;
        }
      }
      return cnt;
    };
    s.runs_512k_4k_aligned += run / 128u;
    s.runs_512k_64k_aligned += count_aligned(128u, 16u);
    s.runs_512k_512k_aligned += count_aligned(128u, 128u);
    s.runs_256k_64k_aligned += count_aligned(64u, 16u);
    s.runs_64k_aligned += count_aligned(16u, 16u);
    i = j;
  }
  return s;
}

bool AlignedDmaPool::alloc_internal(size_t bytes, size_t align, uint64_t dma_limit,
                                    bool track_tentative, DmaRegion &out) {
  if (release_failed() || !_view || !bytes || !align || (align & (align - 1u)) != 0u) return false;
  const size_t need_pages = (bytes + kPageBytes - 1u) / kPageBytes;
  const size_t align_pages = (std::max)(size_t{1}, align / kPageBytes);
  const uintptr_t limit_pfn = dma_limit ? static_cast<uintptr_t>(dma_limit / kPageBytes) : UINTPTR_MAX;

  /* Best-fit scan: pick the smallest contiguous run that holds an aligned `need_pages`
   * span, avoiding slicing big 512 KiB runs for tiny 1–6 page allocations. */
  size_t best_start = SIZE_MAX;
  size_t best_run_len = SIZE_MAX;

  size_t i = 0;
  while (i < _frames.size()) {
    if (_used[i] || !_frames[i]) {
      ++i;
      continue;
    }
    size_t j = i + 1;
    while (j < _frames.size() && !_used[j] && _frames[j] == _frames[j - 1] + 1u) ++j;
    const size_t run_len = j - i;
    if (run_len >= need_pages) {
      size_t k = i;
      while (k + need_pages <= j) {
        const uintptr_t pfn = _frames[k];
        if ((pfn & (align_pages - 1u)) != 0u) {
          const size_t skip = align_pages - (pfn & (align_pages - 1u));
          k += skip;
          continue;
        }
        if (pfn + need_pages <= limit_pfn) {
          if (run_len < best_run_len) {
            best_start = k;
            best_run_len = run_len;
          }
          break;
        }
        break;
      }
    }
    i = j;
  }

  if (best_start == SIZE_MAX) return false;
  for (size_t m = 0; m < need_pages; ++m) _used[best_start + m] = 1u;
  if (track_tentative) _tentative.push_back({best_start, need_pages});

  out.cpu = _view + best_start * kPageBytes;
  out.pa = static_cast<uint64_t>(_frames[best_start]) * kPageBytes;
  out.bytes = bytes;
  std::memset(out.cpu, 0, need_pages * kPageBytes);
  return true;
}

bool AlignedDmaPool::alloc(size_t bytes, size_t align, uint64_t dma_limit, DmaRegion &out) {
  return alloc_internal(bytes, align, dma_limit, false, out);
}

void AlignedDmaPool::free(const DmaRegion &reg) {
  if (!_view || !reg.cpu || !reg.bytes) return;
  if (reg.cpu < _view) return;
  const size_t byte_off = static_cast<size_t>(reg.cpu - _view);
  if ((byte_off % kPageBytes) != 0u) return;
  const size_t start_idx = byte_off / kPageBytes;
  const size_t page_count = (reg.bytes + kPageBytes - 1u) / kPageBytes;
  if (start_idx + page_count > _used.size()) return;
  for (size_t m = 0; m < page_count; ++m) _used[start_idx + m] = 0u;
  _tentative.erase(
      std::remove_if(_tentative.begin(), _tentative.end(),
                     [&](const Span &sp) {
                       return sp.start_idx == start_idx && sp.page_count == page_count;
                     }),
      _tentative.end());
}

bool AlignedDmaPool::alloc(size_t bytes, size_t align, uint64_t &pa_out) {
  DmaRegion reg{};
  if (!alloc_internal(bytes, align, 1ULL << 32, true, reg)) return false;
  pa_out = reg.pa;
  return true;
}

void AlignedDmaPool::barrier() { std::atomic_thread_fence(std::memory_order_seq_cst); }

void AlignedDmaPool::release_all() {
  for (const Span &sp : _tentative) {
    for (size_t m = 0; m < sp.page_count; ++m) {
      if (sp.start_idx + m < _used.size()) _used[sp.start_idx + m] = 0u;
    }
  }
  _tentative.clear();
}

void AlignedDmaPool::commit_allocations() { _tentative.clear(); }

size_t AlignedDmaPool::trim_unused() {
  if (release_failed() || !_view || _frames.empty()) return 0u;
  const size_t before = _scan.released;
  for (const auto &[start, count] : collect_unused_page_runs(_frames, _used)) {
    if (!MapUserPhysicalPages(_view + start * kPageBytes, count, nullptr)) {
      std::fprintf(stderr, "radio: AWE unmap failed: gle=%lu\n", GetLastError());
      _scan.release_failed = true;
      break;
    }
    auto *frames = _frames.data() + start;
    const bool ok = free_4k_pfns(frames, count, _scan);
    std::fill_n(frames, count, 0u); // never retry an ambiguous partial release
    if (!ok) break;
  }
  return _scan.released - before;
}

} // namespace qca

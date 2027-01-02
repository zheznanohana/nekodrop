// SPDX-License-Identifier: GPL-2.0-only
// Exercise the actual allocator against a deterministic PFN stream, without
// a device, a privilege adjustment or real physical page allocations.
#include "qca_aligned_dma.h"
#include "dma.h"
#include "qca_regs.h"
#include <windows.h>
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <vector>

#ifdef NDEBUG
#error DMA self-test requires assertions
#endif

namespace fake {
constexpr size_t MiB = 1u << 20;
constexpr size_t GiB = 1024ull * MiB;
constexpr size_t page = 4096u;
constexpr size_t boundary = qca::kDma32Limit / page;

struct Pool {
  static uint64_t available_bytes();
};

struct Model {
  uint64_t available = 44ull * GiB;
  size_t high_prefix = 0;
  size_t acquired = 0, held = 0, peak = 0;
  unsigned large_calls = 0, small_calls = 0;
  bool no_large = false, recycle = false, stale = false, low_base_only = false;
  bool fail_map = false, partial_release = false, pressure = false;
  bool recycle_base_only = false, fail_recycled_release = false;
  std::vector<unsigned char> owned;
} m;

uint64_t Pool::available_bytes() {
  if (m.pressure && m.acquired) return 0;
  return m.available - (m.stale ? 0 : m.held * page);
}

BOOL provide(ULONG_PTR count, PULONG_PTR out, size_t stride) {
  const size_t n = count * stride;
  assert(n && (n + m.held) * page <= 512u * MiB);
  assert((n + m.held) * page <= m.available);
  const size_t pos = m.recycle ? m.held : m.acquired;
  const size_t start = pos < m.high_prefix ? boundary + pos : 4096u + pos - m.high_prefix;
  if (m.owned.size() < start + n) m.owned.resize(start + n);
  for (size_t i = 0; i < n; ++i) {
    assert(!m.owned[start + i]);
    m.owned[start + i] = 1;
    if (i % stride == 0) out[i / stride] = start + i;
  }
  m.acquired += n;
  m.held += n;
  m.peak = (std::max)(m.held, m.peak);
  return TRUE;
}

BOOL WINAPI large(HANDLE, PULONG_PTR count, PULONG_PTR out, PMEM_EXTENDED_PARAMETER p, ULONG len) {
  assert(len == 1u && p->Type == MemExtendedParameterAttributeFlags &&
         p->ULong64 == MEM_EXTENDED_PARAMETER_NONPAGED_LARGE);
  assert(*count <= 64u);
  ++m.large_calls;
  if (m.no_large) return FALSE;
  return provide(*count, out, 512u);
}
BOOL base_pages(HANDLE, PULONG_PTR count, PULONG_PTR out) {
  ++m.small_calls;
  if (m.low_base_only && m.small_calls == 1) m.high_prefix = m.acquired;
  if (m.recycle_base_only && m.small_calls == 1) {
    m.recycle = true;
    m.high_prefix = 256u * MiB / page;
  }
  if (m.fail_recycled_release && m.held) m.partial_release = true;
  return provide(*count, out, 1u);
}
BOOL release(HANDLE, PULONG_PTR count, PULONG_PTR pfns) {
  assert(*count <= m.held);
  const bool fail = m.partial_release;
  if (fail) {
    *count /= 2;
    m.partial_release = false;
    SetLastError(ERROR_PARTIAL_COPY);
  }
  for (size_t i = 0; i < *count; ++i) {
    assert(pfns[i] < m.owned.size() && m.owned[pfns[i]]);
    m.owned[pfns[i]] = 0;
  }
  m.held -= *count;
  return !fail;
}
unsigned char view;
BOOL map(PVOID, ULONG_PTR count, PULONG_PTR pfns) {
  if (pfns && m.fail_map) return FALSE;
  if (pfns) {
    for (size_t i = 0; i < count; ++i) assert(pfns[i] < boundary && m.owned[pfns[i]]);
  }
  return TRUE;
}
BOOL unmap() { return TRUE; }
} // namespace fake

#define DmaPool fake::Pool
#define enable_lock_memory_privilege() true
#define AllocateUserPhysicalPages fake::base_pages
#define FreeUserPhysicalPages fake::release
#define GetModuleHandleW(name) reinterpret_cast<HMODULE>(1)
#define GetProcAddress(module, name) &fake::large
#define GetLargePageMinimum() (2u * 1024u * 1024u)
#define VirtualAlloc(addr, size, flags, prot) (&fake::view)
#define MapUserPhysicalPages fake::map
#define VirtualFree(addr, size, flags) fake::unmap()
#include "qca_aligned_dma.cpp"
#undef VirtualFree
#undef MapUserPhysicalPages
#undef VirtualAlloc
#undef GetLargePageMinimum
#undef GetProcAddress
#undef GetModuleHandleW
#undef FreeUserPhysicalPages
#undef AllocateUserPhysicalPages
#undef enable_lock_memory_privilege
#undef DmaPool

int main() {
  using namespace fake;
  using namespace qca;
  std::string error;
  for (unsigned scenario = 0; scenario < 15; ++scenario) {
    m = {};
    bool expected = false;
    switch (scenario) {
    case 0: // 42 GiB of high PFNs before the first usable 2 MiB block.
    case 1: // Same byte depth with only 4 KiB pages available.
      m.high_prefix = 42ull * GiB / page;
      m.no_large = scenario == 1;
      expected = true;
      break;
    case 2: m.available = 0; break;
    case 3: m.high_prefix = 256u * MiB / page; m.recycle = true; expected = true; break;
    case 4: m.high_prefix = GiB / page; m.recycle = true; break;
    case 5: m.high_prefix = GiB / page; m.pressure = true; break;
    case 6: m.high_prefix = 4ull * GiB / page; m.available = 3ull * GiB; m.stale = true; break;
    case 7: m.fail_map = true; break;
    case 8: m.high_prefix = GiB / page; m.partial_release = true; break;
    case 9: expected = true; break;
    case 10: // A stream of unique high large pages must not starve the 4 KiB fallback.
      m.high_prefix = 4ull * GiB / page;
      m.available = 3ull * GiB;
      m.low_base_only = true;
      expected = true;
      break;
    case 11: m.no_large = true; m.high_prefix = GiB / page; m.partial_release = true; break;
    case 12: // Low base pages sit behind one recycled batch of high pages.
    case 13: // Only one fallback window remains after an all-high large sweep.
    case 14: // Final release fails while disjoint low pages are also held.
      m.no_large = scenario != 13;
      m.high_prefix = 4ull * GiB / page;
      if (scenario == 13) m.available = 3ull * GiB;
      m.recycle_base_only = true;
      m.fail_recycled_release = scenario == 14;
      expected = scenario != 14;
      break;
    }
    AlignedDmaPool pool;
    const bool ok = pool.init(131072u, 4096u, kDma32Limit, error);
    const auto &scan = pool.scan();
    if (ok != expected) std::fprintf(stderr, "DMA case %u: unexpected result %d: %s\n",
                                     scenario, ok, error.c_str());
    assert(ok == expected && scan.acquired == m.acquired && scan.held_pages() == m.held);
    assert(scan.peak_pages == m.peak && scan.acquired * page <= scan.budget_bytes);
    if (scenario == 0 || scenario == 1) {
      assert(m.peak * page == (scenario == 0 ? 128u : 512u) * MiB);
      assert(m.held * page == (scenario == 0 ? 64u : 512u) * MiB);
    }
    if (scenario == 2) assert(!m.large_calls && !m.small_calls);
    if (scenario == 3) assert(scan.recycled_large && !m.small_calls);
    if (scenario == 4) assert(scan.recycled_large && scan.recycled_small);
    if (scenario == 5) assert(m.large_calls == 1 && !m.small_calls);
    if (scenario == 6) assert(scan.acquired * page == scan.budget_bytes);
    if (scenario == 10) assert(m.small_calls && m.held == 512u * MiB / page);
    if (scenario == 12 || scenario == 13) {
      assert(!pool.stats().backed_by_large_pages && m.held == 256u * MiB / page);
      assert(m.peak == 512u * MiB / page);
      if (scenario == 12) assert(scan.recycled_small);
      if (scenario == 13) assert(m.small_calls == 2u);
    }
    const bool partial = scenario == 8 || scenario == 11 || scenario == 14;
    if (partial) {
      // The API reported a count but did not identify the released pages.
      const size_t held = m.held;
      assert(pool.release_failed() && held);
      if (scenario == 14) assert(held == 128u * MiB / page);
      else assert(m.small_calls == (scenario == 8 ? 0u : 1u));
      assert(!pool.init(131072u, 4096u, kDma32Limit, error) && m.held == held);
    }
    if (scenario == 9) {
      const auto held = m.held;
      assert(held && pool.trim_unused() == held && !m.held && !pool.trim_unused());
    }
    pool.reset();
    assert(scan.held_pages() == m.held && (partial || !m.held));
    assert(std::count(m.owned.begin(), m.owned.end(), 1) == static_cast<ptrdiff_t>(m.held));
    std::printf("DMA case %u: peak=%zu MiB, remaining=%zu pages\n", scenario, m.peak * page / MiB, m.held);
  }
  std::puts("qcaradio DMA self-test: 15 scenarios passed");
}

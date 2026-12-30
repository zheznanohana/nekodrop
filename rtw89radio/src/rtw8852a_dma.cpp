// SPDX-License-Identifier: GPL-2.0-only
// RTL8852AE M2: AX PCIe/HAXI DMA, the minimum DMAC/DLE/HFC setup needed for
// FWDL, and WCPU firmware download.  Ported from the Linux rtw89 snapshot in
// research/linux-8852a/linux/; every register block cites its source.
#include "rtw8852a_dma.h"

#include "dma.h"
#include "rtw89_fw.h"
#include "rtw89_proxy.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iomanip>
#include <memory>
#include <sstream>
#include <span>
#include <thread>
#include <utility>
#include <vector>

namespace rtw89::ax {
namespace {

using namespace std::chrono_literals;

constexpr std::uint32_t field(std::uint32_t value, std::uint32_t mask) {
  return (value << std::countr_zero(mask)) & mask;
}

std::string hex32(std::uint32_t value) {
  char text[11]{};
  std::snprintf(text, sizeof(text), "0x%08x", static_cast<unsigned>(value));
  return text;
}

std::uint32_t read_le32(const std::uint8_t* bytes) {
  return static_cast<std::uint32_t>(bytes[0]) |
         (static_cast<std::uint32_t>(bytes[1]) << 8) |
         (static_cast<std::uint32_t>(bytes[2]) << 16) |
         (static_cast<std::uint32_t>(bytes[3]) << 24);
}

// ---------------------------------------------------------------------------
// AX register constants.  All are from pci.h / reg.h / mac.h in the snapshot.
// ---------------------------------------------------------------------------
// System/power, reg.h:21-38,120-130,143-147.
constexpr std::uint32_t kRaxSysPwCtrl = 0x0004;
constexpr std::uint32_t kPsusOffCapcEn = 1u << 14; // reg.h:30
constexpr std::uint32_t kRaxSysClkCtrl = 0x0008;
constexpr std::uint32_t kCpuClkEn = 1u << 14; // reg.h:38
constexpr std::uint32_t kRaxSysSdioCtrl = 0x0070;
constexpr std::uint32_t kPcieDisWlsusAftPdn = 1u << 14; // reg.h:122
constexpr std::uint32_t kPcieDisL2CtrlLdoHci = 1u << 15; // reg.h:121
constexpr std::uint32_t kRaxHciOptCtrl = 0x0074;
constexpr std::uint32_t kWakeCtrl = 1u << 5; // reg.h:130
constexpr std::uint8_t kChipCbv = 1; // core.h rtw89_chip_ver: CAV=0, CBV=1
constexpr std::uint32_t kRaxPlatformEnable = 0x0088;
constexpr std::uint32_t kPlatformEnable = 1u << 0; // reg.h:147
constexpr std::uint32_t kWcpuEnable = 1u << 1;     // reg.h:146

// PCIe/HAXI, pci.h:673-772,895-900,938-955.
constexpr std::uint32_t kRaxPcieInitCfg1 = 0x1000;
constexpr std::uint32_t kRdxKeeperRx = 1u << 23;   // B_AX_PCIE_RXRST_KEEP_REG
constexpr std::uint32_t kRdxKeeperTx = 1u << 22;   // B_AX_PCIE_TXRST_KEEP_REG
constexpr std::uint32_t kRxbdModeSep = 1u << 18;
constexpr std::uint32_t kMaxRxDmaMask = 0x7u << 14;
constexpr std::uint32_t kRxHciEnable = 1u << 13;
constexpr std::uint32_t kLatencyControl = 1u << 12;
constexpr std::uint32_t kTxHciEnable = 1u << 11;
constexpr std::uint32_t kMaxTxDmaMask = 0x7u << 8;
constexpr std::uint32_t kTxTruncMode = 1u << 5;
constexpr std::uint32_t kRxTruncMode = 1u << 4;
constexpr std::uint32_t kRstBdram = 1u << 3;
constexpr std::uint32_t kDisRxdmaPrefetch = 1u << 2;
constexpr std::uint32_t kStopAxiMaster = 1u << 17; // reg.h:367
constexpr std::uint32_t kRaxPcieInitCfg2 = 0x1004;
constexpr std::uint32_t kWdItvlIdleMask = 0xfu << 24;
constexpr std::uint32_t kWdItvlActMask = 0xfu << 16;
constexpr std::uint32_t kRaxPciePsCtrl = 0x1008;
constexpr std::uint32_t kL1OffPwrOffEn = 1u << 5;
constexpr std::uint32_t kRaxPcieDmaStop1 = 0x1010;
constexpr std::uint32_t kStopRxq = 1u << 0;
constexpr std::uint32_t kStopRpq = 1u << 1;
constexpr std::uint32_t kStopCh12 = 1u << 18;
constexpr std::uint32_t kStopWpdma = 1u << 19;
constexpr std::uint32_t kStopPcieIo = 1u << 20;
constexpr std::uint32_t kTxStop1Mask = 0x7ffu << 8; // ACH0..7, CH8, CH9, CH12; pci.h:710-714
constexpr std::uint32_t kRaxPcieDmaStop2 = 0x1310;
constexpr std::uint32_t kTxStop2All = 0x3u; // pci.h:724
constexpr std::uint32_t kRaxTxbdRwptrClr1 = 0x1014;
constexpr std::uint32_t kTxbdClr1All = 0x7ffu; // pci.h:725-738
constexpr std::uint32_t kRaxRxbdRwptrClr = 0x1018;
constexpr std::uint32_t kRxbdClrAll = 0x3u; // pci.h:740-743
constexpr std::uint32_t kRaxTxbdRwptrClr2 = 0x1314;
constexpr std::uint32_t kTxbdClr2All = 0x3u; // CH10, CH11; pci.h:745-748
constexpr std::uint32_t kRaxPcieDmaBusy1 = 0x101C; // also dma_busy3_reg in rtw8852ae.c
constexpr std::uint32_t kDmaBusy1Check = 0x7ffu << 8; // pci.h:768-771
constexpr std::uint32_t kRxqRpqBusy = 0x3u;            // pci.h:766-767
constexpr std::uint32_t kRaxPcieDmaBusy2 = 0x131C;
constexpr std::uint32_t kDmaBusy2Check = 0x3u; // CH10, CH11; pci.h:774-777
constexpr std::uint32_t kRaxPcieExpCtrl = 0x13F0;
constexpr std::uint32_t kMaxTagNumMask = 0x7u << 16; // pci.h:952
constexpr std::uint32_t kSicEnForceClkreq = 1u << 4; // pci.h:953
constexpr std::uint32_t kRaxPcieDbgCtrl = 0x11C0;
constexpr std::uint32_t kAsffFullNoStk = 1u << 1; // reg.h:422 / pci.h:274
constexpr std::uint32_t kEnStuckDbg = 1u << 0;    // reg.h:423
constexpr std::uint32_t kEnChkdscNoRxStuck = 1u << 20; // pci.h:951
constexpr std::uint32_t kRaxLbcWatchdog = 0x11D8;
constexpr std::uint32_t kLbcTimerMask = 0xfu << 4; // pci.h:939
constexpr std::uint32_t kLbcFlag = 1u << 1;
constexpr std::uint32_t kLbcEn = 1u << 0;
constexpr std::uint32_t kRaxTxAddrInfoMode = 0x8810;
constexpr std::uint32_t kHostAddrInfo8bSel = 1u << 0; // reg.h:705
constexpr std::uint32_t kRaxPktinSetting = 0x9A00;
constexpr std::uint32_t kWdAddrInfoLength = 1u << 1; // reg.h:1794

// AX MDIO window, pci.h:143-181,2525-2590.
constexpr std::uint32_t kRaxMdioCfg = 0x10A0;
constexpr std::uint32_t kMdioPhyAddrMask = 0x3u << 12;
constexpr std::uint32_t kMdioRflag = 1u << 9;
constexpr std::uint32_t kMdioWflag = 1u << 8;
constexpr std::uint32_t kRaxMdioWdata = 0x10A4;
constexpr std::uint32_t kRaxMdioRdata = 0x10A6;
constexpr std::uint8_t kRacRegAna24 = 0x24;
constexpr std::uint8_t kRacRegAna26 = 0x26;
constexpr std::uint16_t kDeglitchMask = 0xfu << 8; // B_AX_DEGLITCH GENMASK(11,8)
constexpr std::uint16_t kRxenMask = 0x3u << 14;    // B_AX_RXEN GENMASK(15,14)
constexpr std::uint8_t kPciePhyGen1 = 0;
constexpr std::uint8_t kPciePhyGen2 = 1;

// TX/RX ring registers, pci.h:539-655.
constexpr std::uint32_t kRaxRxqRxbdNum = 0x1020; // 16-bit
constexpr std::uint32_t kRaxRpqRxbdNum = 0x1022;
constexpr std::uint32_t kRaxCh12TxbdNum = 0x1038;
constexpr std::uint32_t kRaxRxqRxbdIdx = 0x1050;
constexpr std::uint32_t kRaxRpqRxbdIdx = 0x1054;
constexpr std::uint32_t kRaxCh12TxbdIdx = 0x1080;
constexpr std::uint32_t kRaxRxqRxbdDesaL = 0x1100;
constexpr std::uint32_t kRaxRpqRxbdDesaL = 0x1108;
constexpr std::uint32_t kRaxCh12TxbdDesaL = 0x1160;
constexpr std::uint32_t kRaxCh12BdramCtrl = 0x1228;
constexpr std::uint32_t kTxbdHwIdxMask = 0x0fffu << 16; // pci.h:558
constexpr std::uint32_t kBdramCh12 = 60u | (4u << 8) | (1u << 16); // pci.c:1715-1727 dual table
// Data-plane AX TX rings (pci.h:539-655, pci.c:1714-1728 dual BDRAM table).
// ACH0: start_idx=0,max=5,min=2; CH8 management: start=40,max=5,min=1.
constexpr std::uint32_t kRaxAch0TxbdNum = 0x1024;
constexpr std::uint32_t kRaxCh8TxbdNum = 0x1034;
constexpr std::uint32_t kRaxAch0TxbdIdx = 0x1058;
constexpr std::uint32_t kRaxCh8TxbdIdx = 0x1078;
constexpr std::uint32_t kRaxAch0BdramCtrl = 0x1200;
constexpr std::uint32_t kRaxCh8BdramCtrl = 0x1220;
constexpr std::uint32_t kRaxAch0TxbdDesaL = 0x1110;
constexpr std::uint32_t kRaxCh8TxbdDesaL = 0x1150;
constexpr std::uint32_t kBdramAch0 = 0u | (5u << 8) | (2u << 16);
constexpr std::uint32_t kBdramCh8 = 40u | (5u << 8) | (1u << 16);

// DMAC/DLE/HFC, reg.h:547-582,1086-1096,1159-1162,1373-1402,1577-1599.
constexpr std::uint32_t kRaxHciFuncEn = 0x8380;
constexpr std::uint32_t kHciTxDmaEn = 1u << 0;
constexpr std::uint32_t kHciRxDmaEn = 1u << 1;
constexpr std::uint32_t kRaxDmacFuncEn = 0x8400;
constexpr std::uint32_t kMacFuncEn = 1u << 30;
constexpr std::uint32_t kDmacFuncEn = 1u << 29;
constexpr std::uint32_t kDleWdeEn = 1u << 26;
constexpr std::uint32_t kDlePleEn = 1u << 23;
constexpr std::uint32_t kPktBufEn = 1u << 22;
constexpr std::uint32_t kDispatcherEn = 1u << 18;
constexpr std::uint32_t kRaxDmacClkEn = 0x8404;
constexpr std::uint32_t kDleWdeClkEn = 1u << 26;
constexpr std::uint32_t kDlePleClkEn = 1u << 23;
constexpr std::uint32_t kDispatcherClkEn = 1u << 18;
constexpr std::uint32_t kRaxWdePktbufCfg = 0x8C08;
constexpr std::uint32_t kRaxPlePktbufCfg = 0x9008;
constexpr std::uint32_t kDlePageSelMask = 0x3u;
constexpr std::uint32_t kDleStartBoundMask = 0x3fu << 8;
constexpr std::uint32_t kDleFreePageMask = 0x1fffu << 16;
constexpr std::uint32_t kRaxWdeQta0Cfg = 0x8C40;
constexpr std::uint32_t kRaxWdeQta1Cfg = 0x8C44;
constexpr std::uint32_t kRaxWdeQta3Cfg = 0x8C4C;
constexpr std::uint32_t kRaxWdeQta4Cfg = 0x8C50;
constexpr std::uint32_t kRaxPleQta0Cfg = 0x9040;
constexpr std::uint32_t kRaxWdeIniStatus = 0x8D00;
constexpr std::uint32_t kRaxPleIniStatus = 0x9100;
constexpr std::uint32_t kDleMgnIniRdy = 0x3u;
constexpr std::uint32_t kQuotaMinMask = 0x0fffu; // B_AX_*_MIN_SIZE_MASK bits11:0
constexpr std::uint32_t kQuotaMaxMask = 0x0fffu << 16; // bits27:16
constexpr std::uint32_t kRaxHciFcCtrl = 0x8A00;
constexpr std::uint32_t kHciFcEn = 1u << 0;     // reg.h:1093
constexpr std::uint32_t kHciFcCh12En = 1u << 3; // reg.h:1091
constexpr std::uint32_t kHciFcCh12FullMask = 0x3u << 10; // reg.h:1087
constexpr std::uint32_t kRaxChPageCtrl = 0x8A04;
constexpr std::uint32_t kPrecPageCh12Mask = 0x1ffu << 16; // reg.h:1096

// WCPU/firmware, reg.h:210-250, mac.c:4118-4240,7480-7520.
constexpr std::uint32_t kRaxHaltH2cCtrl = 0x0160;
constexpr std::uint32_t kRaxHaltH2c = 0x0168;
constexpr std::uint32_t kRaxHaltC2hCtrl = 0x0164;
constexpr std::uint32_t kRaxHaltC2h = 0x016C;
constexpr std::uint32_t kRaxWcpuFwCtrl = 0x01E0;
constexpr std::uint32_t kWcpuFwdlEn = 1u << 0;
constexpr std::uint32_t kH2cPathRdy = 1u << 1;
constexpr std::uint32_t kFwdlPathRdy = 1u << 2;
constexpr std::uint32_t kWcpuFwdlStsMask = 0x7u << 5;
constexpr std::uint32_t kFwdlInitialState = 0u;
constexpr std::uint32_t kFwdlWcpuFwInitRdy = 7u;
constexpr std::uint32_t kRaxBootReason = 0x01E6;
constexpr std::uint32_t kBootReasonMask = 0x7u;
constexpr std::uint32_t kRaxUdm1 = 0x01F4;
constexpr std::uint32_t kRaxUdm2 = 0x01F8;
constexpr std::uint32_t kRaxFilterModelAddr = 0x0C04; // reg.h:357
constexpr std::uint32_t kRaxIndirAccessEntry = 0x40000; // mac.h:302
constexpr std::uint32_t kCpuLocalBase = 0x18003000; // mac.h:325
constexpr std::uint32_t kRaxWdtCtrl = 0x0040;       // reg.h:11146
constexpr std::uint32_t kRaxWdtStatus = 0x0044;     // reg.h:11156
constexpr std::uint32_t kFsWdtInt = 1u << 8;        // reg.h:11157
constexpr std::uint32_t kFsWdtIntMsk = 1u << 0;     // reg.h:11158

// M2 payload layout: every data-TX slot (both ACH0 and CH8) owns one whole
// 4096B page instead of a packed 1024B slice.  The two TX rings' packed
// single-page footprint grows from 37 to 134 pages (+97); the extra is the
// 128 payload pages now each occupying a full page.  Full11498 RX layout
// needs 192 RX pages, compact4096 needs 64.  Exact requirements are:
// full11498 = 454 pages (192 RX), compact4096 = 326 pages (64 RX).
// Request 480 for the full attempt and 384 for compact, but only fail below
// the exact requirement.  The real M1 card already needed compact fallback
// (64 runs of three low-4GiB pages were unavailable); compact needs only
// single independent pages, so 4096B payload pages do not add a contiguity
// requirement.
constexpr std::size_t kDmaPoolPages = 480;
constexpr std::size_t kDmaMinPoolPages = 454;
constexpr std::size_t kDmaCompactPoolPages = 384;
constexpr std::size_t kDmaCompactMinPoolPages = 326;
static_assert(kRxBufferBytes > DmaPool::kPageBytes &&
                  kRxBufferBytes <= 3 * DmaPool::kPageBytes,
              "AX full RX buffers occupy three contiguous 4 KiB pages");

// ---------------------------------------------------------------------------
// 24-byte descriptor vectors (compile-time checks, independent of Windows).
// core.c:1715-1736 generic rtw89_core_fill_txdesc.  For rtw8852a_chip_info
// (rtw8852a.c:2479-2481), both fill_txdesc and fill_txdesc_fwcmd point to it;
// h2c_desc_size == txwd_body_size == 24 and txwd_info_size == 24.
// The header path carries the 8-byte H2C header + FW header (88 bytes for the
// pinned AX image), while each raw FWDL chunk is the payload size (2020/rest).
// ---------------------------------------------------------------------------
constexpr auto kHeaderTxwd = build_fwcmd_txwd(88, false);
constexpr auto kChunkTxwd = build_fwcmd_txwd(2020, true);
static_assert(kHeaderTxwd[0] == 0x00 && kHeaderTxwd[1] == 0x00 &&
                  kHeaderTxwd[2] == 0x0c && kHeaderTxwd[3] == 0x00 &&
                  kHeaderTxwd[8] == 0x58 && kHeaderTxwd[9] == 0x00,
              "RTL8852AE H2C TXWD dword0 CHANNEL_DMA=12, dword2 TXPKT_SIZE=88");
static_assert(kChunkTxwd[0] == 0x00 && kChunkTxwd[1] == 0x00 &&
                  kChunkTxwd[2] == 0x1c && kChunkTxwd[3] == 0x00 &&
                  kChunkTxwd[8] == 0xe4 && kChunkTxwd[9] == 0x07,
              "RTL8852AE FWDL TXWD dword0 FW_DL|CHANNEL_DMA=12, dword2=2020");
constexpr bool txwd_tail_zero(const std::array<std::uint8_t, 24>& bytes) {
  for (std::size_t i = 12; i < bytes.size(); ++i) {
    if (bytes[i] != 0) return false;
  }
  return true;
}
static_assert(txwd_tail_zero(kHeaderTxwd) && txwd_tail_zero(kChunkTxwd),
              "RTL8852AE firmware TXWD dwords 3..5 stay zero");

struct AxTxBd {
  std::uint16_t length;
  std::uint16_t opt;
  std::uint32_t dma;
};
static_assert(sizeof(AxTxBd) == 8);

struct AxRxBd {
  std::uint16_t buf_size;
  std::uint16_t opt;
  std::uint32_t dma;
};
static_assert(sizeof(AxRxBd) == 8);

constexpr std::uint16_t kTxbdLs = 1u << 14;
constexpr std::uint16_t kBdDmaHiMask = 0x3fc0u;
constexpr std::uint16_t pack_bd_opt(std::uint64_t address) {
  return static_cast<std::uint16_t>(((address >> 26) & kBdDmaHiMask));
}

struct DataTxRing {
  Rtw8852aDataTxChannel channel = Rtw8852aDataTxChannel::Ach0;
  DmaBuf descriptors{};
  // Each 128-byte TXWD page is an independent small DMA allocation (packed by
  // DmaPool into ordinary single pages).  Hardware addresses each page through
  // its TXBD, so no physically contiguous multi-page WD region is required.
  std::array<DmaBuf, kDmaRingSize> wd_pages{};
  std::array<DmaBuf, kDmaRingSize> payloads{};
  std::array<bool, kDmaRingSize> in_flight{};
  std::uint16_t producer = 0;
  std::uint32_t num_reg = 0;
  std::uint32_t idx_reg = 0;
  std::uint32_t bdram_reg = 0;
  std::uint32_t bdram_value = 0;
  std::uint32_t desa_reg = 0;
};

std::array<REGPROXY_OP, 5> make_close_ops() {
  // These replay on handle close, including a crashing process.  AX addresses
  // and bit positions come from pci.h:673-710; do not substitute R_BE values.
  return {{{kRaxPcieInitCfg1, kStopAxiMaster, 4, REGPROXY_SET_BITS, 0},
           {kRaxPcieDmaStop1,
            kTxStop1Mask | kStopWpdma | kStopPcieIo | kStopRxq | kStopRpq,
            4, REGPROXY_SET_BITS, 0},
           {kRaxPcieDmaStop2, kTxStop2All, 4, REGPROXY_SET_BITS, 0},
           {kRaxPcieInitCfg1, kTxHciEnable | kRxHciEnable, 4, REGPROXY_CLEAR_BITS, 0},
           {kRaxHciFuncEn, kHciTxDmaEn | kHciRxDmaEn, 4, REGPROXY_CLEAR_BITS, 0}}};
}

} // namespace

struct Rtw8852aDma::Impl {
  explicit Impl(Rtw89Proxy& device) : proxy(device) {}

  Rtw89Proxy& proxy;
  std::uint8_t cv = 0;
  std::unique_ptr<DmaPool> pool;
  DmaBuf tx_descriptors{};
  DmaBuf rxq_descriptors{};
  DmaBuf rpq_descriptors{};
  std::array<DmaBuf, kDmaRingSize> tx_buffers{};
  std::array<DmaBuf, kDmaRingSize> rxq_buffers{};
  std::array<DmaBuf, kDmaRingSize> rpq_buffers{};
  std::array<DataTxRing, 2> data_tx{};
  bool compact_rx_layout = false;
  std::uint32_t rx_buffer_bytes_used = kRxBufferBytes;
  std::size_t pool_pages_locked_latched = 0;
  std::size_t pool_pages_used_latched = 0;
  std::uint16_t tx_producer = 0;
  std::uint16_t rxq_host = 0;
  std::uint16_t rpq_host = 0;
  std::function<void(const std::string&)> log_sink;
  bool armed = false;
  bool dma_stopped = false;
  bool firmware_started = false;
  std::uint64_t tx_submitted = 0;
  std::uint64_t rxq_seen = 0;
  std::uint64_t c2h_seen = 0;
  std::uint64_t malformed_rx = 0;
  std::uint64_t rpq_seen = 0;
  std::vector<std::vector<std::uint8_t>> c2h_reports;
  std::vector<Rtw8852aRawRxBuffer> raw_rx_buffers;
  std::vector<Rtw8852aRppReport> rpp_reports;

  bool read32(std::uint32_t address, std::uint32_t& value, std::string& error,
              const char* name);
  bool write32(std::uint32_t address, std::uint32_t value, std::string& error,
               const char* name);
  bool set_bits(std::uint32_t address, std::uint32_t bits, std::string& error,
                const char* name);
  bool clear_bits(std::uint32_t address, std::uint32_t bits, std::string& error,
                  const char* name);
  bool replace_bits(std::uint32_t address, std::uint32_t mask, std::uint32_t value,
                    std::string& error, const char* name);
  bool poll_bits(std::uint32_t address, std::uint32_t mask, std::uint32_t expected,
                 std::chrono::milliseconds timeout, const char* name, std::string& error);

  bool wr8(std::uint32_t address, std::uint8_t value, std::string& error,
           const char* name);
  bool wr16(std::uint32_t address, std::uint16_t value, std::string& error,
            const char* name);
  bool rd16(std::uint32_t address, std::uint16_t& value, std::string& error,
            const char* name);

  bool mdio_write16(std::uint8_t address, std::uint16_t value, std::uint8_t speed,
                    std::string& error);
  bool mdio_read16(std::uint8_t address, std::uint8_t speed, std::uint16_t& value,
                   std::string& error);
  bool mdio_write16_clear(std::uint8_t address, std::uint16_t mask, std::uint8_t speed,
                          std::string& error);

  bool cpu_local_write(std::uint32_t offset, std::uint32_t value, std::string& error,
                       const char* name);
  bool cpu_local_read(std::uint32_t offset, std::uint32_t& value, std::string& error,
                      const char* name);
  bool disable_watchdog(std::string& error);

  bool prepare_dmac(std::string& error);
  bool prepare_dle(std::string& error);
  bool prepare_hfc_h2c(std::string& error);
  bool allocate_dma(std::string& error,
                    const std::function<void(const std::string&)>& log);
  bool pcie_pre_init(std::string& error);
  bool startup_cpu(std::string& error);
  bool disable_cpu(std::string& error);
  bool wait_wcpu_bit(std::uint32_t bit, std::chrono::milliseconds timeout,
                     const char* what, std::string& error);
  bool wait_tx_consumed(std::uint16_t producer, std::string& error);
  bool pump_rx(std::string& error);
  bool drain_ring(std::uint32_t index_address, std::uint32_t& hw_index, const char* name,
                  std::string& error);
  bool send_fwcmd(std::span<const std::uint8_t> packet, bool firmware_download,
                  std::string& error);
  bool wait_firmware_ready(std::string& error);
  bool download_firmware(const std::filesystem::path& firmware_directory,
                         std::string& error,
                         const std::function<void(const std::string&)>& log);
};

bool Rtw8852aDma::Impl::read32(std::uint32_t address, std::uint32_t& value,
                               std::string& error, const char* name) {
  value = proxy.read32(address);
  if (proxy.failed()) {
    error = std::string(name) + " (" + hex32(address) + ") read failed";
    return false;
  }
  return true;
}

bool Rtw8852aDma::Impl::write32(std::uint32_t address, std::uint32_t value,
                                std::string& error, const char* name) {
  if (!proxy.write32(address, value)) {
    error = std::string(name) + " (" + hex32(address) + ") write " + hex32(value) +
            " failed";
    return false;
  }
  return true;
}

bool Rtw8852aDma::Impl::set_bits(std::uint32_t address, std::uint32_t bits,
                                 std::string& error, const char* name) {
  if (!proxy.set32(address, bits)) {
    error = std::string(name) + " (" + hex32(address) + ") set " + hex32(bits) +
            " failed";
    return false;
  }
  return true;
}

bool Rtw8852aDma::Impl::clear_bits(std::uint32_t address, std::uint32_t bits,
                                   std::string& error, const char* name) {
  if (!proxy.clear32(address, bits)) {
    error = std::string(name) + " (" + hex32(address) + ") clear " + hex32(bits) +
            " failed";
    return false;
  }
  return true;
}

bool Rtw8852aDma::Impl::replace_bits(std::uint32_t address, std::uint32_t mask,
                                     std::uint32_t value, std::string& error,
                                     const char* name) {
  std::uint32_t old = 0;
  if (!read32(address, old, error, name)) return false;
  return write32(address, (old & ~mask) | field(value, mask), error, name);
}

bool Rtw8852aDma::Impl::poll_bits(std::uint32_t address, std::uint32_t mask,
                                  std::uint32_t expected,
                                  std::chrono::milliseconds timeout, const char* name,
                                  std::string& error) {
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  std::uint32_t value = 0;
  do {
    if (!read32(address, value, error, name)) return false;
    if ((value & mask) == expected) return true;
    std::this_thread::sleep_for(1ms);
  } while (std::chrono::steady_clock::now() < deadline);
  std::ostringstream out;
  out << name << " timed out: " << hex32(address) << "=" << hex32(value) << " mask "
      << hex32(mask) << " expected " << hex32(expected);
  error = out.str();
  return false;
}

bool Rtw8852aDma::Impl::wr8(std::uint32_t address, std::uint8_t value,
                            std::string& error, const char* name) {
  if (!proxy.write8(address, value)) {
    error = std::string(name) + " (" + hex32(address) + ") 8-bit write failed";
    return false;
  }
  return true;
}

bool Rtw8852aDma::Impl::wr16(std::uint32_t address, std::uint16_t value,
                             std::string& error, const char* name) {
  if (!proxy.write16(address, value)) {
    error = std::string(name) + " (" + hex32(address) + ") 16-bit write failed";
    return false;
  }
  return true;
}

bool Rtw8852aDma::Impl::rd16(std::uint32_t address, std::uint16_t& value,
                             std::string& error, const char* name) {
  value = proxy.read16(address);
  if (proxy.failed()) {
    error = std::string(name) + " (" + hex32(address) + ") 16-bit read failed";
    return false;
  }
  return true;
}

// pci.c:2140-2250: rtw89_pci_check_mdio/read16/write16/clear.  The proxy talks
// to the same BAR through 8/16-bit IOCTLs, so no PCI config access is needed
// for the two 8852A PHY calibration writes used by mac_pre_init_ax.
bool Rtw8852aDma::Impl::mdio_write16(std::uint8_t address, std::uint16_t value,
                                     std::uint8_t speed, std::string& error) {
  if (!wr16(kRaxMdioWdata, value, error, "MDIO WDATA")) return false;
  if (!wr8(kRaxMdioCfg, static_cast<std::uint8_t>(address & 0x1fu), error, "MDIO CFG"))
    return false;
  std::uint16_t cfg = 0;
  if (!rd16(kRaxMdioCfg, cfg, error, "MDIO CFG")) return false;
  std::uint16_t page = 0;
  if (speed == kPciePhyGen1)
    page = address < 0x20 ? 0u : 1u;
  else if (speed == kPciePhyGen2)
    page = address < 0x20 ? 2u : 3u;
  else {
    error = "MDIO invalid speed " + std::to_string(speed);
    return false;
  }
  cfg = static_cast<std::uint16_t>((cfg & ~kMdioPhyAddrMask) |
                                   field(page, kMdioPhyAddrMask));
  if (!wr16(kRaxMdioCfg, cfg, error, "MDIO CFG")) return false;
  if (!proxy.set16(kRaxMdioCfg, static_cast<std::uint16_t>(kMdioWflag))) {
    error = "MDIO CFG set WFLAG failed";
    return false;
  }
  const auto deadline = std::chrono::steady_clock::now() + 10ms;
  do {
    if (!rd16(kRaxMdioCfg, cfg, error, "MDIO CFG")) return false;
    if (!(cfg & kMdioWflag)) return true;
    std::this_thread::sleep_for(50us);
  } while (std::chrono::steady_clock::now() < deadline);
  error = "MDIO write " + hex32(address) + " timeout: MDIO_CFG=" + hex32(cfg);
  return false;
}

bool Rtw8852aDma::Impl::mdio_read16(std::uint8_t address, std::uint8_t speed,
                                    std::uint16_t& value, std::string& error) {
  if (!wr8(kRaxMdioCfg, static_cast<std::uint8_t>(address & 0x1fu), error, "MDIO CFG"))
    return false;
  std::uint16_t cfg = 0;
  if (!rd16(kRaxMdioCfg, cfg, error, "MDIO CFG")) return false;
  std::uint16_t page = 0;
  if (speed == kPciePhyGen1)
    page = address < 0x20 ? 0u : 1u;
  else if (speed == kPciePhyGen2)
    page = address < 0x20 ? 2u : 3u;
  else {
    error = "MDIO invalid speed " + std::to_string(speed);
    return false;
  }
  cfg = static_cast<std::uint16_t>((cfg & ~kMdioPhyAddrMask) |
                                   field(page, kMdioPhyAddrMask));
  if (!wr16(kRaxMdioCfg, cfg, error, "MDIO CFG")) return false;
  if (!proxy.set16(kRaxMdioCfg, static_cast<std::uint16_t>(kMdioRflag))) {
    error = "MDIO CFG set RFLAG failed";
    return false;
  }
  const auto deadline = std::chrono::steady_clock::now() + 10ms;
  do {
    if (!rd16(kRaxMdioCfg, cfg, error, "MDIO CFG")) return false;
    if (!(cfg & kMdioRflag)) break;
    std::this_thread::sleep_for(50us);
  } while (std::chrono::steady_clock::now() < deadline);
  if (cfg & kMdioRflag) {
    error = "MDIO read " + hex32(address) + " timeout: MDIO_CFG=" + hex32(cfg);
    return false;
  }
  return rd16(kRaxMdioRdata, value, error, "MDIO RDATA");
}

bool Rtw8852aDma::Impl::mdio_write16_clear(std::uint8_t address, std::uint16_t mask,
                                           std::uint8_t speed, std::string& error) {
  std::uint16_t value = 0;
  if (!mdio_read16(address, speed, value, error)) return false;
  value = static_cast<std::uint16_t>(value & ~mask);
  if (!mdio_write16(address, value, speed, error)) return false;
  return true;
}

bool Rtw8852aDma::Impl::cpu_local_write(std::uint32_t offset, std::uint32_t value,
                                        std::string& error, const char* name) {
  // mac.c:42-50: indirection through FILTER_MODEL_ADDR / INDIR_ACCESS_ENTRY.
  if (!write32(kRaxFilterModelAddr, kCpuLocalBase + offset, error, name)) return false;
  return write32(kRaxIndirAccessEntry, value, error, name);
}

bool Rtw8852aDma::Impl::cpu_local_read(std::uint32_t offset, std::uint32_t& value,
                                       std::string& error, const char* name) {
  if (!write32(kRaxFilterModelAddr, kCpuLocalBase + offset, error, name)) return false;
  return read32(kRaxIndirAccessEntry, value, error, name);
}

bool Rtw8852aDma::Impl::disable_watchdog(std::string& error) {
  // mac.c:4133-4150.  RTL8852A is not an rtl885xb part: use CPU-local memory.
  if (!cpu_local_write(kRaxWdtCtrl, 0, error, "watchdog disable")) return false;
  std::uint32_t status = 0;
  if (!cpu_local_read(kRaxWdtStatus, status, error, "watchdog status")) return false;
  status |= kFsWdtInt;
  status &= ~kFsWdtIntMsk;
  return cpu_local_write(kRaxWdtStatus, status, error, "watchdog status clear");
}

bool Rtw8852aDma::Impl::prepare_dle(std::string& error) {
  // rtw8852a_dle_mem_pcie[RTW89_QTA_DLFW] (rtw8852a.c:93-109),
  // rtw89_mac_dle_init (mac.c:2274-2347), dle_mix_cfg_ax (mac.c:2092-2148),
  // wde_quota_cfg_ax/ple_quota_cfg_ax (mac.c:2176-2212).
  // DLFW: WDE pages {64B, linked 0, unlinked 4096}; PLE {128B, linked64, unlinked1472}.
  // dle_mix_cfg_ax writes lnk_pge_num into *_FREE_PAGE_NUM and only routes
  // unlinked pages through START_BOUND.  WDE FREE_PAGE_NUM is therefore 0;
  // PLE FREE_PAGE_NUM is 64 with START_BOUND=32 (in 8 KiB units).
  if (!clear_bits(kRaxDmacFuncEn, kDleWdeEn | kDlePleEn, error, "DLE disable"))
    return false;
  if (!set_bits(kRaxDmacClkEn, kDleWdeClkEn | kDlePleClkEn, error, "DLE clocks"))
    return false;
  constexpr std::uint32_t kPktbufMask =
      kDlePageSelMask | kDleStartBoundMask | kDleFreePageMask;
  if (!replace_bits(kRaxWdePktbufCfg, kPktbufMask,
                    field(0, kDlePageSelMask) | field(0, kDleStartBoundMask) |
                        field(0, kDleFreePageMask),
                    error, "WDE packet buffer config"))
    return false;
  // PLE bound uses the WDE size before switching: (0+4096)*64/8192 = 32.
  constexpr std::uint32_t kPleBound = (0u + 4096u) * 64u / (8u * 1024u);
  if (!replace_bits(kRaxPlePktbufCfg, kPktbufMask,
                    field(1, kDlePageSelMask) | field(kPleBound, kDleStartBoundMask) |
                        field(64, kDleFreePageMask),
                    error, "PLE packet buffer config"))
    return false;

  // wde_qt4 = {0,0,0,0}; external SCC wde_qt0.wcpu=196.
  if (!write32(kRaxWdeQta0Cfg, 0, error, "WDE quota 0")) return false;
  if (!write32(kRaxWdeQta1Cfg, field(196, kQuotaMinMask), error, "WDE quota 1"))
    return false;
  if (!write32(kRaxWdeQta3Cfg, 0, error, "WDE quota 3")) return false;
  if (!write32(kRaxWdeQta4Cfg, 0, error, "WDE quota 4")) return false;
  // ple_qt13 = {0,0,16,48,0,0,0,0,0,0,0}; Q2=c2h, Q3=h2c.
  for (std::uint32_t index = 0; index <= 10; ++index) {
    const std::uint32_t min = index == 2 ? 16u : index == 3 ? 48u : 0u;
    const std::uint32_t max = min;
    const std::uint32_t value = field(min, kQuotaMinMask) | field(max, kQuotaMaxMask);
    if (!write32(kRaxPleQta0Cfg + index * 4, value, error, "PLE quota"))
      return false;
  }
  if (!set_bits(kRaxDmacFuncEn, kDleWdeEn | kDlePleEn, error, "DLE enable"))
    return false;
  if (!poll_bits(kRaxWdeIniStatus, kDleMgnIniRdy, kDleMgnIniRdy, 500ms,
                 "WDE DLE ready", error))
    return false;
  return poll_bits(kRaxPleIniStatus, kDleMgnIniRdy, kDleMgnIniRdy, 500ms,
                   "PLE DLE ready", error);
}

bool Rtw8852aDma::Impl::prepare_hfc_h2c(std::string& error) {
  // rtw8852a_hfc_param_ini_pcie[RTW89_QTA_DLFW] (rtw8852a.c:43-48) carries
  // only hfc_preccfg_pcie = {ch011_prec=2,h2c_prec=40,wp...,full_cond=...};
  // rtw89_mac_hfc_init(reset=true,en=false,h2c_en=true) takes the early branch
  // (mac.c:1194-1226): clear FC enables, set H2C priority, enable CH12 only.
  if (!clear_bits(kRaxHciFcCtrl, kHciFcEn | kHciFcCh12En, error, "HCI FC disable"))
    return false;
  if (!write32(kRaxChPageCtrl, field(40, kPrecPageCh12Mask), error, "H2C page priority"))
    return false;
  if (!clear_bits(kRaxHciFcCtrl, kHciFcCh12FullMask, error, "H2C full condition"))
    return false;
  if (!clear_bits(kRaxHciFcCtrl, kHciFcEn, error, "HCI FC data disable")) return false;
  return set_bits(kRaxHciFcCtrl, kHciFcCh12En, error, "HCI FC H2C enable");
}

bool Rtw8852aDma::Impl::prepare_dmac(std::string& error) {
  // rtw89_mac_ctrl_hci_dma_trx(true) (mac.h:1653-1668), then
  // rtw89_mac_dmac_pre_init (mac.c:4264-4290):
  //   rtw89_mac_hci_func_en_ax (mac.c:4214-4226),
  //   rtw89_mac_dmac_func_pre_en_ax (mac.c:4228-4258),
  //   rtw89_mac_dle_init(DLFW), rtw89_mac_hfc_init(true,false,true).
  if (!set_bits(kRaxHciFuncEn, kHciTxDmaEn | kHciRxDmaEn, error, "HCI DMA enable"))
    return false;
  // RTL8852A (not RTL8852C): MAC|DMAC|DISPATCHER|PKT_BUF, no AXIDMA bit.
  const std::uint32_t dmac = kMacFuncEn | kDmacFuncEn | kDispatcherEn | kPktBufEn;
  if (!write32(kRaxDmacFuncEn, dmac, error, "DMAC function enable")) return false;
  if (!write32(kRaxDmacClkEn, kDispatcherClkEn, error, "DMAC clock enable")) return false;
  if (!prepare_dle(error)) return false;
  return prepare_hfc_h2c(error);
}

bool Rtw8852aDma::Impl::allocate_dma(
    std::string& error, const std::function<void(const std::string&)>& log) {
  static_assert(kDataTxMaxPayloadBytes <= DmaPool::kPageBytes,
                "data payload buffers must be packable into one page");
  static_assert(kDataTxWdPageBytes <= DmaPool::kPageBytes,
                "TXWD page slots must be packable into one page");
  static_assert(kDmaRingSize * sizeof(AxTxBd) <= DmaPool::kPageBytes);

  auto reset_buffers = [&]() {
    tx_descriptors = {};
    rxq_descriptors = {};
    rpq_descriptors = {};
    for (auto& b : tx_buffers) b = {};
    for (auto& b : rxq_buffers) b = {};
    for (auto& b : rpq_buffers) b = {};
    for (auto& ring : data_tx) {
      ring.descriptors = {};
      for (auto& b : ring.wd_pages) b = {};
      for (auto& b : ring.payloads) b = {};
      ring.in_flight.fill(false);
      ring.producer = 0;
    }
  };
  auto prepare_ring_metadata = [&]() {
    data_tx[0].channel = Rtw8852aDataTxChannel::Ach0;
    data_tx[0].num_reg = kRaxAch0TxbdNum;
    data_tx[0].idx_reg = kRaxAch0TxbdIdx;
    data_tx[0].bdram_reg = kRaxAch0BdramCtrl;
    data_tx[0].bdram_value = kBdramAch0;
    data_tx[0].desa_reg = kRaxAch0TxbdDesaL;
    data_tx[1].channel = Rtw8852aDataTxChannel::Ch8Mgmt;
    data_tx[1].num_reg = kRaxCh8TxbdNum;
    data_tx[1].idx_reg = kRaxCh8TxbdIdx;
    data_tx[1].bdram_reg = kRaxCh8BdramCtrl;
    data_tx[1].bdram_value = kBdramCh8;
    data_tx[1].desa_reg = kRaxCh8TxbdDesaL;
  };
  auto pool_stats = [&]() {
    if (!pool) return std::string("pool=<null>");
    return "pages_locked=" + std::to_string(pool->pages_locked()) +
           " pages_used=" + std::to_string(pool->pages_used()) +
           " longest_run=" + std::to_string(pool->longest_run()) +
           " runs_of_3=" + std::to_string(pool->runs_of(3)) +
           " runs_of_2=" + std::to_string(pool->runs_of(2)) +
           " runs_of_1=" + std::to_string(pool->runs_of(1)) +
           " host_available_bytes=" + std::to_string(DmaPool::available_bytes());
  };

  // One attempt at a concrete layout.  Large physically-contiguous blocks are
  // allocated first (full RX layout needs 64 runs of three pages).  The compact
  // layout uses only single-page allocations: RX buffers are exactly one page,
  // TXWD pages (128B) and descriptor rings pack into single pages, and each
  // 4096B TX payload takes its own single page.  Thus fragmentation of low
  // physical memory cannot break a multi-page run requirement in compact mode.
  auto allocate_layout = [&](bool compact, std::size_t request_pages,
                             std::size_t min_pages) -> bool {
    reset_buffers();
    pool.reset();
    compact_rx_layout = compact;
    rx_buffer_bytes_used = compact ? kRxCompactBufferBytes : kRxBufferBytes;
    prepare_ring_metadata();
    const char* layout = compact ? "compact4096" : "full11498";
    pool = std::make_unique<DmaPool>();
    std::string init_error;
    if (!pool->init(request_pages, min_pages, init_error, 1ull << 32)) {
      error = std::string("DMA pool init[") + layout + "] failed: " + init_error +
              " [requested_pages=" + std::to_string(request_pages) +
              " min_pages=" + std::to_string(min_pages) +
              " host_available_bytes=" + std::to_string(DmaPool::available_bytes()) + "]";
      pool.reset();
      return false;
    }
    pool_pages_locked_latched = pool->pages_locked();
    if (log) {
      std::ostringstream out;
      out << "rtw8852a: DMA pool locked layout=" << layout << " requested_pages="
          << request_pages << " min_pages=" << min_pages << ' ' << pool_stats()
          << " rx_ring=64 rx_buffer_bytes=" << rx_buffer_bytes_used;
      log(out.str());
    }
    auto failed_at = [&](const std::string& what) {
      error = std::string("DMA allocation[") + layout + "] failed at " + what +
              " [" + pool_stats() + "]";
      return false;
    };

    // --- all multi-page allocations first ---
    if (!compact) {
      for (std::size_t i = 0; i < kDmaRingSize; ++i) {
        rxq_buffers[i] = pool->alloc(kRxBufferBytes, 256);
        if (!rxq_buffers[i]) {
          return failed_at("RXQ buffer[" + std::to_string(i) + "] size=" +
                           std::to_string(kRxBufferBytes) + " (3 contiguous pages)");
        }
      }
    }

    // --- single-page allocations only from here on ---
    if (tx_descriptors = pool->alloc(kDmaRingSize * sizeof(AxTxBd), 256);
        !tx_descriptors) {
      return failed_at("TX descriptor ring(CH12) size=512");
    }
    if (rxq_descriptors = pool->alloc(kDmaRingSize * sizeof(AxRxBd), 256);
        !rxq_descriptors) {
      return failed_at("RXQ descriptor ring size=512");
    }
    if (rpq_descriptors = pool->alloc(kDmaRingSize * sizeof(AxRxBd), 256);
        !rpq_descriptors) {
      return failed_at("RPQ descriptor ring size=512");
    }
    for (std::size_t idx = 0; idx < data_tx.size(); ++idx) {
      auto& ring = data_tx[idx];
      const char* rn = idx == 0 ? "ACH0" : "CH8";
      if (ring.descriptors = pool->alloc(kDmaRingSize * sizeof(AxTxBd), 256);
          !ring.descriptors) {
        return failed_at(std::string(rn) + " descriptor ring size=512");
      }
      for (std::size_t s = 0; s < kDmaRingSize; ++s) {
        std::string what = std::string(rn) + " TXWD page slot[" + std::to_string(s) + "]";
        ring.wd_pages[s] = pool->alloc(kDataTxWdPageBytes, 128);
        if (!ring.wd_pages[s]) return failed_at(what + " size=128 align=128");
      }
      for (std::size_t s = 0; s < kDmaRingSize; ++s) {
        std::string what = std::string(rn) + " payload buffer[" + std::to_string(s) + "]";
        ring.payloads[s] = pool->alloc(kDataTxMaxPayloadBytes, 64);
        if (!ring.payloads[s])
          return failed_at(what + " size=" + std::to_string(kDataTxMaxPayloadBytes) + " align=64");
      }
    }
    for (std::size_t i = 0; i < kDmaRingSize; ++i) {
      tx_buffers[i] = pool->alloc_page();
      if (!tx_buffers[i]) return failed_at("CH12 TX buffer[" + std::to_string(i) + "] size=4096");
    }
    if (compact) {
      for (std::size_t i = 0; i < kDmaRingSize; ++i) {
        rxq_buffers[i] = pool->alloc(kRxCompactBufferBytes, 256);
        if (!rxq_buffers[i]) {
          return failed_at("RXQ compact buffer[" + std::to_string(i) + "] size=4096");
        }
      }
    }
    for (std::size_t i = 0; i < kDmaRingSize; ++i) {
      rpq_buffers[i] = pool->alloc_page();
      if (!rpq_buffers[i]) return failed_at("RPQ buffer[" + std::to_string(i) + "] size=4096");
    }
    pool->trim();
    pool_pages_used_latched = pool->pages_used();
    if (log) {
      std::ostringstream out;
      out << "rtw8852a: DMA buffers allocated layout=" << layout << ' ' << pool_stats()
          << " tx_descriptors=" << tx_descriptors.size << " rxq_descriptors="
          << rxq_descriptors.size << " rpq_descriptors=" << rpq_descriptors.size
          << " rxq_buffer_bytes=" << rxq_buffers[0].size
          << " data_wd_slots=2x64 txwd_bytes=" << kDataTxWdPageBytes
          << " payload_bytes=" << kDataTxMaxPayloadBytes;
      log(out.str());
    }
    // Populate RXBD/RPQ descriptors only after every allocation succeeded.
    for (std::size_t i = 0; i < kDmaRingSize; ++i) {
      const auto rxq = AxRxBd{static_cast<std::uint16_t>(rxq_buffers[i].size),
                               pack_bd_opt(rxq_buffers[i].pa),
                               static_cast<std::uint32_t>(rxq_buffers[i].pa)};
      const auto rpq = AxRxBd{static_cast<std::uint16_t>(rpq_buffers[i].size),
                               pack_bd_opt(rpq_buffers[i].pa),
                               static_cast<std::uint32_t>(rpq_buffers[i].pa)};
      std::memcpy(rxq_descriptors.va + i * sizeof(rxq), &rxq, sizeof(rxq));
      std::memcpy(rpq_descriptors.va + i * sizeof(rpq), &rpq, sizeof(rpq));
    }
    std::atomic_thread_fence(std::memory_order_seq_cst);
    return true;
  };

  std::string full_error;
  std::string compact_error;
  for (int attempt = 1; attempt <= 2; ++attempt) {
    if (allocate_layout(false, kDmaPoolPages, kDmaMinPoolPages)) {
      error.clear();
      return true;
    }
    full_error = error;
    if (log) {
      log("rtw8852a: DMA full RX layout attempt " + std::to_string(attempt) +
          "/2 failed: " + error);
    }
    reset_buffers();
    pool.reset();
  }
  for (int attempt = 1; attempt <= 2; ++attempt) {
    if (allocate_layout(true, kDmaCompactPoolPages, kDmaCompactMinPoolPages)) {
      error.clear();
      if (log) {
        log("rtw8852a: DMA compact RX fallback succeeded after full layout failure: " +
            full_error);
        log("rtw8852a: WARNING compact RX buffers are 4096B (64 ring); a buffer also holds "
            "RX info/RXD, so normal small Beacon/management frames stay one buffer but "
            "near-page-size/large MPDUs need hardware FS/LS segmentation (parser supports it; "
            "unverified for 4095B RX) because full11498 layout was unavailable");
      }
      return true;
    }
    compact_error = error;
    if (log) {
      log("rtw8852a: DMA compact RX layout attempt " + std::to_string(attempt) +
          "/2 failed: " + error);
    }
    reset_buffers();
    pool.reset();
  }
  compact_rx_layout = false;
  pool_pages_locked_latched = 0;
  pool_pages_used_latched = 0;
  error = "AX DMA payload/RX buffer allocation failed below 4 GiB; full11498: " +
          full_error + "; compact4096: " + compact_error;
  return false;
}

bool Rtw8852aDma::Impl::pcie_pre_init(std::string& error) {
  // pci.c:3090-3165 rtw89_pci_ops_mac_pre_init_ax, with the no-op branches for
  // RTL8852A removed: ber has no quirk for rtw8852ae, dphy_delay/autok_x/
  // auto_refclk are rtl885xb-only, autoload/l12/gen2/l1/wd_exit_l1/io_rcy are
  // RTL8852C-only.  All remaining AX writes are below.
  if (!set_bits(kRaxPcieInitCfg1, kDisRxdmaPrefetch, error, "RXDMA prefetch threshold"))
    return false;
  if (!clear_bits(kRaxPciePsCtrl, kL1OffPwrOffEn, error, "L1-off power-off")) return false;
  // pci.c:2548-2593: deglitch GEN1/GEN2 and L2 RXEN latency GEN1/GEN2.
  if (!mdio_write16_clear(kRacRegAna24, kDeglitchMask, kPciePhyGen1, error) ||
      !mdio_write16_clear(kRacRegAna24, kDeglitchMask, kPciePhyGen2, error) ||
      !mdio_write16_clear(kRacRegAna26, kRxenMask, kPciePhyGen1, error) ||
      !mdio_write16_clear(kRacRegAna26, kRxenMask, kPciePhyGen2, error)) {
    error = "AX PCIe PHY calibration write failed: " + error;
    return false;
  }
  if (!clear_bits(kRaxSysPwCtrl, kPsusOffCapcEn, error, "APHY power cut")) return false;
  if (!set_bits(kRaxSysSdioCtrl, kPcieDisL2CtrlLdoHci, error, "HCI LDO enable"))
    return false;
  if (!clear_bits(kRaxSysSdioCtrl, kPcieDisWlsusAftPdn, error, "HCI LDO suspend"))
    return false;
  if (!set_bits(kRaxHciOptCtrl, kWakeCtrl, error, "PCIe power wake")) return false;
  if (!clear_bits(kRaxPcieExpCtrl, kSicEnForceClkreq, error, "SIC force clkreq"))
    return false;
  // rtw89_pci_set_lbc: LBC enabled, 2 ms timer, flag+enable.
  if (!replace_bits(kRaxLbcWatchdog, kLbcTimerMask, 8, error, "LBC timer")) return false;
  if (!set_bits(kRaxLbcWatchdog, kLbcFlag | kLbcEn, error, "LBC enable")) return false;
  // rtw89_pci_set_dbg (pci.c:2720-2751).
  if (!set_bits(kRaxPcieDbgCtrl, kAsffFullNoStk | kEnStuckDbg, error, "PCIe debug ctrl"))
    return false;
  if (!replace_bits(kRaxPcieExpCtrl, kAsffFullNoStk | kEnStuckDbg, kEnStuckDbg,
                    error, "PCIe stuck debug"))
    return false;
  if (!set_bits(kRaxPcieExpCtrl, kEnChkdscNoRxStuck, error, "RX stuck check")) return false;
  if (!set_bits(kRaxPcieInitCfg1, kRdxKeeperTx | kRdxKeeperRx, error, "keep registers"))
    return false;
  if (!set_bits(kRaxPcieDmaStop1, kStopWpdma, error, "stop WPDMA")) return false;
  // rtw89_pci_ctrl_dma_all(false).
  if (!set_bits(kRaxPcieDmaStop1, kStopPcieIo, error, "stop PCIe I/O")) return false;
  if (!clear_bits(kRaxPcieInitCfg1, kTxHciEnable | kRxHciEnable, error, "leave HCI DMA"))
    return false;
  // rtw89_pci_poll_dma_all_idle; Windows scheduling needs a larger bounded
  // timeout than Linux's 100 us, but the exact masks/registers are unchanged.
  if (!poll_bits(kRaxPcieDmaBusy1, kDmaBusy1Check, 0, 500ms, "TX DMA channels idle",
                 error) ||
      !poll_bits(kRaxPcieDmaBusy2, kDmaBusy2Check, 0, 500ms, "TX CH10/11 idle", error) ||
      !poll_bits(kRaxPcieDmaBusy1, kRxqRpqBusy, 0, 500ms, "RX DMA channels idle",
                 error))
    return false;
  // rtw89_pci_clr_idx_all_ax (pci.c:2887-2907).
  if (!set_bits(kRaxTxbdRwptrClr1, kTxbdClr1All, error, "TX BD index clear") ||
      !set_bits(kRaxTxbdRwptrClr2, kTxbdClr2All, error, "TX CH10/11 index clear") ||
      !set_bits(kRaxRxbdRwptrClr, kRxbdClrAll, error, "RX BD index clear"))
    return false;
  // rtw89_pci_mode_op (pci.c:2973-3057), rtw8852a_pci_info:
  // trunc TX/RX, packet RX, TX2048B/RX128B bursts, WD 256ns both, LATENCY
  // multi-tag, eight tags, 8-byte host address info.
  if (cv == kChipCbv) {
    if (!set_bits(kRaxPcieInitCfg1, kTxTruncMode | kRxTruncMode, error,
                  "TX/RX trunc mode CBV"))
      return false;
  }
  if (!clear_bits(kRaxPcieInitCfg1, kRxbdModeSep, error, "RX BD packet mode")) return false;
  if (!replace_bits(kRaxPcieInitCfg1, kMaxTxDmaMask, 7, error, "TX burst 2048B") ||
      !replace_bits(kRaxPcieInitCfg1, kMaxRxDmaMask, 3, error, "RX burst 128B") ||
      !set_bits(kRaxPcieInitCfg1, kLatencyControl, error, "multi tag latency"))
    return false;
  if (!replace_bits(kRaxPcieExpCtrl, kMaxTagNumMask, 7, error, "eight tags")) return false;
  if (!replace_bits(kRaxPcieInitCfg2, kWdItvlIdleMask, 1, error, "WD idle interval") ||
      !replace_bits(kRaxPcieInitCfg2, kWdItvlActMask, 1, error, "WD active interval"))
    return false;
  if (!set_bits(kRaxTxAddrInfoMode, kHostAddrInfo8bSel, error, "8-byte TX address info") ||
      !clear_bits(kRaxPktinSetting, kWdAddrInfoLength, error, "WD address length"))
    return false;

  // rtw89_pci_ops_reset / rtw89_pci_reset_trx_rings for the rings M2 owns.
  if (!wr16(kRaxCh12TxbdNum, static_cast<std::uint16_t>(kDmaRingSize), error,
            "CH12 TXBD count") ||
      !write32(kRaxCh12BdramCtrl, kBdramCh12, error, "CH12 BDRAM") ||
      !write32(kRaxCh12TxbdDesaL, static_cast<std::uint32_t>(tx_descriptors.pa), error,
               "CH12 TXBD address low") ||
      !write32(kRaxCh12TxbdDesaL + 4, static_cast<std::uint32_t>(tx_descriptors.pa >> 32),
               error, "CH12 TXBD address high"))
    return false;
  // rtw89_pci_reset_trx_rings for data ACH0/CH8: 8-byte TXBD rings, AX dual
  // BDRAM table values, and 64-bit descriptor base (physical is below 4 GiB).
  for (const auto& ring : data_tx) {
    const char* name = ring.channel == Rtw8852aDataTxChannel::Ach0 ? "ACH0" : "CH8";
    if (!wr16(ring.num_reg, static_cast<std::uint16_t>(kDmaRingSize), error, name) ||
        !write32(ring.bdram_reg, ring.bdram_value, error, name) ||
        !write32(ring.desa_reg, static_cast<std::uint32_t>(ring.descriptors.pa), error,
                 name) ||
        !write32(ring.desa_reg + 4,
                 static_cast<std::uint32_t>(ring.descriptors.pa >> 32), error, name)) {
      error = std::string("AX ") + name + " TX ring programming: " + error;
      return false;
    }
  }
  const auto program_rx = [&](std::uint32_t num_reg, std::uint32_t desa_reg,
                              const DmaBuf& descriptors, const char* name) {
    return wr16(num_reg, static_cast<std::uint16_t>(kDmaRingSize), error, name) &&
           write32(desa_reg, static_cast<std::uint32_t>(descriptors.pa), error, name) &&
           write32(desa_reg + 4, static_cast<std::uint32_t>(descriptors.pa >> 32), error,
                   name);
  };
  if (!program_rx(kRaxRxqRxbdNum, kRaxRxqRxbdDesaL, rxq_descriptors, "RXQ ring") ||
      !program_rx(kRaxRpqRxbdNum, kRaxRpqRxbdDesaL, rpq_descriptors, "RPQ ring"))
    return false;
  // RXQ/RPQ host index starts at 0 for rx_ring_eq_is_full=false; no index write
  // is performed by rtw89_pci_reset_trx_rings in that mode.
  if (!set_bits(kRaxPcieInitCfg1, kRstBdram, error, "BDRAM reset request")) return false;
  if (!poll_bits(kRaxPcieInitCfg1, kRstBdram, 0, 500ms, "BDRAM reset completion", error))
    return false;
  // Disable every TX DMA channel except CH12 (pci.c:264-279,3153-3158).
  if (!set_bits(kRaxPcieDmaStop1, kTxStop1Mask, error, "stop all TX DMA channels") ||
      !set_bits(kRaxPcieDmaStop2, kTxStop2All, error, "stop TX CH10/11") ||
      !clear_bits(kRaxPcieDmaStop1, kStopCh12, error, "enable CH12 FWDL DMA"))
    return false;
  // rtw89_pci_ctrl_dma_all(true): clear STOP_PCIEIO and enable HCI TX/RX.
  if (!clear_bits(kRaxPcieDmaStop1, kStopPcieIo, error, "enable PCIe I/O") ||
      !set_bits(kRaxPcieInitCfg1, kTxHciEnable | kRxHciEnable, error, "enable HCI DMA"))
    return false;
  return true;
}

bool Rtw8852aDma::Impl::disable_cpu(std::string& error) {
  // mac.c:4152-4165 rtw89_mac_disable_cpu_ax.
  if (!clear_bits(kRaxPlatformEnable, kWcpuEnable, error, "WCPU disable")) return false;
  if (!clear_bits(kRaxWcpuFwCtrl, kWcpuFwdlEn | kH2cPathRdy | kFwdlPathRdy, error,
                  "WCPU FWDL disable"))
    return false;
  if (!clear_bits(kRaxSysClkCtrl, kCpuClkEn, error, "WCPU clock disable")) return false;
  if (!disable_watchdog(error)) return false;
  if (!clear_bits(kRaxPlatformEnable, kPlatformEnable, error, "platform reset")) return false;
  return set_bits(kRaxPlatformEnable, kPlatformEnable, error, "platform release");
}

bool Rtw8852aDma::Impl::startup_cpu(std::string& error) {
  // mac.c:4167-4212 rtw89_mac_enable_cpu_ax(dlfw=true), reached through
  // fw.c:__rtw89_fw_download -> fwdl_enable_wcpu.  RTL8852A is not rtl885xb.
  std::uint32_t value = 0;
  if (!read32(kRaxPlatformEnable, value, error, "PLATFORM_ENABLE")) return false;
  if (value & kWcpuEnable) {
    error = "WCPU_EN is already set before firmware download: PLATFORM_ENABLE=" +
            hex32(value);
    return false;
  }
  if (!write32(kRaxUdm1, 0, error, "UDM1") || !write32(kRaxUdm2, 0, error, "UDM2") ||
      !write32(kRaxHaltH2cCtrl, 0, error, "HALT_H2C_CTRL") ||
      !write32(kRaxHaltC2hCtrl, 0, error, "HALT_C2H_CTRL") ||
      !write32(kRaxHaltH2c, 0, error, "HALT_H2C") ||
      !write32(kRaxHaltC2h, 0, error, "HALT_C2H"))
    return false;
  if (!set_bits(kRaxSysClkCtrl, kCpuClkEn, error, "WCPU clock enable")) return false;
  if (!read32(kRaxWcpuFwCtrl, value, error, "WCPU_FW_CTRL")) return false;
  value &= ~(kWcpuFwdlEn | kH2cPathRdy | kFwdlPathRdy | kWcpuFwdlStsMask);
  value = (value & ~kWcpuFwdlStsMask) | field(kFwdlInitialState, kWcpuFwdlStsMask);
  value |= kWcpuFwdlEn; // dlfw=true
  if (!write32(kRaxWcpuFwCtrl, value, error, "WCPU_FW_CTRL")) return false;
  // write16_mask(R_AX_BOOT_REASON, boot_reason=0).
  std::uint16_t reason = 0;
  if (!rd16(kRaxBootReason, reason, error, "BOOT_REASON")) return false;
  reason = static_cast<std::uint16_t>((reason & ~kBootReasonMask) |
                                      field(0, kBootReasonMask));
  if (!wr16(kRaxBootReason, reason, error, "BOOT_REASON")) return false;
  return set_bits(kRaxPlatformEnable, kWcpuEnable, error, "WCPU enable");
}

bool Rtw8852aDma::Impl::wait_wcpu_bit(std::uint32_t bit, std::chrono::milliseconds timeout,
                                      const char* what, std::string& error) {
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  std::uint32_t value = 0;
  do {
    std::string rx_error;
    if (!pump_rx(rx_error)) {
      error = std::string("RXQ poll while waiting for ") + what + ": " + rx_error;
      return false;
    }
    if (!read32(kRaxWcpuFwCtrl, value, error, "WCPU_FW_CTRL")) return false;
    if (value & bit) return true;
    std::this_thread::sleep_for(1ms);
  } while (std::chrono::steady_clock::now() < deadline);
  error = std::string(what) + " timeout: WCPU_FW_CTRL=" + hex32(value) + " expected bit " +
          hex32(bit);
  return false;
}

bool Rtw8852aDma::Impl::wait_tx_consumed(std::uint16_t producer, std::string& error) {
  // pci.c:1340-1380,1420-1430: producer is the low 16-bit host index; hardware
  // completion is TXBD_HW_IDX_MASK[27:16] of the same index register.  Windows
  // uses a bounded millisecond poll (Linux's flush loop is only ~60 us).
  const auto deadline = std::chrono::steady_clock::now() + 1000ms;
  std::uint32_t index = 0;
  do {
    std::string rx_error;
    if (!pump_rx(rx_error)) {
      error = "RXQ poll while waiting for CH12 completion: " + rx_error;
      return false;
    }
    if (!read32(kRaxCh12TxbdIdx, index, error, "CH12 TXBD index")) return false;
    if (((index & kTxbdHwIdxMask) >> 16) == producer) return true;
    std::this_thread::sleep_for(1ms);
  } while (std::chrono::steady_clock::now() < deadline);
  error = "CH12 completion timeout: producer=" + std::to_string(producer) +
          " index=" + hex32(index);
  return false;
}

bool Rtw8852aDma::Impl::send_fwcmd(std::span<const std::uint8_t> packet,
                                   bool firmware_download, std::string& error) {
  // rtw89_pci_fwcmd_submit (pci.c:1571-1605) + rtw89_h2c_tx(fwdl) semantics.
  if (packet.empty() || packet.size() > 0x3fffu) {
    error = "invalid RTL8852AE firmware packet length " + std::to_string(packet.size());
    return false;
  }
  const std::uint16_t slot = tx_producer;
  const std::size_t packet_size = sizeof(std::array<std::uint8_t, 24>) + packet.size();
  if (slot >= kDmaRingSize || !tx_buffers[slot] ||
      packet_size > tx_buffers[slot].size) {
    error = "RTL8852AE CH12 slot cannot hold firmware packet";
    return false;
  }
  const auto txwd = build_fwcmd_txwd(static_cast<std::uint16_t>(packet.size()),
                                     firmware_download);
  std::memcpy(tx_buffers[slot].va, txwd.data(), txwd.size());
  std::memcpy(tx_buffers[slot].va + txwd.size(), packet.data(), packet.size());
  const std::uint64_t pa = tx_buffers[slot].pa;
  const AxTxBd bd{static_cast<std::uint16_t>(packet_size),
                  static_cast<std::uint16_t>(kTxbdLs | pack_bd_opt(pa)),
                  static_cast<std::uint32_t>(pa)};
  std::memcpy(tx_descriptors.va + slot * sizeof(bd), &bd, sizeof(bd));
  std::atomic_thread_fence(std::memory_order_seq_cst);
  tx_producer = static_cast<std::uint16_t>((slot + 1) % kDmaRingSize);
  if (!proxy.write16(kRaxCh12TxbdIdx, tx_producer)) {
    error = "could not advance RTL8852AE CH12 producer index";
    return false;
  }
  ++tx_submitted;
  return wait_tx_consumed(tx_producer, error);
}

bool Rtw8852aDma::Impl::drain_ring(std::uint32_t index_address,
                                   std::uint32_t& hw_index, const char* name,
                                   std::string& error) {
  const std::uint32_t raw = proxy.read32(index_address);
  if (proxy.failed()) {
    error = std::string(name) + " index read failed";
    return false;
  }
  hw_index = (raw & kTxbdHwIdxMask) >> 16;
  if (hw_index >= kDmaRingSize) {
    error = std::string(name) + " invalid hardware index " + hex32(raw);
    return false;
  }
  return true;
}

bool Rtw8852aDma::Impl::pump_rx(std::string& error) {
  // RXQ: rtw89_pci_get_rx_skb_idx / rxbd_recalc (pci.c:152-163,322-335).
  // wp/rp start at 0; the hardware increments the upper index as buffers are
  // completed, and the host returns its next buffer by writing the low index.
  std::uint32_t hw = 0;
  if (!drain_ring(kRaxRxqRxbdIdx, hw, "RXQ", error)) return false;
  bool consumed = false;
  while (rxq_host != hw) {
    const DmaBuf& buffer = rxq_buffers[rxq_host];
    if (!buffer) {
      error = "RXQ reported a buffer without backing memory";
      return false;
    }
    std::atomic_thread_fence(std::memory_order_acquire);
    const std::uint8_t* raw = buffer.va;
    const std::uint32_t info = read_le32(raw);
    const bool fs = ((info >> 15) & 1u) != 0;
    const bool ls = ((info >> 14) & 1u) != 0;
    const std::uint32_t len = info & 0x3fffu;
    const std::uint32_t rxd0 = read_le32(raw + 4);
    const std::uint32_t pkt_size = rxd0 & 0x3fffu;
    const std::uint32_t shift = (rxd0 >> 14) & 3u;
    const std::uint32_t rpkt_type = (rxd0 >> 24) & 0x0fu; // AX_RXD_RPKT_TYPE_MASK
    const std::uint32_t drv_info = (rxd0 >> 28) & 7u;
    const bool long_rxd = (rxd0 >> 31) != 0;
    const std::uint32_t rxd_len = long_rxd ? 32u : 16u;
    const std::uint32_t payload_offset = 4u + shift * 2u + drv_info * 8u + rxd_len;
    ++rxq_seen;
    // Capture every non-C2H receive segment (WiFi data/management or PHY
    // status reports) before the host index is returned.  The new AX RX
    // parser owns descriptor interpretation/reassembly; it receives a copy of
    // raw[4..len], which begins at rxd->dword0.  Linux AX keeps shift=0, but
    // the raw descriptor is preserved so the parser can follow that rule.
    // Only a complete FS+LS C2H is consumed by the firmware report path.
    // A continuation segment (!FS) has payload, not an RXD, at raw+4; copy it
    // verbatim so the AX reassembler can append it to the pending MPDU.
    const bool is_c2h_segment = fs && ls && rpkt_type == 10u;
    if (!is_c2h_segment && len >= 4 && len <= buffer.size) {
      Rtw8852aRawRxBuffer captured;
      captured.rx_info = info;
      captured.data.assign(raw + 4, raw + len);
      raw_rx_buffers.push_back(std::move(captured));
    }
    if (!fs || !ls) {
      ++malformed_rx;
      if (malformed_rx <= 4) {
        std::ostringstream out;
        out << "rtw8852a: RXQ buffer " << rxq_host << " fragmented/unsupported fs=" << fs
            << " ls=" << ls << " len=" << len << " info=" << hex32(info);
        if (log_sink) log_sink(out.str());
      }
    } else if (len > buffer.size || len < payload_offset) {
      ++malformed_rx;
      if (malformed_rx <= 4) {
        std::ostringstream out;
        out << "rtw8852a: RXQ buffer " << rxq_host << " malformed info_len=" << len
            << " payload_offset=" << payload_offset << " pkt_size=" << pkt_size
            << " rxd0=" << hex32(rxd0) << " rxd_len=" << rxd_len;
        if (log_sink) log_sink(out.str());
      }
    } else if (rpkt_type == 10u) { // RTW89_CORE_RX_TYPE_C2H
      ++c2h_seen;
      const std::uint8_t* c2h = raw + payload_offset;
      const std::uint32_t available = len - payload_offset;
      const std::uint32_t c2h_w0 = read_le32(c2h);
      const std::uint32_t c2h_w1 = read_le32(c2h + 4);
      const std::uint32_t c2h_len = c2h_w1 & 0x3fffu;
      std::ostringstream out;
      out << "rtw8852a: C2H slot=" << rxq_host << " bytes=" << available
          << " hdr_len=" << c2h_len << " cat=" << (c2h_w0 & 3u)
          << " class=" << ((c2h_w0 >> 2) & 0x3fu)
          << " func=" << ((c2h_w0 >> 8) & 0xffu) << " w0=" << hex32(c2h_w0)
          << " w1=" << hex32(c2h_w1);
      if (c2h_len < 8 || c2h_len > available) {
        ++malformed_rx;
        out << " [malformed C2H length]";
      } else {
        // Keep the firmware's own header length, not any RX padding.
        c2h_reports.emplace_back(c2h, c2h + c2h_len);
      }
      if (log_sink) log_sink(out.str());
    }
    rxq_host = static_cast<std::uint16_t>((rxq_host + 1) % kDmaRingSize);
    consumed = true;
  }
  if (consumed) {
    std::atomic_thread_fence(std::memory_order_seq_cst);
    if (!proxy.write16(kRaxRxqRxbdIdx, rxq_host)) {
      error = "RXQ host index return write failed";
      return false;
    }
  }
  // RPQ carries TX completion release reports (RPP).  Linux release_tx_skbs
  // (pci.c:663-711) reads the AX RX descriptor at raw+4 and walks 4-byte RPP
  // records from desc.offset+rxd_len to rx_info.len.  Completed buffers are
  // always returned with the same AX index layout as RXQ.
  std::uint32_t rpq_hw = 0;
  if (!drain_ring(kRaxRpqRxbdIdx, rpq_hw, "RPQ", error)) return false;
  const bool rpq_consumed = rpq_hw != rpq_host;
  while (rpq_hw != rpq_host) {
    const DmaBuf& buffer = rpq_buffers[rpq_host];
    if (!buffer) {
      error = "RPQ reported a buffer without backing memory";
      return false;
    }
    std::atomic_thread_fence(std::memory_order_acquire);
    const std::uint8_t* raw = buffer.va;
    const std::uint32_t info = read_le32(raw);
    const bool fs = ((info >> 15) & 1u) != 0;
    const bool ls = ((info >> 14) & 1u) != 0;
    const std::uint32_t len = info & 0x3fffu;
    if (fs && ls && len >= 8 && len <= buffer.size) {
      const std::uint32_t rxd0 = read_le32(raw + 4);
      const std::uint32_t rxd_len = ((rxd0 >> 31) & 1u) ? 32u : 16u;
      const std::uint32_t drv_len = ((rxd0 >> 28) & 7u) * 8u;
      const std::uint32_t offset = 4u + rxd_len + drv_len; // AX shift stays 0
      if (offset <= len) {
        for (std::uint32_t at = offset; at + 4u <= len; at += 4u) {
          const std::uint32_t dword = read_le32(raw + at);
          Rtw8852aRppReport report;
          report.raw = dword;
          report.mac_id = static_cast<std::uint8_t>(dword & 0xffu);
          report.qsel = static_cast<std::uint8_t>((dword >> 8) & 0x1fu);
          report.tx_status = static_cast<std::uint8_t>((dword >> 13) & 7u);
          report.seq = static_cast<std::uint16_t>((dword >> 16) & 0x7fffu);
          report.polluted = ((dword >> 31) & 1u) != 0;
          rpp_reports.push_back(report);
          // TXWD page seq is the ring slot index.  Only report completion
          // releases the host page; status values are left for the TX layer.
          if (report.seq < kDmaRingSize) {
            const bool is_ach0_data = report.qsel <= 0x03u;
            const bool is_ch8_mgmt = report.qsel == 0x12u;
            if (is_ach0_data) data_tx[0].in_flight[report.seq] = false;
            if (is_ch8_mgmt) data_tx[1].in_flight[report.seq] = false;
          }
        }
      }
    }
    ++rpq_seen;
    rpq_host = static_cast<std::uint16_t>((rpq_host + 1) % kDmaRingSize);
  }
  if (rpq_consumed) {
    std::atomic_thread_fence(std::memory_order_seq_cst);
    if (!proxy.write16(kRaxRpqRxbdIdx, rpq_host)) {
      error = "RPQ host index return write failed";
      return false;
    }
  }
  return true;
}

bool Rtw8852aDma::Impl::wait_firmware_ready(std::string& error) {
  // fw.c:rtw89_fw_check_rdy -> mac.c:7490 fw_get_rdy_ax:
  // FIELD_GET(B_AX_WCPU_FWDL_STS_MASK[7:5], R_AX_WCPU_FW_CTRL) == 7.
  const auto deadline = std::chrono::steady_clock::now() + 5s;
  std::uint32_t ctrl = 0;
  do {
    std::string rx_error;
    if (!pump_rx(rx_error)) {
      error = "RXQ poll while waiting for WCPU firmware ready: " + rx_error;
      return false;
    }
    if (!read32(kRaxWcpuFwCtrl, ctrl, error, "WCPU_FW_CTRL")) return false;
    const std::uint32_t status = (ctrl & kWcpuFwdlStsMask) >> 5;
    if (status == kFwdlWcpuFwInitRdy) return true;
    if (status == 2u || status == 3u || status == 4u) {
      const char* why = status == 2u   ? "firmware checksum failure"
                        : status == 3u ? "firmware security failure"
                                       : "firmware CV mismatch";
      error = std::string(why) + " (WCPU_FW_CTRL=" + hex32(ctrl) + ")";
      return false;
    }
    std::this_thread::sleep_for(1ms);
  } while (std::chrono::steady_clock::now() < deadline);
  error = "WCPU firmware init timeout: WCPU_FW_CTRL=" + hex32(ctrl) +
          " status=" + std::to_string((ctrl & kWcpuFwdlStsMask) >> 5);
  return false;
}

bool Rtw8852aDma::Impl::download_firmware(
    const std::filesystem::path& firmware_directory, std::string& error,
    const std::function<void(const std::string&)>& log) {
  if (firmware_started) {
    error = "RTL8852AE firmware download already started in this DMA session";
    return false;
  }
  log_sink = log;
  FirmwareImage image;
  std::string detail;
  const auto select_error = select_firmware_for_cv(
      firmware_directory, cv, image, &detail, FirmwareFamily::Rtw8852a);
  if (select_error != FirmwareError::None) {
    error = "RTL8852AE firmware select failed: " +
            (detail.empty() ? std::string(firmware_error_string(select_error)) : detail);
    return false;
  }
  if (image.family != FirmwareFamily::Rtw8852a ||
      image.part_size != kFwdlAxPartSize || image.chunks.empty() ||
      image.bbmcu0_element != kNoElement) {
    error = "RTL8852AE firmware invariants violated (family/part_size=2020/chunks/no-BBMCU0)";
    return false;
  }
  for (const auto& chunk : image.chunks) {
    if (chunk.size == 0 || chunk.size > kFwdlAxPartSize ||
        image.bytes_at(chunk.payload_offset, chunk.size).size() != chunk.size) {
      error = "RTL8852AE firmware chunk table is invalid";
      return false;
    }
  }
  {
    std::ostringstream out;
    out << "rtw8852a: selected " << image.source.filename().string() << " WCPU "
        << static_cast<unsigned>(image.major_version) << '.'
        << static_cast<unsigned>(image.minor_version) << '.'
        << static_cast<unsigned>(image.sub_version) << '.'
        << static_cast<unsigned>(image.subindex) << " CV " << static_cast<unsigned>(image.selected_cv)
        << ", v" << static_cast<unsigned>(image.header_version) << " header "
        << image.header_length << " bytes, " << image.sections.size() << " sections, "
        << image.chunks.size() << " chunks at part_size " << image.part_size
        << ", ELM records " << image.elements.size() << " (no BBMCU0)";
    if (log) log(out.str());
    log_sink = log;
  }

  // fw.c:__rtw89_fw_download: mac->disable_cpu, then fwdl_enable_wcpu with
  // dlfw=true.  The latter is rtw89_mac_enable_cpu_ax (mac.c:4167-4212).
  if (!disable_cpu(error)) return false;
  if (!startup_cpu(error)) return false;
  if (log) log("rtw8852a: WCPU started in FWDL mode; waiting for H2C path ready");
  if (!wait_wcpu_bit(kH2cPathRdy, 2s, "WCPU H2C path ready", error)) return false;

  // fw.c:1971-1996,2143-2175: header is sent as H2C, then FWDL_PATH_RDY is
  // awaited and halt controls cleared.  The existing generic helper builds
  // exactly [8-byte H2C FWHDR_DL header][v0 FWDL header with w7 part_size].
  std::vector<std::uint8_t> h2c_header;
  detail.clear();
  const auto header_error =
      build_fwdl_h2c_header(image, 0, h2c_header, &detail);
  if (header_error != FirmwareError::None) {
    error = "RTL8852AE FWDL header build failed: " +
            (detail.empty() ? std::string(firmware_error_string(header_error)) : detail);
    return false;
  }
  if (h2c_header.size() != 8 + image.header_length) {
    error = "RTL8852AE FWDL H2C header unexpected size " +
            std::to_string(h2c_header.size());
    return false;
  }
  if (!send_fwcmd(h2c_header, false, error)) {
    error = "RTL8852AE H2C FWDL header transmit failed: " + error;
    return false;
  }
  if (log) {
    log("rtw8852a: H2C FWDL header sent (" + std::to_string(h2c_header.size()) +
        " bytes); waiting for FWDL path ready");
  }
  if (!wait_wcpu_bit(kFwdlPathRdy, 2s, "WCPU FWDL path ready", error)) return false;
  if (!write32(kRaxHaltH2cCtrl, 0, error, "HALT_H2C_CTRL clear") ||
      !write32(kRaxHaltC2hCtrl, 0, error, "HALT_C2H_CTRL clear"))
    return false;

  if (log) {
    log("rtw8852a: WCPU FWDL path active; sending raw chunks as 24-byte-TXWD FWDL packets");
  }
  for (std::size_t i = 0; i < image.chunks.size(); ++i) {
    const auto& chunk = image.chunks[i];
    const auto bytes = image.bytes_at(chunk.payload_offset, chunk.size);
    if (!send_fwcmd(bytes, true, error)) {
      error = "RTL8852AE FWDL chunk " + std::to_string(i) + "/" +
              std::to_string(image.chunks.size()) + " (section " +
              std::to_string(chunk.section_index) + ", address 0x" + hex32(chunk.download_address) +
              ", section offset " + std::to_string(chunk.section_offset) + ") failed: " + error;
      return false;
    }
    if (log && ((i + 1) % 32 == 0 || i + 1 == image.chunks.size())) {
      log("rtw8852a: FWDL progress " + std::to_string(i + 1) + "/" +
          std::to_string(image.chunks.size()) + " chunks, CH12 producer=" +
          std::to_string(tx_producer));
    }
  }
  std::this_thread::sleep_for(5ms);
  if (!wait_firmware_ready(error)) return false;

  // The pinned normal image needs no BBMCU0.  Give firmware a brief moment to
  // flush its C2H log/ack reports so -log captures whether RXQ was exercised.
  for (int i = 0; i < 10; ++i) {
    std::string rx_error;
    if (!pump_rx(rx_error)) {
      if (log) log("rtw8852a: warning: final RXQ poll failed: " + rx_error);
      break;
    }
    std::this_thread::sleep_for(1ms);
  }
  std::uint32_t ctrl = 0;
  if (!read32(kRaxWcpuFwCtrl, ctrl, error, "WCPU_FW_CTRL final")) return false;
  firmware_started = true;
  if (log) {
    std::ostringstream out;
    out << "rtw8852a: WCPU firmware init ready: WCPU_FW_CTRL=" << hex32(ctrl)
        << " status=" << ((ctrl & kWcpuFwdlStsMask) >> 5) << "; TX commands="
        << tx_submitted << ", RXQ buffers=" << rxq_seen << ", C2H=" << c2h_seen
        << ", malformed RX=" << malformed_rx << ", RPQ releases=" << rpq_seen;
    log(out.str());
  }
  return true;
}

Rtw8852aDma::Rtw8852aDma(Rtw89Proxy& proxy) : impl_(std::make_unique<Impl>(proxy)) {}

Rtw8852aDma::~Rtw8852aDma() {
  // If the hardware may still own the DMA rings, never release the AWE pages
  // underneath it.  Deliberately leak the pool until process teardown; the
  // regproxy replay remains armed as the last line of defence.
  if (impl_ && impl_->pool && impl_->armed && !impl_->dma_stopped) {
    static_cast<void>(impl_->pool.release());
  }
}

bool Rtw8852aDma::init(std::uint8_t cv, std::string& error,
                       const std::function<void(const std::string&)>& log) {
  if (!impl_) {
    error = "RTL8852AE DMA object is not constructed";
    return false;
  }
  if (impl_->armed && !impl_->dma_stopped) {
    error = "RTL8852AE DMA is already armed";
    return false;
  }
  error.clear();
  auto close_ops = make_close_ops();
  if (!impl_->proxy.set_close_ops(close_ops)) {
    error = "could not arm RTL8852AE HAXI close operations";
    return false;
  }
  impl_->armed = true;
  impl_->dma_stopped = false;
  impl_->cv = cv;
  impl_->log_sink = log;
  if (!impl_->prepare_dmac(error)) return false;
  if (log) log("rtw8852a: DMAC/DLE/HFC firmware-only pre-init complete (H2C FC enabled)");
  if (!impl_->allocate_dma(error, log)) return false;
  if (!impl_->pcie_pre_init(error)) return false;
  initialized_ = true;
  if (log) {
    log("rtw8852a: AX PCIe pre-init complete; CH12 TX ring, RXQ and RPQ RX rings "
        "programmed (64 entries each, buffers below 4 GiB)");
  }
  return true;
}

bool Rtw8852aDma::load_and_start(
    const std::filesystem::path& firmware_directory, std::string& error,
    const std::function<void(const std::string&)>& log) {
  if (!initialized_ || !impl_) {
    error = "RTL8852AE firmware download requires a completed DMA init";
    return false;
  }
  error.clear();
  return impl_->download_firmware(firmware_directory, error, log);
}

bool Rtw8852aDma::send_h2c(std::span<const std::uint8_t> packet,
                           std::string& error) {
  if (!impl_ || !initialized_ || !impl_->firmware_started) {
    error = "RTL8852AE H2C requires a started firmware session";
    return false;
  }
  error.clear();
  return impl_->send_fwcmd(packet, false, error);
}

bool Rtw8852aDma::pump_c2h(std::string& error) {
  if (!impl_ || !initialized_) {
    error = "RTL8852AE C2H pump requires an initialized DMA session";
    return false;
  }
  error.clear();
  return impl_->pump_rx(error);
}

std::vector<std::vector<std::uint8_t>> Rtw8852aDma::take_c2h_reports() {
  if (!impl_) return {};
  std::vector<std::vector<std::uint8_t>> reports;
  reports.swap(impl_->c2h_reports);
  return reports;
}

std::vector<Rtw8852aRawRxBuffer> Rtw8852aDma::take_raw_rx_buffers() {
  if (!impl_) return {};
  std::vector<Rtw8852aRawRxBuffer> buffers;
  buffers.swap(impl_->raw_rx_buffers);
  return buffers;
}

std::vector<Rtw8852aRppReport> Rtw8852aDma::take_rpp_reports() {
  if (!impl_) return {};
  std::vector<Rtw8852aRppReport> reports;
  reports.swap(impl_->rpp_reports);
  return reports;
}

bool Rtw8852aDma::acquire_data_tx_page(Rtw8852aDataTxChannel channel,
                                       Rtw8852aDataTxPage& page,
                                       std::string& error) {
  if (!impl_ || !initialized_) {
    error = "data TX page requires initialized AX DMA";
    return false;
  }
  const std::size_t index =
      channel == Rtw8852aDataTxChannel::Ach0 ? 0u : 1u;
  if (channel != Rtw8852aDataTxChannel::Ach0 &&
      channel != Rtw8852aDataTxChannel::Ch8Mgmt) {
    error = "unsupported AX data TX channel";
    return false;
  }
  auto& ring = impl_->data_tx[index];
  const std::uint16_t slot = ring.producer;
  if (slot >= kDmaRingSize || ring.in_flight[slot]) {
    error = std::string(channel == Rtw8852aDataTxChannel::Ach0 ? "ACH0" : "CH8") +
            " TX ring full: no free TXWD page at slot " + std::to_string(slot) +
            " (waiting for RPP release)";
    return false;
  }
  auto wd = std::span<std::uint8_t>(
      reinterpret_cast<std::uint8_t*>(ring.wd_pages[slot].va),
      static_cast<std::size_t>(ring.wd_pages[slot].size));
  auto payload = std::span<std::uint8_t>(
      reinterpret_cast<std::uint8_t*>(ring.payloads[slot].va),
      static_cast<std::size_t>(ring.payloads[slot].size));
  std::fill(wd.begin(), wd.end(), 0);
  page = Rtw8852aDataTxPage{};
  page.slot = slot;
  page.sequence = slot;
  page.txwd_page = wd;
  page.payload = payload;
  page.txwd_pa = ring.wd_pages[slot].pa;
  page.payload_pa = ring.payloads[slot].pa;
  error.clear();
  return true;
}

bool Rtw8852aDma::submit_data_tx_page(Rtw8852aDataTxChannel channel,
                                      std::uint16_t slot, std::uint16_t txwd_len,
                                      std::uint16_t payload_len, std::string& error) {
  if (!impl_ || !initialized_) {
    error = "data TX submit requires initialized AX DMA";
    return false;
  }
  if (channel != Rtw8852aDataTxChannel::Ach0 &&
      channel != Rtw8852aDataTxChannel::Ch8Mgmt) {
    error = "unsupported AX data TX channel";
    return false;
  }
  auto& ring = impl_->data_tx[channel == Rtw8852aDataTxChannel::Ach0 ? 0u : 1u];
  const char* name = channel == Rtw8852aDataTxChannel::Ach0 ? "ACH0" : "CH8";
  if (slot != ring.producer || slot >= kDmaRingSize) {
    error = std::string(name) + " TX submit slot " + std::to_string(slot) +
            " is not the next producer " + std::to_string(ring.producer);
    return false;
  }
  if (txwd_len == 0 || txwd_len > kDataTxWdPageBytes ||
      payload_len == 0 || payload_len > kDataTxMaxPayloadBytes ||
      ring.payloads[slot].size < payload_len) {
    error = std::string(name) + " TX submit invalid lengths txwd=" +
            std::to_string(txwd_len) + " payload=" + std::to_string(payload_len);
    return false;
  }
  const std::uint64_t wd_pa = ring.wd_pages[slot].pa;
  AxTxBd txbd{};
  txbd.length = txwd_len;
  txbd.opt = static_cast<std::uint16_t>(kTxbdLs | pack_bd_opt(wd_pa));
  txbd.dma = static_cast<std::uint32_t>(wd_pa);
  std::memcpy(reinterpret_cast<std::uint8_t*>(ring.descriptors.va) +
                  static_cast<std::size_t>(slot) * sizeof(AxTxBd),
              &txbd, sizeof(txbd));
  ring.in_flight[slot] = true;
  const std::uint16_t next = static_cast<std::uint16_t>((slot + 1) % kDmaRingSize);
  std::atomic_thread_fence(std::memory_order_seq_cst);
  if (!impl_->proxy.write16(ring.idx_reg, next)) {
    ring.in_flight[slot] = false;
    error = std::string(name) + " TXBD host index write failed at slot " +
            std::to_string(slot);
    return false;
  }
  ring.producer = next;
  error.clear();
  return true;
}

bool Rtw8852aDma::compact_rx_layout() const noexcept {
  return impl_ && impl_->compact_rx_layout;
}

bool Rtw8852aDma::stop(std::string& error,
                       const std::function<void(const std::string&)>& log) {
  if (!impl_) return true;
  if (!impl_->armed && !initialized_) return true;
  error.clear();
  initialized_ = false;
  bool ok = true;
  // Same ordering as the replay: stop AXI master, stop every DMA channel,
  // then remove HCI TX/RX ownership.  No R_BE bit is reused here.
  ok = ok && impl_->set_bits(kRaxPcieInitCfg1, kStopAxiMaster, error, "stop AXI master");
  ok = ok && impl_->set_bits(kRaxPcieDmaStop1,
                             kTxStop1Mask | kStopWpdma | kStopPcieIo | kStopRxq | kStopRpq,
                             error, "stop all DMA channels");
  ok = ok && impl_->set_bits(kRaxPcieDmaStop2, kTxStop2All, error, "stop DMA CH10/11");
  ok = ok && impl_->clear_bits(kRaxPcieInitCfg1, kTxHciEnable | kRxHciEnable, error,
                               "clear HCI DMA enables");
  ok = ok && impl_->clear_bits(kRaxHciFuncEn, kHciTxDmaEn | kHciRxDmaEn, error,
                               "clear HCI TX/RX function enables");
  if (!ok) return false;
  if (!impl_->poll_bits(kRaxPcieDmaBusy1, kDmaBusy1Check | kRxqRpqBusy, 0, 500ms,
                        "HAXI DMA idle", error) ||
      !impl_->poll_bits(kRaxPcieDmaBusy2, kDmaBusy2Check, 0, 500ms,
                        "HAXI DMA CH10/11 idle", error)) {
    return false;
  }
  impl_->dma_stopped = true;
  const std::span<const REGPROXY_OP> empty_ops{};
  const bool disarmed = impl_->proxy.set_close_ops(empty_ops);
  impl_->armed = !disarmed;
  impl_->pool.reset();
  impl_->log_sink = {};
  if (!disarmed) {
    error = "HAXI DMA is idle but clearing RTL8852AE close operations failed";
    return false;
  }
  if (log) log("rtw8852a: AX HAXI DMA stopped and idle; close operations disarmed");
  return true;
}

std::string Rtw8852aDma::describe_status() const {
  if (!impl_) return "rtw8852a: register snapshot unavailable\n";
  struct Entry {
    const char* name;
    std::uint32_t address;
  };
  // Keep this count derived from the actual initializer.  A previous
  // hard-coded 26 with only 24 entries zero-initialized the tail to
  // {nullptr, 0}; streaming entry.name then crashed the failure path with an
  // access violation before any snapshot could be printed.
  constexpr Entry entries[] = {
      {"WCPU_FW_CTRL", kRaxWcpuFwCtrl},
      {"PLATFORM_ENABLE", kRaxPlatformEnable},
      {"SYS_CLK_CTRL", kRaxSysClkCtrl},
      {"HALT_H2C_CTRL", kRaxHaltH2cCtrl},
      {"HALT_C2H_CTRL", kRaxHaltC2hCtrl},
      {"HALT_H2C", kRaxHaltH2c},
      {"HALT_C2H", kRaxHaltC2h},
      {"HCI_OPT_CTRL", kRaxHciOptCtrl},
      {"HCI_FUNC_EN", kRaxHciFuncEn},
      {"DMAC_FUNC_EN", kRaxDmacFuncEn},
      {"DMAC_CLK_EN", kRaxDmacClkEn},
      {"HCI_FC_CTRL", kRaxHciFcCtrl},
      {"CH_PAGE_CTRL", kRaxChPageCtrl},
      {"PCIE_HAXI_INIT_CFG1", kRaxPcieInitCfg1},
      {"PCIE_DMA_STOP1", kRaxPcieDmaStop1},
      {"PCIE_DMA_STOP2", kRaxPcieDmaStop2},
      {"PCIE_DMA_BUSY1", kRaxPcieDmaBusy1},
      {"PCIE_DMA_BUSY2", kRaxPcieDmaBusy2},
      {"CH12_TXBD_IDX", kRaxCh12TxbdIdx},
      {"ACH0_TXBD_IDX", kRaxAch0TxbdIdx},
      {"CH8_TXBD_IDX", kRaxCh8TxbdIdx},
      {"RXQ_RXBD_IDX", kRaxRxqRxbdIdx},
      {"RPQ_RXBD_IDX", kRaxRpqRxbdIdx},
      {"WDE_INI_STATUS", kRaxWdeIniStatus},
  };
  static_assert(std::size(entries) == 24);
  std::ostringstream out;
  out << "rtw8852a: register snapshot before cleanup (host tx=" << impl_->tx_producer
      << ", rxq_host=" << impl_->rxq_host << ", rpq_host=" << impl_->rpq_host << ')';
  for (const auto& entry : entries) {
    if (entry.name == nullptr) continue; // defensive: never stream a null name
    const std::uint32_t value = impl_->proxy.read32(entry.address);
    if (entry.name != nullptr) out << "\n  " << entry.name << '=' << hex32(value);
  }
  // PLE_INI_STATUS is intentionally separate from the array only in ordering;
  // keep it grouped after the WDE status above for side-by-side diagnosis.
  out << "\n  PLE_INI_STATUS=" << hex32(impl_->proxy.read32(kRaxPleIniStatus));
  out << "\n  tx_submitted=" << impl_->tx_submitted << " rxq_seen=" << impl_->rxq_seen
      << " c2h_seen=" << impl_->c2h_seen << " malformed_rx=" << impl_->malformed_rx
      << " rpq_seen=" << impl_->rpq_seen;
  out << "\n  DMA_POOL layout=" << (impl_->compact_rx_layout ? "compact4096" : "full11498")
      << " rx_buffer_bytes=" << impl_->rx_buffer_bytes_used
      << " pages_locked=" << impl_->pool_pages_locked_latched
      << " pages_used=" << impl_->pool_pages_used_latched;
  if (impl_->pool) {
    out << " live_pages_locked=" << impl_->pool->pages_locked()
        << " live_pages_used=" << impl_->pool->pages_used()
        << " live_longest_run=" << impl_->pool->longest_run()
        << " live_runs_of_3=" << impl_->pool->runs_of(3)
        << " live_runs_of_2=" << impl_->pool->runs_of(2);
  }
  if (impl_->proxy.failed()) out << " [one or more MMIO reads failed]";
  return out.str();
}

} // namespace rtw89::ax

// SPDX-License-Identifier: GPL-2.0-only
// RTL8852AE (RTW89_CHIP_AX) PCIe/HAXI DMA and WCPU firmware download.
//
// The register sequences are derived from the Linux rtw89 snapshot recorded in
// research/linux-8852a/linux/ (torvalds/linux commit
// 204d9a62039b78714199e4e77b03d07618af1f3e).  This is the AX generation path,
// not the RTL8922AE BE implementation in rtw8922a.cpp.
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <vector>

class Rtw89Proxy;

namespace rtw89::ax {

// CH12 is the fixed FWDL/H2C channel on RTL8852AE (rtw8852a.c HFC table names
// FWCMDQ; pci.c:1340-1380 kicks off that ring).  A 64-entry ring is enough for
// the sequential, one-command-in-flight M2 downloader; Linux allocates 256.
inline constexpr std::uint32_t kDmaRingSize = 64;
// Linux ax/pci RX buffer size: RTW89_PCI_RX_BUF_SIZE = 11454 + 40 + 4.
// This covers a maximum MPDU plus RX descriptor/PHY report and keeps the
// one-segment-per-RXBD layout used by rtw89_pci_rxbd_deliver_skbs.  Each such
// buffer needs three physically adjacent below-4GiB pages.  If Windows cannot
// provide enough such runs, init automatically falls back to a one-page
// (4096-byte) RX layout and reports it in the log/status.
inline constexpr std::uint32_t kRxBufferBytes = 11454 + 40 + 4;
inline constexpr std::uint32_t kRxCompactBufferBytes = 4096;

// One hardware-written RXQ buffer, copied out before its host index is
// returned.  rx_info is the first hardware dword (FS/LS/write length/tag);
// data is the remaining bytes raw[4..write_length), starting with the AX RX
// descriptor.  rtw8852a_rx.cpp parses/reassembles these into MPDUs.
struct Rtw8852aRawRxBuffer {
  std::uint32_t rx_info = 0;
  std::vector<std::uint8_t> data;
};

// Data-plane TX channels allocated by this milestone.  CH8 is MAC0 management
// (qsel B0_MGMT=0x12) and ACH0 is best-effort data (qsel BE_0=0).  CH12 stays
// the separate firmware/H2C ring used by M2..M5.
enum class Rtw8852aDataTxChannel : std::uint8_t { Ach0 = 0, Ch8Mgmt = 8 };

// AX data TX uses one 128-byte TXWD page per MPDU: 24B body + 24B info +
// 8B PciTxWpInfo + 8B addr-info = 64 bytes used.  Payload is a separate
// contiguous DMA buffer, described by addr-info. M2 uses one full 4096B page
// per slot so a normal ~1500B MPDU (and legacy MPDU up to 4095B) fits non-aggregated.
// Acquire returns writable host spans for both; submit publishes the TXBD and
// kicks the ring. Rtw8852aTx still supports legacy rates / 20MHz only.
inline constexpr std::uint16_t kDataTxWdPageBytes = 128;
inline constexpr std::uint16_t kDataTxMaxPayloadBytes = 4096;
// IEEE 802.11 legacy PSDU limit excluding hardware-appended FCS. The last
// byte of the 4096B DMA page is therefore not a valid raw legacy frame byte.
inline constexpr std::uint16_t kDataTxMaxFrameBytes = 4095;
static_assert(kDataTxMaxFrameBytes <= 0x3fff, "TXWD TXPKT_SIZE is 14-bit");
static_assert(kDataTxMaxFrameBytes <= 0xffff, "PciTxAddrInfo.length is 16-bit");
struct Rtw8852aDataTxPage {
  std::uint16_t slot = 0;
  std::uint16_t sequence = 0;
  std::span<std::uint8_t> txwd_page;
  std::span<std::uint8_t> payload;
  std::uint64_t txwd_pa = 0;
  std::uint64_t payload_pa = 0;
};

// AX RPP format (pci.h:1504-1515, pci.c:592-602): one 32-bit dword in an RPQ
// payload.  tx_status 0=RTW89_TX_DONE, 1=retry limit, 2=lifetime, 3=drop.
struct Rtw8852aRppReport {
  std::uint32_t raw = 0;
  std::uint16_t seq = 0;
  std::uint8_t qsel = 0;
  std::uint8_t tx_status = 0;
  std::uint8_t mac_id = 0;
  bool polluted = false;
};

// Build the 24-byte generic TXWD body (txwd_body / txwd_info, not the BE v2
// descriptor) used by RTL8852AE firmware commands.  Layout from txrx.h:69-115
// and core.c:1558-1627,1601:
//   dword0: CHANNEL_DMA[19:16]=12, FW_DL bit20 only for raw FWDL slices;
//           WD_PAGE=0, WD_INFO_EN=0.
//   dword2: TXPKT_SIZE[13:0] = payload bytes following this 24-byte header
//           (includes the 8-byte H2C firmware header for an H2C packet).
// The returned bytes are directly copied before the payload for DMA.
[[nodiscard]] constexpr std::array<std::uint8_t, 24> build_fwcmd_txwd(
    std::uint16_t packet_size, bool firmware_download) noexcept {
  std::array<std::uint32_t, 6> words{};
  words[0] = (12u << 16) | (firmware_download ? (1u << 20) : 0u);
  words[2] = static_cast<std::uint32_t>(packet_size) & 0x3fffu;
  std::array<std::uint8_t, 24> bytes{};
  for (std::size_t i = 0; i < words.size(); ++i) {
    bytes[i * 4 + 0] = static_cast<std::uint8_t>(words[i]);
    bytes[i * 4 + 1] = static_cast<std::uint8_t>(words[i] >> 8);
    bytes[i * 4 + 2] = static_cast<std::uint8_t>(words[i] >> 16);
    bytes[i * 4 + 3] = static_cast<std::uint8_t>(words[i] >> 24);
  }
  return bytes;
}

class Rtw8852aDma {
 public:
  explicit Rtw8852aDma(Rtw89Proxy& proxy);
  ~Rtw8852aDma();
  Rtw8852aDma(const Rtw8852aDma&) = delete;
  Rtw8852aDma& operator=(const Rtw8852aDma&) = delete;

  // Arm the regproxy crash-stop sequence, bring up the AX DMA controller and
  // DLE/HFC firmware queues, allocate <4 GiB buffers, and apply the AX PCIe
  // pre-init sequence.  cv is the already-read RTL8852AE chip version.
  bool init(std::uint8_t cv, std::string& error,
            const std::function<void(const std::string&)>& log);

  // Select rtw8852a_fw-1.bin (then rtw8852a_fw.bin), start WCPU in FWDL mode,
  // send the 24-byte-TXWD H2C header and raw FWDL chunks, and wait for WCPU
  // status 7 (RTW89_FWDL_WCPU_FW_INIT_RDY).  No BBMCU0 stage is used.
  bool load_and_start(const std::filesystem::path& firmware_directory,
                      std::string& error,
                      const std::function<void(const std::string&)>& log);

  // M3/M4 shared host-command path (pci.c firmware-command TXWD + CH12 ring).
  // packet is the complete ordinary H2C skb: 8-byte generic H2C header plus
  // payload; it is framed with fw_dl=false, unlike the raw FWDL slices above.
  bool send_h2c(std::span<const std::uint8_t> packet, std::string& error);

  // Poll RXQ/RPQ once and retain valid C2H payloads (raw bytes starting with
  // the 8-byte C2H header, followed by its w2/body).  take clears the queue.
  bool pump_c2h(std::string& error);
  std::vector<std::vector<std::uint8_t>> take_c2h_reports();
  std::vector<Rtw8852aRawRxBuffer> take_raw_rx_buffers();
  std::vector<Rtw8852aRppReport> take_rpp_reports();

  // Data-plane channels ACH0/CH8: reserve the next free 128B TXWD page plus a
  // full-page 4096B payload buffer, then publish.  A page remains in flight
  // until its RPP (decoded from RPQ by pump_c2h) is taken/reclaims it.
  bool acquire_data_tx_page(Rtw8852aDataTxChannel channel,
                            Rtw8852aDataTxPage& page, std::string& error);
  bool submit_data_tx_page(Rtw8852aDataTxChannel channel, std::uint16_t slot,
                           std::uint16_t txwd_len, std::uint16_t payload_len,
                           std::string& error);

  // Stop the AX HAXI/DMA channels, verify they are idle, and disarm close ops.
  // Safe to call after a partial init.  On failure the DMA pool and close ops
  // are deliberately retained so a crashing process still stops the card.
  bool stop(std::string& error,
            const std::function<void(const std::string&)>& log);

  // Read-only diagnostic snapshot for a failed firmware download.  Includes
  // WCPU_FW_CTRL, platform/clock/DMAC/HCI enables, HAXI stop/busy/indices, and
  // HALT/HCI-FC state.  Hex values are printed in a stable order.
  [[nodiscard]] std::string describe_status() const;

  [[nodiscard]] bool initialized() const noexcept { return initialized_; }
  // True when init fell back to one-page RX buffers (still FS/LS reassembled).
  [[nodiscard]] bool compact_rx_layout() const noexcept;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
  bool initialized_ = false;
};

} // namespace rtw89::ax

// SPDX-License-Identifier: GPL-2.0-only
// RTL8852AE minimal device facade for the M1/M2 radio daemon.
// Wraps the already validated AX bring-up modules in the same order as
// rtw8852aprobe's TX path.  M2 supports 2.4 GHz 20 MHz, legacy rates,
// management / non-QoS Data / QoS Data subtype8 (TID0 or TID3) normal-ACK / QoS Null,
// non-aggregated MPDUs up to 4095 bytes (legacy PSDU limit; DMA page is 4096B).
// QoS Data is supported for TID0/TID3 on BE_0/ACH0 only; other TIDs are
// rejected until ACH1..3 are ported. No Block Ack or A-MSDU.
// M3 added 5 GHz 20 MHz RX monitor (channels 36..64,100..144,149..165).
// M4 adds the Linux static WW 5G20 TXPWR plan and enables TX on 5 GHz: every
// successful channel tune applies the matching band's TXPWR tables and runs
// the full RFK channel sequence before re-enabling TX. Country/TPC/DFS/SAR
// certification is still not implemented (static Worldwide bring-up defaults).
#pragma once

#include "rtw8852a_early.h"
#include "rtw8852a_rx.h"
#include "rtw8852a_tx.h"
#include "rtw89_stage.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace rtw89::ax {

class Rtw8852aDevice {
 public:
  using Logger = rtw89::ax::Logger;
  using RawRxHandler = std::function<void(std::span<const std::uint8_t>,
                                           const Rtw8852aRxDescInfo&)>;
  enum class TxResult { Submitted, Busy, InvalidFrame, Failed };
  // Accepted for API familiarity with the radio daemon. AX M1 always submits
  // immediately and uses the fixed caller rate, so these are informational.
  enum class TxPublish { Immediate, BatchData };
  enum class TxRatePolicy { Fixed, AdaptiveBulk, AggregateBulk };

  explicit Rtw8852aDevice(Logger logger = {});
  ~Rtw8852aDevice();
  Rtw8852aDevice(const Rtw8852aDevice&) = delete;
  Rtw8852aDevice& operator=(const Rtw8852aDevice&) = delete;

  // The following stages intentionally mirror Rtw8922a's bring-up vocabulary:
  // attach -> power_on_and_efuse -> init_dma -> load_firmware -> start_mac_phy
  // -> set_regulatory_domain -> set_channel -> set_monitor_rx.
  bool attach(std::string& error);
  bool power_on_and_efuse(std::string& error);
  bool init_dma(std::string& error);
  bool load_firmware(const std::filesystem::path& firmware_directory,
                     std::string& error);
  bool start_mac_phy(std::string& error);
  bool set_regulatory_domain(std::string_view domain, std::string& error);
  bool set_channel(rtw89::Band band, int primary, int center, int width_mhz,
                   std::string& error);
  bool set_mac_address(const Rtw8852aMacAddress& mac, std::string& error,
                       const Rtw8852aMacAddress& bssid = kRtw8852aAwdlBssid);
  bool set_monitor_rx(bool enable, std::string& error);

  // frame is a FCS-free MPDU of 24..4095 bytes. data_rate uses
  // rtw89::HwRateV1 legacy codes 0x000..0x00b; bw must be 0 (20 MHz); gi_ltf
  // must be 0. Unsupported MCS/VHT, control/ordered frames, QoS subtypes other
  // than Data(8)/Null(12), non-normal QoS ACK policy, A-MSDU Present, TID>7,
  // and oversized frames return InvalidFrame.
  TxResult transmit(std::span<const std::uint8_t> frame, std::uint16_t data_rate,
                    std::uint8_t bw, bool no_ack, std::string& error,
                    std::uint8_t gi_ltf = 0, std::uint16_t radiotap_len = 0,
                    TxPublish publish = TxPublish::Immediate,
                    TxRatePolicy rate_policy = TxRatePolicy::Fixed);
  bool flush_tx(std::string& error);
  bool tx_idle() const;

  // One DMA C2H/RPP pump feeds TX completion tracking; raw RXQ buffers are
  // reassembled by Rtw8852aRxParser and delivered one MPDU per callback.
  // Caller owns thread affinity: do not call concurrently with transmit/set_*.
  bool poll_raw(const RawRxHandler& on_raw, std::string& error);

  [[nodiscard]] Rtw8852aTxStats tx_stats() const noexcept;
  [[nodiscard]] Rtw8852aRxParserStats rx_parser_stats() const noexcept;
  [[nodiscard]] bool compact_rx_layout() const noexcept;
  [[nodiscard]] std::uint64_t firmware_halt_reports() const noexcept { return 0; }
  [[nodiscard]] const Rtw8852aMacAddress& mac_address() const noexcept;
  [[nodiscard]] const Rtw8852aMacAddress& bssid() const noexcept;
  [[nodiscard]] std::optional<rtw89::Channel> current_channel() const;
  [[nodiscard]] bool initialized() const noexcept;

  // M1 no-BA stubs. begin_* return false with a log; end_* are safe no-ops.
  bool note_awdl_peer_rates(const Rtw8852aMacAddress& peer, bool ht_rates,
                            std::uint8_t vht_streams,
                            std::uint8_t ampdu_density = 0);
  bool begin_tx_ba(const Rtw8852aMacAddress& peer, std::uint16_t window,
                   std::string& error);
  bool end_tx_ba(std::string& error);
  bool begin_rx_ba(const Rtw8852aMacAddress& peer, std::uint8_t tid,
                   std::uint16_t ssn, std::uint16_t window,
                   std::string& error);
  bool end_rx_ba(std::uint8_t tid, std::string& error);
  bool end_all_ba(std::string& error);

  bool close(std::string& error);
  void close() noexcept;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace rtw89::ax

// SPDX-License-Identifier: GPL-2.0-only
// Minimal RTL8852AE host device facade for the M1 radio daemon.
#include "rtw8852a_device.h"

#include "rtw8852a_coex.h"
#include "rtw8852a_dma.h"
#include "rtw8852a_mac.h"
#include "rtw8852a_phy.h"
#include "rtw8852a_rfk.h"
#include "rtw89_fw.h"
#include "rtw89_proxy.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <utility>

namespace rtw89::ax {
namespace {
std::string hex4(std::uint32_t v) {
  char b[8]{};
  std::snprintf(b, sizeof(b), "%04x", v & 0xffffu);
  return b;
}
std::string mac_text(const Rtw8852aMacAddress& m) {
  char b[18]{};
  std::snprintf(b, sizeof(b), "%02x:%02x:%02x:%02x:%02x:%02x",
                m[0], m[1], m[2], m[3], m[4], m[5]);
  return b;
}
} // namespace

struct Rtw8852aDevice::Impl {
  explicit Impl(Logger log_in) : logger(std::move(log_in)) {}

  Logger logger;
  Rtw89Proxy proxy;
  EarlyState state;
  std::unique_ptr<Rtw8852aDma> dma;
  std::unique_ptr<Rtw8852aMac> mac;
  std::unique_ptr<Rtw8852aPhy> phy;
  std::unique_ptr<Rtw8852aTx> tx;
  Rtw8852aRxParser parser;
  Rtw8852aMacAddress mac_address{kRtw8852aDefaultMac};
  Rtw8852aMacAddress bssid{kRtw8852aAwdlBssid};
  std::optional<rtw89::Channel> channel;
  std::filesystem::path firmware_directory;
  std::string regulatory_domain;
  bool attached = false;
  bool powered = false;
  bool power_may_be_on = false;
  bool dma_ready = false;
  bool firmware_loaded = false;
  bool mac_ready = false;
  bool phy_ready = false;
  bool rfk_ready = false;
  bool channel_ready = false;
  bool monitor_enabled = false;
  bool peer_rate_warned = false;

  void log(const std::string& s) const { if (logger) logger(s); }
  void fail_log(const std::string& stage, const std::string& e) const {
    log("rtw8852a: M1 device " + stage + " failed: " + e);
  }
  bool ready() const {
    return attached && powered && dma_ready && firmware_loaded && mac_ready &&
           phy_ready && rfk_ready && tx != nullptr;
  }
};

Rtw8852aDevice::Rtw8852aDevice(Logger logger)
    : impl_(std::make_unique<Impl>(std::move(logger))) {}
Rtw8852aDevice::~Rtw8852aDevice() { close(); }

bool Rtw8852aDevice::attach(std::string& error) {
  error.clear();
  if (!impl_) { error = "device object invalid"; return false; }
  if (impl_->attached) { error = "RTL8852AE device already attached"; return false; }
  std::string open_error;
  if (!impl_->proxy.open_any(open_error)) {
    error = "cannot open a Realtek register-proxy interface: " + open_error;
    impl_->fail_log("attach", error);
    return false;
  }
  const auto vendor = impl_->proxy.vendor();
  const auto device = impl_->proxy.device();
  std::ostringstream ident;
  ident << "rtw8852a: M1 attach: PCI " << hex4(vendor) << ':' << hex4(device)
        << " subsystem 0x" << std::hex << impl_->proxy.subsystem_id()
        << std::dec << " BAR=" << impl_->proxy.bar_len() << " bytes";
  impl_->log(ident.str());
  if (vendor != 0x10ecu || device != 0x8852u) {
    error = "register proxy holds " + hex4(vendor) + ":" + hex4(device) +
            ", expected 10ec:8852 (RTL8852AE)";
    impl_->fail_log("attach", error);
    impl_->proxy.close();
    return false;
  }
  if (impl_->proxy.bar_len() < 0x100000u) {
    error = "RTL8852AE BAR shorter than 1 MiB";
    impl_->fail_log("attach", error);
    impl_->proxy.close();
    return false;
  }
  impl_->attached = true;
  return true;
}

bool Rtw8852aDevice::power_on_and_efuse(std::string& error) {
  error.clear();
  if (!impl_ || !impl_->attached) { error = "power_on_and_efuse requires attached device"; return false; }
  if (impl_->powered || impl_->dma) { error = "RTL8852AE power/eFuse stage already completed"; return false; }
  if (!read_chip_ver(impl_->proxy, impl_->state, error, impl_->logger)) {
    impl_->fail_log("read_chip_ver", error); return false;
  }
  // Leave the device in the probe-validated fresh power-on state for DMA.
  impl_->power_may_be_on = true;
  if (!power_on(impl_->proxy, impl_->state, error, impl_->logger)) {
    impl_->fail_log("power_on", error); return false;
  }
  if (!read_efuse(impl_->proxy, impl_->state, error, impl_->logger)) {
    impl_->fail_log("read_efuse", error); return false;
  }
  if (!power_off(impl_->proxy, impl_->state, error, impl_->logger)) {
    impl_->fail_log("power cycle off", error); return false;
  }
  impl_->power_may_be_on = false;
  impl_->power_may_be_on = true;
  if (!power_on(impl_->proxy, impl_->state, error, impl_->logger)) {
    impl_->fail_log("power_on after eFuse", error); return false;
  }
  impl_->powered = true;
  if (mac_looks_valid(impl_->state.efuse.mac)) impl_->mac_address = impl_->state.efuse.mac;
  impl_->log("rtw8852a: M1 power/eFuse ready: CV=" + std::to_string(impl_->state.cv) +
             " RFE=0x" + hex4(impl_->state.efuse.rfe_type) +
             " MAC=" + mac_text(impl_->mac_address) +
             " xtal_k=0x" + hex4(impl_->state.efuse.xtal_k));
  return true;
}

bool Rtw8852aDevice::init_dma(std::string& error) {
  error.clear();
  if (!impl_ || !impl_->powered) { error = "init_dma requires powered device after eFuse"; return false; }
  if (impl_->dma) { error = "RTL8852AE DMA already initialized"; return false; }
  impl_->dma = std::make_unique<Rtw8852aDma>(impl_->proxy);
  if (!impl_->dma->init(impl_->state.cv, error, impl_->logger)) {
    impl_->fail_log("DMA init", error); return false;
  }
  impl_->dma_ready = true;
  if (impl_->dma->compact_rx_layout()) {
    impl_->log("rtw8852a: WARNING M1/M2 DMA is using compact RX layout (4096B buffers incl RX info/RXD, 64 ring); "
               "small frames stay one buffer, near-page-size/large RX MPDUs depend on hardware FS/LS segments and long data RX must be validated");
  }
  return true;
}

bool Rtw8852aDevice::load_firmware(const std::filesystem::path& firmware_directory,
                                   std::string& error) {
  error.clear();
  if (!impl_ || !impl_->dma_ready || !impl_->dma) { error = "load_firmware requires initialized DMA"; return false; }
  if (impl_->firmware_loaded) { error = "RTL8852AE firmware already loaded"; return false; }
  impl_->firmware_directory = firmware_directory;
  if (!impl_->dma->load_and_start(firmware_directory, error, impl_->logger)) {
    impl_->fail_log("firmware load/start", error); return false;
  }
  impl_->firmware_loaded = true;
  impl_->log("rtw8852a: M1 firmware loaded and WCPU started from " + firmware_directory.string());
  return true;
}

bool Rtw8852aDevice::start_mac_phy(std::string& error) {
  error.clear();
  if (!impl_ || !impl_->firmware_loaded || !impl_->dma) {
    error = "start_mac_phy requires loaded firmware and DMA"; return false;
  }
  if (impl_->mac_ready || impl_->rfk_ready) { error = "RTL8852AE MAC/PHY already started"; return false; }
  impl_->log("rtw8852a: M1 starting MAC initialization after firmware ready");
  impl_->mac = std::make_unique<Rtw8852aMac>(impl_->proxy, *impl_->dma, impl_->state.cv);
  if (!impl_->mac->init(error, impl_->logger)) {
    impl_->fail_log("MAC init", error); return false;
  }
  if (!impl_->mac->send_default_tables(error, impl_->logger)) {
    impl_->fail_log("MAC default tables", error); return false;
  }
  rtw89::FirmwareImage image;
  std::string detail;
  const auto selected = rtw89::select_firmware_for_cv(
      impl_->firmware_directory, impl_->state.cv, image, &detail,
      rtw89::FirmwareFamily::Rtw8852a);
  if (selected != rtw89::FirmwareError::None) {
    error = "PHY firmware ELM select: " +
            (detail.empty() ? std::string(rtw89::firmware_error_string(selected)) : detail);
    impl_->fail_log("firmware ELM select", error); return false;
  }
  impl_->phy = std::make_unique<Rtw8852aPhy>(
      impl_->proxy, *impl_->dma, impl_->state.cv, impl_->state.phycap_fields, 2,
      impl_->state.efuse.xtal_k);
  // Probe reads the power-on coex baseline after MAC init/default tables and
  // before PHY init; coex_poweron is read-only. The actual writes remain after
  // PHY init: coex_init -> WONLY grant -> RFK init (matching probe TX).
  impl_->log("rtw8852a: M1 applying verified TX coex profile groups=0x" +
             hex4(kCoexTxDefaultGroups) + " (all except CCA_CFG) + grant_diag=wonly");
  rtw8852a_coex_poweron(impl_->proxy, impl_->logger);
  impl_->log("rtw8852a: M1 starting AX PHY initialization (RFE=0x" +
             hex4(impl_->state.efuse.rfe_type) + " CV=" + std::to_string(impl_->state.cv) + ")");
  if (!impl_->phy->init(image, impl_->state.efuse.rfe_type, error, impl_->logger)) {
    impl_->fail_log("PHY init", error); return false;
  }
  impl_->phy_ready = true;
  impl_->mac_ready = true;
  const Rtw8852aCoexRfWrite rf_write =
      [&phy = impl_->phy](std::uint8_t path, std::uint32_t address,
                          std::uint32_t mask, std::uint32_t data,
                          std::string& rf_error) {
        return phy->write_rf_register(path, address, mask, data, rf_error);
      };
  if (!rtw8852a_coex_init(impl_->proxy, impl_->state.efuse.rfe_type, rf_write,
                          error, impl_->logger, kCoexTxDefaultGroups)) {
    impl_->fail_log("coex init", error); return false;
  }
  if (!rtw8852a_grant_diag_apply(impl_->proxy, Rtw8852aGrantDiag::WOnly, error, impl_->logger)) {
    impl_->fail_log("WONLY grant apply", error); return false;
  }
  if (!rtw8852a_rfk_init(*impl_->phy, impl_->proxy, impl_->logger, error)) {
    impl_->fail_log("RFK init", error); return false;
  }
  impl_->rfk_ready = true;
  // TX H2C stream starts at seq8: MAC consumed seq0/1, PHY+RF consumed seq2..7.
  impl_->tx = std::make_unique<Rtw8852aTx>(impl_->proxy, *impl_->dma, 8);
  impl_->log("rtw8852a: M1 MAC/PHY/coex/WONLY/RFK init complete; M2 TX data plane: Legacy/20MHz max_frame=4095 (4096B DMA page) QoS-Data8-TID0/3(BE_0/ACH0) normal-ACK no-aggregation");
  return true;
}

bool Rtw8852aDevice::set_regulatory_domain(std::string_view domain, std::string& error) {
  error.clear();
  if (!impl_ || !impl_->attached) { error = "set_regulatory_domain requires attached device"; return false; }
  impl_->regulatory_domain = std::string(domain);
  std::string normalized;
  for (char c : domain) {
    if (c >= 'a' && c <= 'z') normalized.push_back(static_cast<char>(c - 'a' + 'A'));
    else normalized.push_back(c);
  }
  if (normalized.empty() || normalized == "WW" || normalized == "00" || normalized == "ZZ") {
    impl_->log("rtw8852a: M1 regulatory_domain='" + normalized +
               "': static Worldwide 2.4GHz default TX power tables; no country-specific limits/TPC/SAR applied");
  } else {
    impl_->log("rtw8852a: WARNING M1 regulatory_domain='" + normalized +
               "' accepted for daemon compatibility only: regulatory limits/TPC/SAR are NOT applied; "
               "TX power remains static Worldwide 2.4GHz default");
  }
  return true;
}

bool Rtw8852aDevice::set_channel(rtw89::Band band, int primary, int center,
                                 int width_mhz, std::string& error) {
  error.clear();
  if (!impl_ || !impl_->ready() || !impl_->phy || !impl_->dma) {
    error = "set_channel requires completed M1 device initialization"; return false;
  }
  auto ch = rtw89::make_channel(band, primary, center, width_mhz);
  if (!ch) { error = "unsupported channel/center/width"; return false; }
  if (width_mhz != 20) {
    error = "only 20MHz channel width is supported"; return false;
  }
  const bool is_2g = band == rtw89::Band::Ghz2;
  if (is_2g && (primary < 1 || primary > 13)) {
    error = "M1 2.4GHz supports channels 1..13 at 20MHz"; return false;
  }
  if (!is_2g && band != rtw89::Band::Ghz5) {
    error = "only 2.4GHz and 5GHz bands are supported"; return false;
  }
  if (impl_->channel_ready && impl_->channel && impl_->channel->primary == ch->primary &&
      impl_->channel->band == ch->band) {
    impl_->channel = ch;
    return true;
  }
  if (!tx_idle()) {
    error = "cannot change channel while TX completions are pending";
    return false;
  }
  // Keep TX gated during the tune/calibration, then re-enable it only after
  // both the PHY tune+TXPWR and full RFK channel sequence succeed. Both bands
  // now use the Linux-ordered full RFK channel path (RX DCK -> IQK -> TSSI ->
  // DPK); 5G TXPWR is the M4 static WW default plan applied inside PHY tune.
  if (impl_->tx) impl_->tx->set_tx_allowed(false);
  impl_->channel_ready = false;
  if (!impl_->phy->set_channel(band, static_cast<std::uint8_t>(primary), 20, error)) {
    impl_->fail_log("set_channel", error); return false;
  }
  impl_->log(std::string("rtw8852a: M4 ") + (is_2g ? "2.4GHz" : "5GHz") +
             " TXPWR applied by PHY; running full RFK channel sequence (RX DCK -> IQK -> TSSI -> DPK)");
  if (!rtw8852a_rfk_channel(*impl_->phy, impl_->proxy, impl_->logger, error, impl_->state)) {
    impl_->fail_log("RFK channel", error); return false;
  }
  if (impl_->tx) impl_->tx->set_tx_allowed(true);
  // Readback confirmation before monitor/TX: scoreboard/GNT/ctrl-path/PLT
  // must still be retained after tuning and full RFK calibration.
  rtw8852a_coex_log_status(impl_->proxy, "AX M1/M4 post-RFK-channel", impl_->logger);
  rtw8852a_grant_diag_log_status(impl_->proxy, Rtw8852aGrantDiag::WOnly,
                                 "AX M1/M4 post-RFK-channel/pre-TX confirm", impl_->logger);
  impl_->channel = ch;
  impl_->channel_ready = true;
  impl_->log("rtw8852a: M1/M3/M4 channel ready primary=" + std::to_string(primary) +
             " center=" + std::to_string(int(ch->center)) + " bandwidth=20MHz band=" +
             (is_2g ? "2.4GHz" : "5GHz") +
             (is_2g ? " TX=enabled(static WW 2.4G20 TXPWR)" : " TX=enabled(static WW 5G20 TXPWR, full RFK)"));
  return true;
}

bool Rtw8852aDevice::set_mac_address(const Rtw8852aMacAddress& mac, std::string& error,
                                     const Rtw8852aMacAddress& bssid) {
  error.clear();
  if (!impl_ || !impl_->ready() || !impl_->tx) {
    error = "set_mac_address requires completed M1 device initialization"; return false;
  }
  if (!tx_idle()) { error = "cannot update address CAM while TX completions are pending"; return false; }
  const int net_type = bssid == kRtw8852aAwdlBssid ? 1 : 0;
  if (!impl_->tx->set_mac_address(mac, bssid, error, impl_->logger, net_type)) {
    impl_->fail_log("set_mac_address", error); return false;
  }
  // The CAM H2C wait pumps C2H/raw RX. Probe discards raw buffers captured
  // during setup before starting normal TX/RX; do the same so a setup-time
  // monitor segment cannot surface as an orphan first frame.
  const auto setup_raw = impl_->dma->take_raw_rx_buffers();
  if (!setup_raw.empty())
    impl_->log("rtw8852a: M1 discarded " + std::to_string(setup_raw.size()) +
               " raw RX buffer(s) captured during address-CAM setup");
  impl_->mac_address = mac;
  impl_->bssid = bssid;
  impl_->log("rtw8852a: M1 address CAM set self=" + mac_text(mac) + " bssid=" + mac_text(bssid) +
             (net_type == 1 ? " net_type=AD_HOC" : " net_type=NO_LINK"));
  return true;
}

bool Rtw8852aDevice::set_monitor_rx(bool enable, std::string& error) {
  error.clear();
  if (!impl_ || !impl_->phy || !impl_->phy_ready || !impl_->channel_ready) {
    error = "set_monitor_rx requires initialized PHY and tuned channel"; return false;
  }
  if (!impl_->phy->configure_monitor_rx(enable, error)) {
    impl_->fail_log("monitor RX configure", error); return false;
  }
  impl_->monitor_enabled = enable;
  impl_->log(std::string("rtw8852a: M1 monitor RX ") + (enable ? "enabled" : "disabled"));
  return true;
}

Rtw8852aDevice::TxResult Rtw8852aDevice::transmit(
    std::span<const std::uint8_t> frame, std::uint16_t data_rate, std::uint8_t bw,
    bool no_ack, std::string& error, std::uint8_t gi_ltf, std::uint16_t radiotap_len,
    TxPublish publish, TxRatePolicy rate_policy) {
  error.clear();
  (void)radiotap_len;
  (void)publish;
  (void)rate_policy;
  auto invalid = [&](const std::string& why) {
    error = "M1 AX TX rejected frame: " + why;
    if (impl_) impl_->log(error);
    return TxResult::InvalidFrame;
  };
  if (!impl_ || !impl_->ready() || !impl_->tx) {
    error = "transmit requires completed M1 device initialization"; return TxResult::Failed;
  }
  if (!impl_->channel_ready) return invalid("channel not configured");
  if (frame.size() < 24) return invalid("frame shorter than 24 bytes");
  if (frame.size() > kDataTxMaxFrameBytes)
    return invalid("frame length " + std::to_string(frame.size()) + " exceeds M2 limit " +
                   std::to_string(kDataTxMaxFrameBytes) + " bytes");
  if (data_rate > 0x000bu) return invalid("non-legacy rate/MCS/VHT not supported in M1");
  if (bw != 0) return invalid("only 20MHz bandwidth supported in M1");
  if (gi_ltf != 0) return invalid("short GI/HT GI not supported in legacy M1");
  static constexpr std::array<std::uint16_t, 12> kMbps{1, 2, 5, 11, 6, 9, 12, 18, 24, 36, 48, 54};
  const std::uint16_t mbps = kMbps[data_rate];
  const std::uint16_t fc = static_cast<std::uint16_t>(frame[0] | (frame[1] << 8));
  if ((fc & 0x0003u) != 0u) return invalid("802.11 protocol version must be 0");
  const std::uint8_t type = static_cast<std::uint8_t>((fc >> 2) & 3u);
  const std::uint8_t subtype = static_cast<std::uint8_t>((fc >> 4) & 0x0fu);
  if (type == 0) {
    // Any management frame (Action/Probe/etc.) is accepted; header len 24.
  } else if (type == 2) {
    if (fc & 0x8000u) return invalid("ordered data frames not supported");
    if ((fc & 0x0300u) == 0x0300u)
      return invalid("four-address ToDS+FromDS data frames not supported");
    const bool qos = (subtype & 8u) != 0;
    if (qos && subtype != 8u && subtype != 12u)
      return invalid("QoS Data subtype " + std::to_string(subtype) +
                     " unsupported (M2 supports QoS Data8 and QoS Null12)");
    if (qos) {
      if (frame.size() < 26) return invalid("QoS data frame shorter than 26-byte header");
      const std::uint16_t qos_ctrl = static_cast<std::uint16_t>(frame[24] | (frame[25] << 8));
      if (qos_ctrl & 0x0080u) return invalid("QoS A-MSDU Present not supported in M2");
      if ((qos_ctrl & 0x0060u) != 0u)
        return invalid("QoS ACK policy not normal (only QoS Control bits6:5=00 supported)");
      const std::uint8_t tid = static_cast<std::uint8_t>(qos_ctrl & 0x000fu);
      if (tid != 0u && tid != 3u)
        return invalid("QoS TID " + std::to_string(tid) +
                       " unsupported in M2 port (only TID0/TID3 on BE_0/ACH0; ACH1..3 not ported)");
    }
  } else {
    return invalid("only management or data frames supported");
  }
  const auto result = impl_->tx->transmit(frame, mbps, no_ack, error, impl_->logger);
  switch (result) {
    case Rtw8852aTx::Result::Submitted: return TxResult::Submitted;
    case Rtw8852aTx::Result::Busy: return TxResult::Busy;
    case Rtw8852aTx::Result::Failed: return TxResult::Failed;
  }
  error = "unknown AX TX result";
  return TxResult::Failed;
}

bool Rtw8852aDevice::flush_tx(std::string& error) {
  error.clear();
  if (!impl_ || !impl_->ready() || !impl_->tx) { error = "flush_tx requires initialized device"; return false; }
  // Rtw8852aTx publishes every accepted frame immediately; no BatchData queue.
  return true;
}

bool Rtw8852aDevice::tx_idle() const {
  if (!impl_ || !impl_->tx) return true;
  const auto s = impl_->tx->stats();
  const std::uint64_t terminal = s.done + s.retry_limit + s.life_time + s.macid_drop + s.bad_status;
  return terminal >= s.submitted;
}

bool Rtw8852aDevice::poll_raw(const RawRxHandler& on_raw, std::string& error) {
  error.clear();
  if (!impl_ || !impl_->ready() || !impl_->dma || !impl_->tx) {
    error = "poll_raw requires completed M1 device initialization"; return false;
  }
  // tx_->poll() is the single DMA pump: it decodes RPP/TX completions and leaves
  // raw Wi-Fi RX buffers in DMA's queue for the AX parser below.
  if (!impl_->tx->poll(error, impl_->logger)) return false;
  for (const auto& raw : impl_->dma->take_raw_rx_buffers()) {
    if (!impl_->parser.feed(raw, error)) return false;
  }
  auto frames = impl_->parser.take_frames();
  for (const auto& f : frames) {
    if (on_raw) on_raw(f.frame, f.desc);
  }
  return true;
}

Rtw8852aTxStats Rtw8852aDevice::tx_stats() const noexcept {
  return impl_ && impl_->tx ? impl_->tx->stats() : Rtw8852aTxStats{};
}
Rtw8852aRxParserStats Rtw8852aDevice::rx_parser_stats() const noexcept {
  return impl_ ? impl_->parser.stats() : Rtw8852aRxParserStats{};
}
bool Rtw8852aDevice::compact_rx_layout() const noexcept {
  return impl_ && impl_->dma && impl_->dma_ready && impl_->dma->compact_rx_layout();
}
const Rtw8852aMacAddress& Rtw8852aDevice::mac_address() const noexcept {
  static const Rtw8852aMacAddress empty{};
  return impl_ ? impl_->mac_address : empty;
}
const Rtw8852aMacAddress& Rtw8852aDevice::bssid() const noexcept {
  static const Rtw8852aMacAddress empty{};
  return impl_ ? impl_->bssid : empty;
}
std::optional<rtw89::Channel> Rtw8852aDevice::current_channel() const {
  return impl_ && impl_->channel_ready ? impl_->channel : std::nullopt;
}
bool Rtw8852aDevice::initialized() const noexcept { return impl_ && impl_->ready(); }

bool Rtw8852aDevice::note_awdl_peer_rates(const Rtw8852aMacAddress& peer, bool ht_rates,
                                          std::uint8_t vht_streams, std::uint8_t ampdu_density) {
  (void)vht_streams; (void)ampdu_density;
  if (!impl_) return false;
  if ((ht_rates || vht_streams != 0) && !impl_->peer_rate_warned) {
    impl_->peer_rate_warned = true;
    impl_->log("rtw8852a: M1 note_awdl_peer_rates peer=" + mac_text(peer) +
               " ignored: HT/VHT rates and A-MPDU not supported; fixed legacy 2.4GHz20 only");
  }
  return false;
}
bool Rtw8852aDevice::begin_tx_ba(const Rtw8852aMacAddress& peer, std::uint16_t window,
                                 std::string& error) {
  error = "M1 AX device does not support TX Block Ack / A-MPDU (peer=" + mac_text(peer) +
          " window=" + std::to_string(window) + ")";
  if (impl_) impl_->log("rtw8852a: " + error);
  return false;
}
bool Rtw8852aDevice::end_tx_ba(std::string& error) { error.clear(); return true; }
bool Rtw8852aDevice::begin_rx_ba(const Rtw8852aMacAddress& peer, std::uint8_t tid,
                                 std::uint16_t ssn, std::uint16_t window,
                                 std::string& error) {
  error = "M1 AX device does not support RX Block Ack reorder (peer=" + mac_text(peer) +
          " tid=" + std::to_string(tid) + " ssn=" + std::to_string(ssn) +
          " window=" + std::to_string(window) + ")";
  if (impl_) impl_->log("rtw8852a: RX ADDBA declined: " + error);
  return false;
}
bool Rtw8852aDevice::end_rx_ba(std::uint8_t tid, std::string& error) {
  (void)tid; error.clear(); return true;
}
bool Rtw8852aDevice::end_all_ba(std::string& error) { error.clear(); return true; }

bool Rtw8852aDevice::close(std::string& error) {
  error.clear();
  if (!impl_) return true;
  std::string first_error;
  auto remember = [&](const std::string& e) { if (first_error.empty()) first_error = e; };
  impl_->tx.reset();
  impl_->channel_ready = false;
  impl_->channel.reset();
  if (impl_->dma) {
    std::string stop_error;
    if (!impl_->dma->stop(stop_error, impl_->logger)) {
      impl_->log("rtw8852a: M1 cleanup DMA stop failed: " + stop_error);
      remember("DMA stop: " + stop_error);
    } else {
      impl_->dma_ready = false;
      impl_->log("rtw8852a: M1 cleanup DMA stopped");
    }
  }
  if (impl_->attached && impl_->power_may_be_on) {
    std::string off_error;
    if (!power_off(impl_->proxy, impl_->state, off_error, impl_->logger)) {
      impl_->log("rtw8852a: M1 cleanup power_off failed: " + off_error);
      remember("power_off: " + off_error);
    } else {
      impl_->powered = false;
      impl_->power_may_be_on = false;
      impl_->log("rtw8852a: M1 cleanup power_off complete");
    }
  }
  if (impl_->attached) impl_->proxy.close();
  impl_->attached = false;
  impl_->monitor_enabled = false;
  impl_->phy_ready = false;
  impl_->mac_ready = false;
  impl_->rfk_ready = false;
  impl_->firmware_loaded = false;
  if (first_error.empty()) impl_->dma.reset();
  impl_->phy.reset();
  impl_->mac.reset();
  if (!first_error.empty()) {
    error = first_error;
    return false;
  }
  return true;
}
void Rtw8852aDevice::close() noexcept {
  if (!impl_) return;
  std::string ignored;
  (void)close(ignored);
}

} // namespace rtw89::ax

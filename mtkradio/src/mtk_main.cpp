// SPDX-License-Identifier: GPL-2.0-only
/*
 * mtkradio: user-mode MediaTek MT7922 / MT7921 radio daemon for nekodrop / winawdl.
 *
 * Modes:
 *   mtkradio --probe                     Safe test: open regproxy, read chip ID & driver-own
 *   mtkradio --reset                     CBTOP RGU whole-path Wi-Fi subsystem reset
 *   mtkradio --boot-test [ch] [--width]  Boot firmware, tune, sniff 802.11/AWDL frames for 10s
 *   mtkradio <channel> [--width 20|40|80] [--country CC] [--firmware DIR]
 *            [--sta-config FILE] [--run-for SECONDS] [--verbose]
 *                                        Serve \\.\pipe\winawdl-radio for awdld / nekodrop
 *
 * With --sta-config the radio also runs a 5 GHz Wi-Fi station beside AWDL
 * (Concurrent mode): iwxradio's WifiStation through MtkStation (mtk_station.h)
 * with mtradio's host-side CCMP. When the router is on another channel than
 * AWDL, the scheduler time-shares the single channel in step with awdld's
 * 16-entry channel sequence, naming the router's channel in the away entries
 * (iwxradio's coex_plan.h). stdin takes "scan [SSID hex]" and "rejoin" from
 * NekoDropService.
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <timeapi.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <span>
#include <string>
#include <thread>
#include <vector>

#include "awdl_policy.h"
#include "coex_plan.h"
#include "mtk_awdl_tx.h"
#include "mtk_dev.h"
#include "mtk_station.h"
#include "pipe_server.h"
#include "plat.h"
#include "radio_link.h"
#include "rx_ba_reorder.h"
#include "wifi_sta.h"

namespace {

using Clock = std::chrono::steady_clock;

std::atomic<bool> g_stop{false};
bool stopping() { return g_stop.load(); }

BOOL WINAPI on_console(DWORD) {
  g_stop = true;
  return TRUE;
}

void log_line(const std::string &line) {
  SYSTEMTIME t;
  GetLocalTime(&t);
  std::fprintf(stderr, "%02u:%02u:%02u.%03u mtkradio: %s\n", t.wHour, t.wMinute, t.wSecond,
               t.wMilliseconds, line.c_str());
  std::fflush(stderr);
}

void log_fmt(const char *fmt, ...) {
  char buf[768];
  va_list ap;
  va_start(ap, fmt);
  std::vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  log_line(buf);
}

std::string mac_str(const uint8_t *m) {
  char s[18];
  std::snprintf(s, sizeof(s), "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
  return s;
}

std::string exe_dir() {
  char path[MAX_PATH] = {};
  GetModuleFileNameA(nullptr, path, MAX_PATH);
  std::string s = path;
  const size_t slash = s.find_last_of("\\/");
  return slash == std::string::npos ? "." : s.substr(0, slash);
}

uint16_t channel_to_mhz(uint8_t ch) {
  if (ch >= 1 && ch <= 13) return static_cast<uint16_t>(2407 + ch * 5);
  if (ch == 14) return 2484;
  return static_cast<uint16_t>(5000 + ch * 5);
}

/* Minimal 18-byte radiotap header carrying channel + dBm signal for awdld. */
#pragma pack(push, 1)
struct MinimalRadiotap {
  uint8_t version;
  uint8_t pad;
  uint16_t length;
  uint32_t present; /* bit 3 = Channel, bit 5 = Antenna signal (dBm) */
  uint16_t freq_mhz;
  uint16_t flags;
  int8_t dbm;
  uint8_t pad2;
};
#pragma pack(pop)

void append_rx_wire(const mtk::RxFrame &f, std::vector<uint8_t> &batch) {
  MinimalRadiotap rt{};
  rt.version = 0;
  rt.length = sizeof(rt);
  rt.present = (1u << 3) | (1u << 5);
  rt.freq_mhz = channel_to_mhz(f.channel);
  rt.flags = (f.channel <= 14) ? 0x00a0u : 0x0140u; /* 2 GHz CCK/OFDM vs 5 GHz OFDM */
  rt.dbm = f.dbm;

  const radio_link_header hdr{static_cast<uint16_t>(RADIO_LINK_RX), 0,
                              static_cast<uint32_t>(sizeof(rt) + f.len)};
  const size_t old_sz = batch.size();
  batch.resize(old_sz + sizeof(hdr) + sizeof(rt) + f.len);
  uint8_t *dst = batch.data() + old_sz;
  std::memcpy(dst, &hdr, sizeof(hdr));
  std::memcpy(dst + sizeof(hdr), &rt, sizeof(rt));
  std::memcpy(dst + sizeof(hdr) + sizeof(rt), f.data, f.len);
}

bool is_awdl_bssid(const uint8_t *frame, size_t len) {
  if (len < 22) return false;
  static constexpr uint8_t kAwdl[6] = {0x00, 0x25, 0x00, 0xff, 0x94, 0x73};
  return std::memcmp(frame + 16, kAwdl, 6) == 0;
}

/* Local messages alongside radio_link_type. */
constexpr uint16_t kStaEthernet = 0x100;   /* Ethernet frame from the TAP adapter */
constexpr uint16_t kScanRequest = 0x101;   /* "scan [SSID hex]" on stdin */
constexpr uint16_t kRejoinRequest = 0x102; /* "rejoin" on stdin */
constexpr uint16_t kBackgroundScan = 0x103; /* "scan-bg [SSID hex]" on stdin */

struct PendingCmd {
  uint16_t type = 0;
  std::vector<uint8_t> payload;
  uint64_t at_us = 0;
};

/* Networks heard in beacons and probe responses, for NekoDropService's Wi-Fi list. */
struct BssSeen {
  std::string ssid;
  uint8_t channel = 0;
  int8_t dbm = -127;
  std::string security;
  Clock::time_point seen{};
};

std::string bss_security(const uint8_t *ies, size_t len, uint16_t capability) {
  bool psk = false, sae = false, dot1x = false, rsn = false, owe = false;
  for (size_t i = 0; i + 2 <= len;) {
    const uint8_t id = ies[i], n = ies[i + 1];
    if (i + 2 + n > len) break;
    if (id == 48 && n >= 8) {
      rsn = true;
      const uint8_t *r = ies + i + 2;
      size_t o = 2 + 4;
      const unsigned pc = r[o] | (r[o + 1] << 8);
      o += 2 + 4u * pc;
      if (o + 2 <= n) {
        const unsigned ac = r[o] | (r[o + 1] << 8);
        o += 2;
        for (unsigned k = 0; k < ac && o + 4 <= n; k++, o += 4) {
          if (r[o] != 0x00 || r[o + 1] != 0x0f || r[o + 2] != 0xac) continue;
          if (r[o + 3] == 2 || r[o + 3] == 6) psk = true;
          else if (r[o + 3] == 8) sae = true;
          else if (r[o + 3] == 18) owe = true;
          else if (r[o + 3] == 1 || r[o + 3] == 5) dot1x = true;
        }
      }
    }
    i += 2 + n;
  }
  if (rsn) {
    if (psk && sae) return "wpa2/3-psk";
    if (sae) return "wpa3-sae";
    if (psk) return "wpa2-psk";
    if (owe) return "owe";
    if (dot1x) return "802.1x";
    return "rsn";
  }
  return (capability & 0x10) ? "wep" : "open";
}

/* Our AWDL schedule's clock, tracked from the sync TLV (4) of outgoing awdld frames. */
struct AwClock {
  bool valid = false;
  double aw_us = 16 * 1024.0;
  double base_us = 0;
  uint64_t last_note_us = 0;

  void note(uint64_t t_us, unsigned counter, unsigned period_tu) {
    if (period_tu < 8 || period_tu > 64) return;
    aw_us = period_tu * 1024.0;
    const double candidate = static_cast<double>(t_us) - counter * aw_us;
    if (!valid || candidate < base_us || candidate - base_us > 1.5 * aw_us ||
        t_us - last_note_us > 5000000) {
      base_us = candidate;
    }
    valid = true;
    last_note_us = t_us;
  }

  unsigned entry(uint64_t t_us) const {
    const double aws = (static_cast<double>(t_us) - (valid ? base_us : 0.0)) / aw_us;
    const int64_t aw = static_cast<int64_t>(aws >= 0 ? aws : aws - 1);
    return static_cast<unsigned>(((aw / 4) % 16 + 16) % 16);
  }
};

bool frame_sync(const uint8_t *f, size_t len, unsigned &counter, unsigned &period_tu) {
  for (size_t i = 40; i + 3 <= len;) {
    const size_t n = static_cast<size_t>(f[i + 1]) | (static_cast<size_t>(f[i + 2]) << 8);
    if (i + 3 + n > len) return false;
    const uint8_t *v = f + i + 3;
    if (f[i] == 4 && n >= 31) {
      period_tu = static_cast<unsigned>(v[5] | (v[6] << 8));
      counter = static_cast<unsigned>(v[29] | (v[30] << 8));
      return true;
    }
    i += 3 + n;
  }
  return false;
}

/* While AirDrop moves no data, Wi-Fi gets 12 of 16 entries (AWDL keeps 4 to stay discoverable). */
constexpr uint8_t kNoPeerAway[16] = {0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};

} // namespace

int main(int argc, char **argv) {
  SetConsoleCtrlHandler(on_console, TRUE);
  timeBeginPeriod(1);

  bool probe_only = false;
  bool reset_only = false;
  bool boot_test = false;
  bool no_block_ack = false;
  bool he80 = false;
  uint8_t channel = 149;
  unsigned width = 80;
  unsigned run_for = 0;
  std::string sta_config_path;
  mtk::MtkDevice::Options dev_opts;
  dev_opts.firmware_dir = exe_dir() + "\\firmware";

  for (int i = 1; i < argc; i++) {
    const std::string a = argv[i];
    const auto next_val = [&]() -> std::string { return (i + 1 < argc) ? argv[++i] : ""; };
    if (a == "--probe") {
      probe_only = true;
    } else if (a == "--reset") {
      reset_only = true;
    } else if (a == "--boot-test") {
      boot_test = true;
    } else if (a == "--width") {
      width = static_cast<unsigned>(std::atoi(next_val().c_str()));
    } else if (a == "--firmware" || a == "--fw-dir") {
      dev_opts.firmware_dir = next_val();
    } else if (a == "--country") {
      dev_opts.country = next_val();
    } else if (a == "--sta-config") {
      sta_config_path = next_val();
    } else if (a == "--run-for") {
      run_for = static_cast<unsigned>(std::atoi(next_val().c_str()));
    } else if (a == "--verbose") {
      dev_opts.verbose = true;
    } else if (a == "--no-block-ack") {
      no_block_ack = true;
    } else if (a == "--he80") {
      he80 = true;
    } else if (a == "--he-tx") {
      dev_opts.he_tx = true;
    } else if (a == "--tap" || a == "--profile" || a == "--mac" || a == "--pipe") {
      (void)next_val(); /* accepted for compatibility with NekoDropService */
    } else if (!a.empty() && a[0] >= '0' && a[0] <= '9') {
      const int ch = std::atoi(a.c_str());
      if (ch > 0 && ch <= 233) channel = static_cast<uint8_t>(ch);
    }
  }
  if (channel <= 14) width = 20;

  mtk::MtkDevice dev(log_line);
  dev.set_stop_check(stopping);
  std::string err;

  if (probe_only) {
    if (!dev.probe(err)) {
      log_line("PROBE FAILED: " + err);
      return 1;
    }
    log_line("PROBE OK! MTK chip ready for bring-up.");
    return 0;
  }

  if (reset_only) {
    if (!dev.hard_reset(err)) {
      log_line("RESET FAILED: " + err);
      return 1;
    }
    return 0;
  }

  if (!dev.open(dev_opts, err)) {
    log_line("bring-up failed: " + err);
    return 1;
  }

  /* Default locally-administered MAC until awdld sends RADIO_LINK_SET_ADDRESS. */
  const uint8_t default_mac[6] = {0x02, 0x79, 0x22, 0xaa, 0xbb, 0xcc};
  if (!dev.start_monitor(channel, width, default_mac)) {
    log_line("bring-up failed: start_monitor failed on ch " + std::to_string(channel));
    return 1;
  }

  if (boot_test) {
    log_line("boot-test: sniffing ch " + std::to_string(channel) + " for 10 seconds...");
    const uint8_t test_awdl_frame[36] = {
        0xd0, 0x00, 0x00, 0x00,                         /* Action (No-Ack) */
        0x00, 0x25, 0x00, 0xff, 0x94, 0x73,             /* DA: AWDL multicast */
        0x02, 0x79, 0x22, 0xaa, 0xbb, 0xcc,             /* SA: our local MAC */
        0x00, 0x25, 0x00, 0xff, 0x94, 0x73,             /* BSSID: AWDL BSSID */
        0x10, 0x00,                                     /* SeqCtl = 1 */
        0x7f, 0x00, 0x17, 0xf2, 0x08, 0x00, 0x00, 0x00, /* Apple AWDL OUI header */
        0x00, 0x00, 0x00, 0x00};
    const bool tx_ok = dev.transmit(test_awdl_frame, sizeof(test_awdl_frame), 6);
    if (dev_opts.verbose) {
      log_line(std::string("test TX injection: ") + (tx_ok ? "queued OK" : "FAILED"));
    }
    uint64_t rx_total = 0, rx_awdl = 0;
    const uint64_t end_ms = GetTickCount64() + 10000;
    while (!stopping() && GetTickCount64() < end_ms) {
      const size_t n = dev.poll([&](const mtk::RxFrame &f) {
        rx_total++;
        if (is_awdl_bssid(f.data, f.len)) rx_awdl++;
      });
      if (n == 0) Sleep(1);
    }
    log_line("boot-test done: total_80211=" + std::to_string(rx_total) +
             " awdl_frames=" + std::to_string(rx_awdl));
    dev.close();
    return 0;
  }

  /* Full winawdl radio link daemon mode: daemon explicitly manages AWDL peers & BA. */
  dev.set_auto_snoop_ba(false);
  PipeServer pipe(RADIO_LINK_PIPE_NAME, stopping, 1u << 19);
  if (!pipe.valid()) {
    log_line("bring-up failed: cannot create named pipe " RADIO_LINK_PIPE_NAME);
    dev.close();
    return 1;
  }

  /* Runtime channel moves and STA record commands use bounded timeouts so
   * timesharing and scans never stall the radio for seconds. MT7921 (0x7961)
   * needs > 500 ms when entering a new 80 MHz calibration subband (e.g. ch 36 /
   * 52 / 100 / 116 / 132), and timing out early causes overlapping switches (#72). */
  const bool is_mt7921 = (dev.chip_id() == 0x7961);
  dev.move_timeout_ms = is_mt7921 ? 1500u : 500u;
  dev.sta_cmd_timeout_ms = is_mt7921 ? 1000u : 500u;

  std::mutex cmd_mu;
  std::deque<PendingCmd> cmds;
  auto push_cmd = [&](PendingCmd m) {
    std::lock_guard<std::mutex> lk(cmd_mu);
    if (cmds.size() < 4096) cmds.push_back(std::move(m));
  };

  std::array<uint8_t, 6> bssid_filter{};
  bool filter_active = false;
  uint8_t awdl_channel = channel;

  std::thread reader([&]() {
    while (!stopping()) {
      if (!pipe.wait_for_client()) continue;
      log_line("awdld client connected");

      radio_link_hello hello{RADIO_LINK_VERSION, awdl_channel,
                             static_cast<uint8_t>(awdl_channel <= 14 ? 20 : width),
                             {pipe.shm_cap_flag(), 0}};
      pipe.send(RADIO_LINK_HELLO,
                std::span<const uint8_t>(reinterpret_cast<const uint8_t *>(&hello), sizeof(hello)));

      while (!stopping() && pipe.connected()) {
        radio_link_header hdr{};
        if (!pipe.read_exact(&hdr, sizeof(hdr))) break;
        if (hdr.length > RADIO_LINK_MAX_PAYLOAD) break;
        std::vector<uint8_t> payload(hdr.length);
        if (hdr.length && !pipe.read_exact(payload.data(), hdr.length)) break;
        push_cmd({hdr.type, std::move(payload), now_us()});
      }
      log_line("awdld client disconnected");
      pipe.drop_client();
    }
  });

  log_line("ready on channel " + std::to_string(channel) + ", waiting for a client");

  /* Concurrent Wi-Fi station (optional --sta-config). */
  std::unique_ptr<MtkStation> sta_dev;
  std::unique_ptr<WifiStation> sta;
  WifiStation::State published_wifi = WifiStation::State::Idle;
  Clock::time_point running_since{};
  std::thread tap_thread;

  std::function<void(unsigned, bool, unsigned)> on_awdl_tx_status;
  uint64_t awdl_tx_acked = 0, awdl_tx_failed = 0;
  dev.set_tx_status_handler([&](unsigned token, bool acked, unsigned tries) {
    if (sta_dev && sta_dev->on_tx_status(token, acked)) return;
    if (on_awdl_tx_status) {
      on_awdl_tx_status(token, acked, tries);
      return;
    }
    if (acked) awdl_tx_acked++;
    else awdl_tx_failed++;
  });

  if (!sta_config_path.empty()) {
    StaConfig cfg;
    std::string cfg_err;
    const bool loaded = cfg.load(sta_config_path, cfg_err);
    /* The file holds the Wi-Fi password: remove once read. */
    DeleteFileA(sta_config_path.c_str());
    if (!loaded) {
      log_line("station config: " + cfg_err);
      log_line("event: wifi failed");
    } else if (cfg.channel <= 14) {
      log_fmt("station: \"%s\" is on 2.4 GHz (channel %u); MT7922/MT7921 Concurrent mode joins only 5 GHz networks beside AirDrop",
              cfg.ssid.c_str(), cfg.channel);
      log_line("event: wifi failed");
    } else {
      cfg.block_ack = true;
      sta_dev = std::make_unique<MtkStation>(dev, log_line);
      sta = std::make_unique<WifiStation>(*sta_dev, log_line);
      if (!sta->start(cfg, cfg_err)) {
        log_line("station: " + cfg_err);
        log_line("event: wifi failed");
        sta.reset();
        sta_dev.reset();
      } else {
        log_fmt("station: joining \"%s\" on channel %u, AWDL on %u%s", cfg.ssid.c_str(),
                cfg.channel, awdl_channel,
                cfg.channel == awdl_channel ? " (one channel for both)"
                                            : " (the card moves between the two)");
        WifiStation *sta_ptr = sta.get();
        tap_thread = std::thread([&push_cmd, sta_ptr] {
          std::vector<uint8_t> eth;
          while (!stopping()) {
            if (!sta_ptr->tap().read(eth, 200)) {
              Sleep(20);
              continue;
            }
            if (!eth.empty()) push_cmd({kStaEthernet, std::move(eth), now_us()});
          }
        });
      }
    }
  }

  /* Service commands on stdin: "scan[-bg] [SSID hex]", "rejoin", and "quit". */
  std::thread([&push_cmd] {
    char line[128];
    while (!stopping() && std::fgets(line, sizeof(line), stdin)) {
      if (std::strncmp(line, "quit", 4) == 0) {
        g_stop = true;
        break;
      }
      if (std::strncmp(line, "rejoin", 6) == 0) {
        push_cmd({kRejoinRequest, {}, now_us()});
        continue;
      }
      if (std::strncmp(line, "scan", 4) != 0) continue;
      const bool background = std::strncmp(line + 4, "-bg", 3) == 0;
      std::vector<uint8_t> ssid;
      for (const char *h = line + (background ? 7 : 4); *h;) {
        if (*h == ' ') {
          h++;
          continue;
        }
        if (!std::isxdigit(static_cast<unsigned char>(h[0])) ||
            !std::isxdigit(static_cast<unsigned char>(h[1]))) {
          break;
        }
        const char b[3] = {h[0], h[1], 0};
        if (ssid.size() < 32) ssid.push_back(static_cast<uint8_t>(std::strtoul(b, nullptr, 16)));
        h += 2;
      }
      push_cmd({background ? kBackgroundScan : kScanRequest, std::move(ssid), now_us()});
    }
  }).detach();

  std::thread timer;
  if (run_for) {
    timer = std::thread([secs = run_for] {
      const auto end = Clock::now() + std::chrono::seconds(secs);
      while (!stopping() && Clock::now() < end) Sleep(100);
      g_stop = true;
    });
  }

  std::array<uint8_t, 6> own_mac{};
  std::memcpy(own_mac.data(), default_mac, 6);
  uint16_t mgmt_seq = 0;

  using Mac = std::array<uint8_t, 6>;
  struct AwdlPeer {
    Mac mac{};
    uint8_t wcid = 0;
    bool sta_ok = false;
    bool tx_ba = false;
    bool ba_fallback = false;
    bool addba_pending = false;
    uint8_t dialog = 0;
    unsigned addba_tries = 0;
    uint16_t seq = 0;
    uint16_t ack_seq = 0;
    uint16_t addba_ssn = 0;
    uint64_t data_frames = 0;
    uint64_t bulk_frames = 0;
    uint64_t rx_bulk = 0;
    uint64_t addba_sent_us = 0;
    uint64_t last_tx_ba_us = 0;
    uint64_t tx_ba_agreed_us = 0;
    uint64_t last_active_us = 0;
    uint64_t awake_until_us = 0;
    mtk::awdl_tx::AwdlRateLadder rate_ladder;
    size_t wtbl_rate_level = 999u;
    uint64_t last_wtbl_check_us = 0;
    bool wtbl_rate_ok = false;
  };
  struct RetryFrame {
    std::vector<uint8_t> bytes;
    uint64_t expires_us = 0;
    uint64_t awake_until_us = 0;
    uint64_t retry_after_us = 0;
    unsigned attempts_left = 0;
    unsigned initial_attempts = 0;
    uint8_t sta_wcid = 0;
    uint64_t enqueue_order = 0;
  };

  /* Peer AWDL schedule, WTBL peer table, TCP ACK tracker & country/channel learning. */
  std::vector<AwdlPeer> peers;
  std::map<Mac, mtk::awdl_tx::PeerTxSchedule> peer_scheds;
  mtk::awdl_tx::PauseSafety pause_safety;
  mtk::awdl_tx::TcpAckTracker tcp_acks;
  std::map<unsigned, bool> inflight_unicast;
  std::map<unsigned, uint8_t> inflight_wcid;
  std::map<unsigned, uint8_t> inflight_rate_wcid;
  std::set<unsigned> retry_tokens;
  std::map<unsigned, RetryFrame> retry_candidates;
  std::deque<RetryFrame> retry_q;
  std::vector<RetryFrame> flushed_requeue;
  unsigned unicast_inflight = 0;
  uint64_t retry_enqueue_seq = 0;
  uint64_t last_peer_awdl_us = 0;
  uint64_t last_peer_pm_us = 0;
  uint64_t wcid_tx_done = 0, last_wcid_done = 0, unicast_stall_since_us = 0;
  bool unicast_ba_reset_done = false, flushing_stalled_wcid = false;
  unsigned wcid_consecutive_stalls = 0;
  uint64_t unicast_acked = 0, unicast_failed = 0, unicast_tries_sum = 0;
  uint64_t tx_sta_frames = 0, rx_ba_sessions = 0, tx_ba_sessions = 0;
  uint64_t window_retries = 0, window_retry_acked = 0, zombie_purged = 0;
  uint64_t retry_expired = 0, window_holds = 0, wcid_recoveries = 0;
  uint64_t hold_total_us = 0, hold_since_diag_us = 0, pause_cap_hits = 0, wtbl_reapplies = 0;
  std::map<Mac, std::array<uint8_t, 16>> logged_peer_scheds;
  uint8_t peer_seq[16] = {};
  unsigned peer5g = 0;
  awdl::PeerCountry peer_country;

  /* Concurrent Wi-Fi timesharing & scan state. */
  AwClock aw_clock;
  awdl_plan::InfraMeter infra_meter;
  uint8_t away[16] = {};
  bool timeshare = false;
  bool ps_asked = false;
  Clock::time_point ps_at{};
  uint64_t last_awdl_data_us = 0;
  uint64_t here_us = 0, here_total_us = 0, here_last_us = 0;
  uint64_t moves = 0, move_us = 0, move_us_max = 0, tx_stale = 0;
  unsigned move_fail_logged = 0;
  bool move_failed = false;
  Clock::time_point move_retry_at{};
  std::vector<uint8_t> rewritten;
  std::map<std::string, BssSeen> bss_map;

  struct Scan {
    bool active = false, ps_done = false, background = false, home = false;
    std::vector<uint8_t> channels, ssid;
    size_t next = 0;
    unsigned visits = 0, home_visits = 0;
    Clock::time_point until{}, started{};
    uint64_t frames = 0, beacons = 0, mgmt = 0, ctrl = 0, data = 0;
    std::map<uint8_t, std::pair<uint64_t, uint64_t>> heard;
  } scan;

  auto station_on_air = [&]() -> bool { return sta && sta_dev && sta_dev->joined(); };

  auto note_bss = [&](const mtk::RxFrame &f) {
    if (f.len < 2) return;
    const uint16_t fc = static_cast<uint16_t>(f.data[0] | (f.data[1] << 8));
    const bool beacon = f.len >= 36 && ((fc & 0xfcu) == 0x80u || (fc & 0xfcu) == 0x50u);
    if (scan.active) {
      scan.frames++;
      scan.beacons += beacon;
      const uint8_t ftype = static_cast<uint8_t>((fc >> 2) & 0x3u);
      if (ftype == 0) scan.mgmt++;
      else if (ftype == 1) scan.ctrl++;
      else if (ftype == 2) scan.data++;
      auto &h = scan.heard[f.channel];
      h.first++;
      h.second += beacon;
    }
    if (!beacon) return;
    const std::string key = mac_str(f.data + 16);
    if (bss_map.size() >= 256 && !bss_map.count(key)) return;
    BssSeen &b = bss_map[key];
    const uint8_t *ies = f.data + 36;
    const size_t n = f.len - 36;
    uint8_t ch = f.channel;
    for (size_t i = 0; i + 2 <= n;) {
      const uint8_t id = ies[i], l = ies[i + 1];
      if (i + 2 + l > n) break;
      if (id == 0 && l <= 32) b.ssid.assign(reinterpret_cast<const char *>(ies + i + 2), l);
      else if ((id == 3 || id == 61) && l >= 1 && ies[i + 2]) ch = ies[i + 2];
      i += 2 + l;
    }
    b.channel = ch;
    b.dbm = f.dbm;
    b.security = bss_security(ies, n, static_cast<uint16_t>(f.data[34] | (f.data[35] << 8)));
    b.seen = Clock::now();
  };

  auto send_probe = [&](uint8_t ch) {
    std::vector<uint8_t> f(24, 0);
    f[0] = 0x40;
    std::memset(&f[4], 0xff, 6);
    std::memcpy(&f[10], own_mac.data(), 6);
    std::memset(&f[16], 0xff, 6);
    mgmt_seq = static_cast<uint16_t>((mgmt_seq + 1) & 0xfff);
    f[22] = static_cast<uint8_t>(mgmt_seq << 4);
    f[23] = static_cast<uint8_t>(mgmt_seq >> 4);
    f.push_back(0);
    f.push_back(static_cast<uint8_t>(scan.ssid.size()));
    f.insert(f.end(), scan.ssid.begin(), scan.ssid.end());
    if (ch <= 14) f.insert(f.end(), {1, 8, 0x82, 0x84, 0x8b, 0x96, 0x0c, 0x12, 0x18, 0x24});
    else f.insert(f.end(), {1, 8, 0x8c, 0x12, 0x98, 0x24, 0xb0, 0x48, 0x60, 0x6c});
    (void)dev.transmit_raw(f.data(), f.size(), mtk::MtkDevice::tx_rate_ofdm(6), 0, true, true);
  };

  auto start_scan = [&](const std::vector<uint8_t> &ssid, bool background) {
    if (scan.active) return;
    scan = Scan{};
    scan.active = true;
    scan.background = background;
    scan.ssid = ssid;
    scan.started = Clock::now();
    for (uint8_t c = 36; c <= 64; c += 4) scan.channels.push_back(c);
    for (uint8_t c = 100; c <= 144; c += 4) scan.channels.push_back(c);
    for (uint8_t c = 149; c <= 165; c += 4) scan.channels.push_back(c);
    // The MT792x Concurrent station can join only 5 GHz; probing 2.4 GHz
    // here would waste off-channel time producing results the service discards.
    log_line("event: scan-started");
  };

  auto scan_step = [&]() -> bool {
    const auto now = Clock::now();
    // A 9.6 s uninterrupted scan expired the AWDL peer in under 3 s, and
    // cut active uploads in both directions (#54, #56). Yield background scans
    // for 15 s after AWDL data or while an active peer sync is fresh (#66, #87).
    const uint64_t t = now_us();
    const bool peer_fresh = last_peer_awdl_us && t >= last_peer_awdl_us && (t - last_peer_awdl_us) < 3000000ull;
    if (scan.background && (scan.next == 0 || scan.home) &&
        ((last_awdl_data_us && t - last_awdl_data_us < 15000000u) || peer_fresh)) {
      scan.active = false;
      log_line("scan: yielded to AirDrop traffic");
      log_line("event: scan-interrupted air-drop");
      return true;
    }
    if (!scan.ps_done) {
      const bool running = sta && sta->state() == WifiStation::State::Running;
      if (station_on_air() && running && dev.channel() == sta_dev->channel()) {
        if (!ps_asked) {
          sta_dev->send_null(true);
          ps_asked = true;
          ps_at = now;
          return true;
        }
        if (sta_dev->null_pending() && now - ps_at < std::chrono::milliseconds(8)) return false;
      }
      ps_asked = false;
      scan.ps_done = true;
      if (sta_dev) sta_dev->on_channel(false);
    }
    if (scan.until != Clock::time_point{} && now < scan.until) return false;
    if (scan.next >= scan.channels.size()) {
      scan.active = false;
      std::string heard;
      for (const auto &[ch, c] : scan.heard) {
        heard += " " + std::to_string(ch) + ":" + std::to_string(c.first) + "/" +
                 std::to_string(c.second);
      }
      log_fmt("scan: %llu frames (%llu mgmt, %llu ctrl, %llu data), %llu beacons or probe responses, %u AWDL home visits (channel:frames/beacons%s)",
              static_cast<unsigned long long>(scan.frames),
              static_cast<unsigned long long>(scan.mgmt),
              static_cast<unsigned long long>(scan.ctrl),
              static_cast<unsigned long long>(scan.data),
              static_cast<unsigned long long>(scan.beacons), scan.home_visits, heard.c_str());
      unsigned n = 0;
      for (const auto &[bssid, b] : bss_map) {
        if (b.seen < scan.started || b.ssid.empty()) continue;
        std::string hex;
        char h[3];
        for (unsigned char c : b.ssid) {
          std::snprintf(h, sizeof(h), "%02x", c);
          hex += h;
        }
        log_fmt("event: bss %s %u %d %s %s", bssid.c_str(), b.channel, b.dbm, b.security.c_str(),
                hex.c_str());
        n++;
      }
      log_fmt("event: scan-done %u", n);
      return true;
    }
    // Give queued AWDL TX and the peer's sync frames a chance at least every
    // three scan channels. Keep the normal active/passive dwell per channel.
    if (!scan.home && scan.visits >= 3) {
      dev.kick_tx();
      if (dev.channel() != awdl_channel || dev.width_mhz() != (awdl_channel > 14 ? width : 20u)) {
        if (!dev.set_channel(awdl_channel, awdl_channel > 14 ? width : 20u)) {
          scan.active = false;
          move_failed = true;
          move_retry_at = Clock::now() + std::chrono::milliseconds(500);
          log_fmt("scan: could not return to AWDL channel %u", awdl_channel);
          log_line("event: scan-interrupted retune");
          return true;
        }
      }
      scan.visits = 0;
      scan.home_visits++;
      scan.home = true;
      scan.until = Clock::now() + std::chrono::milliseconds(200);
      return true;
    }
    scan.home = false;
    scan.visits++;
    const uint8_t ch = scan.channels[scan.next++];
    dev.kick_tx();
    if (!dev.set_channel(ch, 20, mtk::CH_SWITCH_SCAN_BYPASS_DPD)) {
      log_fmt("scan: could not tune to channel %u; skipping dwell", ch);
      return true;
    }
    const bool radar = ch >= 52 && ch <= 144;
    if (!radar) send_probe(ch);
    scan.until = Clock::now() + std::chrono::milliseconds(radar ? 250 : 150);
    return true;
  };

  auto update_plan = [&](uint64_t t, uint8_t s) {
    const bool moving = last_awdl_data_us && t - last_awdl_data_us < awdl_plan::kDataHoldUS;
    infra_meter.note(t, sta->rx_packets() + sta->tx_packets(), sta->rx_bytes() + sta->tx_bytes());
    uint8_t next_away[16];
    if (!moving ||
        !awdl_plan::plan_entries(true, s, sta_dev->width(), awdl_channel, true, infra_meter.cls,
                                 next_away)) {
      std::memcpy(next_away, kNoPeerAway, 16);
    }
    if (std::memcmp(next_away, away, 16) != 0) {
      std::memcpy(away, next_away, 16);
      for (auto &[mac, ps] : peer_scheds) ps.set_own_away(away);
      unsigned n = 0;
      for (uint8_t a : away) n += a;
      log_fmt("timeshare: %u of 16 entries on the router's channel %u (%s)", n, s,
              moving ? "AirDrop moving data" : "AirDrop idle");
    }
  };

  auto move_to = [&](uint8_t want, unsigned w) -> bool {
    const uint8_t at = dev.channel();
    const bool at_router = station_on_air() && at == sta_dev->channel();
    const uint64_t t = now_us();
    if (here_last_us && sta && sta->state() == WifiStation::State::Running) {
      here_total_us += t - here_last_us;
      if (at_router) here_us += t - here_last_us;
    }
    here_last_us = t;
    if (want == at && w == dev.width_mhz() && !move_failed) {
      if (ps_asked) {
        ps_asked = false;
        if (at_router && sta_dev->associated() && sta && sta->state() == WifiStation::State::Running) {
          sta_dev->send_null(false);
        }
      }
      if (sta_dev) sta_dev->on_channel(at_router);
      return false;
    }
    if (move_failed && Clock::now() < move_retry_at) {
      return false;
    }
    const bool running = sta && sta->state() == WifiStation::State::Running;
    if (want != at && at_router && sta_dev->associated() && running) {
      if (!ps_asked) {
        sta_dev->on_channel(false);
        sta_dev->send_null(true);
        ps_asked = true;
        ps_at = Clock::now();
        return true;
      }
      if (sta_dev->null_pending() && Clock::now() - ps_at < std::chrono::milliseconds(8)) {
        return false;
      }
    }
    ps_asked = false;
    if (sta_dev) sta_dev->on_channel(false);
    dev.kick_tx();
    if (want != at && !at_router && unicast_inflight > 0) {
      dev.drain_tx_completions(6);
    }
    const auto t0 = Clock::now();
    const bool ok = dev.set_channel(want, w);
    const uint64_t us = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - t0).count());
    moves++;
    move_us += us;
    if (us > move_us_max) move_us_max = us;
    if (!ok && move_fail_logged++ < 5) log_fmt("channel move to %u failed", want);
    if (ok) {
      move_failed = false;
      move_retry_at = {};
    } else {
      move_failed = true;
      move_retry_at = Clock::now() + std::chrono::milliseconds(1000);
    }
    const bool to_router = station_on_air() && want == sta_dev->channel();
    if (to_router) {
      sta_dev->on_channel(true);
      if (sta_dev->associated() && running && want != awdl_channel) sta_dev->send_null(false);
    }
    return true;
  };

  auto schedule = [&]() -> bool {
    if (scan.active) {
      timeshare = false;
      return scan_step();
    }
    uint8_t want = awdl_channel;
    unsigned want_w = width;
    timeshare = false;
    if (station_on_air()) {
      const uint8_t s = sta_dev->channel();
      const WifiStation::State st = sta->state();
      const bool joining = st == WifiStation::State::Listening ||
                           st == WifiStation::State::Authenticating ||
                           st == WifiStation::State::Associating ||
                           st == WifiStation::State::Handshake;
      if (s == awdl_channel) {
        want_w = width;
      } else if (joining) {
        want = s;
        want_w = width;
      } else if (st == WifiStation::State::Running &&
                 Clock::now() - running_since < std::chrono::seconds(3)) {
        want = s;
        want_w = sta_dev->width();
      } else if (st == WifiStation::State::Running) {
        timeshare = true;
        const uint64_t t = now_us();
        update_plan(t, s);
        if (away[aw_clock.entry(t + 2000)]) {
          want = s;
          want_w = sta_dev->width();
        }
      }
    }
    return move_to(want, want > 14 ? want_w : 20u);
  };

  constexpr unsigned kReservedTxSlots = 16;
  constexpr unsigned kUnicastInflightMax = 48;
  constexpr unsigned kBaUnicastInflightMax = 80;
  constexpr unsigned kMaxRetryInflight = 24;
  constexpr size_t kMaxCtrlLane = 512;
  constexpr size_t kMaxDataLane = 4096;
  constexpr size_t kMaxRetryQueue = 256;
  constexpr unsigned kPeerRetryAttempts = 100;
  constexpr uint64_t kPeerRetryLifetimeUs = 3500000ull;
  constexpr uint64_t kPeerRetrySpacingUs = 4000ull;
  constexpr uint8_t kAwdlStaTxAttempts = 10u;

  std::deque<PendingCmd> ctrl_q;
  std::deque<PendingCmd> data_q;
  std::vector<uint8_t> qos_buf;
  std::vector<uint8_t> amsdu_scratch;
  std::vector<uint8_t> rx_batch;
  rx_batch.reserve(128 * 1024);
  mtk::RxBaReorder ba_reorder;
  std::vector<std::vector<uint8_t>> pending_ba_actions;
  std::vector<Mac> pending_rx_bulk_peers;
  bool tcp_ack_advanced = false;
  uint64_t last_active_us = 0;
  constexpr uint64_t kSpinWindowUs = 5000; /* 5 ms active spin before Sleep(1) */
  auto last_report = Clock::now();
  auto last_peer_maint = last_report;
  uint64_t rx_total = 0, rx_awdl = 0, rx_to_us = 0, rx_self = 0;

  auto active_bssid = [&]() -> const uint8_t * {
    return filter_active ? bssid_filter.data() : mtk::awdl_tx::kAwdlBssid;
  };

  auto ofdm6_params = []() -> mtk::TxParams {
    mtk::TxParams p{};
    p.is_ht = false;
    p.is_vht = false;
    p.rate_mbps = 6;
    return p;
  };

  auto find_peer = [&](const uint8_t *mac) -> AwdlPeer * {
    for (auto &p : peers) {
      if (std::memcmp(p.mac.data(), mac, 6) == 0) return &p;
    }
    return nullptr;
  };

  auto ensure_peer = [&](const uint8_t *mac) -> AwdlPeer * {
    if (no_block_ack || awdl_channel <= 14) return nullptr;
    if (auto *p = find_peer(mac)) return p;
    const int wcid = dev.ensure_awdl_peer(mac);
    AwdlPeer p{};
    std::memcpy(p.mac.data(), mac, 6);
    p.wcid = wcid > 0 ? static_cast<uint8_t>(wcid) : 0u;
    p.sta_ok = wcid > 0;
    p.last_active_us = now_us();
    peers.push_back(p);
    return &peers.back();
  };

  auto purge_acked_retries = [&]() {
    zombie_purged += std::erase_if(retry_q, [&](const RetryFrame &r) {
      return tcp_acks.is_outbound_acked(r.bytes.data(), r.bytes.size());
    });
    for (auto it = retry_candidates.begin(); it != retry_candidates.end();) {
      if (tcp_acks.is_outbound_acked(it->second.bytes.data(), it->second.bytes.size())) {
        it = retry_candidates.erase(it);
        zombie_purged++;
      } else {
        ++it;
      }
    }
  };

  auto clear_retry_state = [&]() {
    retry_candidates.clear();
    retry_tokens.clear();
    retry_q.clear();
    flushed_requeue.clear();
    peer_scheds.clear();
    pause_safety = {};
    tcp_acks.clear();
    last_peer_pm_us = 0;
    last_peer_awdl_us = 0;
  };

  auto emit_rx = [&](const uint8_t *d, size_t n, uint8_t ch, int8_t rssi) {
    if (!pipe.connected()) return;
    mtk::awdl_tx::deamsdu_for_awdld(d, n, amsdu_scratch,
                                     [&](const uint8_t *mpdu, size_t mlen, bool) {
                                       if (tcp_acks.note_peer_rx(mpdu, mlen)) {
                                         tcp_ack_advanced = true;
                                       }
                                       append_rx_wire({mpdu, mlen, rssi, ch}, rx_batch);
                                     });
  };

  auto end_peer_tx_ba = [&](AwdlPeer &p, const char *why) {
    if (!p.tx_ba) return;
    (void)dev.set_awdl_tx_ba(p.wcid, p.mac.data(), 0, 0, 0, false, false);
    uint8_t delba[mtk::awdl_tx::kDelbaFrameLen]{};
    mgmt_seq = static_cast<uint16_t>((mgmt_seq + 1u) & 0x0fffu);
    mtk::awdl_tx::build_delba(delba, p.mac.data(), own_mac.data(), active_bssid(), 0, true,
                              mgmt_seq);
    (void)dev.transmit_tracked(delba, sizeof(delba), ofdm6_params(), true);
    p.tx_ba = false;
    p.addba_pending = false;
    p.addba_tries = 0;
    p.ba_fallback = false;
    p.bulk_frames = 0;
    log_fmt("A-MPDU TX to %s ended (%s)", mac_str(p.mac.data()).c_str(), why);
  };

  auto maybe_ask_tx_ba = [&](AwdlPeer &p, uint64_t now) {
    if (no_block_ack || !p.sta_ok || p.tx_ba || p.ba_fallback || p.bulk_frames < 8u ||
        p.addba_tries >= 8u || !retry_q.empty()) {
      return;
    }
    if (p.addba_pending && now >= p.addba_sent_us && (now - p.addba_sent_us) < 200000ull) return;
    if (auto it = peer_scheds.find(p.mac); it != peer_scheds.end()) {
      it->second.set_own_away(timeshare ? away : nullptr);
      if (it->second.valid(now) && it->second.has_channel(awdl_channel) &&
          it->second.remaining_open_us(now, awdl_channel) < 4000ull) {
        return;
      }
    }
    p.addba_pending = true;
    p.addba_tries++;
    p.addba_sent_us = now;
    p.dialog = static_cast<uint8_t>(p.dialog == 255u ? 1u : p.dialog + 1u);
    p.addba_ssn = static_cast<uint16_t>((p.seq + 1u) & 0x0fffu);
    uint8_t req[mtk::awdl_tx::kAddbaFrameLen]{};
    mgmt_seq = static_cast<uint16_t>((mgmt_seq + 1u) & 0x0fffu);
    mtk::awdl_tx::build_addba_request(req, p.mac.data(), own_mac.data(), active_bssid(), p.dialog,
                                      0u, mtk::awdl_tx::kBaWindowMax, p.addba_ssn, mgmt_seq);
    (void)dev.transmit_tracked(req, sizeof(req), ofdm6_params(), true);
  };

  auto allowed_inflight = [&](const uint8_t *dst_mac, uint64_t now) -> unsigned {
    const AwdlPeer *p = dst_mac ? find_peer(dst_mac) : nullptr;
    const unsigned cap = (p && p->tx_ba) ? kBaUnicastInflightMax : kUnicastInflightMax;
    if (!dst_mac) return cap;
    Mac dst{};
    std::memcpy(dst.data(), dst_mac, 6);
    auto it = peer_scheds.find(dst);
    const bool sched_valid =
        it != peer_scheds.end() && it->second.valid(now) && it->second.has_channel(awdl_channel);
    const uint8_t sched_ch = sched_valid ? it->second.channel_at(now) : 0u;
    /* PM=0 override only applies when peer schedule says unspecified/sleep (ch==0) or our
     * channel, never when the peer explicitly moved away to another channel (e.g. ch 6). */
    if (p && now < p->awake_until_us && (sched_ch == 0u || sched_ch == awdl_channel) &&
        (!timeshare || away[aw_clock.entry(now)] == 0)) {
      pause_safety.allow_pause(false, now);
      return cap;
    }
    if (it == peer_scheds.end()) return cap;
    it->second.set_own_away(timeshare ? away : nullptr);
    if (!sched_valid) {
      pause_safety.allow_pause(false, now);
      return cap;
    }
    const unsigned rec = it->second.recommended_inflight(now, awdl_channel, cap);
    if (rec == 0) {
      const bool was_paused = pause_safety.paused;
      if (pause_safety.allow_pause(true, now)) return 0u;
      if (was_paused) pause_cap_hits++;
      return 2u;
    }
    pause_safety.allow_pause(false, now);
    return rec;
  };

  auto extract_cmd_frame = [](const PendingCmd &m, const uint8_t *&f, size_t &flen) -> bool {
    if (m.type != RADIO_LINK_TX || m.payload.size() < 4) return false;
    const size_t rt =
        static_cast<size_t>(m.payload[2]) | (static_cast<size_t>(m.payload[3]) << 8);
    if (rt >= m.payload.size() || m.payload.size() - rt < 24) return false;
    f = m.payload.data() + rt;
    flen = m.payload.size() - rt;
    return true;
  };

  auto is_unicast_data_cmd = [&](const PendingCmd &m) -> bool {
    const uint8_t *f = nullptr;
    size_t flen = 0;
    if (!extract_cmd_frame(m, f, flen)) return false;
    return (f[0] & 0x0cu) == 0x08u && (f[4] & 1u) == 0;
  };

  auto has_earlier_flow_retry = [&](const PendingCmd &m) -> bool {
    if (retry_q.empty()) return false;
    const uint8_t *f = nullptr;
    size_t flen = 0;
    mtk::awdl_tx::TcpSegment tcp{};
    if (!extract_cmd_frame(m, f, flen) || !mtk::awdl_tx::parse_awdl_tcp(f, flen, tcp) ||
        tcp.payload_bytes == 0) {
      return false;
    }
    const uint32_t key = mtk::awdl_tx::TcpAckTracker::flow_key(tcp.source, tcp.destination);
    for (const auto &r : retry_q) {
      mtk::awdl_tx::TcpSegment pending{};
      if (mtk::awdl_tx::parse_awdl_tcp(r.bytes.data(), r.bytes.size(), pending) &&
          pending.payload_bytes > 0 && (pending.flags & 0x05u) == 0 &&
          mtk::awdl_tx::TcpAckTracker::flow_key(pending.source, pending.destination) == key &&
          mtk::awdl_tx::tcp_seq_gt(tcp.sequence, pending.sequence)) {
        return true;
      }
    }
    return false;
  };

  auto send_decline_addba = [&](const uint8_t *req_frame) {
    uint8_t resp[33]{};
    resp[0] = 0xd0u;
    std::memcpy(resp + 4, req_frame + 10, 6);
    std::memcpy(resp + 10, own_mac.data(), 6);
    std::memcpy(resp + 16, req_frame + 16, 6);
    mgmt_seq = static_cast<uint16_t>((mgmt_seq + 1u) & 0x0fffu);
    const uint16_t sc = static_cast<uint16_t>(mgmt_seq << 4);
    resp[22] = static_cast<uint8_t>(sc & 0xffu);
    resp[23] = static_cast<uint8_t>(sc >> 8);
    resp[24] = 3u;
    resp[25] = 1u;
    resp[26] = req_frame[26];
    resp[27] = 37u; /* declined */
    resp[29] = req_frame[27];
    resp[30] = req_frame[28];
    (void)dev.transmit_tracked(resp, sizeof(resp), ofdm6_params(), true);
  };

  auto process_ba_action = [&](const std::vector<uint8_t> &frame, uint64_t now) {
    if (frame.size() < 28) return;
    const uint8_t action = frame[25];
    const uint8_t *from = frame.data() + 10;
    if (action == 0u && frame.size() >= 33u) {
      const uint8_t token = frame[26];
      const uint16_t req_params = static_cast<uint16_t>(frame[27] | (frame[28] << 8));
      const uint16_t seqctl = static_cast<uint16_t>(frame[31] | (frame[32] << 8));
      const bool immediate = (req_params & 2u) != 0;
      const bool peer_amsdu = (req_params & 1u) != 0;
      const uint8_t tid = static_cast<uint8_t>((req_params >> 2) & 0x0fu);
      uint16_t win = static_cast<uint16_t>((req_params >> 6) & 0x03ffu);
      if (win == 0 || win > mtk::awdl_tx::kBaWindowMax) win = mtk::awdl_tx::kBaWindowMax;
      const uint16_t ssn = static_cast<uint16_t>((seqctl >> 4) & 0x0fffu);
      AwdlPeer *p = immediate ? ensure_peer(from) : nullptr;
      if (!p || !p->sta_ok || tid >= 8u) {
        send_decline_addba(frame.data());
        return;
      }
      p->last_active_us = now;
      if (p->tx_ba && now >= p->last_tx_ba_us && (now - p->last_tx_ba_us) >= 1000000ull) {
        end_peer_tx_ba(*p, "peer restarted session");
      }
      const bool allow_amsdu = he80 && peer_amsdu;
      if (!dev.set_awdl_rx_ba(p->wcid, from, tid, ssn, win, allow_amsdu, true)) {
        send_decline_addba(frame.data());
        return;
      }
      ba_reorder.on_addba(from, tid, ssn, win, now, emit_rx);
      uint8_t resp[33]{};
      resp[0] = 0xd0u;
      std::memcpy(resp + 4, from, 6);
      std::memcpy(resp + 10, own_mac.data(), 6);
      std::memcpy(resp + 16, frame.data() + 16, 6);
      mgmt_seq = static_cast<uint16_t>((mgmt_seq + 1u) & 0x0fffu);
      const uint16_t sc = static_cast<uint16_t>(mgmt_seq << 4);
      resp[22] = static_cast<uint8_t>(sc & 0xffu);
      resp[23] = static_cast<uint8_t>(sc >> 8);
      resp[24] = 3u;
      resp[25] = 1u;
      resp[26] = token;
      const uint16_t rsp_params = static_cast<uint16_t>((allow_amsdu ? 1u : 0u) | 2u |
                                                        (static_cast<uint16_t>(tid) << 2) |
                                                        (win << 6));
      resp[29] = static_cast<uint8_t>(rsp_params & 0xffu);
      resp[30] = static_cast<uint8_t>(rsp_params >> 8);
      (void)dev.transmit_tracked(resp, sizeof(resp), ofdm6_params(), true);
      rx_ba_sessions++;
      log_fmt("A-MPDU RX from %s accepted: wcid=%u tid=%u win=%u amsdu=%u",
              mac_str(from).c_str(), p->wcid, tid, win, allow_amsdu ? 1u : 0u);
    } else if (action == 1u && frame.size() >= 33u) {
      mtk::awdl_tx::AddbaAnswer ans{};
      if (!mtk::awdl_tx::parse_addba_response(frame.data(), frame.size(), own_mac.data(), ans)) {
        return;
      }
      AwdlPeer *p = find_peer(from);
      if (!p || !p->addba_pending || ans.token != p->dialog || ans.tid != 0u) return;
      p->addba_pending = false;
      const uint16_t live_ssn = static_cast<uint16_t>((p->seq + 1u) & 0x0fffu);
      if (ans.status == 0 && ans.immediate &&
          dev.set_awdl_tx_ba(p->wcid, from, 0u, live_ssn, ans.window, false, true)) {
        p->tx_ba = true;
        p->tx_ba_agreed_us = p->last_tx_ba_us = p->last_active_us = now;
        tx_ba_sessions++;
        log_fmt("A-MPDU TX to %s agreed: wcid=%u win=%u ssn=%u", mac_str(from).c_str(), p->wcid,
                ans.window, live_ssn);
      } else {
        p->ba_fallback = true;
        log_fmt("A-MPDU TX to %s refused (status=%u)", mac_str(from).c_str(), ans.status);
      }
    } else if (action == 2u && frame.size() >= 28u) {
      const uint16_t params = static_cast<uint16_t>(frame[26] | (frame[27] << 8));
      const bool peer_was_originator = ((params >> 11) & 1u) != 0;
      const uint8_t tid = static_cast<uint8_t>((params >> 12) & 0x0fu);
      if (AwdlPeer *p = find_peer(from)) {
        if (p->sta_ok && tid < 8u) {
          if (peer_was_originator) {
            (void)dev.set_awdl_rx_ba(p->wcid, from, tid, 0, 0, false, false);
          } else {
            (void)dev.set_awdl_tx_ba(p->wcid, from, tid, 0, 0, false, false);
          }
        }
        if (!peer_was_originator && tid == 0u) {
          p->tx_ba = false;
          p->addba_pending = false;
          p->addba_tries = 0;
          p->bulk_frames = 0;
        }
      }
      if (peer_was_originator) {
        ba_reorder.on_delba(from, tid, emit_rx);
      }
    }
  };

  on_awdl_tx_status = [&](unsigned token, bool acked, unsigned tries) {
    auto it = inflight_unicast.find(token);
    const bool was_unicast = (it != inflight_unicast.end() && it->second);
    if (it != inflight_unicast.end()) inflight_unicast.erase(it);
    const bool was_wcid = inflight_wcid.erase(token) > 0;
    const auto rit = inflight_rate_wcid.find(token);
    const uint8_t rate_wcid = (rit != inflight_rate_wcid.end()) ? rit->second : 0u;
    if (rit != inflight_rate_wcid.end()) inflight_rate_wcid.erase(rit);
    const bool flushed_wcid = flushing_stalled_wcid && was_wcid;
    if (was_wcid && !flushed_wcid) wcid_tx_done++;
    if (was_unicast && unicast_inflight > 0) unicast_inflight--;
    const bool effective_acked = flushed_wcid ? false : acked;
    if (rate_wcid != 0 && !flushed_wcid) {
      for (auto &p : peers) {
        if (p.wcid == rate_wcid) {
          p.rate_ladder.note(effective_acked, dev.width_mhz());
          break;
        }
      }
    }
    if (effective_acked) awdl_tx_acked++;
    else awdl_tx_failed++;
    if (was_unicast) {
      unicast_tries_sum += tries;
      if (effective_acked) unicast_acked++;
      else unicast_failed++;
    }
    const bool was_retry = retry_tokens.erase(token) > 0;
    if (was_retry && effective_acked) window_retry_acked++;
    if (auto cand = retry_candidates.extract(token);
        cand && !effective_acked && cand.mapped().attempts_left > 0 &&
        now_us() < cand.mapped().expires_us) {
      if (tcp_acks.is_outbound_acked(cand.mapped().bytes.data(), cand.mapped().bytes.size())) {
        zombie_purged++;
      } else if (flushed_wcid) {
        cand.mapped().retry_after_us = 0;
        cand.mapped().awake_until_us = 0;
        flushed_requeue.push_back(std::move(cand.mapped()));
      } else if (retry_q.size() < kMaxRetryQueue) {
        if (was_retry) retry_q.push_front(std::move(cand.mapped()));
        else retry_q.push_back(std::move(cand.mapped()));
      }
    }
  };

  auto recover_stalled_peers = [&]() {
    for (auto &p : peers) {
      if (p.tx_ba) end_peer_tx_ba(p, "tx-stall");
    }
    dev.drain_tx_completions(10);
    flushing_stalled_wcid = true;
    flushed_requeue.clear();
    for (auto &p : peers) {
      if (p.sta_ok) {
        (void)dev.remove_awdl_peer(p.wcid, p.mac.data());
        p.sta_ok = false;
      }
    }
    dev.drain_tx_completions(25);
    flushing_stalled_wcid = false;
    unsigned requeued = 0;
    if (!flushed_requeue.empty()) {
      std::sort(flushed_requeue.begin(), flushed_requeue.end(),
                [](const RetryFrame &a, const RetryFrame &b) {
                  return a.enqueue_order < b.enqueue_order;
                });
      for (auto it = flushed_requeue.rbegin(); it != flushed_requeue.rend(); ++it) {
        if (retry_q.size() < kMaxRetryQueue &&
            !tcp_acks.is_outbound_acked(it->bytes.data(), it->bytes.size())) {
          retry_q.push_front(std::move(*it));
          requeued++;
        }
      }
      flushed_requeue.clear();
    }
    for (auto &p : peers) {
      p.tx_ba = false;
      p.addba_pending = false;
      p.addba_tries = 0;
      p.ba_fallback = false;
      p.bulk_frames = 0;
      const int wcid = dev.ensure_awdl_peer(p.mac.data());
      p.wcid = wcid > 0 ? static_cast<uint8_t>(wcid) : 0u;
      p.sta_ok = wcid > 0;
      p.wtbl_rate_level = 999u;
      p.wtbl_rate_ok = false;
    }
    wcid_recoveries++;
    log_fmt("reset stalled WCID TX queues (wcid_inflight=%zu, unicast=%u, requeued=%u, free=%u)",
            inflight_wcid.size(), unicast_inflight, requeued, dev.tx_slots_free());
  };

  auto maintain_peers = [&](uint64_t now, bool queue_empty) {
    const bool has_wcid_inflight = !inflight_wcid.empty();
    if (!has_wcid_inflight || wcid_tx_done != last_wcid_done) {
      if (wcid_tx_done != last_wcid_done) wcid_consecutive_stalls = 0;
      last_wcid_done = wcid_tx_done;
      unicast_stall_since_us = 0;
      unicast_ba_reset_done = false;
    } else if (!unicast_stall_since_us) {
      unicast_stall_since_us = now;
    } else {
      const uint64_t flush_us = mtk::awdl_tx::wcid_stall_threshold_us(
          inflight_wcid.size(), queue_empty, now, last_peer_pm_us);
      if (!unicast_ba_reset_done && flush_us > 0 && (now - unicast_stall_since_us) >= flush_us) {
        unicast_ba_reset_done = true;
        log_fmt("TX BA queue stalled (wcid_inflight=%zu, unicast=%u, free=%u); flushing WCID",
                inflight_wcid.size(), unicast_inflight, dev.tx_slots_free());
        recover_stalled_peers();
        if (inflight_wcid.empty()) {
          last_wcid_done = wcid_tx_done;
          unicast_stall_since_us = 0;
          unicast_ba_reset_done = false;
          wcid_consecutive_stalls++;
        }
      }
    }

    for (auto &p : peers) {
      if (p.tx_ba && mtk::awdl_tx::tx_ba_idle_expired(!inflight_wcid.empty(),
                                                      !queue_empty || !retry_q.empty(),
                                                      p.last_tx_ba_us, p.tx_ba_agreed_us, now)) {
        end_peer_tx_ba(p, "idle");
      }
    }

    if (unicast_inflight == 0 && inflight_wcid.empty() && queue_empty && retry_q.empty()) {
      for (auto it = peers.begin(); it != peers.end();) {
        if (!it->tx_ba && it->last_active_us && now >= it->last_active_us &&
            (now - it->last_active_us) >= 45000000ull) {
          for (uint8_t tid = 0; tid < 8u; ++tid) {
            ba_reorder.on_delba(it->mac.data(), tid, emit_rx);
          }
          if (it->sta_ok) (void)dev.remove_awdl_peer(it->wcid, it->mac.data());
          log_fmt("AWDL peer %s (wcid=%u) evicted after idle", mac_str(it->mac.data()).c_str(),
                  it->wcid);
          it = peers.erase(it);
        } else {
          ++it;
        }
      }
    }
  };

  auto drain_retry_queue = [&](uint64_t now) -> size_t {
    if (retry_q.empty()) return 0;
    retry_expired += std::erase_if(retry_q, [&](const RetryFrame &r) {
      return now >= r.expires_us;
    });
    zombie_purged += std::erase_if(retry_q, [&](const RetryFrame &r) {
      return tcp_acks.is_outbound_acked(r.bytes.data(), r.bytes.size());
    });
    size_t sent = 0;
    while (!retry_q.empty() && retry_tokens.size() < kMaxRetryInflight &&
           dev.tx_slots_free() > kReservedTxSlots) {
      auto ready = std::find_if(retry_q.begin(), retry_q.end(), [&](const RetryFrame &r) {
        if (r.retry_after_us > now) return false;
        const uint8_t *dst = r.bytes.size() >= 10 ? r.bytes.data() + 4 : nullptr;
        const unsigned lim = allowed_inflight(dst, now);
        if (unicast_inflight >= lim) return false;
        if (now < r.awake_until_us) return true;
        if (!dst) return true;
        Mac m{};
        std::memcpy(m.data(), dst, 6);
        auto it = peer_scheds.find(m);
        if (it == peer_scheds.end()) return true;
        it->second.set_own_away(timeshare ? away : nullptr);
        if (it->second.valid(now) && it->second.has_channel(awdl_channel)) {
          return it->second.remaining_open_us(now, awdl_channel) > 0;
        }
        return true;
      });
      if (ready == retry_q.end()) break;

      auto &frame = ready->bytes;
      frame[1] |= 0x08u; /* 802.11 Retry bit */
      const unsigned tried = ready->initial_attempts > ready->attempts_left
                                 ? (ready->initial_attempts - ready->attempts_left)
                                 : 0u;
      const AwdlPeer *peer = frame.size() >= 10 ? find_peer(frame.data() + 4) : nullptr;
      int tok = -1;
      uint8_t used_wcid = 0;
      if (ready->sta_wcid != 0 && tried < 6u && (frame[0] & 0x80u) != 0 && peer && peer->sta_ok &&
          peer->wcid == ready->sta_wcid && !peer->tx_ba) {
        tok = dev.transmit_awdl_qos(frame.data(), frame.size(), ready->sta_wcid, false, 6u, false);
        used_wcid = ready->sta_wcid;
      } else {
        mtk::TxParams rp{};
        if (frame.size() < 800u || tried >= 10u) {
          rp.rate_mbps = 6u;
        } else if (tried < 2u) {
          rp.is_ht = true;
          rp.mcs = 2u;
          rp.bw = 0u;
        } else if (tried < 5u) {
          rp.rate_mbps = 24u;
        } else {
          rp.rate_mbps = 12u;
        }
        tok = dev.transmit_tracked(frame.data(), frame.size(), rp, false);
      }
      if (tok < 0) break;

      const unsigned utok = static_cast<unsigned>(tok);
      inflight_unicast[utok] = true;
      if (used_wcid != 0) inflight_wcid[utok] = used_wcid;
      unicast_inflight++;
      retry_tokens.insert(utok);
      ready->attempts_left--;
      bool sched_valid = false;
      if (frame.size() >= 10) {
        Mac m{};
        std::memcpy(m.data(), frame.data() + 4, 6);
        if (auto it = peer_scheds.find(m); it != peer_scheds.end()) {
          sched_valid = it->second.valid(now) && it->second.has_channel(awdl_channel);
        }
      }
      ready->retry_after_us = now + (sched_valid ? kPeerRetrySpacingUs : 15000ull);
      ready->awake_until_us = 0;
      if (ready->attempts_left > 0) {
        retry_candidates.emplace(utok, std::move(*ready));
      }
      retry_q.erase(ready);
      window_retries++;
      sent++;
    }
    return sent;
  };

  auto send_unicast_data = [&](const PendingCmd &c, uint64_t now) -> bool {
    const uint8_t *frame = nullptr;
    size_t flen = 0;
    mtk::TxParams tx_params{};
    if (!mtk::parse_tx_radiotap(c.payload.data(), c.payload.size(), frame, flen, tx_params)) {
      return true;
    }
    last_awdl_data_us = now;

    mtk::awdl_tx::TcpSegment tx_tcp{};
    const bool has_tcp = mtk::awdl_tx::parse_awdl_tcp(frame, flen, tx_tcp);
    const bool pure_ack = has_tcp && mtk::awdl_tx::is_pure_tcp_ack(tx_tcp);
    const bool closing_tcp = has_tcp && ((tx_tcp.flags & 0x05u) != 0);
    if (has_tcp) {
      tcp_acks.note_local_tx(tx_tcp);
      if (tx_tcp.payload_bytes > 0) {
        const uint32_t key =
            mtk::awdl_tx::TcpAckTracker::flow_key(tx_tcp.source, tx_tcp.destination);
        zombie_purged += std::erase_if(retry_q, [&](const RetryFrame &r) {
          mtk::awdl_tx::TcpSegment old_tcp{};
          return mtk::awdl_tx::parse_awdl_tcp(r.bytes.data(), r.bytes.size(), old_tcp) &&
                 old_tcp.payload_bytes > 0 &&
                 mtk::awdl_tx::TcpAckTracker::flow_key(old_tcp.source, old_tcp.destination) ==
                     key &&
                 old_tcp.sequence == tx_tcp.sequence;
        });
      }
    }

    if (!no_block_ack && awdl_channel > 14 && flen >= 24) {
      AwdlPeer *p = (flen >= 800u) ? ensure_peer(frame + 4) : find_peer(frame + 4);
      if (p) p->last_active_us = now;
      if (p && p->sta_ok) {
        if (flen >= 800u) p->bulk_frames++;
        const bool send_bulk_qos = (flen >= 800u);
        const bool send_ack_qos =
            !send_bulk_qos && pure_ack && (p->rx_bulk >= 2u || p->bulk_frames >= 2u);
        if (send_bulk_qos || send_ack_qos) {
          const uint8_t tid = send_ack_qos ? 6u : 0u;
          const uint16_t next_seq =
              static_cast<uint16_t>(((tid == 6u ? p->ack_seq : p->seq) + 1u) & 0x0fffu);
          if (mtk::awdl_tx::to_qos_data(frame, flen, tid, next_seq, qos_buf)) {
            const uint8_t rem_tries = send_ack_qos ? 6u : kAwdlStaTxAttempts;
            mtk::TxParams qos_rate{};
            const mtk::TxParams *rate_ptr = nullptr;
            if (!send_ack_qos) {
              const auto &rl = p->rate_ladder.current(dev.width_mhz());
              qos_rate.is_vht = rl.is_vht;
              qos_rate.is_ht = rl.is_ht;
              qos_rate.mcs = rl.mcs;
              qos_rate.nss = rl.nss;
              qos_rate.bw = rl.bw;
              qos_rate.sgi = rl.sgi;
              qos_rate.rate_mbps = rl.ofdm_mbps;
              if (p->wtbl_rate_level != p->rate_ladder.level) {
                p->wtbl_rate_ok = dev.set_awdl_peer_rate(p->wcid, qos_rate);
                p->wtbl_rate_level = p->rate_ladder.level;
                p->last_wtbl_check_us = now;
              } else if (p->wtbl_rate_ok && now >= p->last_wtbl_check_us &&
                         (now - p->last_wtbl_check_us) >= 20000ull) {
                p->last_wtbl_check_us = now;
                if (dev.repair_awdl_peer_rate(p->wcid, qos_rate, p->rate_ladder.consec_fail == 0u)) {
                  wtbl_reapplies++;
                }
              }
              /* Use WTBL rate table (no MT_TXD2_FIX_RATE) when programmed so Connac2
               * aggregates full 64-frame VHT80 2SS A-MPDUs; fallback to FIX_RATE only if not. */
              rate_ptr = p->wtbl_rate_ok ? nullptr : &qos_rate;
            }
            const int tok = dev.transmit_awdl_qos(qos_buf.data(), qos_buf.size(), p->wcid,
                                                  !send_ack_qos && p->tx_ba, rem_tries, false,
                                                  rate_ptr);
            if (tok < 0) {
              return dev.tx_slots_free() != 0;
            }
            if (tid == 6u) p->ack_seq = next_seq;
            else p->seq = next_seq;
            if (!send_ack_qos) {
              p->data_frames++;
              if (p->tx_ba) p->last_tx_ba_us = now;
            }
            tx_sta_frames++;
            const unsigned utok = static_cast<unsigned>(tok);
            inflight_unicast[utok] = true;
            inflight_wcid[utok] = p->wcid;
            if (!send_ack_qos) inflight_rate_wcid[utok] = p->wcid;
            unicast_inflight++;
            if (!send_ack_qos && is_awdl_bssid(qos_buf.data(), qos_buf.size())) {
              const uint64_t life = closing_tcp ? 180000ull : kPeerRetryLifetimeUs;
              const unsigned tries = closing_tcp ? 4u : kPeerRetryAttempts;
              retry_candidates.emplace(
                  utok, RetryFrame{qos_buf, now + life, 0, 0, tries, tries, p->wcid,
                                   ++retry_enqueue_seq});
            }
            if (!send_ack_qos) maybe_ask_tx_ba(*p, now);
            return true;
          }
        }
      }
    }

    /* Small control/handshake frames or non-BA fallback: keep <800B frames on safe 6 Mbps OFDM. */
    mtk::TxParams fp = tx_params;
    if (flen < 800u) {
      fp.is_ht = false;
      fp.is_vht = false;
      fp.rate_mbps = 6u;
    }
    const int tok = dev.transmit_tracked(frame, flen, fp, false);
    if (tok < 0) {
      return dev.tx_slots_free() != 0;
    }
    const unsigned utok = static_cast<unsigned>(tok);
    inflight_unicast[utok] = true;
    unicast_inflight++;
    if (is_awdl_bssid(frame, flen)) {
      const bool unestablished = (find_peer(frame + 4) == nullptr);
      const uint64_t life = (closing_tcp || unestablished) ? 180000ull : kPeerRetryLifetimeUs;
      const unsigned tries = (closing_tcp || unestablished) ? 4u : kPeerRetryAttempts;
      retry_candidates.emplace(
          utok, RetryFrame{{frame, frame + flen}, now + life, 0, 0, tries, tries, 0,
                           ++retry_enqueue_seq});
    }
    return true;
  };

  while (!stopping()) {
    size_t tx_sent = 0;
    bool did_local = false;

    /* Separate local commands, AWDL control/mgmt, and unicast AWDL data lanes. */
    std::deque<PendingCmd> local_q;
    {
      std::lock_guard<std::mutex> lk(cmd_mu);
      while (!cmds.empty() && local_q.size() + ctrl_q.size() < 2048) {
        PendingCmd &m = cmds.front();
        if (m.type != RADIO_LINK_TX) {
          local_q.push_back(std::move(m));
        } else if (is_unicast_data_cmd(m)) {
          if (data_q.size() < kMaxDataLane) data_q.push_back(std::move(m));
        } else {
          if (ctrl_q.size() >= kMaxCtrlLane) ctrl_q.pop_front();
          ctrl_q.push_back(std::move(m));
        }
        cmds.pop_front();
      }
    }
    {
      PendingCmd shm_tx;
      shm_tx.type = RADIO_LINK_TX;
      const uint64_t t_now = now_us();
      while (data_q.size() < kMaxDataLane && pipe.pop_shm_tx(shm_tx.payload)) {
        shm_tx.at_us = t_now;
        if (is_unicast_data_cmd(shm_tx)) {
          data_q.push_back(std::move(shm_tx));
        } else {
          if (ctrl_q.size() >= kMaxCtrlLane) ctrl_q.pop_front();
          ctrl_q.push_back(std::move(shm_tx));
        }
        shm_tx.payload.clear();
      }
    }

    for (const auto &c : local_q) {
      did_local = true;
      if (c.type == kStaEthernet) {
        if (sta) sta->on_ethernet(c.payload.data(), c.payload.size());
      } else if (c.type == kScanRequest || c.type == kBackgroundScan) {
        start_scan(c.payload, c.type == kBackgroundScan);
      } else if (c.type == kRejoinRequest) {
        if (sta) {
          log_line("event: wifi-stall");
          sta->rejoin("the gateway stopped answering");
        }
      } else if (c.type == RADIO_LINK_SET_CHANNEL && c.payload.size() >= 1) {
        const uint8_t ch = c.payload[0];
        if (ch != awdl_channel) {
          log_fmt("channel %u -> %u", awdl_channel, ch);
          awdl_channel = ch;
          clear_retry_state();
          data_q.clear();
        }
      } else if (c.type == RADIO_LINK_SET_ADDRESS && c.payload.size() >= 6) {
        dev.kick_tx();
        if (std::memcmp(own_mac.data(), c.payload.data(), 6) != 0) {
          clear_retry_state();
          ba_reorder.clear();
          peers.clear();
          inflight_wcid.clear();
          inflight_rate_wcid.clear();
        }
        std::memcpy(own_mac.data(), c.payload.data(), 6);
        dev.set_address(own_mac.data());
      } else if (c.type == RADIO_LINK_SET_BSSID_FILTER && c.payload.size() >= 6) {
        std::memcpy(bssid_filter.data(), c.payload.data(), 6);
        filter_active = false;
        for (uint8_t b : bssid_filter) {
          if (b != 0) filter_active = true;
        }
      }
    }

    if (schedule()) did_local = true;

    /* Send AWDL control/mgmt frames first (PSF/MIF/broadcast), dropping stale >40 ms. */
    const bool on_awdl_ch = (dev.channel() == awdl_channel && (!scan.active || scan.home));
    if (on_awdl_ch) {
      const uint64_t now = now_us();
      while (!ctrl_q.empty()) {
        const PendingCmd &c = ctrl_q.front();
        if (now > c.at_us && now - c.at_us > 40000ull) {
          tx_stale++;
          ctrl_q.pop_front();
          continue;
        }
        const uint8_t *frame = nullptr;
        size_t flen = 0;
        mtk::TxParams tx_params{};
        if (mtk::parse_tx_radiotap(c.payload.data(), c.payload.size(), frame, flen, tx_params)) {
          if (awdl::is_awdl_action(frame, flen)) {
            unsigned counter = 0, period = 0;
            if (frame_sync(frame, flen, counter, period)) aw_clock.note(c.at_us, counter, period);
            if (timeshare && station_on_air()) {
              rewritten.assign(frame, frame + flen);
              if (awdl_plan::rewrite_frame(rewritten.data(), flen, away, sta_dev->channel())) {
                frame = rewritten.data();
              }
            }
          }
          if (dev.transmit_tracked(frame, flen, tx_params, false) < 0) break;
          tx_sent++;
        }
        ctrl_q.pop_front();
      }
      dev.kick_tx();
    } else {
      while (ctrl_q.size() > 256) {
        ctrl_q.pop_front();
        tx_stale++;
      }
    }

    pending_ba_actions.clear();
    pending_rx_bulk_peers.clear();
    tcp_ack_advanced = false;
    rx_batch.clear();
    const size_t got = dev.poll([&](const mtk::RxFrame &f) {
      rx_total++;
      note_bss(f);
      if (station_on_air() && f.len >= 20) {
        const RxFrame r{f.data, f.len, f.dbm, f.channel, 0, 0, false};
        /* Block Ack Request (control subtype 8) from the AP for reorder windows. */
        const bool bar =
            (f.data[0] & 0xfcu) == 0x84u && std::memcmp(f.data + 10, sta_dev->ap(), 6) == 0;
        if (bar || sta->owns(r)) {
          sta_dev->receive(f);
          RxFrame opened{};
          while (sta_dev->take(opened)) sta->on_frame(opened);
          return;
        }
      }

      /* Our own transmissions heard back (#137): ignore. */
      if (f.len >= 16 && std::memcmp(f.data + 10, own_mac.data(), 6) == 0) {
        rx_self++;
        return;
      }
      const uint64_t heard = now_us();
      if (awdl::is_awdl_action(f.data, f.len)) {
        rx_awdl++;
        if (f.channel == awdl_channel && on_awdl_ch && f.len >= 40) {
          last_peer_awdl_us = heard;
          Mac src{};
          std::memcpy(src.data(), f.data + 10, 6);
          auto &ps = peer_scheds[src];
          ps.set_own_away(timeshare ? away : nullptr);
          if (ps.note_awdl_action(f.data, f.len, heard) && ps.has_seq) {
            std::array<uint8_t, 16> cur{};
            std::memcpy(cur.data(), ps.channels, 16);
            auto &prev = logged_peer_scheds[src];
            if (prev != cur) {
              prev = cur;
              unsigned on_ch = 0;
              std::string seq_s;
              for (unsigned i = 0; i < 16u; ++i) {
                if (i) seq_s += ",";
                seq_s += std::to_string(cur[i]);
                if (cur[i] == awdl_channel) on_ch++;
              }
              log_fmt("peer-sched %s: [%s] (%u/16 on ch %u)", mac_str(src.data()).c_str(),
                      seq_s.c_str(), on_ch, awdl_channel);
            }
          }
        }
        uint8_t seq[16];
        if (awdl::peer_sequence(f.data, f.len, seq) && std::memcmp(seq, peer_seq, 16) != 0) {
          std::memcpy(peer_seq, seq, 16);
          const unsigned ch = awdl::peer_channel(seq);
          if (ch && ch != peer5g) {
            peer5g = ch;
            log_line("event: peer-channel " + std::to_string(ch));
          }
        }
        char cc[3];
        if (awdl::peer_country(f.data, f.len, cc) && peer_country.note(cc)) {
          log_line("event: peer-country " + std::string(peer_country.confirmed));
        }
      }

      if (f.len >= 16 && (f.data[1] & 0x10u) != 0 && find_peer(f.data + 10) != nullptr) {
        last_peer_pm_us = heard;
      }

      const bool to_us_data = f.len >= 24 && (f.data[0] & 0x0cu) == 0x08u &&
                              std::memcmp(f.data + 4, own_mac.data(), 6) == 0;
      if (to_us_data) {
        rx_to_us++;
        last_awdl_data_us = heard;
        if (is_awdl_bssid(f.data, f.len)) {
          const bool pm = (f.data[1] & 0x10u) != 0;
          if (AwdlPeer *p = find_peer(f.data + 10)) {
            p->last_active_us = heard;
            p->awake_until_us = pm ? 0ull : (heard + 12000ull);
            if (f.len >= 600u) p->rx_bulk++;
          } else if (f.len >= 600u && pending_rx_bulk_peers.size() < 4) {
            Mac src{};
            std::memcpy(src.data(), f.data + 10, 6);
            pending_rx_bulk_peers.push_back(src);
          }
          if (!pm && !retry_q.empty()) {
            for (auto &r : retry_q) {
              if (r.bytes.size() >= 10 && std::memcmp(r.bytes.data() + 4, f.data + 10, 6) == 0) {
                r.awake_until_us = heard + 4000ull;
              }
            }
          }
          if (tcp_acks.note_peer_rx(f.data, f.len)) tcp_ack_advanced = true;
        }
      }

      /* Defer Block Ack Action frames until dev.poll() finishes so MCU commands
       * never re-enter MtkDevice::_rx_pkt_buf mid-ring. */
      if (!no_block_ack && on_awdl_ch && f.len >= 28 && (f.data[0] & 0xfcu) == 0xd0u &&
          std::memcmp(f.data + 4, own_mac.data(), 6) == 0 && f.data[24] == 3u) {
        if (pending_ba_actions.size() < 16) {
          pending_ba_actions.emplace_back(f.data, f.data + f.len);
        }
        return;
      } else if (!no_block_ack && on_awdl_ch && f.len >= 20 && f.data[0] == 0x84u &&
                 std::memcmp(f.data + 4, own_mac.data(), 6) == 0) {
        ba_reorder.on_bar(f.data, f.len, heard, emit_rx);
        return;
      }

      if (!pipe.connected()) return;
      if (filter_active && f.len >= 22 && std::memcmp(f.data + 16, bssid_filter.data(), 6) != 0) {
        return;
      }
      if (!no_block_ack && on_awdl_ch && f.len >= 26 && (f.data[0] & 0x8cu) == 0x88u &&
          std::memcmp(f.data + 4, own_mac.data(), 6) == 0) {
        if (ba_reorder.process(f.data, f.len, f.channel, f.dbm, heard, emit_rx)) {
          return;
        }
      }
      emit_rx(f.data, f.len, f.channel, f.dbm);
    });

    if (pipe.connected() && !no_block_ack) {
      ba_reorder.flush_expired(now_us(), emit_rx);
    }
    if (tcp_ack_advanced) purge_acked_retries();
    if (!rx_batch.empty()) pipe.send_raw(rx_batch);

    if (on_awdl_ch && !pending_rx_bulk_peers.empty()) {
      const uint64_t now = now_us();
      for (const auto &mac : pending_rx_bulk_peers) {
        if (AwdlPeer *p = ensure_peer(mac.data())) {
          p->rx_bulk++;
          p->last_active_us = now;
        }
      }
    }
    if (on_awdl_ch && !pending_ba_actions.empty()) {
      const uint64_t now = now_us();
      for (const auto &act : pending_ba_actions) {
        process_ba_action(act, now);
        tx_sent++;
      }
    }

    /* Drain software retries first, then new unicast AWDL data with slot-edge tapering. */
    if (on_awdl_ch) {
      const uint64_t now = now_us();
      const size_t retried = drain_retry_queue(now);
      if (retried > 0) {
        dev.kick_tx();
        tx_sent += retried;
      }
      unsigned burst = 0;
      while (!data_q.empty()) {
        const uint8_t *f = nullptr;
        size_t flen = 0;
        if (extract_cmd_frame(data_q.front(), f, flen) && tcp_acks.is_outbound_acked(f, flen)) {
          data_q.pop_front();
          zombie_purged++;
          continue;
        }
        if (dev.tx_slots_free() <= kReservedTxSlots) break;
        const uint8_t *dst = (f && flen >= 10) ? (f + 4) : nullptr;
        const unsigned lim = allowed_inflight(dst, now);
        if (lim == 0) {
          window_holds++;
          if (!hold_since_diag_us) hold_since_diag_us = now;
          break;
        }
        if (hold_since_diag_us) {
          if (now > hold_since_diag_us) hold_total_us += (now - hold_since_diag_us);
          hold_since_diag_us = 0;
        }
        if (unicast_inflight >= lim) break;
        if (has_earlier_flow_retry(data_q.front())) break;
        if (!send_unicast_data(data_q.front(), now)) break;
        data_q.pop_front();
        tx_sent++;
        if (++burst >= 64u) {
          dev.kick_tx();
          burst = 0;
        }
      }
      dev.kick_tx();
    }

    /* Station timers, reorder timeouts, state events, and ADDBA answers. */
    if (sta && sta_dev) {
      sta->tick(now_us());
      sta_dev->tick();
      RxFrame late{};
      while (sta_dev->take(late)) {
        sta->on_frame(late);
        did_local = true;
      }
      if (sta->state() != published_wifi) {
        published_wifi = sta->state();
        if (published_wifi == WifiStation::State::Running) running_since = Clock::now();
        if (published_wifi == WifiStation::State::Failed && !sta->unsupported().empty())
          log_fmt("event: wifi-unsupported %s", sta->unsupported().c_str());
        log_fmt("event: wifi %s", sta->state_name());
      }
      std::vector<uint8_t> ans;
      while (sta->take_addba(ans)) {
        TxRate r; /* 6 Mb/s */
        sta_dev->sta_transmit(ans.data(), ans.size(), r, (ans[1] & 0x40) != 0);
        did_local = true;
      }
    }

    const auto maint_interval =
        !inflight_wcid.empty() ? std::chrono::milliseconds(50) : std::chrono::milliseconds(250);
    if (Clock::now() - last_peer_maint >= maint_interval) {
      maintain_peers(now_us(), data_q.empty());
      last_peer_maint = Clock::now();
    }

    if (Clock::now() - last_report > std::chrono::seconds(10)) {
      log_fmt("rx: %llu frames, %llu awdl, %llu addressed to us, %llu our own echoes; tx: %llu acked, %llu failed",
              static_cast<unsigned long long>(rx_total), static_cast<unsigned long long>(rx_awdl),
              static_cast<unsigned long long>(rx_to_us), static_cast<unsigned long long>(rx_self),
              static_cast<unsigned long long>(awdl_tx_acked),
              static_cast<unsigned long long>(awdl_tx_failed));
      const uint64_t uc_done = unicast_acked + unicast_failed;
      const double avg_tries = uc_done ? static_cast<double>(unicast_tries_sum) / uc_done : 0.0;
      const char *cur_rate = (!peers.empty() && peers[0].sta_ok)
                                 ? peers[0].rate_ladder.current(dev.width_mhz()).name
                                 : "none";
      std::string wtbl_info;
      if (dev_opts.verbose) {
        if (!peers.empty() && peers[0].sta_ok) wtbl_info += " | " + dev.wtbl_diag(peers[0].wcid);
        if (station_on_air() && sta_dev->associated()) {
          wtbl_info += " | " + dev.wtbl_diag(mtk::MtkDevice::kApWcid);
        }
      }
      log_fmt("awdl-tx: peers=%zu rate=%s qos=%llu rx_ba=%llu tx_ba=%llu uc_ok=%llu uc_fail=%llu "
              "tries=%.2f retries=%llu/%llu ack_purged=%llu expired=%llu holds=%llu "
              "hold_ms=%llu pcaps=%llu reapply=%llu wcid_resets=%llu dq=%zu free=%u%s",
              peers.size(), cur_rate, static_cast<unsigned long long>(tx_sta_frames),
              static_cast<unsigned long long>(rx_ba_sessions),
              static_cast<unsigned long long>(tx_ba_sessions),
              static_cast<unsigned long long>(unicast_acked),
              static_cast<unsigned long long>(unicast_failed), avg_tries,
              static_cast<unsigned long long>(window_retry_acked),
              static_cast<unsigned long long>(window_retries),
              static_cast<unsigned long long>(zombie_purged),
              static_cast<unsigned long long>(retry_expired),
              static_cast<unsigned long long>(window_holds),
              static_cast<unsigned long long>(hold_total_us / 1000ull),
              static_cast<unsigned long long>(pause_cap_hits),
              static_cast<unsigned long long>(wtbl_reapplies),
              static_cast<unsigned long long>(wcid_recoveries), data_q.size(),
              dev.tx_slots_free(), wtbl_info.c_str());
      if (sta && sta_dev) {
        const MtkStation::Stats &s = sta_dev->stats();
        unsigned router = 0;
        for (uint8_t a : away) router += a;
        log_fmt("wifi: %s, %llu packets in, %llu out; frames to the AP %llu sent, %llu acked, "
                "%llu failed, %llu held, %llu dropped, rate %s (%llu at it); from the AP %llu "
                "(and %llu to others), %llu opened, %llu bad MIC, %llu without key, %llu "
                "replayed, %llu repeats, %llu sent again by the AP, A-MPDU sessions %u (%llu "
                "reordered, %llu late); sleep/wake frames %llu/%llu sent, %llu/%llu acked; "
                "channel moves %llu (%llu us average, %llu us longest), %u of 16 entries on the "
                "router's channel%s, %llu%% of the time there; AWDL frames held too long %llu",
                sta->state_name(), static_cast<unsigned long long>(sta->rx_packets()),
                static_cast<unsigned long long>(sta->tx_packets()),
                static_cast<unsigned long long>(s.tx), static_cast<unsigned long long>(s.tx_acked),
                static_cast<unsigned long long>(s.tx_failed),
                static_cast<unsigned long long>(s.tx_held),
                static_cast<unsigned long long>(s.tx_dropped), sta_dev->rate_name().c_str(),
                static_cast<unsigned long long>(s.tx_fw), static_cast<unsigned long long>(s.rx),
                static_cast<unsigned long long>(s.rx_others),
                static_cast<unsigned long long>(s.rx_opened),
                static_cast<unsigned long long>(s.rx_bad_mic),
                static_cast<unsigned long long>(s.rx_no_key),
                static_cast<unsigned long long>(s.rx_replay),
                static_cast<unsigned long long>(s.rx_repeat),
                static_cast<unsigned long long>(s.rx_retry), s.rx_ba,
                static_cast<unsigned long long>(s.rx_reordered),
                static_cast<unsigned long long>(s.rx_late),
                static_cast<unsigned long long>(s.sleep_sent),
                static_cast<unsigned long long>(s.wake_sent),
                static_cast<unsigned long long>(s.sleep_acked),
                static_cast<unsigned long long>(s.wake_acked),
                static_cast<unsigned long long>(moves),
                static_cast<unsigned long long>(moves ? move_us / moves : 0ull),
                static_cast<unsigned long long>(move_us_max), timeshare ? router : 0u,
                aw_clock.valid ? "" : " (no AWDL clock yet)",
                static_cast<unsigned long long>(here_total_us ? here_us * 100 / here_total_us
                                                              : 0ull),
                static_cast<unsigned long long>(tx_stale));
      }
      last_report = Clock::now();
    }

    if (got > 0 || did_local || tx_sent > 0) {
      last_active_us = now_us();
    } else {
      const uint64_t t = now_us();
      const bool recent_data = last_awdl_data_us && (t - last_awdl_data_us) < 80000ull;
      const bool switch_due =
          timeshare && away[aw_clock.entry(t + 2000)] != away[aw_clock.entry(t + 4000)];
      if (unicast_inflight > 0 || recent_data || ps_asked || switch_due) {
        YieldProcessor();
      } else if (t - last_active_us < kSpinWindowUs) {
        SwitchToThread();
      } else {
        Sleep(1);
      }
    }
  }

  g_stop = true;
  /* Halt WFDMA and reset WFSYS immediately on shutdown (before joining worker
   * threads) so DMA is guaranteed idle well before process exit frees AWE pages (#72). */
  log_line("closing MTK radio (WFSYS reset)");
  dev.close();
  if (reader.joinable()) reader.join();
  if (tap_thread.joinable()) tap_thread.join();
  if (timer.joinable()) timer.join();
  if (sta) sta->stop();
  timeEndPeriod(1);
  return 0;
}

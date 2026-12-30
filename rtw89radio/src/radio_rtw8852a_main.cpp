// SPDX-License-Identifier: GPL-2.0-only
// M1/M2 RTL8852AE minimal radio pipe daemon: 2.4GHz 20MHz legacy, no BA/SHM.
// M2 adds 4095-byte non-aggregated TX MPDUs and QoS Data subtype8 TID0/TID3.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <timeapi.h>

#include "awdl_policy.h"
#include "pipe_server.h"
#include "radio_link.h"
#include "rtw8852a_device.h"
#include "rtw89_radiotap.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <limits>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

std::atomic<bool> g_stop{false};
std::mutex g_log_mu;
std::ofstream g_log_file;

void log_line(const std::string& msg) {
  std::lock_guard<std::mutex> lock(g_log_mu);
  std::printf("radio: %s\n", msg.c_str());
  std::fflush(stdout);
  if (g_log_file) {
    g_log_file << "radio: " << msg << '\n';
    g_log_file.flush();
  }
}

bool service_stdin_available() {
  const HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
  return input != nullptr && input != INVALID_HANDLE_VALUE &&
         GetFileType(input) == FILE_TYPE_PIPE;
}

void read_service_stdin() {
  const HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
  std::string pending;
  std::array<char, 256> bytes{};
  while (!g_stop.load()) {
    DWORD available = 0;
    if (!PeekNamedPipe(input, nullptr, 0, nullptr, &available, nullptr)) break;
    if (available == 0) { Sleep(10); continue; }
    const DWORD requested = (std::min)(available, static_cast<DWORD>(bytes.size()));
    DWORD got = 0;
    if (!ReadFile(input, bytes.data(), requested, &got, nullptr) || got == 0) break;
    pending.append(bytes.data(), got);
    for (;;) {
      const size_t end = pending.find('\n');
      if (end == std::string::npos) break;
      std::string line = pending.substr(0, end);
      pending.erase(0, end + 1);
      if (!line.empty() && line.back() == '\r') line.pop_back();
      if (line == "quit") { g_stop.store(true); return; }
    }
  }
  if (!pending.empty() && pending.back() == '\r') pending.pop_back();
  if (pending == "quit") g_stop.store(true);
}

BOOL WINAPI console_ctrl_handler(DWORD ctrl_type) {
  switch (ctrl_type) {
    case CTRL_C_EVENT: case CTRL_BREAK_EVENT: case CTRL_CLOSE_EVENT:
    case CTRL_LOGOFF_EVENT: case CTRL_SHUTDOWN_EVENT:
      g_stop.store(true); return TRUE;
    default: return FALSE;
  }
}

int decimal_arg(const char* text) {
  if (!text || !*text) return -1;
  int value = 0;
  for (const char* p = text; *p; ++p) {
    if (*p < '0' || *p > '9') return -1;
    const int digit = *p - '0';
    if (value > ((std::numeric_limits<int>::max)() - digit) / 10) return -1;
    value = value * 10 + digit;
  }
  return value;
}

std::filesystem::path exe_directory() {
  wchar_t path[MAX_PATH]{};
  const DWORD len = GetModuleFileNameW(nullptr, path, MAX_PATH);
  if (len == 0 || len >= MAX_PATH) return L".";
  return std::filesystem::path(path).parent_path();
}

std::filesystem::path resolve_firmware_dir(const std::filesystem::path& explicit_dir) {
  if (!explicit_dir.empty()) return explicit_dir;
  const auto beside_exe = exe_directory() / L"firmware";
  std::error_code ec;
  if (std::filesystem::exists(beside_exe / L"rtw8852a_fw-1.bin", ec) ||
      std::filesystem::exists(beside_exe / L"rtw8852a_fw.bin", ec)) {
    return beside_exe;
  }
  return L"third_party/linux-firmware-rtw8852a";
}

std::string mac_string(const rtw89::ax::Rtw8852aMacAddress& m) {
  char b[18]{};
  std::snprintf(b, sizeof(b), "%02x:%02x:%02x:%02x:%02x:%02x",
                m[0], m[1], m[2], m[3], m[4], m[5]);
  return b;
}

// IEEE 802.11 FCS is the standard Ethernet CRC32 appended little-endian.
// Some AX RX paths/versions retain the trailing FCS, some strip by pkt_size.
// Detect the actual contract from a valid FCS rather than unconditionally
// truncating four bytes of a real payload.
std::uint32_t crc32_bytes(std::span<const std::uint8_t> data) {
  std::uint32_t crc = 0xffffffffu;
  for (const std::uint8_t byte : data) {
    crc ^= byte;
    for (int bit = 0; bit < 8; ++bit)
      crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
  }
  return crc ^ 0xffffffffu;
}
bool has_valid_trailing_fcs(std::span<const std::uint8_t> frame) {
  if (frame.size() < 5) return false;
  const size_t n = frame.size();
  const std::uint32_t wire = static_cast<std::uint32_t>(frame[n - 4]) |
      (static_cast<std::uint32_t>(frame[n - 3]) << 8) |
      (static_cast<std::uint32_t>(frame[n - 2]) << 16) |
      (static_cast<std::uint32_t>(frame[n - 1]) << 24);
  return crc32_bytes(frame.first(n - 4)) == wire;
}

struct PendingCmd { std::uint16_t type = 0; std::vector<std::uint8_t> payload; };

bool valid_channel(int channel) {
  if (channel >= 1 && channel <= 13) return true;
  return channel > 14 &&
         rtw89::make_channel(rtw89::Band::Ghz5, channel, 0, 20).has_value();
}

rtw89::Band band_for_channel(int channel) {
  return channel <= 14 ? rtw89::Band::Ghz2 : rtw89::Band::Ghz5;
}

struct Options {
  int channel = 6;
  int width = 20;
  std::string country;
  std::filesystem::path fw_dir;
  std::filesystem::path log_path;
};

void usage() {
  std::fputs(
      "usage: nekodrop-radio-rtw8852a [CHANNEL] [--ch N] [--width 20] [--country CC]\n"
      "                               [--fw-dir DIR] [--log FILE]\n"
      "  RTL8852AE M1/M2/M3 radio pipe daemon: 20MHz legacy, no BA/AMSDU, no SHM.\n"
      "  2.4GHz channels 1..13 and 5GHz channels 36..64/100..144/149..165 (20MHz):\n"
      "  RX+TX using static Worldwide default TXPWR tables (M4); full RFK per tune.\n", stderr);
}

bool parse_options(int argc, char** argv, Options& o) {
  bool channel_set = false;
  for (int i = 1; i < argc; ++i) {
    const std::string_view a(argv[i]);
    auto need_value = [&]() -> bool { return ++i < argc; };
    if (a == "--help" || a == "-h") { usage(); std::exit(0); }
    if (a == "--ch") {
      if (channel_set || !need_value()) return false;
      const int ch = decimal_arg(argv[i]);
      if (!valid_channel(ch)) return false;
      o.channel = ch; channel_set = true;
    } else if (a == "--width") {
      if (!need_value()) return false;
      const int w = decimal_arg(argv[i]);
      if (w != 20) return false;
      o.width = w;
    } else if (a == "--country") {
      if (!need_value() || !*argv[i]) return false;
      o.country = argv[i];
      if (o.country.size() > 16) return false;
    } else if (a == "--fw-dir") {
      if (!need_value()) return false;
      o.fw_dir = std::filesystem::path(argv[i]);
    } else if (a == "--log") {
      if (!need_value()) return false;
      o.log_path = std::filesystem::path(argv[i]);
    } else if (!a.empty() && a[0] != '-' && !channel_set) {
      const int ch = decimal_arg(argv[i]);
      if (!valid_channel(ch)) return false;
      o.channel = ch; channel_set = true;
    } else {
      return false;
    }
  }
  return valid_channel(o.channel) && o.width == 20;
}

} // namespace

int main(int argc, char** argv) {
  Options options;
  if (!parse_options(argc, argv, options)) { usage(); return 2; }
  if (!options.log_path.empty()) {
    g_log_file.open(options.log_path, std::ios::out | std::ios::app);
    if (!g_log_file) {
      std::fprintf(stderr, "nekodrop-radio-rtw8852a: cannot open --log file\n");
      return 2;
    }
  }
  SetConsoleCtrlHandler(console_ctrl_handler, TRUE);
  const bool hires = timeBeginPeriod(1) == TIMERR_NOERROR;
  const auto fw_dir = resolve_firmware_dir(options.fw_dir);

  rtw89::ax::Rtw8852aDevice device([](const std::string& s) { log_line(s); });
  std::thread service_reader;
  if (service_stdin_available()) service_reader = std::thread(read_service_stdin);
  bool close_done = false;
  auto shutdown = [&](bool failed) {
    g_stop.store(true);
    if (service_reader.joinable()) service_reader.join();
    if (!close_done) {
      std::string close_error;
      if (!device.close(close_error)) {
        log_line("cleanup failed: " + close_error);
        failed = true;
      }
      close_done = true;
    }
    if (hires) timeEndPeriod(1);
    if (g_log_file) g_log_file.flush();
    return failed ? 1 : 0;
  };
  auto fail_bringup = [&](const std::string& stage, const std::string& error) {
    log_line("bring-up failed: " + stage + ": " + error);
    return shutdown(true);
  };

  std::string err;
  if (!device.attach(err)) return fail_bringup("attach", err);
  if (!device.power_on_and_efuse(err)) return fail_bringup("power/eFuse", err);
  if (!device.init_dma(err)) return fail_bringup("DMA init", err);
  if (!device.load_firmware(fw_dir, err)) return fail_bringup("firmware", err);
  if (!device.start_mac_phy(err)) return fail_bringup("MAC/PHY/coex/RFK init", err);
  if (!device.set_regulatory_domain(options.country, err)) return fail_bringup("regulatory", err);
  if (!device.set_channel(band_for_channel(options.channel), options.channel, 0, 20, err))
    return fail_bringup("channel", err);
  if (!device.set_monitor_rx(true, err)) return fail_bringup("monitor RX", err);
  if (g_stop.load()) return shutdown(false);

  const auto stopping = []() { return g_stop.load(); };
  // M1 is deliberately pure named pipe: disable RadioShmServer and advertise
  // reserved[0]=0 in HELLO so awdld/clients use the buffered pipe path.
  PipeServer pipe(RADIO_LINK_PIPE_NAME, stopping, bool{false}, 1u << 19);
  if (!pipe.valid()) { log_line("bring-up failed: cannot create named pipe " RADIO_LINK_PIPE_NAME); return shutdown(true); }

  std::mutex pipe_mu;
  std::uint64_t pipe_session = 0;
  bool hello_sent = false;
  std::deque<PendingCmd> cmds;
  int active_ch = options.channel;
  int active_width = 20;
  auto own_mac = device.mac_address();
  rtw89::ax::Rtw8852aMacAddress bssid_filter{};
  bool filter_active = false;
  bool client_address_set = false;

  std::thread reader([&]() {
    while (!stopping()) {
      if (!pipe.wait_for_client()) continue;
      {
        std::lock_guard<std::mutex> lk(pipe_mu);
        const radio_link_hello hello{RADIO_LINK_VERSION,
                                     static_cast<std::uint8_t>(active_ch),
                                     static_cast<std::uint8_t>(active_width), {0, 0}};
        if (!pipe.send(RADIO_LINK_HELLO,
                       {reinterpret_cast<const std::uint8_t*>(&hello), sizeof(hello)})) {
          pipe.drop_client(); continue;
        }
        ++pipe_session;
        hello_sent = true;
        log_line("client connected (shm=0, M1 pipe-only)");
      }
      while (!stopping() && pipe.connected()) {
        radio_link_header hdr{};
        if (!pipe.read_exact(&hdr, sizeof(hdr))) break;
        if (hdr.length > RADIO_LINK_MAX_PAYLOAD) break;
        std::vector<std::uint8_t> payload(hdr.length);
        if (hdr.length && !pipe.read_exact(payload.data(), hdr.length)) break;
        std::lock_guard<std::mutex> lk(pipe_mu);
        if (cmds.size() == 4096) break;
        cmds.push_back(PendingCmd{hdr.type, std::move(payload)});
      }
      {
        std::lock_guard<std::mutex> lk(pipe_mu);
        hello_sent = false;
        cmds.clear();
      }
      pipe.drop_client();
      log_line("client gone");
    }
  });

  std::deque<std::vector<std::uint8_t>> tx_q;
  std::deque<PendingCmd> control_q; // preserves order while TX drains for channel/address changes
  constexpr size_t kMaxQueuedTx = 1024;
  std::uint64_t session = 0;
  bool failed = false;
  std::uint64_t rx_total = 0, rx_crc = 0, rx_icv = 0, rx_self = 0, rx_data = 0, rx_awdl = 0;
  std::uint64_t rx_to_us = 0, rx_filtered = 0, rx_short = 0, rx_forwarded = 0;
  std::uint64_t rx_fcs_stripped = 0, rx_fcs_none = 0, rx_non_mgmt_data = 0;
  std::uint64_t tx_invalid = 0, tx_busy_polls = 0;
  std::uint64_t tx_q_drops = 0, tx_malformed_rt = 0, tx_wrong_addr = 0;
  bool channel_wait_logged = false, address_wait_logged = false;
  bool tx_pending_timed = false;
  std::chrono::steady_clock::time_point tx_pending_since{};

  log_line("event: channel " + std::to_string(active_ch) + " active");
  log_line("M1/M2 AX radio profile: channel=" + std::to_string(active_ch) +
           " band=" + (active_ch <= 14 ? "2.4GHz" : "5GHz") +
           " width=20MHz legacy-only no-BA no-SHM; default coex=0x7ef + WONLY grant; "
           "M2 max_frame=4095 (4096B DMA page) QoS-Data-subtype8 TID0/TID3 BE_0/ACH0 normal-ACK; "
           "M4 TX enabled with " + (active_ch <= 14 ? "static WW 2.4G20" : "static WW 5G20") + " TXPWR");
  log_line("RX radiotap uses -60 dBm placeholder; M1 AX RX descriptor has no measured RSSI");
  log_line("ready on channel " + std::to_string(active_ch) + ", waiting for a client");

  auto last_report = std::chrono::steady_clock::now();
  while (!stopping()) {
    std::deque<PendingCmd> local_q;
    bool reset_session = false;
    {
      std::lock_guard<std::mutex> lk(pipe_mu);
      const std::uint64_t next_session = hello_sent ? pipe_session : 0;
      if (session != next_session) {
        reset_session = true;
        session = next_session;
        local_q.swap(cmds);
        cmds.clear();
      } else {
        local_q.swap(cmds);
      }
    }
    if (reset_session) {
      tx_q.clear();
      control_q.clear();
      client_address_set = false;
      filter_active = false;
      bssid_filter.fill(0);
      channel_wait_logged = false;
      address_wait_logged = false;
    }
    for (auto& pending : local_q) control_q.push_back(std::move(pending));

    while (!control_q.empty()) {
      PendingCmd c = std::move(control_q.front());
      control_q.pop_front();
      if (c.type == RADIO_LINK_TX) {
        if (tx_q.size() < kMaxQueuedTx) tx_q.push_back(std::move(c.payload));
        else ++tx_q_drops;
      } else if (c.type == RADIO_LINK_SET_CHANNEL) {
        if (c.payload.size() != 1) { log_line("ignored malformed SET_CHANNEL length=" + std::to_string(c.payload.size())); continue; }
        const int next_ch = c.payload[0];
        if (next_ch == 0 || next_ch == active_ch) continue; // 0 = AWDL idle schedule entry
        if (!valid_channel(next_ch)) {
          log_line("unsupported channel " + std::to_string(next_ch) +
                   " ignored (20MHz supported: 2.4GHz 1..13, 5GHz 36..64/100..144/149..165)");
          continue;
        }
        if (!device.tx_idle()) {
          // Do not drop an AWDL schedule move just because the previous frame's
          // RPP is still in flight. Keep this command and everything after it
          // ordered; TX continues below and poll_raw frees slots.
          if (!channel_wait_logged) {
            channel_wait_logged = true;
            log_line("channel move to " + std::to_string(next_ch) + " deferred until pending TX completions drain");
          }
          control_q.push_front(std::move(c));
          break;
        }
        channel_wait_logged = false;
        std::string ch_err;
        if (!device.set_channel(band_for_channel(next_ch), next_ch, 0, 20, ch_err)) {
          log_line("channel move to " + std::to_string(next_ch) + " rejected: " + ch_err);
          continue;
        }
        tx_q.clear();
        {
          std::lock_guard<std::mutex> lk(pipe_mu);
          active_ch = next_ch;
          active_width = 20;
        }
        log_line("event: channel " + std::to_string(next_ch) + " active");
      } else if (c.type == RADIO_LINK_SET_ADDRESS) {
        if (c.payload.size() != own_mac.size()) { log_line("ignored malformed SET_ADDRESS length=" + std::to_string(c.payload.size())); continue; }
        if (!device.tx_idle()) {
          if (!address_wait_logged) {
            address_wait_logged = true;
            log_line("SET_ADDRESS deferred until pending TX completions drain");
          }
          control_q.push_front(std::move(c));
          break;
        }
        address_wait_logged = false;
        rtw89::ax::Rtw8852aMacAddress mac{};
        std::memcpy(mac.data(), c.payload.data(), mac.size());
        std::string addr_err;
        if (!device.set_mac_address(mac, addr_err)) {
          log_line("set_mac_address failed: " + addr_err);
          continue;
        }
        own_mac = mac;
        client_address_set = true;
        log_line("address set to " + mac_string(own_mac));
      } else if (c.type == RADIO_LINK_SET_BSSID_FILTER) {
        if (c.payload.size() != bssid_filter.size()) { log_line("ignored malformed SET_BSSID_FILTER length=" + std::to_string(c.payload.size())); continue; }
        std::memcpy(bssid_filter.data(), c.payload.data(), bssid_filter.size());
        filter_active = std::any_of(bssid_filter.begin(), bssid_filter.end(), [](std::uint8_t b) { return b != 0; });
        log_line(filter_active ? ("BSSID filter set to " + mac_string(bssid_filter)) : std::string("BSSID filter cleared (accept all third addresses)"));
      } else {
        log_line("ignored unknown pipe command type=" + std::to_string(c.type) + " length=" + std::to_string(c.payload.size()));
      }
    }
    if (failed) break;

    // Drain queued TX FIFO. Unsupported radiotap/frames are dropped as invalid;
    // Busy keeps the head frame for a later poll iteration.
    while (client_address_set && !tx_q.empty()) {
      auto& packet = tx_q.front();
      std::span<const std::uint8_t> frame;
      rtw89::radiotap::TxParams params{};
      std::uint16_t rt_len = 0;
      if (packet.size() >= 4) rt_len = static_cast<std::uint16_t>(packet[2] | (packet[3] << 8));
      if (!rtw89::radiotap::parse_tx_radiotap(packet, frame, params)) {
        ++tx_invalid; ++tx_malformed_rt;
        if (tx_malformed_rt <= 8) log_line("TX invalid: malformed/unsupported radiotap or FCS-present frame dropped");
        tx_q.pop_front(); continue;
      }
      const auto current = device.current_channel();
      if (!current || !params.matches_primary(current->bw, current->primary_subband_index)) {
        ++tx_invalid; ++tx_malformed_rt;
        if (tx_malformed_rt <= 8) log_line("TX invalid: rate/bandwidth does not match current primary channel");
        tx_q.pop_front(); continue;
      }
      if (frame.size() < 16 || std::memcmp(frame.data() + 10, own_mac.data(), 6) != 0) {
        ++tx_invalid; ++tx_wrong_addr;
        if (tx_wrong_addr <= 8) log_line("TX invalid: A2 does not match SET_ADDRESS own MAC");
        tx_q.pop_front(); continue;
      }
      std::string tx_err;
      const auto result = device.transmit(frame, params.hw_rate, params.bw, params.no_ack,
                                          tx_err, params.gi_ltf, rt_len,
                                          rtw89::ax::Rtw8852aDevice::TxPublish::Immediate,
                                          rtw89::ax::Rtw8852aDevice::TxRatePolicy::Fixed);
      if (result == rtw89::ax::Rtw8852aDevice::TxResult::Submitted) {
        tx_q.pop_front();
      } else if (result == rtw89::ax::Rtw8852aDevice::TxResult::InvalidFrame) {
        ++tx_invalid;
        tx_q.pop_front();
      } else if (result == rtw89::ax::Rtw8852aDevice::TxResult::Busy) {
        ++tx_busy_polls;
        break;
      } else {
        log_line("TX failed: " + tx_err);
        failed = true;
        break;
      }
    }
    if (failed) break;

    std::vector<std::uint8_t> rx_batch;
    rx_batch.reserve(32768);
    std::uint64_t got = 0;
    const auto on_raw = [&](std::span<const std::uint8_t> frame,
                            const rtw89::ax::Rtw8852aRxDescInfo& desc) {
      ++got;
      if (desc.crc32_err) { ++rx_crc; return; }
      if (desc.icv_err) { ++rx_icv; return; }
      std::span<const std::uint8_t> payload = frame;
      if (has_valid_trailing_fcs(payload)) {
        payload = payload.first(payload.size() - 4);
        ++rx_fcs_stripped;
      } else {
        ++rx_fcs_none; // no matching trailing CRC32; likely already FCS-free
      }
      // Match the reference RX acceptance shape: valid 802.11 version and a
      // complete >=24B management/data header with three addresses.
      if (payload.size() < 24 || (payload[0] & 0x03u) != 0) { ++rx_short; return; }
      const std::uint16_t fc = static_cast<std::uint16_t>(payload[0] | (payload[1] << 8));
      const std::uint8_t type = static_cast<std::uint8_t>((fc >> 2) & 3u);
      if (type != 0 && type != 2) { ++rx_non_mgmt_data; return; }
      ++rx_total;
      if (std::memcmp(payload.data() + 10, own_mac.data(), 6) == 0) { ++rx_self; return; }
      // Count only real Apple AWDL action frames, not arbitrary management actions.
      if (awdl::is_awdl_action(payload.data(), payload.size())) ++rx_awdl;
      if (type == 2) ++rx_data;
      const bool to_us = std::memcmp(payload.data() + 4, own_mac.data(), 6) == 0;
      if (to_us) ++rx_to_us;
      if (filter_active && std::memcmp(payload.data() + 16, bssid_filter.data(), 6) != 0) {
        ++rx_filtered; return;
      }
      if (!client_address_set) return;
      rtw89::radiotap::append_rx_wire(payload, -60, static_cast<std::uint8_t>(active_ch), rx_batch);
      ++rx_forwarded;
    };
    if (!device.poll_raw(on_raw, err)) {
      log_line("poll failed: " + err);
      failed = true;
      break;
    }
    if (!rx_batch.empty()) {
      std::lock_guard<std::mutex> lk(pipe_mu);
      if (hello_sent && session == pipe_session) (void)pipe.send_raw(rx_batch);
    }

    const auto now = std::chrono::steady_clock::now();
    const auto tx_now = device.tx_stats();
    const std::uint64_t tx_terminal_now = tx_now.done + tx_now.retry_limit + tx_now.life_time +
                                          tx_now.macid_drop + tx_now.bad_status;
    if (tx_terminal_now < tx_now.submitted) {
      if (!tx_pending_timed) { tx_pending_timed = true; tx_pending_since = now; }
      else if (now - tx_pending_since >= std::chrono::seconds(5)) {
        log_line("TX completion timeout: submitted=" + std::to_string(tx_now.submitted) +
                 " terminal=" + std::to_string(tx_terminal_now) +
                 " for >=5s; aborting for clean reset/watchdog restart");
        failed = true;
        break;
      }
    } else {
      tx_pending_timed = false;
    }
    if (now - last_report >= std::chrono::seconds(5)) {
      last_report = now;
      const auto st = tx_now;
      const auto ps = device.rx_parser_stats();
      const std::uint64_t tx_fail = st.ack_failed + st.bad_status;
      char line[1400]{};
      std::snprintf(line, sizeof(line),
          "rx: %llu frames (%llu self, %llu AWDL action, %llu data, %llu addressed to us) "
          "(tx %llu [%llu CH0 data], ok %llu [%llu ACK requested, %llu no ACK], retry_fail %llu, "
          "drop 0, invalid %llu, unexpected RPQ %llu, firmware halts %llu) "
          "RX discarded [CRC %llu, ICV %llu, header conversion 0] producer-index writes 0; "
          "M1 rx_forwarded=%llu rx_filtered=%llu rx_non_mgmt_data=%llu rx_short_or_invalid=%llu "
          "FCS[stripped=%llu none=%llu] tx_busy=%llu tx_q_drop=%llu "
          "parser[completed=%llu segments=%llu malformed=%llu truncated=%llu nonwifi=%llu] compact_rx=%d",
          static_cast<unsigned long long>(rx_total), static_cast<unsigned long long>(rx_self),
          static_cast<unsigned long long>(rx_awdl), static_cast<unsigned long long>(rx_data),
          static_cast<unsigned long long>(rx_to_us),
          static_cast<unsigned long long>(st.submitted), static_cast<unsigned long long>(st.ach0_submitted),
          static_cast<unsigned long long>(st.done), static_cast<unsigned long long>(st.acked),
          static_cast<unsigned long long>(st.noack_ok), static_cast<unsigned long long>(tx_fail),
          static_cast<unsigned long long>(tx_invalid), static_cast<unsigned long long>(st.unexpected),
          static_cast<unsigned long long>(device.firmware_halt_reports()),
          static_cast<unsigned long long>(rx_crc), static_cast<unsigned long long>(rx_icv),
          static_cast<unsigned long long>(rx_forwarded), static_cast<unsigned long long>(rx_filtered),
          static_cast<unsigned long long>(rx_non_mgmt_data), static_cast<unsigned long long>(rx_short),
          static_cast<unsigned long long>(rx_fcs_stripped), static_cast<unsigned long long>(rx_fcs_none),
          static_cast<unsigned long long>(tx_busy_polls), static_cast<unsigned long long>(tx_q_drops),
          static_cast<unsigned long long>(ps.completed), static_cast<unsigned long long>(ps.segments),
          static_cast<unsigned long long>(ps.malformed), static_cast<unsigned long long>(ps.truncated),
          static_cast<unsigned long long>(ps.non_wifi_reports), device.compact_rx_layout() ? 1 : 0);
      log_line(line);
    }
    if (got == 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }

  g_stop.store(true);
  if (reader.joinable()) reader.join();
  return shutdown(failed);
}

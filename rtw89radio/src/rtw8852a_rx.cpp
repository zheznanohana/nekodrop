// SPDX-License-Identifier: GPL-2.0-only
// RTL8852AE AX receive descriptor decoding and segment reassembly.
// Descriptor field layout: core.c:4171-4223 + txrx.h:345-428; delivery and
// FS/LS semantics: pci.c:189-230,264-335,338-450.
#include "rtw8852a_rx.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace rtw89::ax {
namespace {

std::uint32_t le32(const std::uint8_t* p) {
  return static_cast<std::uint32_t>(p[0]) |
         (static_cast<std::uint32_t>(p[1]) << 8) |
         (static_cast<std::uint32_t>(p[2]) << 16) |
         (static_cast<std::uint32_t>(p[3]) << 24);
}

std::uint16_t le16(const std::uint8_t* p) {
  return static_cast<std::uint16_t>(p[0] | (static_cast<std::uint16_t>(p[1]) << 8));
}

std::string mac_string(const std::uint8_t* p) {
  char text[18]{};
  std::snprintf(text, sizeof(text), "%02x:%02x:%02x:%02x:%02x:%02x",
                p[0], p[1], p[2], p[3], p[4], p[5]);
  return text;
}

std::string ssid_string(const std::uint8_t* p, std::size_t len) {
  std::string out;
  out.reserve(len);
  for (std::size_t i = 0; i < len; ++i) {
    if (p[i] >= 0x20 && p[i] <= 0x7e && p[i] != '\\') {
      out.push_back(static_cast<char>(p[i]));
    } else {
      char esc[5]{};
      std::snprintf(esc, sizeof(esc), "\\x%02x", p[i]);
      out += esc;
    }
  }
  return out;
}

Rtw8852aRxDescInfo decode_desc(const std::uint8_t* data, std::size_t available) {
  Rtw8852aRxDescInfo d;
  if (available < 8) return d;
  const std::uint32_t w0 = le32(data);
  const std::uint32_t w1 = le32(data + 4);
  d.pkt_size = static_cast<std::uint16_t>(w0 & 0x3fffu);
  d.shift_bits = static_cast<std::uint8_t>((w0 >> 14) & 3u);
  d.wl_hd_iv_len = static_cast<std::uint8_t>((w0 >> 16) & 0x3fu);
  d.bb_sel = ((w0 >> 22) & 1u) != 0;
  d.mac_info_valid = ((w0 >> 23) & 1u) != 0;
  d.pkt_type = static_cast<std::uint8_t>((w0 >> 24) & 0x0fu);
  d.drv_info_size = static_cast<std::uint8_t>((w0 >> 28) & 7u);
  d.long_rxdesc = ((w0 >> 31) & 1u) != 0;
  d.ppdu_type = static_cast<std::uint8_t>(w1 & 0x0fu);
  d.ppdu_cnt = static_cast<std::uint8_t>((w1 >> 4) & 7u);
  d.sr_en = ((w1 >> 7) & 1u) != 0;
  d.user_id = static_cast<std::uint8_t>((w1 >> 8) & 0xffu);
  d.data_rate = static_cast<std::uint16_t>((w1 >> 16) & 0x1ffu);
  d.gi_ltf = static_cast<std::uint8_t>((w1 >> 25) & 7u);
  d.bw = static_cast<std::uint8_t>((w1 >> 30) & 3u);
  if (available >= 12) d.free_run_cnt = le32(data + 8);
  if (available >= 16) {
    const std::uint32_t w3 = le32(data + 12);
    d.addr1_match = (w3 & 1u) != 0;
    d.sw_dec = ((w3 >> 1) & 1u) != 0;
    d.hw_dec = ((w3 >> 2) & 1u) != 0;
    d.ampdu = ((w3 >> 3) & 1u) != 0;
    d.crc32_err = ((w3 >> 9) & 1u) != 0;
    d.icv_err = ((w3 >> 10) & 1u) != 0;
  }
  d.rxd_len = d.long_rxdesc ? 32 : 16;
  if (d.long_rxdesc && available >= 32) {
    const std::uint32_t w4 = le32(data + 16);
    const std::uint32_t w5 = le32(data + 20);
    const std::uint32_t w7 = le32(data + 28);
    d.frame_type = static_cast<std::uint8_t>(w4 & 3u);
    d.sec_cam_id = static_cast<std::uint8_t>(w5 & 0xffu);
    d.addr_cam_id = static_cast<std::uint8_t>((w5 >> 8) & 0xffu);
    d.mac_id = static_cast<std::uint8_t>((w5 >> 16) & 0xffu);
    d.rx_pl_id = static_cast<std::uint8_t>((w5 >> 24) & 0x0fu);
    d.addr_cam_valid = ((w5 >> 28) & 1u) != 0;
    d.sec_type = static_cast<std::uint8_t>((w7 >> 17) & 0x0fu);
  }
  return d;
}

} // namespace

bool Rtw8852aRxParser::feed(const Rtw8852aRawRxBuffer& buffer,
                            std::string& error) {
  error.clear();
  ++stats_.segments;
  const std::uint32_t info = buffer.rx_info;
  const bool fs = ((info >> 15) & 1u) != 0;
  const bool ls = ((info >> 14) & 1u) != 0;
  const std::uint32_t write_len = info & 0x3fffu;
  if (write_len < 8 || write_len > kRxBufferBytes ||
      buffer.data.size() + 4 != write_len) {
    ++stats_.malformed;
    return true;
  }
  const std::uint8_t* data = buffer.data.data();
  const std::size_t size = buffer.data.size();
  if (!fs) {
    // Linux deliver_skbs: a continuation segment has no RX descriptor; bytes
    // at raw+4 (buffer.data[0]) are already MPDU payload.
    if (!pending_desc_) {
      ++stats_.orphan_segments;
      return true;
    }
    pending_.insert(pending_.end(), data, data + size);
    if (ls) {
      const std::size_t expected = pending_desc_->pkt_size;
      std::size_t use = pending_.size();
      if (expected == 0) {
        ++stats_.malformed;
        pending_.clear();
        pending_desc_.reset();
        return true;
      }
      if (use < expected) ++stats_.truncated;
      if (use > expected) use = expected; // discard FCS/padding past RPKT_LEN
      Rtw8852aRxFrame frame;
      frame.desc = *pending_desc_;
      frame.frame.assign(pending_.begin(), pending_.begin() + use);
      frames_.push_back(std::move(frame));
      pending_.clear();
      pending_desc_.reset();
      ++stats_.completed;
    }
    return true;
  }

  if (size < 16) {
    ++stats_.malformed;
    if (ls) {
      pending_.clear();
      pending_desc_.reset();
    }
    return true;
  }
  Rtw8852aRxDescInfo desc = decode_desc(data, size);
  if (desc.long_rxdesc && (size < 32 || desc.rxd_len != 32)) {
    ++stats_.malformed;
    return true;
  }
  // Linux rxdesc query sets drv_info_size from dword0[30:28]; desc_info.shift
  // is never assigned on AX and remains zero.  Do not move this offset using
  // the unrelated SHIFT hardware bits.  `data` starts at raw+4.
  const std::size_t payload_offset = static_cast<std::size_t>(desc.rxd_len) +
                                     static_cast<std::size_t>(desc.drv_info_size) * 8u;
  // Linux desc_info.offset points just past driver info; delivery adds rxd_len.
  desc.offset = static_cast<std::uint16_t>(
      4u + static_cast<std::size_t>(desc.drv_info_size) * 8u);
  if (payload_offset > size) {
    ++stats_.malformed;
    return true;
  }
  if (desc.pkt_type != 0) { // RTW89_CORE_RX_TYPE_WIFI == 0
    ++stats_.non_wifi_reports;
    return true;
  }
  if (!pending_.empty()) {
    ++stats_.restarted;
    pending_.clear();
    pending_desc_.reset();
  }
  pending_desc_ = desc;
  pending_.assign(data + payload_offset, data + size);
  if (ls) {
    if (pending_desc_->pkt_size == 0) {
      ++stats_.malformed;
      pending_.clear();
      pending_desc_.reset();
      return true;
    }
    std::size_t use = pending_.size();
    if (use < pending_desc_->pkt_size) ++stats_.truncated;
    if (use > pending_desc_->pkt_size) use = pending_desc_->pkt_size;
    Rtw8852aRxFrame frame;
    frame.desc = *pending_desc_;
    frame.frame.assign(pending_.begin(), pending_.begin() + use);
    frames_.push_back(std::move(frame));
    pending_.clear();
    pending_desc_.reset();
    ++stats_.completed;
  }
  return true;
}

std::vector<Rtw8852aRxFrame> Rtw8852aRxParser::take_frames() {
  std::vector<Rtw8852aRxFrame> out;
  out.swap(frames_);
  return out;
}

Rtw8852aRxParserStats Rtw8852aRxParser::stats() const noexcept { return stats_; }

Rtw8852aRxSummary summarize_rx_frame(const Rtw8852aRxFrame& rx) {
  Rtw8852aRxSummary out;
  const auto& f = rx.frame;
  out.length = f.size();
  out.crc32_err = rx.desc.crc32_err;
  out.icv_err = rx.desc.icv_err;
  out.addr1_match = rx.desc.addr1_match;
  out.long_rxdesc = rx.desc.long_rxdesc;
  if (f.size() < 2) return out;
  out.frame_control = le16(f.data());
  out.type = static_cast<std::uint8_t>((out.frame_control >> 2) & 3u);
  out.subtype = static_cast<std::uint8_t>((out.frame_control >> 4) & 0x0fu);
  if (out.type != 0) return out; // management classification only
  if (f.size() >= 16) out.bssid = mac_string(f.data() + 10); // addr3
  out.beacon = out.subtype == 8;
  out.probe_response = out.subtype == 5;
  if (!(out.beacon || out.probe_response) || f.size() < 36) return out;
  out.beacon_interval = le16(f.data() + 32);
  out.capability = le16(f.data() + 34);
  std::size_t offset = 36;
  bool ssid_seen = false;
  while (offset + 2 <= f.size()) {
    const std::uint8_t id = f[offset];
    const std::uint8_t len = f[offset + 1];
    if (offset + 2 + len > f.size()) break;
    const std::uint8_t* value = f.data() + offset + 2;
    if (id == 0 && len <= 32) {
      ssid_seen = true;
      out.ssid_present = true;
      out.ssid_hidden = len == 0;
      out.ssid = ssid_string(value, len);
    } else if (id == 3 && len >= 1) {
      out.channel = value[0];
    }
    offset += 2 + len;
  }
  (void)ssid_seen;
  return out;
}

} // namespace rtw89::ax

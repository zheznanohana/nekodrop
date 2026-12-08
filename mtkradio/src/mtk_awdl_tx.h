// SPDX-License-Identifier: GPL-2.0-only
/*
 * AWDL data-path helpers for MediaTek Connac2 (mtkradio):
 * - Plain 802.11 Data (0x08) -> QoS Data (0x88) conversion (TID 0 bulk, TID 6 pure TCP ACK)
 * - Active TX Block Ack (ADDBA Request / Response / idle DELBA) framing
 * - Apple RFC1042 inner SNAP unwrap + QoS A-MSDU de-aggregation for awdld (OWL)
 * - AWDL IPv6/TCP cumulative ACK tracker to purge already-acked software retries
 * - Merged PSF (TLV 4) + MIF (TLV 18) peer schedule & slot-edge inflight tapering
 */
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <vector>

namespace mtk::awdl_tx {

constexpr uint8_t kAwdlBssid[6] = {0x00, 0x25, 0x00, 0xff, 0x94, 0x73};
constexpr size_t kAddbaFrameLen = 33;
constexpr size_t kDelbaFrameLen = 30;
constexpr uint16_t kBaWindowMax = 64;
constexpr uint64_t kBaTxIdleEndUS = 1500000;

/* Unwraps an outer RFC1042 LLC/SNAP header (aa:aa:03:00:00:00 + inner length)
 * that macOS/iOS wraps around Apple AWDL SNAP (aa:aa:03:00:17:f2:08:00) inside
 * A-MSDU subframes when HE/VHT A-MSDU is negotiated. */
inline bool unwrap_rfc1042_awdl(const uint8_t *payload, size_t payload_len, size_t &skip_out,
                                size_t &keep_len_out) {
  static constexpr uint8_t kRfc1042[6] = {0xaa, 0xaa, 0x03, 0x00, 0x00, 0x00};
  static constexpr uint8_t kAwdlSnap[8] = {0xaa, 0xaa, 0x03, 0x00, 0x17, 0xf2, 0x08, 0x00};
  if (!payload || payload_len < 16u || std::memcmp(payload, kRfc1042, sizeof(kRfc1042)) != 0) {
    return false;
  }
  const uint16_t inner_len =
      static_cast<uint16_t>((static_cast<uint16_t>(payload[6]) << 8) | payload[7]);
  if (inner_len < 16u || inner_len >= 0x0600u || 8u + inner_len > payload_len) return false;
  if (std::memcmp(payload + 8, kAwdlSnap, sizeof(kAwdlSnap)) == 0) {
    skip_out = 8u;
    keep_len_out = inner_len;
    return true;
  }
  if (inner_len >= 30u && std::memcmp(payload + 22, kAwdlSnap, sizeof(kAwdlSnap)) == 0) {
    skip_out = 22u;
    keep_len_out = inner_len - 14u;
    return true;
  }
  return false;
}

/* Splits a received 802.11 QoS Data A-MSDU (QoS Control bit 7 = 0x80) into
 * standard non-A-MSDU QoS Data MPDUs and unwraps RFC1042 AWDL headers so
 * awdld (OWL) can parse every subframe cleanly. */
template <typename EmitFn>
inline void deamsdu_for_awdld(const uint8_t *data, size_t len, std::vector<uint8_t> &scratch,
                              EmitFn &&emit) {
  if (len >= 26u && (data[0] & 0x8cu) == 0x88u) {
    const uint16_t fc = static_cast<uint16_t>(data[0] | (static_cast<uint16_t>(data[1]) << 8));
    const size_t qos_off = ((fc & 0x0300u) == 0x0300u) ? 30u : 24u;
    const size_t hdr_len = qos_off + 2u + ((fc & 0x8000u) ? 4u : 0u);
    if (len > hdr_len + 14u && (data[qos_off] & 0x80u) != 0) {
      size_t off = hdr_len;
      unsigned emitted = 0;
      while (off + 14u <= len) {
        const size_t sub_len = (static_cast<size_t>(data[off + 12]) << 8) | data[off + 13];
        if (sub_len == 0 || off + 14u + sub_len > len) break;
        const uint8_t *sub_ptr = data + off + 14u;
        size_t clean_len = sub_len;
        size_t skip = 0, inner_len = 0;
        if (unwrap_rfc1042_awdl(sub_ptr, sub_len, skip, inner_len)) {
          sub_ptr += skip;
          clean_len = inner_len;
        }
        scratch.resize(hdr_len + clean_len);
        std::memcpy(scratch.data(), data, hdr_len);
        scratch[qos_off] &= static_cast<uint8_t>(~0x80u); /* clear A-MSDU Present */
        std::memcpy(scratch.data() + hdr_len, sub_ptr, clean_len);
        emit(scratch.data(), scratch.size(), true);
        emitted++;
        const size_t step = (14u + sub_len + 3u) & ~size_t(3u);
        if (off + step > len) break;
        off += step;
      }
      if (emitted > 0) return;
    } else if (len > hdr_len + 16u) {
      size_t skip = 0, inner_len = 0;
      if (unwrap_rfc1042_awdl(data + hdr_len, len - hdr_len, skip, inner_len)) {
        scratch.resize(hdr_len + inner_len);
        std::memcpy(scratch.data(), data, hdr_len);
        std::memcpy(scratch.data() + hdr_len, data + hdr_len + skip, inner_len);
        emit(scratch.data(), scratch.size(), false);
        return;
      }
    }
  }
  emit(data, len, false);
}

/* ---- AWDL IPv6 / TCP inspection & cumulative ACK tracker ---- */

struct TcpSegment {
  uint16_t source = 0;
  uint16_t destination = 0;
  uint8_t flags = 0;
  uint32_t payload_bytes = 0;
  uint32_t sequence = 0;
  uint32_t acknowledgment = 0;
};

inline bool tcp_seq_leq(uint32_t a, uint32_t b) { return static_cast<int32_t>(a - b) <= 0; }
inline bool tcp_seq_gt(uint32_t a, uint32_t b) { return static_cast<int32_t>(a - b) > 0; }

inline bool is_pure_tcp_ack(const TcpSegment &seg) {
  return seg.payload_bytes == 0 && (seg.flags & 0x17u) == 0x10u;
}

inline bool parse_awdl_tcp(const uint8_t *frame, size_t length, TcpSegment &out) {
  if (!frame || length < 24u) return false;
  const uint16_t fc = static_cast<uint16_t>(frame[0] | (static_cast<uint16_t>(frame[1]) << 8));
  if (((fc >> 2) & 3u) != 2u || (frame[4] & 1u) != 0 || (fc & 0x4300u) != 0) return false;
  size_t header = (fc & 0x80u) ? ((fc & 0x8000u) ? 30u : 26u) : 24u;
  if (header >= length) return false;
  size_t skip = 0, wrapped_len = 0;
  if (unwrap_rfc1042_awdl(frame + header, length - header, skip, wrapped_len)) {
    header += skip;
    length = header + wrapped_len;
  }
  static constexpr uint8_t kAwdlSnap[8] = {0xaa, 0xaa, 0x03, 0x00, 0x17, 0xf2, 0x08, 0x00};
  if (length < header + 16u + 60u ||
      std::memcmp(frame + header, kAwdlSnap, sizeof(kAwdlSnap)) != 0 ||
      frame[header + 14] != 0x86u || frame[header + 15] != 0xddu) {
    return false;
  }
  const uint8_t *ip = frame + header + 16u;
  if ((ip[0] >> 4) != 6u || ip[6] != 6u) return false;
  const auto be16 = [](const uint8_t *p) -> uint16_t {
    return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
  };
  const auto be32 = [&](const uint8_t *p) -> uint32_t {
    return (static_cast<uint32_t>(be16(p)) << 16) | be16(p + 2);
  };
  const uint8_t *tcp = ip + 40u;
  const uint32_t tcp_length = be16(ip + 4);
  const uint32_t tcp_header = static_cast<uint32_t>((tcp[12] >> 4) & 0x0fu) * 4u;
  if (tcp_header < 20u || tcp_header > tcp_length || tcp_length > length - header - 56u) {
    return false;
  }
  out = TcpSegment{be16(tcp), be16(tcp + 2), tcp[13], tcp_length - tcp_header, be32(tcp + 4),
                   be32(tcp + 8)};
  return true;
}

class TcpAckTracker {
public:
  static uint32_t flow_key(uint16_t local_port, uint16_t peer_port) {
    return (static_cast<uint32_t>(local_port) << 16) | peer_port;
  }

  void clear() { _acked.clear(); }

  bool note_peer_rx(const uint8_t *frame, size_t len) {
    TcpSegment rx;
    if (!parse_awdl_tcp(frame, len, rx)) return false;
    const uint32_t key = flow_key(rx.destination, rx.source);
    if (rx.flags & 0x04u) {
      _acked.erase(key);
      return false;
    }
    if (!(rx.flags & 0x10u)) return false;
    auto it = _acked.find(key);
    if (it == _acked.end() || (rx.flags & 0x02u) != 0) {
      _acked[key] = rx.acknowledgment;
      return true;
    }
    if (tcp_seq_gt(rx.acknowledgment, it->second)) {
      it->second = rx.acknowledgment;
      return true;
    }
    return false;
  }

  void note_local_tx(const TcpSegment &tx) {
    const uint32_t key = flow_key(tx.source, tx.destination);
    if ((tx.flags & 0x04u) != 0 || ((tx.flags & 0x02u) != 0 && (tx.flags & 0x10u) == 0)) {
      _acked.erase(key);
    }
  }

  bool is_outbound_acked(const uint8_t *frame, size_t len) const {
    TcpSegment tx;
    if (!parse_awdl_tcp(frame, len, tx)) return false;
    if (tx.payload_bytes == 0 || (tx.flags & 0x07u) != 0) return false;
    const auto it = _acked.find(flow_key(tx.source, tx.destination));
    if (it == _acked.end()) return false;
    const uint32_t seq_end = tx.sequence + tx.payload_bytes;
    const uint32_t ahead = it->second - seq_end;
    return tcp_seq_leq(seq_end, it->second) && ahead < (64u << 20);
  }

private:
  std::map<uint32_t, uint32_t> _acked;
};

/* ---- 802.11 QoS Data & Block Ack framing ---- */

/* Converts a 3-address unicast 802.11 plain Data (0x08) or QoS Data (0x88)
 * frame into QoS Data (0x88) on `tid` with 12-bit sequence number `seq`. */
inline bool to_qos_data(const uint8_t *in, size_t len, uint8_t tid, uint16_t seq,
                        std::vector<uint8_t> &out) {
  if (!in || len < 24u || len > 3800u || (in[4] & 1u) != 0) return false;
  const uint16_t fc = static_cast<uint16_t>(in[0] | (static_cast<uint16_t>(in[1]) << 8));
  if (((fc >> 2) & 3u) != 2u || (fc & 0x4300u) != 0) return false;
  const bool was_qos = (fc & 0x0080u) != 0;
  const size_t old_hdr = was_qos ? ((fc & 0x8000u) ? 30u : 26u) : 24u;
  if (len < old_hdr) return false;

  out.resize(26u + (len - old_hdr));
  std::memcpy(out.data(), in, 24u);
  out[0] = 0x88u;
  out[1] = static_cast<uint8_t>(in[1] & ~0x80u); /* strip +HTC if any */
  const uint16_t sc = static_cast<uint16_t>((seq & 0x0fffu) << 4);
  out[22] = static_cast<uint8_t>(sc & 0xffu);
  out[23] = static_cast<uint8_t>(sc >> 8);
  out[24] = static_cast<uint8_t>(tid & 0x07u); /* Normal Ack, A-MSDU = 0 */
  out[25] = 0;
  if (len > old_hdr) {
    std::memcpy(out.data() + 26u, in + old_hdr, len - old_hdr);
  }
  return true;
}

inline size_t build_addba_request(uint8_t out[kAddbaFrameLen], const uint8_t peer[6],
                                  const uint8_t own[6], const uint8_t bssid[6], uint8_t token,
                                  uint8_t tid, uint16_t win, uint16_t start_seq,
                                  uint16_t mgmt_seq) {
  std::memset(out, 0, kAddbaFrameLen);
  out[0] = 0xd0u;
  std::memcpy(out + 4, peer, 6);
  std::memcpy(out + 10, own, 6);
  std::memcpy(out + 16, bssid, 6);
  const uint16_t sc = static_cast<uint16_t>((mgmt_seq & 0x0fffu) << 4);
  out[22] = static_cast<uint8_t>(sc & 0xffu);
  out[23] = static_cast<uint8_t>(sc >> 8);
  out[24] = 3u; /* Category: Block Ack */
  out[25] = 0u; /* Action: ADDBA Request */
  out[26] = token;
  /* A-MSDU = 0, Policy = Immediate (bit 1), TID, Buffer Size */
  const uint16_t params =
      static_cast<uint16_t>(2u | (static_cast<uint16_t>(tid & 7u) << 2) | (win << 6));
  out[27] = static_cast<uint8_t>(params & 0xffu);
  out[28] = static_cast<uint8_t>(params >> 8);
  const uint16_t ssn_sc = static_cast<uint16_t>((start_seq & 0x0fffu) << 4);
  out[31] = static_cast<uint8_t>(ssn_sc & 0xffu);
  out[32] = static_cast<uint8_t>(ssn_sc >> 8);
  return kAddbaFrameLen;
}

struct AddbaAnswer {
  uint8_t token = 0;
  uint8_t tid = 0;
  uint16_t status = 0;
  uint16_t window = 0;
  bool immediate = false;
  bool amsdu = false;
};

inline bool parse_addba_response(const uint8_t *f, size_t len, const uint8_t own[6],
                                 AddbaAnswer &out) {
  if (!f || !own || len < kAddbaFrameLen || (f[0] & 0xfcu) != 0xd0u ||
      std::memcmp(f + 4, own, 6) != 0 || f[24] != 3u || f[25] != 1u) {
    return false;
  }
  out.token = f[26];
  out.status = static_cast<uint16_t>(f[27] | (static_cast<uint16_t>(f[28]) << 8));
  const uint16_t params = static_cast<uint16_t>(f[29] | (static_cast<uint16_t>(f[30]) << 8));
  out.amsdu = (params & 1u) != 0;
  out.immediate = (params & 2u) != 0;
  out.tid = static_cast<uint8_t>((params >> 2) & 0x0fu);
  const uint16_t raw_win = static_cast<uint16_t>((params >> 6) & 0x03ffu);
  out.window = (raw_win == 0 || raw_win > kBaWindowMax) ? kBaWindowMax : raw_win;
  return out.tid < 8u;
}

inline size_t build_delba(uint8_t out[kDelbaFrameLen], const uint8_t peer[6],
                          const uint8_t own[6], const uint8_t bssid[6], uint8_t tid,
                          bool initiator, uint16_t mgmt_seq) {
  std::memset(out, 0, kDelbaFrameLen);
  out[0] = 0xd0u;
  std::memcpy(out + 4, peer, 6);
  std::memcpy(out + 10, own, 6);
  std::memcpy(out + 16, bssid, 6);
  const uint16_t sc = static_cast<uint16_t>((mgmt_seq & 0x0fffu) << 4);
  out[22] = static_cast<uint8_t>(sc & 0xffu);
  out[23] = static_cast<uint8_t>(sc >> 8);
  out[24] = 3u;
  out[25] = 2u;
  const uint16_t params = static_cast<uint16_t>((initiator ? (1u << 11) : 0u) |
                                                (static_cast<uint16_t>(tid & 0x0fu) << 12));
  out[26] = static_cast<uint8_t>(params & 0xffu);
  out[27] = static_cast<uint8_t>(params >> 8);
  out[28] = 39u; /* Reason 39: QSTA_TIMEOUT */
  return kDelbaFrameLen;
}

inline bool tx_ba_idle_expired(bool has_inflight, bool has_queued, uint64_t last_tx_ba_us,
                               uint64_t agreed_us, uint64_t now_us) {
  if (has_inflight || has_queued) return false;
  const uint64_t since = last_tx_ba_us > agreed_us ? last_tx_ba_us : agreed_us;
  return since != 0 && now_us >= since && (now_us - since) >= kBaTxIdleEndUS;
}

/* ---- Merged PSF/MIF Peer Schedule & Slot-Edge Inflight Tapering ---- */

inline bool parse_chanseq_tlv_body(const uint8_t *val, size_t size, uint8_t out[16]) {
  if (!val || size < 6u || val[0] != 15u || val[2] != 0u) return false;
  const uint8_t enc = val[1];
  if (enc == 0u) {
    if (size < 22u) return false;
    for (unsigned i = 0; i < 16u; ++i) out[i] = val[6u + i];
    return true;
  }
  if (enc == 1u) {
    if (size < 38u) return false;
    for (unsigned i = 0; i < 16u; ++i) out[i] = val[6u + 2u * i + 1u];
    return true;
  }
  if (enc == 3u) {
    if (size < 38u) return false;
    for (unsigned i = 0; i < 16u; ++i) out[i] = val[6u + 2u * i];
    return true;
  }
  return false;
}

struct PeerTxSchedule {
  uint64_t sampled_us = 0;
  uint64_t remaining_us = 0;
  uint64_t eaw_us = 64u * 1024u;
  uint8_t channels[16]{};
  uint8_t own_away[16]{};
  unsigned slot = 0;
  bool has_sync = false;
  bool has_seq = false;

  void reset() {
    uint8_t saved_away[16];
    std::memcpy(saved_away, own_away, sizeof(saved_away));
    *this = PeerTxSchedule{};
    std::memcpy(own_away, saved_away, sizeof(saved_away));
  }

  void set_own_away(const uint8_t away[16]) {
    if (away) std::memcpy(own_away, away, 16);
    else std::memset(own_away, 0, 16);
  }

  bool note_awdl_action(const uint8_t *frame, size_t length, uint64_t now_us) {
    if (!frame || length < 40u) return false;
    bool updated = false;
    uint8_t embedded_seq[16]{};
    bool has_embedded = false;
    bool explicit_seq = false;
    for (size_t i = 40u; i + 3u <= length;) {
      const size_t tlen = static_cast<size_t>(frame[i + 1]) |
                          (static_cast<size_t>(frame[i + 2]) << 8);
      if (i + 3u + tlen > length) break;
      const uint8_t *v = frame + i + 3u;
      if (frame[i] == 18u && parse_chanseq_tlv_body(v, tlen, channels)) {
        has_seq = true;
        explicit_seq = true;
        updated = true;
      } else if (frame[i] == 4u && tlen >= 31u) {
        const unsigned down_tu = static_cast<unsigned>(v[1] | (static_cast<unsigned>(v[2]) << 8));
        unsigned aw_tu = static_cast<unsigned>(v[5] | (static_cast<unsigned>(v[6]) << 8));
        if (aw_tu == 0) aw_tu = 16u;
        const unsigned presence = v[27] ? v[27] : 4u;
        const unsigned eaw_tu = aw_tu * presence;
        const unsigned counter =
            static_cast<unsigned>(v[29] | (static_cast<unsigned>(v[30]) << 8));
        if (aw_tu >= 8u && aw_tu <= 64u && presence >= 1u && presence <= 8u &&
            down_tu <= eaw_tu + 2u) {
          sampled_us = now_us;
          eaw_us = static_cast<uint64_t>(eaw_tu) * 1024ull;
          remaining_us =
              static_cast<uint64_t>(down_tu <= eaw_tu ? down_tu : eaw_tu) * 1024ull;
          slot = (counter / presence) % 16u;
          has_sync = true;
          updated = true;
        }
        if (tlen >= 54u && !has_embedded &&
            parse_chanseq_tlv_body(v + 32u, tlen - 32u, embedded_seq)) {
          has_embedded = true;
        }
      }
      i += 3u + tlen;
    }
    if (!explicit_seq && has_embedded) {
      std::memcpy(channels, embedded_seq, 16);
      has_seq = true;
      updated = true;
    }
    return updated;
  }

  bool slot_open(unsigned idx, uint8_t ch) const {
    const unsigned s = idx & 15u;
    return channels[s] == ch && own_away[s] == 0;
  }

  bool has_channel(uint8_t ch) const {
    if (!has_seq) return false;
    for (unsigned i = 0; i < 16u; ++i) {
      if (channels[i] == ch) return true;
    }
    return false;
  }

  bool valid(uint64_t now_us) const {
    const uint64_t period = eaw_us ? eaw_us : (64ull * 1024ull);
    return has_sync && has_seq && now_us >= sampled_us && (now_us - sampled_us) < (32ull * period);
  }

  uint8_t channel_at(uint64_t now_us) const {
    if (!valid(now_us)) return 0u;
    const uint64_t period = eaw_us ? eaw_us : (64ull * 1024ull);
    const uint64_t rem0 = remaining_us <= period ? remaining_us : period;
    const uint64_t elapsed = (now_us - sampled_us) + (period - rem0);
    const unsigned idx = static_cast<unsigned>((slot + (elapsed / period)) & 15u);
    return channels[idx];
  }

  uint64_t remaining_open_us(uint64_t now_us, uint8_t ch) const {
    if (!valid(now_us) || !has_channel(ch)) return 16ull * 65536ull;
    const uint64_t period = eaw_us ? eaw_us : (64ull * 1024ull);
    const uint64_t rem0 = remaining_us <= period ? remaining_us : period;
    const uint64_t elapsed = (now_us - sampled_us) + (period - rem0);
    const uint64_t pos = elapsed % period;
    const unsigned idx = static_cast<unsigned>((slot + (elapsed / period)) & 15u);
    if (!slot_open(idx, ch)) return 0;

    const bool prev_open = slot_open((idx + 15u) & 15u, ch);
    constexpr uint64_t kStartGuardUS = 2000;
    constexpr uint64_t kEndGuardUS = 3500;
    if (!prev_open && pos < kStartGuardUS) return 0;

    unsigned run = 1u;
    while (run < 16u && slot_open(idx + run, ch)) ++run;
    if (run >= 16u) return 16ull * period;

    const uint64_t total = static_cast<uint64_t>(run) * period - pos;
    return total > kEndGuardUS ? (total - kEndGuardUS) : 0;
  }

  unsigned recommended_inflight(uint64_t now_us, uint8_t ch, unsigned max_slots) const {
    if (!valid(now_us) || !has_channel(ch)) return max_slots;
    const uint64_t rem = remaining_open_us(now_us, ch);
    if (rem == 0) return 0;
    if (rem >= 18000ull) return max_slots;
    if (rem >= 10000ull) return std::min<unsigned>(max_slots, 24u);
    if (rem >= 5000ull) return std::min<unsigned>(max_slots, 8u);
    return std::min<unsigned>(max_slots, 2u);
  }
};

/* Safety cap on schedule pauses so a stale/mis-phased sync never wedges TX. */
struct PauseSafety {
  bool paused = false;
  uint64_t since_us = 0;
  uint64_t holdoff_until_us = 0;

  bool allow_pause(bool want_pause, uint64_t now_us, uint64_t max_pause_us = 150000ull) {
    if (paused && now_us >= since_us && (now_us - since_us) >= max_pause_us) {
      paused = false;
      holdoff_until_us = now_us + 50000ull;
      return false;
    }
    if (want_pause && now_us < holdoff_until_us) want_pause = false;
    if (want_pause && !paused) {
      paused = true;
      since_us = now_us;
    } else if (!want_pause) {
      paused = false;
    }
    return paused;
  }
};

/* Connac2/Connac3 WCID stall flush threshold (matching mtradio #193). */
inline uint64_t wcid_stall_threshold_us(size_t wcid_inflight, bool queue_empty, uint64_t now_us,
                                        uint64_t last_peer_pm_us) {
  if (wcid_inflight == 0) return 0;
  if (last_peer_pm_us != 0 && now_us >= last_peer_pm_us &&
      (now_us - last_peer_pm_us) < 1000000ull) {
    return 120000ull;
  }
  return (!queue_empty || wcid_inflight >= 16u) ? 350000ull : 500000ull;
}

struct TxRateLevel {
  const char *name;
  bool is_vht;
  bool is_ht;
  uint8_t mcs;
  uint8_t nss;
  uint8_t bw; /* 0=20, 1=40, 2=80 */
  bool sgi;
  uint8_t ofdm_mbps;
};

/* Adaptive VHT80 2SS rate ladder for Connac2 IBSS/AWDL peers whose firmware RA
 * stays at legacy 802.11a OFDM (54/48/36/24 Mbps, non-aggregated). */
struct AwdlRateLadder {
  static constexpr TxRateLevel kLevels[] = {
      {"OFDM24", false, false, 0, 1, 0, false, 24},
      {"HT20-MCS4", false, true, 4, 1, 0, true, 0},
      {"HT20-MCS7", false, true, 7, 1, 0, true, 0},
      {"VHT80-1SS-MCS4", true, false, 4, 1, 2, true, 0},
      {"VHT80-2SS-MCS4", true, false, 4, 2, 2, true, 0},
      {"VHT80-2SS-MCS6", true, false, 6, 2, 2, true, 0},
      {"VHT80-2SS-MCS7", true, false, 7, 2, 2, true, 0},
      {"VHT80-2SS-MCS8", true, false, 8, 2, 2, true, 0},
      {"VHT80-2SS-MCS9", true, false, 9, 2, 2, true, 0},
  };
  static constexpr size_t kNumLevels = sizeof(kLevels) / sizeof(kLevels[0]);
  size_t level = 6; /* Start at VHT80-2SS-MCS7 (650 Mbps) */
  unsigned ok = 0;
  unsigned fail = 0;
  unsigned consec_fail = 0;

  const TxRateLevel &current(unsigned width_mhz) const {
    const size_t max_idx = (width_mhz >= 80u) ? (kNumLevels - 1u) : 2u;
    return kLevels[level <= max_idx ? level : max_idx];
  }

  void note(bool acked, unsigned width_mhz) {
    const size_t max_idx = (width_mhz >= 80u) ? (kNumLevels - 1u) : 2u;
    if (level > max_idx) level = max_idx;
    if (acked) {
      ok++;
      consec_fail = 0;
    } else {
      fail++;
      consec_fail++;
      if (consec_fail >= 8u && level > 0) {
        level--;
        ok = fail = consec_fail = 0;
        return;
      }
    }
    const unsigned total = ok + fail;
    if (total < 64u) return;
    if (fail * 100u > total * 15u && level > 0) {
      level--;
    } else if (fail * 100u < total * 4u && level < max_idx) {
      level++;
    }
    ok = fail = 0;
  }
};

} // namespace mtk::awdl_tx

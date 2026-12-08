// SPDX-License-Identifier: GPL-2.0-only
#include "mtk_awdl_tx.h"

#include <cassert>
#include <cstdint>
#include <cstring>
#include <vector>

namespace {

std::vector<uint8_t> make_awdl_tcp_frame(bool qos, uint16_t src_port, uint16_t dst_port,
                                         uint32_t seq, uint32_t ack, uint8_t flags,
                                         size_t payload_len) {
  const size_t hdr_len = qos ? 26u : 24u;
  const size_t tcp_total = 20u + payload_len;
  std::vector<uint8_t> f(hdr_len + 16u + 40u + tcp_total, 0);
  f[0] = qos ? 0x88u : 0x08u;
  /* Unicast DA: 02:11:22:33:44:55, SA: 02:79:22:aa:bb:cc, BSSID: AWDL */
  const uint8_t da[6] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55};
  const uint8_t sa[6] = {0x02, 0x79, 0x22, 0xaa, 0xbb, 0xcc};
  std::memcpy(f.data() + 4, da, 6);
  std::memcpy(f.data() + 10, sa, 6);
  std::memcpy(f.data() + 16, mtk::awdl_tx::kAwdlBssid, 6);

  /* AWDL SNAP + EtherType IPv6 (86:dd) */
  uint8_t *llc = f.data() + hdr_len;
  const uint8_t snap[8] = {0xaa, 0xaa, 0x03, 0x00, 0x17, 0xf2, 0x08, 0x00};
  std::memcpy(llc, snap, 8);
  llc[14] = 0x86u;
  llc[15] = 0xddu;

  /* IPv6 header */
  uint8_t *ip = llc + 16u;
  ip[0] = 0x60u;
  ip[4] = static_cast<uint8_t>(tcp_total >> 8);
  ip[5] = static_cast<uint8_t>(tcp_total & 0xffu);
  ip[6] = 6u; /* Next Header: TCP */
  ip[7] = 64u;

  /* TCP header */
  uint8_t *tcp = ip + 40u;
  tcp[0] = static_cast<uint8_t>(src_port >> 8);
  tcp[1] = static_cast<uint8_t>(src_port & 0xffu);
  tcp[2] = static_cast<uint8_t>(dst_port >> 8);
  tcp[3] = static_cast<uint8_t>(dst_port & 0xffu);
  tcp[4] = static_cast<uint8_t>(seq >> 24);
  tcp[5] = static_cast<uint8_t>((seq >> 16) & 0xffu);
  tcp[6] = static_cast<uint8_t>((seq >> 8) & 0xffu);
  tcp[7] = static_cast<uint8_t>(seq & 0xffu);
  tcp[8] = static_cast<uint8_t>(ack >> 24);
  tcp[9] = static_cast<uint8_t>((ack >> 16) & 0xffu);
  tcp[10] = static_cast<uint8_t>((ack >> 8) & 0xffu);
  tcp[11] = static_cast<uint8_t>(ack & 0xffu);
  tcp[12] = 0x50u; /* 20-byte TCP header */
  tcp[13] = flags;
  return f;
}

} // namespace

int main() {
  using namespace mtk::awdl_tx;

  /* 1. Plain 0x08 Data -> QoS 0x88 Data conversion (TID 0 bulk vs TID 6 pure ACK). */
  auto plain_data = make_awdl_tcp_frame(false, 8770, 51234, 1000, 500, 0x18u, 1400);
  TcpSegment seg{};
  assert(parse_awdl_tcp(plain_data.data(), plain_data.size(), seg));
  assert(!is_pure_tcp_ack(seg));
  assert(seg.payload_bytes == 1400 && seg.sequence == 1000);

  std::vector<uint8_t> qos_data;
  assert(to_qos_data(plain_data.data(), plain_data.size(), 0u, 0x123u, qos_data));
  assert(qos_data.size() == plain_data.size() + 2u);
  assert(qos_data[0] == 0x88u && qos_data[24] == 0u && qos_data[25] == 0u);
  assert((((qos_data[22] | (qos_data[23] << 8)) >> 4) & 0x0fff) == 0x123);

  auto plain_ack = make_awdl_tcp_frame(false, 8770, 51234, 2400, 9000, 0x10u, 0);
  assert(parse_awdl_tcp(plain_ack.data(), plain_ack.size(), seg));
  assert(is_pure_tcp_ack(seg));
  std::vector<uint8_t> qos_ack;
  assert(to_qos_data(plain_ack.data(), plain_ack.size(), 6u, 0x045u, qos_ack));
  assert(qos_ack[0] == 0x88u && qos_ack[24] == 6u);

  /* 2. Cumulative TCP ACK tracker purges acknowledged outbound segments cleanly. */
  TcpAckTracker tracker;
  assert(parse_awdl_tcp(qos_data.data(), qos_data.size(), seg));
  tracker.note_local_tx(seg);
  assert(!tracker.is_outbound_acked(qos_data.data(), qos_data.size()));

  auto peer_ack_partial = make_awdl_tcp_frame(true, 51234, 8770, 500, 2000, 0x10u, 0);
  assert(tracker.note_peer_rx(peer_ack_partial.data(), peer_ack_partial.size()));
  assert(!tracker.is_outbound_acked(qos_data.data(), qos_data.size()));

  auto peer_ack_full = make_awdl_tcp_frame(true, 51234, 8770, 500, 2400, 0x10u, 0);
  assert(tracker.note_peer_rx(peer_ack_full.data(), peer_ack_full.size()));
  assert(tracker.is_outbound_acked(qos_data.data(), qos_data.size()));

  /* 3. ADDBA Request / Response / DELBA round-trip. */
  const uint8_t peer[6] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55};
  const uint8_t own[6] = {0x02, 0x79, 0x22, 0xaa, 0xbb, 0xcc};
  uint8_t req[kAddbaFrameLen]{};
  assert(build_addba_request(req, peer, own, kAwdlBssid, 7u, 0u, 64u, 0x124u, 11u) == 33u);
  assert(req[0] == 0xd0u && req[24] == 3u && req[25] == 0u && req[26] == 7u);

  uint8_t resp[kAddbaFrameLen]{};
  resp[0] = 0xd0u;
  std::memcpy(resp + 4, own, 6);
  std::memcpy(resp + 10, peer, 6);
  std::memcpy(resp + 16, kAwdlBssid, 6);
  resp[24] = 3u;
  resp[25] = 1u;
  resp[26] = 7u;
  const uint16_t rsp_params = static_cast<uint16_t>(1u | 2u | (0u << 2) | (64u << 6));
  resp[29] = static_cast<uint8_t>(rsp_params & 0xffu);
  resp[30] = static_cast<uint8_t>(rsp_params >> 8);
  AddbaAnswer ans{};
  assert(parse_addba_response(resp, sizeof(resp), own, ans));
  assert(ans.status == 0 && ans.token == 7u && ans.tid == 0u && ans.window == 64u && ans.amsdu);

  uint8_t delba[kDelbaFrameLen]{};
  assert(build_delba(delba, peer, own, kAwdlBssid, 0u, true, 12u) == 30u);
  assert(delba[24] == 3u && delba[25] == 2u && ((delba[26] | (delba[27] << 8)) & (1u << 11)) != 0);
  assert(tx_ba_idle_expired(false, false, 1000000ull, 900000ull, 2600000ull));
  assert(!tx_ba_idle_expired(true, false, 1000000ull, 900000ull, 2600000ull));

  /* 4. RFC1042 unwrap + 2-subframe QoS A-MSDU de-aggregation. */
  std::vector<uint8_t> inner_awdl(plain_ack.begin() + 24, plain_ack.end());
  std::vector<uint8_t> wrapped_sub(8u + inner_awdl.size(), 0);
  const uint8_t rfc1042[6] = {0xaa, 0xaa, 0x03, 0x00, 0x00, 0x00};
  std::memcpy(wrapped_sub.data(), rfc1042, 6);
  wrapped_sub[6] = static_cast<uint8_t>(inner_awdl.size() >> 8);
  wrapped_sub[7] = static_cast<uint8_t>(inner_awdl.size() & 0xffu);
  std::memcpy(wrapped_sub.data() + 8, inner_awdl.data(), inner_awdl.size());

  std::vector<uint8_t> amsdu(26, 0);
  amsdu[0] = 0x88u;
  std::memcpy(amsdu.data() + 4, own, 6);
  std::memcpy(amsdu.data() + 10, peer, 6);
  std::memcpy(amsdu.data() + 16, kAwdlBssid, 6);
  amsdu[24] = 0x80u; /* A-MSDU Present */
  for (int k = 0; k < 2; ++k) {
    const size_t sub_off = amsdu.size();
    const size_t sub_len = wrapped_sub.size();
    const size_t padded = (14u + sub_len + 3u) & ~size_t(3u);
    amsdu.resize(sub_off + padded, 0);
    std::memcpy(amsdu.data() + sub_off, own, 6);
    std::memcpy(amsdu.data() + sub_off + 6, peer, 6);
    amsdu[sub_off + 12] = static_cast<uint8_t>(sub_len >> 8);
    amsdu[sub_off + 13] = static_cast<uint8_t>(sub_len & 0xffu);
    std::memcpy(amsdu.data() + sub_off + 14, wrapped_sub.data(), sub_len);
  }

  std::vector<uint8_t> scratch;
  unsigned count = 0;
  deamsdu_for_awdld(amsdu.data(), amsdu.size(), scratch,
                    [&](const uint8_t *mpdu, size_t mlen, bool was_amsdu) {
                      assert(was_amsdu);
                      assert((mpdu[24] & 0x80u) == 0);
                      TcpSegment s{};
                      assert(parse_awdl_tcp(mpdu, mlen, s));
                      assert(is_pure_tcp_ack(s));
                      count++;
                    });
  assert(count == 2u);

  /* 5. Merged MIF (TLV 18) + PSF (TLV 4) schedule & slot-edge tapering. */
  std::vector<uint8_t> mif(40 + 3 + 38, 0);
  mif[0] = 0xd0u;
  mif[24] = 0x7fu;
  mif[25] = 0x00u;
  mif[26] = 0x17u;
  mif[27] = 0xf2u;
  mif[28] = 0x08u;
  mif[40] = 18u;
  mif[41] = 38u;
  uint8_t *seq_v = mif.data() + 43;
  seq_v[0] = 15u;
  seq_v[1] = 3u; /* OPCLASS encoding */
  seq_v[2] = 0u;
  for (unsigned i = 0; i < 16u; ++i) {
    seq_v[6 + 2 * i] = (i < 12u) ? 149u : 6u; /* slots 0..11 on 149, 12..15 away */
    seq_v[6 + 2 * i + 1] = 128u;
  }

  std::vector<uint8_t> psf(40 + 3 + 32, 0);
  std::memcpy(psf.data(), mif.data(), 40);
  psf[40] = 4u;
  psf[41] = 32u;
  uint8_t *sync_v = psf.data() + 43;
  sync_v[1] = 12u; /* 12 TU (~12.288 ms) remaining in slot 11 before away slot 12! */
  sync_v[5] = 16u; /* 16 TU AW */
  sync_v[27] = 4u; /* 4 AWs per EAW (64 TU) */
  const uint16_t aw_counter = 11u * 4u; /* slot 11 */
  sync_v[29] = static_cast<uint8_t>(aw_counter & 0xffu);
  sync_v[30] = static_cast<uint8_t>(aw_counter >> 8);

  PeerTxSchedule sched;
  assert(sched.note_awdl_action(mif.data(), mif.size(), 100000ull));
  assert(!sched.valid(100000ull)); /* waiting for TLV 4 sync */
  assert(sched.note_awdl_action(psf.data(), psf.size(), 102000ull));
  assert(sched.valid(102000ull));
  /* ~12.288 ms - 3.5 ms guard = ~8.788 ms left -> tapered to 8 frames (< 60)! */
  assert(sched.recommended_inflight(102000ull, 149u, 60u) == 8u);
  /* 15 ms later we are inside slot 12 (away on ch 6) -> 0 frames! */
  assert(sched.recommended_inflight(117000ull, 149u, 60u) == 0u);
  /* Early in slot 0 (lots of open slots ahead) -> full 60 frames! */
  assert(sched.recommended_inflight(102000ull + 12u * 1024ull + 4u * 65536ull + 5000ull, 149u, 60u) == 60u);

  /* 6. WCID stall flush thresholds (#193). */
  assert(wcid_stall_threshold_us(0, true, 500000ull, 450000ull) == 0ull);
  assert(wcid_stall_threshold_us(4, true, 500000ull, 450000ull) == 120000ull);
  assert(wcid_stall_threshold_us(20, true, 2000000ull, 450000ull) == 350000ull);
  assert(wcid_stall_threshold_us(2, true, 2000000ull, 450000ull) == 500000ull);

  /* 7. Adaptive VHT80 2SS rate ladder. */
  AwdlRateLadder ladder;
  assert(ladder.current(80u).is_vht && ladder.current(80u).mcs == 7u && ladder.current(80u).nss == 2u);
  for (int i = 0; i < 64; ++i) ladder.note(true, 80u);
  assert(ladder.current(80u).mcs == 8u);
  for (int i = 0; i < 64; ++i) ladder.note(true, 80u);
  assert(ladder.current(80u).mcs == 9u);
  for (int i = 0; i < 8; ++i) ladder.note(false, 80u);
  assert(ladder.current(80u).mcs == 8u);
  assert(ladder.current(20u).is_ht && ladder.current(20u).mcs == 7u);

  return 0;
}

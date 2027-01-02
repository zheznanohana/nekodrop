// SPDX-License-Identifier: GPL-2.0-only
#include "mt7925_discovery.h"
#include "awdl_tx_window.h"

#include <cassert>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {

using Frame = std::vector<uint8_t>;
using Clock = std::chrono::steady_clock;

struct Peer {
  uint16_t seq = 0;
  bool tx_ba = false, addba_pending = false;
  Clock::time_point addba_at{};
};

Frame discovery(bool group) {
  Frame f(24 + 16 + 40 + 8, 0);
  f[0] = 0x08;
  f[4] = group ? 0x33 : 0x02;
  f[5] = group ? 0x33 : 0x03;
  f[9] = 0xfb;
  f[10] = 0x06;
  std::memcpy(&f[16], mt::kAwdlBssid, 6);
  f[22] = 0x30;
  f[23] = 0x12;
  const uint8_t snap[] = {0xaa, 0xaa, 3, 0, 0x17, 0xf2, 8, 0};
  std::memcpy(&f[24], snap, sizeof(snap));
  f[38] = 0x86;
  f[39] = 0xdd;
  f[40] = 0x60;
  f[45] = 8;
  f[46] = 17;
  f[80] = f[82] = 0x14;
  f[81] = f[83] = 0xe9; // mDNS port 5353
  f[85] = 8;
  return f;
}

struct Radio {
  mt::DiscoveryQos discovery;
  uint16_t chip = 0x7925;
  bool local = false;

  Frame send(const Frame &in, Peer *peer = nullptr, int result = 1) {
    const uint8_t *f = in.data();
    size_t len = in.size();
    Frame wire;
    int calls = 0;
    const int token = discovery.transmit(chip, local, f, len, peer, [&](const uint8_t *buf, size_t n) {
      ++calls;
      wire.assign(buf, buf + n);
      return result;
    });
    assert(calls == 1 && token == result);
    assert(wire == Frame(f, f + len)); // Retries copy the bytes returned to the caller.
    return wire;
  }
};

void test_discovery_frames() {
  Radio radio;
  const Frame mdns = discovery(true), probe = discovery(false);
  const auto group = radio.send(mdns);
  assert(group.size() == mdns.size() + 2);
  assert(group[0] == 0x88 && group[24] == 6 && group[25] == 0);
  assert(std::memcmp(&group[1], &mdns[1], 23) == 0);
  assert(std::memcmp(&group[26], &mdns[24], mdns.size() - 24) == 0);

  const auto failed = radio.send(probe, nullptr, -1);
  assert(radio.discovery.last_seq(&probe[4]) == 0);
  const auto unicast = radio.send(probe);
  assert(failed == unicast && unicast[0] == 0x88 && unicast[24] == 0 && unicast[25] == 0);
  assert(unicast[22] == 0x10 && unicast[23] == 0);
  assert(std::memcmp(&unicast[26], &probe[24], probe.size() - 24) == 0);
  assert(radio.send(group) == group && radio.send(unicast) == unicast);
}

void test_peer_sequences() {
  Radio radio;
  const Frame probe = discovery(false);
  Frame other = probe;
  ++other[9];
  assert(radio.send(probe)[22] == 0x10);
  assert(radio.send(other)[22] == 0x10);
  assert(radio.send(probe)[22] == 0x20);

  Peer peer;
  peer.seq = radio.discovery.last_seq(&probe[4]);
  assert(peer.seq == 2);
  assert(radio.send(probe, &peer, -1)[22] == 0x30 && peer.seq == 2);
  assert(radio.send(probe, &peer, 0)[22] == 0x30 && peer.seq == 3);
  radio.discovery.remember(&probe[4], peer.seq);
  assert(radio.send(probe)[22] == 0x40);
  assert(radio.send(other)[22] == 0x20);
  peer.seq = 4095;
  assert(radio.send(probe, &peer)[22] == 0 && peer.seq == 0);

  for (unsigned n = 1; n < 64; ++n) {
    Frame fresh = probe;
    fresh[8] = static_cast<uint8_t>(n);
    assert(radio.send(fresh)[22] == 0x10);
    assert(radio.send(fresh)[22] == 0x20);
  }
  assert(radio.send(probe)[22] == 0x10);
  radio.discovery = {};
  assert(radio.discovery.last_seq(&probe[4]) == 0);
}

void test_block_ack() {
  Radio radio;
  const Frame probe = discovery(false);
  Peer peer;
  peer.tx_ba = true;
  assert(radio.send(probe, &peer) == probe && peer.seq == 0);
  peer.tx_ba = false;
  peer.addba_pending = true;
  peer.addba_at = Clock::time_point::max(); // Keep the request live even if the test is preempted.
  assert(radio.send(probe, &peer) == probe && peer.addba_pending && peer.seq == 0);

  peer.addba_at = Clock::now() - mt::kMt7925AddbaRetry;
  const auto failed = radio.send(probe, &peer, -1);
  assert(peer.addba_pending && peer.seq == 0);
  const auto sent = radio.send(probe, &peer);
  assert(sent == failed && sent[0] == 0x88 && sent[22] == 0x10);
  assert(!peer.addba_pending && peer.seq == 1);
  assert(radio.send(probe, &peer)[22] == 0x20);
}

void test_short_tcp_retry() {
  Radio radio;
  Frame tcp = discovery(false);
  tcp.resize(799);
  const auto payload = tcp.size() - 80;
  tcp[44] = static_cast<uint8_t>(payload >> 8);
  tcp[45] = static_cast<uint8_t>(payload);
  tcp[46] = 6;
  tcp[92] = 0x50;
  tcp[93] = 0x18;
  awdl::TcpSegment original{}, retry{};
  assert(awdl::parse_awdl_tcp(tcp.data(), tcp.size(), original));
  auto wire = radio.send(tcp);
  assert(tcp.size() < mt::kBulkFrameBytes && wire.size() == 801);
  wire[1] |= 0x08;
  assert(awdl::parse_awdl_tcp(wire.data(), wire.size(), retry));
  assert(retry.sequence == original.sequence && retry.payload_bytes == payload - 20);
  assert(retry.flags == original.flags && wire[22] == 0x10);
  assert(radio.send(wire) == wire && radio.discovery.last_seq(&tcp[4]) == 1);
  tcp.resize(800);
  assert(radio.send(tcp) == tcp);
}

void test_passthrough() {
  Radio radio;
  const Frame mdns = discovery(true), probe = discovery(false);
  for (auto chip : {0x7902, 0x7927}) {
    radio.chip = static_cast<uint16_t>(chip);
    assert(radio.send(mdns) == mdns);
    assert(radio.send(probe) == probe);
  }
  radio.chip = 0x7925;
  radio.local = true;
  assert(radio.send(mdns) == mdns && radio.send(probe) == probe);
  radio.local = false;
  for (auto index : {0, 1, 16, 22}) {
    Frame invalid = mdns;
    invalid[index] ^= 1;
    assert(radio.send(invalid) == invalid);
  }
  for (auto flag : {2, 4, 8, 64, 128}) {
    Frame invalid = probe;
    invalid[1] = static_cast<uint8_t>(flag);
    assert(radio.send(invalid) == invalid);
  }
  for (size_t n = 1; n <= 24; ++n) {
    Frame truncated(mdns.begin(), mdns.begin() + n);
    assert(radio.send(truncated) == truncated);
  }
  Frame limit = mdns;
  limit.resize(DmaPool::kPageBytes - mt::kTxFrameOffset - 2);
  assert(radio.send(limit).size() == limit.size() + 2);
  limit.push_back(0);
  assert(radio.send(limit) == limit);
}

} // namespace

int main() {
  test_discovery_frames();
  test_peer_sequences();
  test_block_ack();
  test_short_tcp_retry();
  test_passthrough();
  std::puts("PASS: MT7925 discovery, peer sequencing, retries, isolation and size limits");
  return 0;
}

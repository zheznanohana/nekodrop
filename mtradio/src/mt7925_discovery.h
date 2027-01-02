// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include "awdl_policy.h"
#include "dma.h"
#include "mt_regs.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace mt {

inline constexpr uint8_t kAwdlBssid[6] = {0x00, 0x25, 0x00, 0xff, 0x94, 0x73};
inline constexpr size_t kBulkFrameBytes = 800;
inline constexpr auto kMt7925AddbaRetry = std::chrono::milliseconds(200);

class DiscoveryQos {
  // Discovery starts before the firmware has a station. Keep a bounded set of
  // TID 0 counters and hand the current number to the station when it appears.
  struct Counter {
    std::array<uint8_t, 6> addr{};
    uint16_t seq = 0;
  };
  std::array<Counter, 16> pending_{};
  size_t next_ = 0;
  std::vector<uint8_t> qos_;

  Counter *find(const uint8_t *dst) {
    for (auto &e : pending_)
      if (std::memcmp(e.addr.data(), dst, e.addr.size()) == 0) return &e;
    return nullptr;
  }

public:
  uint16_t last_seq(const uint8_t *dst) {
    const auto *e = find(dst);
    return e ? e->seq : 0;
  }

  // Keep the latest number when the firmware station is evicted after idle.
  void remember(const uint8_t *dst, uint16_t seq) {
    auto *e = find(dst);
    if (!e) {
      e = &pending_[next_];
      next_ = (next_ + 1) % pending_.size();
      std::memcpy(e->addr.data(), dst, e->addr.size());
    }
    e->seq = seq;
  }

  // Some Apple N1 devices ignore plain data (#535). The MT7925 sends mDNS
  // and short replies on the fixed-rate queue, outside send_to_station().
  // Leave the caller pointing at the exact bytes to keep for any retry.
  template <typename Peer, typename Send>
  int transmit(uint16_t chip, bool local, const uint8_t *&frame, size_t &len, Peer *peer, Send send) {
    // Exclude DS, fragmented, retry, protected and ordered frames.
    if (chip != 0x7925 || local || len <= 24 || len > DmaPool::kPageBytes - kTxFrameOffset - 2 ||
        frame[0] != 0x08 || (frame[1] & 0xcf) || (frame[22] & 0x0f) ||
        std::memcmp(frame + 16, kAwdlBssid, sizeof(kAwdlBssid)) != 0)
      return send(frame, len);

    const bool group = (frame[4] & 1) != 0;
    // Leave TID 0 to the station during a live Block Ack negotiation or session.
    if (!group && len >= kBulkFrameBytes) return send(frame, len);
    if (!group && peer) {
      if (peer->tx_ba) return send(frame, len);
      if (peer->addba_pending && std::chrono::steady_clock::now() - peer->addba_at < kMt7925AddbaRetry)
        return send(frame, len);
    }
    const uint16_t last = group ? 0 : (peer ? peer->seq : last_seq(frame + 4));
    const uint16_t seq = static_cast<uint16_t>((last + 1u) & 0xfffu);
    const size_t size = awdl::build_apple_qos_data(frame, len, seq, qos_);
    if (!size) return send(frame, len);
    frame = qos_.data();
    len = size;
    const int token = send(frame, len);
    if (token < 0 || group) return token;
    if (peer) {
      // Bulk traffic may have stopped before the next ADDBA retry. Ignore a
      // late response once we consume the outstanding request's sequence.
      peer->addba_pending = false;
      peer->seq = seq;
    } else {
      remember(frame + 4, seq);
    }
    return token;
  }
};

} // namespace mt

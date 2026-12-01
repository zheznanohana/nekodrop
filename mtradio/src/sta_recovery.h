// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <algorithm>
#include <cstdint>
#include <utility>

namespace awdl {

enum class StaStep { none, remove, add };

struct StaInflightToken {
  uint8_t wcid;
  uint64_t submitted;
  bool uncertain = false;

  bool link_acked(bool firmware_acked) const { return firmware_acked && !uncertain; }
};

template <typename Tokens>
void mark_sta_removal(Tokens &tokens, uint8_t wcid) {
  for (auto &item : tokens)
    if (item.second.wcid == wcid) item.second.uncertain = true;
}

template <typename Queue, typename Frame>
void enqueue_wcid_replay(Queue &queue, Frame &&frame) {
  const auto pos = std::find_if(queue.begin(), queue.end(), [&frame](const auto &queued) {
    return !queued.wcid_replay || queued.enqueue_order > frame.enqueue_order;
  });
  queue.insert(pos, std::forward<Frame>(frame));
}

struct StaInflight {
  unsigned count = 0, token = 0;
  uint64_t oldest = 0;

  void note(unsigned id, uint64_t submitted) {
    if (!count || submitted < oldest) {
      oldest = submitted;
      token = id;
    }
    ++count;
  }
};

struct StaTxProgress {
  static constexpr uint64_t peer_pm_recent_us = 1000000, recovery_gap_us = 5000000;
  static constexpr unsigned recovery_limit = 2;
  uint64_t last_completion = 0, last_recovery = 0, last_peer_pm = 0;
  uint64_t progress_since = 0, last_success = 0;
  unsigned attempts = 0;
  bool reported = false;

  bool recent_pm(uint64_t now) const {
    return last_peer_pm && now >= last_peer_pm && now - last_peer_pm < peer_pm_recent_us;
  }

  uint64_t stall_threshold(uint64_t now, const StaInflight &pending, bool peer_backlog) const {
    if (!pending.count) return 0;
    if (recent_pm(now)) return 120000;
    return pending.count >= 16 || peer_backlog ? 350000 : 500000;
  }

  bool stalled(uint64_t now, const StaInflight &pending, uint64_t threshold) const {
    const auto since = std::max(pending.oldest, last_completion);
    return pending.count && threshold && now >= since && now - since >= threshold;
  }

  bool can_recover(uint64_t now, uint64_t oldest, bool sta_ok) const {
    return sta_ok && attempts < recovery_limit && oldest > last_recovery &&
           (!last_recovery || (now >= last_recovery && now - last_recovery >= recovery_gap_us));
  }

  void recovery(uint64_t now) {
    last_recovery = now;
    progress_since = last_success = 0;
    ++attempts;
    reported = false;
  }

  void completed(uint64_t now, uint64_t submitted, bool acked = true) {
    last_completion = now;
    if (submitted <= last_recovery || !acked) return;
    reported = false;
    if (!attempts) return;
    // A short burst after rebuilding the STA does not end the recovery episode.
    if (!last_success || now - last_success >= recovery_gap_us / 2) progress_since = now;
    last_success = now;
    if (now - progress_since >= 2 * recovery_gap_us) attempts = 0;
  }
};

struct StaRecovery {
  static constexpr unsigned failure_limit = 4;
  static constexpr uint64_t retry_us = 2000000, demand_gap_us = 5000000;
  bool sta_ok = false;
  bool remove_pending = false;
  unsigned failures = 0;
  uint64_t retry_at = 0, last_demand = 0;

  void demand(uint64_t now) {
    if (last_demand && now - last_demand >= demand_gap_us && failures == failure_limit)
      failures = 0;
    last_demand = now;
  }

  StaStep next(uint64_t now, bool in_flight) const {
    if (sta_ok || failures >= failure_limit || now < retry_at ||
        !last_demand || now < last_demand || now - last_demand >= demand_gap_us)
      return StaStep::none;
    if (remove_pending) return StaStep::remove;
    return in_flight ? StaStep::none : StaStep::add;
  }

  void invalidate() {
    sta_ok = false;
    remove_pending = true;
    failures = 0;
    retry_at = 0;
  }

  void result(StaStep step, bool ok, uint64_t now) {
    sta_ok = step == StaStep::add && ok;
    // A timed-out add may still have created a record at this WCID.
    remove_pending = !ok;
    if (ok) {
      retry_at = 0;
      if (sta_ok) failures = 0;
    } else {
      ++failures;
      retry_at = now + retry_us;
    }
  }
};

} // namespace awdl

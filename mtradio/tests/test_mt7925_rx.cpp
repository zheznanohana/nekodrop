// SPDX-License-Identifier: GPL-2.0-only
#include "mt7902.h"
#include "mt7925_nic_reply.h"

#undef NDEBUG
#include <cassert>
#include <cstdio>

struct Mt7925RxTest {
  static void run() {
    Mt7902 card(true);
    Mt7902::RxRing ring;
    std::array<mt::Desc, 4> descriptors{};
    std::array<std::array<uint8_t, 8>, 4> bytes{};
    bytes[0] = {1, 2, 3};
    bytes[1] = {4, 5};
    bytes[3] = {6, 7};
    ring.n = static_cast<unsigned>(descriptors.size());
    ring.buf_len = static_cast<unsigned>(bytes[0].size());
    ring.desc = {reinterpret_cast<uint8_t *>(descriptors.data()), 0, sizeof(descriptors)};
    for (auto &buffer : bytes) ring.bufs.push_back({buffer.data(), 0, buffer.size()});
    const auto written = [&](unsigned slot, unsigned length, bool last) {
      descriptors[slot].ctrl = mt::kDescDmaDone | (length << mt::kDescSdLen0Shift) |
                               (last ? mt::kDescLastSec0 : 0);
    };
    std::vector<uint8_t> frame;
    written(0, 3, false);
    assert(!card.rx_take(ring, frame, true));
    assert(ring.tail == 1 && ring.refill_pending && frame.empty());
    assert(!card.rx_take(ring, frame, true));
    assert(ring.partial == std::vector<uint8_t>({1, 2, 3}));
    written(1, 2, true);
    assert(card.rx_take(ring, frame, true));
    assert(frame == std::vector<uint8_t>({1, 2, 3, 4, 5}) && ring.partial.empty());

    written(2, 9, true); // Reported length exceeds the DMA buffer.
    assert(!card.rx_take(ring, frame, true));
    assert(ring.tail == 3 && frame.empty());
    written(3, 2, true);
    assert(card.rx_take(ring, frame, true));
    assert(ring.tail == 0 && frame == std::vector<uint8_t>({6, 7}));

    // A dropped final segment invalidates the whole frame, including the
    // first segment already held from an earlier poll.
    written(0, 3, false);
    assert(!card.rx_take(ring, frame, true));
    written(1, 2, true);
    descriptors[1].ctrl |= mt::bit(14);
    bytes[2] = {8, 9};
    written(2, 2, true);
    assert(card.rx_take(ring, frame, true));
    assert(frame == std::vector<uint8_t>({8, 9}) && ring.tail == 3);
    assert(ring.dropped_descriptors == 1 && (ring.last_drop_ctrl & mt::bit(14)));

    written(3, 2, true);
    descriptors[3].ctrl |= mt::bit(7);
    descriptors[3].buf1 = 1u << 12; // Repeat in the versioned layout.
    written(0, 3, true);
    descriptors[0].ctrl |= mt::bit(7);
    descriptors[0].buf1 = 2u << 12;
    descriptors[0].info = mt::bit(9); // Old packet carrying a valid DMA fragment.
    assert(card.rx_take(ring, frame, true));
    assert(frame == std::vector<uint8_t>({1, 2, 3}) && ring.tail == 1);
    assert(ring.dropped_descriptors == 2 && ring.last_drop_buf1 == 1u << 12);
    assert(!descriptors[3].buf1 && !descriptors[3].info);

    written(1, 2, true);
    descriptors[1].ctrl |= mt::bit(12);
    written(2, 2, true);
    // The synchronous TX-free path peeks the header at slot 1. It must
    // leave slot 2 for the next read if the peeked descriptor is dropped.
    assert(!card.rx_take(ring, frame, false, true) && ring.tail == 2);
    assert(card.rx_take(ring, frame, false, true) && frame == std::vector<uint8_t>({8, 9}));
    assert(ring.trace_descriptors == 0);
    card.enable_tx_free_trace();
    written(3, 3, true);
    descriptors[3].ctrl |= mt::bit(14);
    written(0, 2, true);
    assert(card.rx_take(ring, frame, true) && ring.trace_descriptors == 2);
  }

  static void run_sta() {
    using namespace mt::mt7925;
    Mt7902 card(true);
    auto &tx = card._tx_mcu;
    std::array<mt::Desc, 4> tx_desc{};
    std::array<std::array<uint8_t, 512>, 2> tx_buf{};
    tx.n = static_cast<unsigned>(tx_desc.size());
    tx.desc = {reinterpret_cast<uint8_t *>(tx_desc.data()), 0, sizeof(tx_desc)};
    for (auto &buf : tx_buf) tx.bufs.push_back({buf.data(), 0, buf.size()});
    // The offline proxy reports all ones, which maps to consumer index 3.
    tx.head = 1;
    const uint8_t peer[6] = {2, 1, 2, 3, 4, 5};
    Mt7902::PeerCaps caps{};
    card.start_awdl_sta(1, peer, &caps);
    const uint8_t seq = card._awdl_sta->seq;
    assert(seq && !card.service_awdl_sta() && !card._awdl_sta->sent && tx.head == 1);
    card._seq = seq - 1;
    assert(card.next_mcu_seq() != seq);
    tx.head = 3;
    card._awdl_sta->next_submit = 0;
    assert(!card.service_awdl_sta() && card._awdl_sta->sent && tx.head == 0);
    const auto *cmd = reinterpret_cast<const mt::McuUniTxd *>(tx_buf[1].data());
    assert(cmd->seq == seq && cmd->cid == mt::kMcuUniStaRecUpdate);
    assert(!card.service_awdl_sta() && tx.head == 0);

    std::array<mt::Desc, 4> data_desc{}, event_desc{};
    std::array<std::array<uint8_t, 64>, 4> data_buf{}, event_buf{};
    const auto setup_rx = [](Mt7902::RxRing &ring, auto &desc, auto &buf) {
      ring.n = static_cast<unsigned>(desc.size());
      ring.buf_len = static_cast<unsigned>(buf[0].size());
      ring.desc = {reinterpret_cast<uint8_t *>(desc.data()), 0, sizeof(desc)};
      for (auto &page : buf) ring.bufs.push_back({page.data(), 0, page.size()});
    };
    setup_rx(card._rx_data, data_desc, data_buf);
    setup_rx(card._rx_mcu, event_desc, event_buf);
    unsigned wlan = 0, completions = 0;
    card.set_rx_handler([&](const Mt7902::RxFrame &rx) {
      assert(rx.len == 10);
      ++wlan;
    });
    std::vector<uint8_t> ordinary(42);
    ordinary[0] = 42;
    ordinary[3] = mt::kPktTypeNormal << 3;
    card.dispatch_mcu_wait(ordinary);
    assert(!wlan && card._mcu_deferred.size() == 1);
    card.drain_mcu_deferred();
    assert(wlan == 1 && card._mcu_deferred.empty());

    card._tx_slots.resize(1);
    card._tx_slots[0].in_use = true;
    assert(card.allocate_mt7925_tx_token(0) == 0);
    card.set_tx_status_handler([&](unsigned token, bool acked, unsigned) {
      assert(token == 0 && acked);
      ++completions;
    });
    std::vector<uint8_t> notify = {16, 0, 1, mt::kPktTypeTxrxNotify << 3,
                                   0, 0, 4, 0, 0, 0, 0, 0x40, 0, 0x80, 0xff, 0x3f};
    std::copy(notify.begin(), notify.end(), data_buf[0].begin());
    data_desc[0].ctrl = mt::kDescDmaDone | mt::kDescLastSec0 |
                        (static_cast<uint32_t>(notify.size()) << mt::kDescSdLen0Shift);
    assert(card.poll() == 1 && card._rx_data.tail == 1);
    assert(completions == 1 && !card._tx_slots[0].in_use && !card.service_awdl_sta());

    std::vector<uint8_t> reply(52);
    reply[0] = 52;
    reply[3] = mt::kPktTypeRxEvent << 3;
    reply[32] = 20;
    reply[36] = 1;
    reply[37] = seq;
    reply[44] = kChipConfig;
    card.handle_rx(reply);
    assert(!card.service_awdl_sta());
    reply[44] = mt::kMcuUniStaRecUpdate;
    std::copy(reply.begin(), reply.end(), event_buf[0].begin());
    event_desc[0].ctrl = mt::kDescDmaDone | mt::kDescLastSec0 |
                         (static_cast<uint32_t>(reply.size()) << mt::kDescSdLen0Shift);
    assert(card.poll() == 1 && card._rx_mcu.tail == 1);
    assert(card.service_awdl_sta() == 0 && !card.service_awdl_sta());

    tx.head = 3;
    card.start_awdl_sta(1, peer, nullptr);
    assert(!card.service_awdl_sta() && card._awdl_sta->sent);
    const uint8_t timed_out = card._awdl_sta->seq;
    card._awdl_sta->deadline = 0;
    assert(card.service_awdl_sta() == kStaTimeout);
    card._seq = timed_out - 1;
    assert(card.next_mcu_seq() != timed_out);
    tx.head = 3;
    card.start_awdl_sta(1, peer, nullptr);
    assert(!card.service_awdl_sta() && card._awdl_sta->sent);
    reply[37] = timed_out;
    card.handle_rx(reply);
    assert(!card.service_awdl_sta() && !card._retired_awdl_seq[timed_out]);
    reply[37] = card._awdl_sta->seq;
    reply[48] = 7;
    card.handle_rx(reply);
    assert(card.service_awdl_sta() == 7);

    // A synchronous command can be issued before poll() has posted either
    // ring's consumed descriptors. Both rings must be posted before waiting.
    tx.head = 3;
    card._rx_data.refill_pending = card._rx_mcu.refill_pending = true;
    assert(!card.mcu_send(Mt7902::uni_cmd(mt::kMcuUniStaRecUpdate), nullptr, 0, true, nullptr, 0, false));
    assert(!card._rx_data.refill_pending && !card._rx_mcu.refill_pending);
  }

  static void run_token_reuse() {
    Mt7902 card(true);
    card._tx_slots.resize(3);
    const auto arm = [&](uint16_t slot) {
      card._tx_slots[slot].in_use = true;
      return card.allocate_mt7925_tx_token(slot);
    };
    const auto notify = [&](std::initializer_list<uint16_t> tokens) {
      std::vector<uint32_t> words{
          0, 4u << 16, 1u << 30 // Per-batch header with status 0.
      };
      auto it = tokens.begin();
      while (it != tokens.end()) {
        uint32_t word = *it++;
        word |= uint32_t(it == tokens.end() ? 0x7fffu : *it++) << 15;
        words.push_back(word);
      }
      words[0] = static_cast<uint32_t>(words.size() * sizeof(uint32_t)) |
                 (static_cast<uint32_t>(tokens.size()) << 16) | (mt::kPktTypeTxrxNotify << 27);
      const auto *p = reinterpret_cast<const uint8_t *>(words.data());
      card.handle_rx({p, p + words.size() * sizeof(uint32_t)});
    };
    std::vector<unsigned> completed;
    card.set_tx_status_handler([&](unsigned slot, bool acked, unsigned) {
      assert(acked);
      completed.push_back(slot);
    });
    const auto first = arm(0);
    const auto delayed = arm(1);
    const auto third = arm(2);
    notify({third, first});
    assert((completed == std::vector<unsigned>{2, 0}));
    // DMA slot zero may be used again, but the retired firmware ID may not
    // complete it and an outstanding ID cannot be assigned even at wrap.
    card._next_mt7925_tx_token = delayed;
    const auto reused = arm(0);
    assert(reused != delayed);
    notify({first, delayed});
    assert((completed == std::vector<unsigned>{2, 0, 1}));
    assert(card._tx_slots[0].in_use);
    notify({reused, reused});
    assert((completed == std::vector<unsigned>{2, 0, 1, 0}));
    assert(!card._tx_slots[0].in_use);
  }

};

int main() {
  Mt7925RxTest::run();
  std::puts("PASS: MT7925 RX split frames, descriptor drops, refill, and continued polling");
  Mt7925RxTest::run_token_reuse();
  std::puts("PASS: batched TX-free, duplicate notification and reused DMA slot isolation");
  Mt7925RxTest::run_sta();
  std::puts("PASS: separate STA submission/reply passes, live RX/TX-free, wrong and late replies, timeout and firmware errors");
}

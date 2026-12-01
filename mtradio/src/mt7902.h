// SPDX-License-Identifier: GPL-2.0-only
/* User-mode driver for the MediaTek MT7902 (PCIe, connac2), a port of the
 * parts of Linux mt76/mt7921 (Lorenzo Bianconi, Sean Wang, MediaTek) that a
 * listener/injector needs: register access through the register proxy, the
 * WFDMA rings in AWE pages below 4 GiB, the MCU message channel, and the ROM
 * patch and RAM firmware download. No interrupts: the rings are polled. */
#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "dma.h"
#include "mt_regs.h"
#include "proxy.h"

class Mt7902 {
public:
  using Logger = std::function<void(const std::string &)>;

  explicit Mt7902(bool probe_mt7925 = false) : _probe_mt7925(probe_mt7925) {}
  ~Mt7902();
  Mt7902(const Mt7902 &) = delete;
  Mt7902 &operator=(const Mt7902 &) = delete;

  void set_logger(Logger log) { _log = std::move(log); }

  /* Steps of open(), each usable on its own by the probe. */
  bool attach(std::string &error);          /* register proxy, ownership, chip id */
  bool reset_and_dma(std::string &error);   /* WFSYS reset, rings, DMA on */
  bool load_firmware(const std::string &firmware_dir, std::string &error);
  bool query_capabilities(std::string &error); /* MAC address from the firmware */
  bool open(const std::string &firmware_dir, std::string &error);
  void close();

  uint16_t chip_id() const { return _chip; }
  bool is_mt7925() const { return _probe_mt7925; }
  uint8_t chip_rev() const { return _rev; }
  const uint8_t *mac_address() const { return _mac; }
  const std::string &firmware_version() const { return _fw_version; }

  /* Registers by chip bus address (translated as mt7921's __mt7921_reg_addr). */
  uint32_t rr(uint32_t addr);
  void wr(uint32_t addr, uint32_t value);
  uint32_t rmw(uint32_t addr, uint32_t mask, uint32_t value);
  void set(uint32_t addr, uint32_t bits) { rmw(addr, 0, bits); }
  void clear(uint32_t addr, uint32_t bits) { rmw(addr, bits, 0); }
  bool poll(uint32_t addr, uint32_t mask, uint32_t value, unsigned timeout_ms);
  uint32_t l1_rr(uint32_t addr);
  void l1_wr(uint32_t addr, uint32_t value);

  /* An MCU command. `cid` with `ext_cid` 0 and `ce` false is a plain command.
   * With `wait`, returns the firmware's answer (its RXD header first) in
   * `answer`. Returns false on a full ring or no answer in time. */
  struct Command {
    uint8_t cid = 0;
    uint8_t ext_cid = 0;
    bool ce = false;
    bool query = false;
    bool uni = false; /* connac2 unified command: cid is the 16-bit UNI id */
    bool wait_nic_capability = false; /* MT7925 CHIP_CONFIG/NIC_CAPA returns a separate data event. */
  };
  static Command ext_cmd(uint8_t id) {
    Command c;
    c.cid = mt::kMcuCmdExtCid;
    c.ext_cid = id;
    return c;
  }
  static Command ce_cmd(uint8_t id) {
    Command c;
    c.cid = id;
    c.ce = true;
    return c;
  }
  static Command uni_cmd(uint8_t id) {
    Command c;
    c.cid = id;
    c.uni = true;
    return c;
  }

  /* ---- Radio (mt7921_radio.cpp): a listener and injector for AWDL ---- */
  struct RxFrame {
    const uint8_t *data; /* 802.11 header first, no FCS */
    size_t len;
    int8_t dbm;
    uint8_t channel;
  };
  using RxHandler = std::function<void(const RxFrame &)>;
  using TxStatusHandler = std::function<void(unsigned token, bool acked, unsigned tries)>;
  void set_rx_handler(RxHandler h) { _on_rx = std::move(h); }
  void set_tx_status_handler(TxStatusHandler h) { _on_tx_status = std::move(h); }

  /* After open(): EEPROM from efuse, MAC on, channel domain, interface,
   * sniffer on `channel`. `country` is two letters. */
  bool radio_start(uint8_t channel, uint8_t width_mhz, const std::string &country, std::string &error);
  bool set_channel(uint8_t channel, uint8_t width_mhz);
  /* How set_channel moves (the station's time sharing pays it twice an
   * entry): the sniffer's own channel too, and whether to wait for the
   * firmware's answers. Microseconds of the last move's steps: RF channel
   * switch, sniffer, MAC timing. */
  bool move_sniffer = true, move_wait = true;
  /* How long a move waits for the firmware's answer: now and then it takes
   * a third of a second, longer than a router lets a station be away. */
  unsigned move_timeout_ms = 3000;
  bool he80 = false;
  uint64_t last_move_us[3] = {};
  /* The address the card acknowledges unicast frames for, and the BSSID of
   * its (ad-hoc) interface. */
  bool set_identity(const uint8_t own[6], const uint8_t bssid[6]);
  /* A second own address, for the Wi-Fi station (own MAC 1, BSS 1): the
   * MAC acknowledges unicast frames to it too. `bssid` is the AP's. */
  bool set_station_identity(const uint8_t addr[6], const uint8_t bssid[6]);
  void clear_station_identity();
  static constexpr uint8_t kStationOmac = 1;
  /* Queues one 802.11 frame (no FCS) at `rate` (TXD rate value, see
   * tx_rate_*), from own MAC `omac`. Returns its token (named again in the
   * TX status), or -1 when every TX slot is still out or the ring is full. */
  int transmit(const uint8_t *frame, size_t len, uint16_t rate, uint8_t omac = 0, unsigned attempts = 15);
  /* Test knobs for transmit(): -1 keeps the default. */
  int force_no_ack = -1, force_altx = -1, force_bw = -1;
  unsigned tx_slots_free() const { return static_cast<unsigned>(_tx_free_slots.size()); }
  void set_tx_batch(bool on) {
    _tx_batch = on;
    if (!on) flush_tx();
  }
  void flush_tx();
  /* Drains the RX rings and the firmware's TX-done reports. Returns frames handled. */
  unsigned poll();
  uint8_t channel() const { return _channel; }
  uint8_t width_mhz() const { return _width; }
  /* Diagnostics: RX packets by RXD type, and the data TX ring's indices. */
  uint64_t rx_types[32] = {};
  std::string tx_ring_state();
  void enable_tx_free_trace() { _trace_tx_free = true; }
  uint64_t trace_rx_data_descriptors() const { return _rx_data.trace_descriptors; }
  uint64_t trace_rx_mcu_descriptors() const { return _rx_mcu.trace_descriptors; }
  void note_relay_completion() { _trace_relay_us = trace_clock_us(); }
  std::string tx_free_trace();
  std::string take_late_tx_free_trace();
  uint32_t rx_filter_reg() { return rr(0x820e5000); /* MT_WF_RFCR(0) */ }

  /* ---- Peer stations (mt7902_sta.cpp): firmware rate control and A-MPDU ---- */
  struct PeerCaps {
    uint16_t ht_cap = 0x01ef;    /* LDPC, 40 MHz, SGI 20/40, RX STBC */
    uint8_t ampdu_params = 0x03; /* 64 KiB A-MPDU, no spacing rule */
    uint8_t rx_mcs[2] = {0xff, 0xff};
    bool vht = true;
    uint32_t vht_cap = 0x038001b2; /* MPDU 11454, RX LDPC, SGI80, TX/RX STBC, A-MPDU exp 7 */
    uint16_t vht_mcs = 0xfffa;   /* MCS 0-9 on two streams */
    uint8_t bw = 2;              /* IEEE80211_STA_RX_BW_80 */
    uint8_t nss = 2;
  };
  static constexpr uint8_t kFirstPeerWcid = 1, kLastPeerWcid = 8;
  /* The Wi-Fi station's access point, under own MAC 1 (mt_station.h). */
  static constexpr uint8_t kApWcid = 9;
  /* How long STA record commands wait for the firmware's answer. */
  unsigned sta_cmd_timeout_ms = 3000;
  int64_t last_awdl_sta_result() const { return _last_awdl_sta_result; }
  /* `omac`: the own MAC (and BSS) the peer talks to: 0 for AWDL. */
  bool sta_add(uint8_t wcid, const uint8_t peer[6], const PeerCaps &caps, uint8_t omac = 0);
  bool sta_remove(uint8_t wcid, const uint8_t peer[6], uint8_t omac = 0);
  void start_awdl_sta(uint8_t wcid, const uint8_t peer[6], const PeerCaps *add);
  std::optional<int64_t> service_awdl_sta();
  bool sta_ba(uint8_t wcid, const uint8_t peer[6], uint8_t tid, uint16_t ssn, uint16_t win, bool tx, bool enable,
              uint8_t omac = 0, bool amsdu = false);
  /* A QoS data frame to a peer station: the firmware's rate, Block Ack
   * allowed when `allow_ba`, the frame's own sequence number kept. Token or -1. */
  int transmit_sta(const uint8_t *frame, size_t len, uint8_t wcid, uint8_t omac = 0, bool allow_ba = true,
                   unsigned attempts = 15);

  static uint16_t tx_rate_ofdm(unsigned mbps);
  static uint16_t tx_rate_cck(unsigned mbps_x2);
  static uint16_t tx_rate_ht(unsigned mcs);
  static uint16_t tx_rate_vht(unsigned mcs, unsigned nss = 1);
  bool mcu_send(const Command &cmd, const void *data, size_t len, bool wait,
                std::vector<uint8_t> *answer = nullptr, unsigned timeout_ms = 3000, bool log_timeout = true,
                int64_t *uni_result = nullptr);

  /* Frames and events the firmware sent that no command waited for. */
  using EventHandler = std::function<void(const uint8_t *data, size_t len)>;
  void set_event_handler(EventHandler h) { _on_event = std::move(h); }
  /* Takes what the MCU ring holds and hands it to the event handler. */
  void poll_events();

private:
  friend struct Mt7925RxTest;
  struct TxFreeTrace {
    uint64_t serial = 0;
    uint64_t queued_us = 0, submitted_us = 0, dma_seen_us = 0;
    unsigned wcid = 0, tid = 0;
    int seq = -1;
  };
  struct RxWriteback {
    uint32_t ctrl = 0, buf1 = 0, info = 0;
  };
  struct TxFreeEvent {
    TxFreeTrace tx;
    unsigned token;
    uint32_t header0, header1, word, status;
    bool parsed, valid, callback, relay_accounted;
    unsigned rx_ring, rx_desc;
    uint64_t visible_us, read_us, parse_us, released_us, relay_us;
    bool mcu_wait;
    RxWriteback writeback;
  };
  bool _trace_tx_free = false;
  uint64_t _trace_relay_us = 0;
  uint64_t _trace_tx_serial = 0, _trace_tx_total = 0;
  uint64_t _trace_published = 0, _trace_last_sample_us = 0;
  unsigned _trace_published_head = 0;
  std::array<unsigned, 256> _trace_tx_descriptors{};
  std::array<TxFreeTrace, 256> _trace_tx_pending{};
  std::array<TxFreeEvent, 64> _trace_tx_recent{};
  std::array<TxFreeEvent, 64> _trace_tx_late{};
  uint64_t _trace_late_total = 0, _trace_late_read = 0;
  static void append_tx_free_event(std::string &trace, const TxFreeEvent &event);
  static uint64_t trace_clock_us();
  void trace_tx_published();
  void sample_tx_free_rings(uint64_t now);
  struct TxFreePoll {
    uint64_t at_us, gap_us, duration_us;
    unsigned data_frames, event_frames;
  };
  uint64_t _trace_poll_start = 0, _trace_poll_total = 0, _trace_slow_polls = 0;
  uint64_t _trace_max_gap_us = 0, _trace_max_poll_us = 0;
  std::array<TxFreePoll, 32> _trace_poll_recent{};
  std::array<TxFreePoll, 32> _trace_poll_slow{};
  struct TxFreeRingSample {
    uint64_t at_us;
    unsigned tx_cpu, tx_dma, data_cpu, data_dma, data_tail, event_cpu, event_dma, event_tail;
    bool data_ready, event_ready;
    RxWriteback data_head{}, event_head{};
  };
  uint64_t _trace_ring_samples = 0, _trace_last_ring_sample_us = 0;
  std::array<TxFreeRingSample, 128> _trace_ring_recent{};
  uint64_t _trace_visible_us = 0, _trace_read_us = 0;
  unsigned _trace_rx_ring = 0, _trace_rx_desc = 0;
  bool _trace_rx_mcu_wait = false;
  RxWriteback _trace_rx_writeback{};
  void trace_tx_free(unsigned token, uint32_t header0, uint32_t header1, uint32_t word,
                     uint32_t status, bool parsed, bool valid, bool callback,
                     uint64_t parse_us, uint64_t released_us = 0);

  struct TxRing {
    unsigned hw = 0;
    unsigned n = 0;
    unsigned head = 0;
    DmaBuf desc;
    std::vector<DmaBuf> bufs; /* slot s uses bufs[s % bufs.size()] */
  };
  struct RxRing {
    unsigned hw = 0;
    unsigned n = 0;
    unsigned tail = 0; /* next descriptor the card fills */
    uint32_t buf_len = 0;
    DmaBuf desc;
    std::vector<DmaBuf> bufs; /* one per descriptor */
    // MT7925 can expose the first segment before the rest of the frame.
    std::vector<uint8_t> partial;
    bool discard_partial = false;
    bool refill_pending = false;
    uint64_t dropped_descriptors = 0;
    uint64_t trace_descriptors = 0;
    uint32_t last_drop_ctrl = 0, last_drop_buf1 = 0, last_drop_info = 0;
    std::array<uint64_t, 256> trace_visible{};
    uint64_t partial_visible_us = 0, partial_read_us = 0;
    unsigned partial_desc = 0;
    RxWriteback partial_writeback{};
  };

  uint32_t reg_addr(uint32_t addr);
  uint32_t map_l1(uint32_t addr);
  void log(const std::string &line) const;

  bool alloc_tx(TxRing &r, unsigned hw, unsigned n, unsigned nbufs, std::string &error);
  bool alloc_rx(RxRing &r, unsigned hw, unsigned n, uint32_t buf_len, std::string &error);
  void poll_data_tx_free();
  void reset_tx(TxRing &r);
  void reset_rx(RxRing &r);
  bool dma_disable(bool force);
  void dma_enable();
  /* Queues one buffer on a TX ring and rings the doorbell. */
  bool tx_raw(TxRing &r, const void *data, size_t len, unsigned timeout_ms = 1000);
  bool try_tx_raw(TxRing &r, const void *data, size_t len, uint64_t *publish_at = nullptr);
  /* One complete frame from an RX ring (segments joined), or false if none. */
  bool rx_take(RxRing &r, std::vector<uint8_t> &out, bool defer_refill = false, bool mcu_wait = false);
  void flush_rx(RxRing &r);

  bool send_patch(const std::vector<uint8_t> &fw, std::string &error);
  bool send_ram(const std::vector<uint8_t> &fw, std::string &error);
  bool init_download(uint32_t addr, uint32_t len, uint32_t mode);
  bool send_scatter(const uint8_t *data, size_t len);
  int patch_sem(bool get);
  bool reset_wfsys();
  size_t mcu_rx_header_size() const;
  std::vector<uint8_t> mcu_message(const Command &cmd, const void *data, size_t len, uint8_t seq) const;
  uint8_t next_mcu_seq();
  bool awdl_sta_reply(const std::vector<uint8_t> &frame);
  void dispatch_mcu_wait(std::vector<uint8_t> &frame);
  void drain_mcu_deferred();
  const char *chip_name() const { return _probe_mt7925 ? "mt7925" : "mt7902"; }

  /* The pool outlives the proxy handle: closing the handle runs the close ops
   * that stop the card's DMA, and only then are its pages given back. */
  DmaPool _pool;
  RegProxy _proxy;
  const bool _probe_mt7925 = false;
  bool _owned = false;
  Logger _log;
  EventHandler _on_event;
  uint32_t _l1_base = 0xffffffff; /* last L1 window programmed */
  uint16_t _chip = 0;
  uint8_t _rev = 0;
  uint8_t _seq = 0;
  uint8_t _mac[6] = {};
  std::string _fw_version;
  bool _dma_on = false;
  bool _tx_batch = false, _tx_dirty = false;

  TxRing _tx_data, _tx_mcu, _tx_fwdl;
  RxRing _rx_mcu, _rx_data;

  /* Radio state */
  bool start_mt7925_radio(const std::string &country, std::string &error);
  bool set_rx_filter_mt7925();
  bool set_bss_qos_mt7925(uint8_t bss_idx);
  bool set_edca_mt7925(uint8_t bss_idx);
  bool sta_add_mt7925(uint8_t wcid, const uint8_t peer[6], const PeerCaps &caps, uint8_t omac,
                     bool deferred = false);
  bool sta_rec_mt7925(uint8_t omac, const void *data, size_t size, const char *op);
  void prepare_awdl_sta(const void *data, size_t size);
  int64_t _last_awdl_sta_result = 0;
  bool sta_remove_mt7925(uint8_t wcid, const uint8_t peer[6], uint8_t omac, bool deferred = false);
  bool sta_ba_mt7925(uint8_t wcid, uint8_t tid, uint16_t ssn, uint16_t win, bool tx, bool enable, uint8_t omac,
                     bool amsdu);
  int transmit_sta_mt7925(const uint8_t *frame, size_t len, uint8_t wcid, uint8_t omac, bool allow_ba,
                          unsigned attempts);
  int transmit_mt7925(const uint8_t *frame, size_t len, uint16_t rate, uint32_t queue, uint8_t omac,
                      unsigned attempts);
  void handle_mt7925_rx(const std::vector<uint8_t> &buf);
  void handle_rx(const std::vector<uint8_t> &buf);
  void handle_tx_free(const uint8_t *data, size_t len);
  bool add_interface(bool enable);
  bool add_omac(uint8_t omac, const uint8_t addr[6], const uint8_t bssid[6], bool enable);
  bool sniffer(bool enable);
  bool sniffer_config(bool wait = true);
  bool channel_switch(uint8_t ext_cmd_id, bool wait = true);
  void set_timing(); /* mt792x_mac_set_timeing */
  /* Copies the frame into a free TX slot and queues it with this TXD. */
  int queue_frame(const uint8_t *frame, size_t len, uint32_t txd[8]);
  struct TxSlot {
    DmaBuf page; /* TXD + TXP at 0, the frame at kTxFrameOffset */
    bool in_use = false;
  };
  std::vector<TxSlot> _tx_slots;
  std::vector<uint16_t> _tx_free_slots;
  // mt76 uses 8192 MT7925 IDs. Rotate wire tokens independently of DMA slots,
  // and keep every live mapping until its real TX-free arrives.
  uint16_t allocate_mt7925_tx_token(uint16_t slot);
  std::array<uint16_t, 8192> _mt7925_token_slots{}; // DMA slot plus one, zero is unused.
  uint16_t _next_mt7925_tx_token = 0;
  RxHandler _on_rx;
  TxStatusHandler _on_tx_status;
  uint8_t _channel = 0, _width = 20;
  uint8_t _own[6] = {}, _bssid[6] = {};
  bool _iface_up = false;
  uint8_t _sta_addr[6] = {}, _sta_bssid[6] = {};
  bool _sta_iface_up = false;
  std::vector<uint8_t> _rx_scratch;
  std::vector<uint8_t> _rx_unpad;
  std::deque<std::vector<uint8_t>> _mcu_deferred;
  uint64_t _mcu_deferred_drops = 0;
  struct StaMcuTiming {
    uint64_t start = 0, publish_at = 0, submitted = 0, reply = 0, submit_us = 0, rx_us = 0, match_us = 0;
    uint64_t callback_us = 0, reg_us = 0, reg_max_us = 0, idle_us = 0;
    unsigned tx_tries = 0, rx_tries = 0, waits = 0, unmatched = 0, regs = 0;
    void reg(uint64_t elapsed);
  };
  struct PendingAwdlSta {
    std::vector<uint8_t> msg;
    uint8_t seq = 0, wcid = 0;
    bool add = false;
    uint64_t deadline = 0, next_submit = 0;
    uint64_t sent = 0;
    std::optional<int64_t> result;
    StaMcuTiming timing;
  };
  std::optional<PendingAwdlSta> _awdl_sta;
  std::array<uint64_t, 16> _retired_awdl_seq{};
  bool _awdl_seq_reserved = false;
  StaMcuTiming *_mcu_timing = nullptr;
  uint64_t _rx_sync_sta_generation = 0;
  void log_sta_mcu(const StaMcuTiming &timing, const char *mode, const char *op,
                   unsigned wcid, unsigned seq, int64_t result);
};

// SPDX-License-Identifier: GPL-2.0-only
// RTL8852AE PHY initialization: runtime ELM tables, AX direct RF writes,
// BB reset/sethw, NCTL preinit+table, reference TX power and PHY-cap trims.
#pragma once

#include "rtw89_stage.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

class Rtw89Proxy;

namespace rtw89 {
struct FirmwareImage;
}

namespace rtw89::ax {

struct PhycapFields;
class Rtw8852aDma;

// Optional bisect checkpoints for hardware bring-up.  They are intentionally
// success-returning prefixes: the probe cleans up normally after reaching one.
enum class PhyStopAfter {
  None,
  ResetBbRf,
  BbTable,
  TxpwrUnit,
  BbReset,
  RfPathA,
};

class Rtw8852aPhy {
 public:
  // trims comes from early read_efuse() -> state.phycap_fields.  first_h2c_seq
  // is the next firmware-session-wide generic H2C sequence number: the probe's
  // MAC stage consumed seq 0 (set_ofld) and seq 1 (optional default CMAC), so
  // it passes 2.  RF table pages continue that one sequence.
  // xtal_cap is state.efuse.xtal_k (Linux efuse->xtal_cap, 7-bit crystal
  // trim); the default retains compatibility for unit/runtime callers.
  Rtw8852aPhy(Rtw89Proxy& proxy, Rtw8852aDma& dma, std::uint8_t cv,
              const PhycapFields& trims, std::uint8_t first_h2c_seq,
              std::uint8_t xtal_cap = 0x4a);
  ~Rtw8852aPhy();
  Rtw8852aPhy(const Rtw8852aPhy&) = delete;
  Rtw8852aPhy& operator=(const Rtw8852aPhy&) = delete;

  // Runs the PHY part of rtw89_core_start for RTL8852A/RFE/CV selected by
  // parse_elm: reset_bb_rf -> BB ELM -> init_txpwr_unit -> bb_reset -> RF ELM
  // direct writes + RF_REG OUTSRC H2C pages -> bb_sethw -> preinit_rf_nctl_ax
  // + NCTL ELM -> set_txpwr_ref -> power_trim.  RFK/channel/DM algorithms are
  // deliberately not part of this milestone.
  bool init(const rtw89::FirmwareImage& image, std::uint8_t rfe_type,
            std::string& error,
            const std::function<void(const std::string&)>& log,
            PhyStopAfter stop_after = PhyStopAfter::None);

  // Direct AX RF window helpers, left public for the next RFK/channel stage.
  // address is 8-bit RF register, mask/data are 20-bit aligned/field values as
  // in Linux rtw89_write_rf.  Writes do RMW + the required 1 us delay.
  bool read_rf_register(std::uint8_t path, std::uint32_t address,
                        std::uint32_t& value, std::string& error) const;
  bool write_rf_register(std::uint8_t path, std::uint32_t address,
                         std::uint32_t mask, std::uint32_t data,
                         std::string& error);

  // M5/M3 channel tune for 2.4 GHz 20 MHz (channels 1..14) and 5 GHz 20 MHz
  // (Linux AX 8852A legal non-UNII-4 set: 36..64, 100..144, 149..165 step 4),
  // following rtw8852a_set_channel_mac/bb and enter/exit helpers. Both bands
  // apply their static Worldwide default 20MHz TXPWR tables (M4 adds 5G20).
  // RX/TX gating and full RFK channel sequencing are owned by Rtw8852aDevice.
  bool set_channel(rtw89::Band band, std::uint8_t channel,
                   std::uint8_t width_mhz, std::string& error);

  // Accept-all monitor receive policy: AX RX_FLTR_OPT sniffer+group addresses,
  // management/control/data to host, clear HDR_RX_STOP, enable PPDU status
  // reporting to host.  enable=false restores DEFAULT_AX_RX_FLTR.
  bool configure_monitor_rx(bool enable, std::string& error);

  [[nodiscard]] std::string describe_status() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
  bool initialized_ = false;
};

} // namespace rtw89::ax

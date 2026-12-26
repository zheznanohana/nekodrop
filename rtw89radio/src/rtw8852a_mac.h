// SPDX-License-Identifier: GPL-2.0-only
// RTL8852AE P4: AX MAC initialization after WCPU firmware is running.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

class Rtw89Proxy;

namespace rtw89::ax {

class Rtw8852aDma;

class Rtw8852aMac {
 public:
  Rtw8852aMac(Rtw89Proxy& proxy, Rtw8852aDma& dma, std::uint8_t cv);
  ~Rtw8852aMac();
  Rtw8852aMac(const Rtw8852aMac&) = delete;
  Rtw8852aMac& operator=(const Rtw8852aMac&) = delete;

  // The post-firmware part of rtw89_mac_init for RTL8852A/MAC0/SCC:
  // enable_bb_rf -> sys_init_ax -> trx_init_ax -> pci mac_post_init_ax ->
  // send_all_early_h2c -> set_ofld_cfg.  No PHY/RFK/channel programming.
  bool init(std::string& error,
            const std::function<void(const std::string&)>& log);

  // Optional post-start firmware-table readiness exchange (H2C done ACK):
  // the AX-generic 68-byte default CMAC table for MACID 0.  Linux 8852A's
  // h2c_default_dmac_tbl op is NULL, so no default DMAC H2C is invented.
  bool send_default_tables(std::string& error,
                           const std::function<void(const std::string&)>& log);

  // Compact readback of the enable/IMR/channel/HFC state for diagnostics.
  [[nodiscard]] std::string describe_status() const;

  // Pure byte-vector builder, exposed for offline checks.  Linux AX old table:
  // fw.c:4049-4097 H2C_CMC_TBL_LEN=68, CTRL_INFO_MACID[6:0], OP bit7,
  // MGQ_RPT_EN dword1 bit21, TX_PWR_MODE dword5 bits11:9, N TX/RX paths and
  // mask shadow in dword6/14, DOPPLER/TXPWR_TOL in dword7/15.
  [[nodiscard]] static std::array<std::uint8_t, 68>
  build_default_cmac_table(std::uint8_t mac_id,
                           bool tx_rpt_enabled = false) noexcept;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
  bool initialized_ = false;
};

} // namespace rtw89::ax

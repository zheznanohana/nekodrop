// SPDX-License-Identifier: GPL-2.0-only
// RTL8852AE (10EC:8852) hardware probe: M1 identity/CV or power-on -> eFuse ->
// power-off; M2 adds fw (AX DMA -> FWDL -> WCPU ready), M3/P4 adds mac
// (AX MAC initialization and firmware H2C/ACK checks), M4 adds phy (runtime
// BB/RF/NCTL ELM, RF firmware pages, reset/NCTL/TX-power reference).  Hardware
// sequences live in the rtw8852a_* modules; this file owns the command line,
// logging and failure-safe cleanup.
#include "rtw89_proxy.h"
#include "rtw8852a_early.h"
#include "rtw8852a_coex.h"
#include "rtw8852a_dma.h"
#include "rtw8852a_mac.h"
#include "rtw8852a_phy.h"
#include "rtw8852a_rx.h"
#include "rtw8852a_rfk.h"
#include "rtw8852a_tx.h"
#include "rtw89_fw.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <cctype>
#include <iomanip>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <string_view>

namespace {

constexpr std::uint16_t kVendor = 0x10EC;
constexpr std::uint16_t kDevice = 0x8852;
constexpr auto kUsage =
    "usage: rtw8852aprobe <id|efuse|fw|mac|phy> [--log FILE]\n"
    "       rtw8852aprobe <fw|mac|phy> [--fw-dir DIR] [--log FILE]\n"
    "       rtw8852aprobe phy [--phy-stop-after reset|bb|txpwr|bbreset|rfa]\n"
    "       rtw8852aprobe rx [--ch 6|36..64|100..144|149..165] [--width 20] [--sec 10] [--fw-dir DIR] [--log FILE]\n"
    "                        (5GHz 20MHz RX/TX supported; band inferred from channel: 1..14=2.4G, others=5G)\n"
    "       rtw8852aprobe tx [--broadcast [--ssid NAME]] [--ch 6] [--width 20] [--count 1]\n"
    "                        [--rate 6] [--country CC] [--mac 02:..:..:..:..:..] [--fw-dir DIR] [--log FILE]\n"
    "       rtw8852aprobe tx --qos-null --bssid <AP MAC> [--mac 02:..:..:..:..:..] [--ch 6]\n"
    "                        [--width 20] [--count 1] [--rate 6] [--country CC] [--fw-dir DIR] [--log FILE]\n"
    "       TX debug overrides (default profile = coex safe mask 0x7ef [all except CCA_CFG] + grant-diag wonly):\n"
    "                        [--coex-minimal MASK]          explicit 0..0x7ff overrides default 0x7ef (0=no writes)\n"
    "                        [--grant-diag scoreboard|wonly|none]  explicit grant diag; none disables default wonly\n"
    "                        [--no-coex]                   skip coex; also skips default wonly unless --grant-diag explicit\n"
    "       rtw8852aprobe loopback [--allow-no-echo] [--ch 6] [--width 20] [--count 1] [--rate 6]\n"
    "                               [--country CC] [--mac 02:..:..:..:..:..] [--fw-dir DIR] [--log FILE]\n";

std::string hex4(std::uint16_t value) {
    char text[5]{};
    std::snprintf(text, sizeof(text), "%04x", static_cast<unsigned>(value));
    return text;
}

std::string hex8(std::uint32_t value) {
    char text[9]{};
    std::snprintf(text, sizeof(text), "%08x", static_cast<unsigned>(value));
    return text;
}

void append_identity(const Rtw89Proxy& proxy, const rtw89::ax::Logger& log) {
    const std::string line =
        "rtw8852a: PCI " + hex4(proxy.vendor()) + ":" + hex4(proxy.device()) +
        " subsystem " + hex8(proxy.subsystem_id()) +
        " BAR len " + std::to_string(proxy.bar_len()) + " bytes (0x" +
        hex8(proxy.bar_len()) + ")";
    log(line);
}

// Opens the only supported vendor (Realtek), reports what the proxy actually
// holds, then requires RTL8852AE.  The full subsystem is logged for the bench
// record but is deliberately not a match condition here.
bool open_rtl8852ae(Rtw89Proxy& proxy, const rtw89::ax::Logger& log, std::string& error) {
    std::string open_error;
    if (!proxy.open_any(open_error)) {
        error = "cannot open a Realtek register-proxy interface: " + open_error;
        return false;
    }
    append_identity(proxy, log);
    if (proxy.vendor() != kVendor || proxy.device() != kDevice) {
        error = "register proxy holds " + hex4(proxy.vendor()) + ":" + hex4(proxy.device()) +
                ", expected 10ec:8852";
        return false;
    }
    return true;
}

int run_id(const rtw89::ax::Logger& log) {
    Rtw89Proxy proxy;
    rtw89::ax::EarlyState state;
    std::string error;
    if (!open_rtl8852ae(proxy, log, error) ||
        !rtw89::ax::read_chip_ver(proxy, state, error, log)) {
        log("rtw8852a: " + error);
        log("RESULT failed after id: " + error);
        return 1;
    }
    log("rtw8852a: CV " + std::string(rtw89::ax::cv_name(state.cv)) + " (" +
         std::to_string(static_cast<unsigned>(state.cv)) + ")");
    log("RESULT ok: reached id");
    return 0;
}

int run_efuse(const rtw89::ax::Logger& log) {
    Rtw89Proxy proxy;
    std::string error;
    if (!open_rtl8852ae(proxy, log, error)) {
        log("rtw8852a: " + error);
        log("RESULT failed: " + error);
        return 1;
    }

    rtw89::ax::EarlyState state;
    std::string failure;
    bool ok = rtw89::ax::probe_chip(proxy, state, failure, log);
    if (!ok) {
        // probe_chip already powers off after a successful power-on, including
        // when read_efuse fails.  It returns before that cleanup if power-on
        // itself fails (and leaves powered=true if its power-off failed), so
        // the probe makes one unconditional safety attempt on every failure.
        log("rtw8852a: probe failed: " + failure + "; ensuring power-off");
        std::string cleanup_error;
        if (rtw89::ax::power_off(proxy, state, cleanup_error, log)) {
            log("rtw8852a: safety power_off complete");
        } else {
            log("rtw8852a: safety power_off failed: " + cleanup_error);
            failure += "; safety power_off failed: " + cleanup_error;
        }
    }

    log(rtw89::ax::describe(state));
    if (!ok) {
        log("RESULT failed: " + failure);
        return 1;
    }
    log("RESULT ok: reached efuse");
    return 0;
}

int hex_digit_wide(wchar_t c) {
    if (c >= L'0' && c <= L'9') return static_cast<int>(c - L'0');
    if (c >= L'a' && c <= L'f') return static_cast<int>(c - L'a') + 10;
    if (c >= L'A' && c <= L'F') return static_cast<int>(c - L'A') + 10;
    return -1;
}

bool parse_mac_wide(const wchar_t* text, rtw89::ax::Rtw8852aMacAddress& mac) {
    const std::wstring_view view(text);
    if (view.size() != 17) return false;
    for (std::size_t i = 0; i < 6; ++i) {
        const int hi = hex_digit_wide(view[i * 3]);
        const int lo = hex_digit_wide(view[i * 3 + 1]);
        if (hi < 0 || lo < 0) return false;
        if (i != 5 && view[i * 3 + 2] != L':') return false;
        mac[i] = static_cast<std::uint8_t>((hi << 4) | lo);
    }
    return true;
}

bool parse_country_wide(const wchar_t* text, std::string& country) {
    const std::wstring_view view(text);
    if (view.size() != 2) return false;
    country.clear();
    for (wchar_t c : view) {
        if (c < 0x20 || c > 0x7e) return false;
        country.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
    }
    return true;
}

bool parse_ascii_string_wide(const wchar_t* text, std::string& out, std::size_t max_len) {
    const std::wstring_view view(text);
    if (view.size() > max_len) return false;
    out.clear();
    for (wchar_t c : view) {
        if (c < 0x20 || c > 0x7e) return false;
        out.push_back(static_cast<char>(c));
    }
    return true;
}

const char* mgmt_subtype_name(unsigned subtype) {
    switch (subtype) {
        case 0: return "assoc-req";
        case 1: return "assoc-resp";
        case 2: return "reassoc-req";
        case 3: return "reassoc-resp";
        case 4: return "probe-req";
        case 5: return "probe-resp";
        case 8: return "beacon";
        case 10: return "disassoc";
        case 11: return "auth";
        case 12: return "deauth";
        case 13: return "action";
        case 14: return "action-noack";
        default: return "mgmt-other";
    }
}

void append_failure(std::string& failure, const std::string& text) {
    if (!failure.empty()) failure += "; ";
    failure += text;
}

int run_fw(const std::filesystem::path& firmware_directory, const rtw89::ax::Logger& log) {
    Rtw89Proxy proxy;
    rtw89::ax::EarlyState state;
    std::unique_ptr<rtw89::ax::Rtw8852aDma> dma;
    std::string error;
    std::string failure;
    bool operation_ok = false;
    bool power_attempted = false;
    if (!open_rtl8852ae(proxy, log, error)) {
        log("rtw8852a: " + error);
        proxy.close();
        log("RESULT failed: " + error);
        return 1;
    }
    if (!rtw89::ax::read_chip_ver(proxy, state, error, log)) {
        failure = "chip version: " + error;
    } else {
        dma = std::make_unique<rtw89::ax::Rtw8852aDma>(proxy);
        power_attempted = true;
        if (!rtw89::ax::power_on(proxy, state, error, log)) {
            failure = "power_on: " + error;
        } else {
            if (!dma->init(state.cv, error, log)) {
                failure = "DMA init: " + error;
            } else if (!dma->load_and_start(firmware_directory, error, log)) {
                failure = "firmware download/start: " + error;
            } else {
                operation_ok = true;
            }
        }
    }

    if (!operation_ok && dma) {
        log("rtw8852a: firmware path failed; capturing register snapshot before cleanup");
        log(dma->describe_status());
    }

    // Cleanup runs for success and failure alike.  DMA is stopped while the
    // card is still powered, then the WCPU/eFuse power-off sequence runs, and
    // finally the proxy handle is closed (close ops remain armed if stop failed).
    if (dma) {
        std::string dma_error;
        if (!dma->stop(dma_error, log)) {
            log("rtw8852a: DMA stop failed: " + dma_error);
            if (operation_ok) failure.clear();
            append_failure(failure, "DMA stop: " + dma_error);
            operation_ok = false;
        }
    }
    if (power_attempted) {
        std::string power_error;
        if (!rtw89::ax::power_off(proxy, state, power_error, log)) {
            log("rtw8852a: power_off failed: " + power_error);
            if (operation_ok) failure.clear();
            append_failure(failure, "power_off: " + power_error);
            operation_ok = false;
        } else {
            log("rtw8852a: power_off complete");
        }
    }
    proxy.close();

    if (!operation_ok) {
        if (failure.empty()) failure = "unknown firmware probe failure";
        log("RESULT failed: " + failure);
        return 1;
    }
    log("RESULT ok: reached fw");
    return 0;
}

int run_mac(const std::filesystem::path& firmware_directory, const rtw89::ax::Logger& log) {
    Rtw89Proxy proxy;
    rtw89::ax::EarlyState state;
    std::unique_ptr<rtw89::ax::Rtw8852aDma> dma;
    std::unique_ptr<rtw89::ax::Rtw8852aMac> mac;
    std::string error;
    std::string failure;
    bool operation_ok = false;
    bool power_attempted = false;

    if (!open_rtl8852ae(proxy, log, error)) {
        log("rtw8852a: " + error);
        proxy.close();
        log("RESULT failed: " + error);
        return 1;
    }
    if (!rtw89::ax::read_chip_ver(proxy, state, error, log)) {
        failure = "chip version: " + error;
    } else {
        dma = std::make_unique<rtw89::ax::Rtw8852aDma>(proxy);
        power_attempted = true;
        if (!rtw89::ax::power_on(proxy, state, error, log)) {
            failure = "power_on: " + error;
        } else if (!dma->init(state.cv, error, log)) {
            failure = "DMA init: " + error;
        } else if (!dma->load_and_start(firmware_directory, error, log)) {
            failure = "firmware download/start: " + error;
        } else {
            mac = std::make_unique<rtw89::ax::Rtw8852aMac>(proxy, *dma, state.cv);
            log("rtw8852a: starting AX MAC initialization after firmware ready");
            if (!mac->init(error, log)) {
                failure = "MAC init: " + error;
            } else if (!mac->send_default_tables(error, log)) {
                failure = "MAC readiness default tables: " + error;
            } else {
                operation_ok = true;
                log("rtw8852a: AX MAC post-firmware init and H2C/ACK checks complete");
            }
        }
    }

    if (!operation_ok) {
        if (dma) {
            log("rtw8852a: mac path failed; capturing DMA/HAXI register snapshot before cleanup");
            log(dma->describe_status());
        }
        if (mac) {
            log("rtw8852a: mac path failed; capturing AX MAC register snapshot before cleanup");
            log(mac->describe_status());
        }
    }

    // Same failure-safe teardown as fw: stop DMA while powered, power the
    // MAC/WCPU off, then close the proxy (replay remains armed if stop failed).
    if (dma) {
        std::string dma_error;
        if (!dma->stop(dma_error, log)) {
            log("rtw8852a: DMA stop failed: " + dma_error);
            if (operation_ok) failure.clear();
            append_failure(failure, "DMA stop: " + dma_error);
            operation_ok = false;
        }
    }
    if (power_attempted) {
        std::string power_error;
        if (!rtw89::ax::power_off(proxy, state, power_error, log)) {
            log("rtw8852a: power_off failed: " + power_error);
            if (operation_ok) failure.clear();
            append_failure(failure, "power_off: " + power_error);
            operation_ok = false;
        } else {
            log("rtw8852a: power_off complete");
        }
    }
    proxy.close();

    if (!operation_ok) {
        if (failure.empty()) failure = "unknown AX MAC probe failure";
        log("RESULT failed: " + failure);
        return 1;
    }
    log("RESULT ok: reached mac");
    return 0;
}

int run_phy(const std::filesystem::path& firmware_directory, const rtw89::ax::Logger& log,
            rtw89::ax::PhyStopAfter stop_after) {
    Rtw89Proxy proxy;
    rtw89::ax::EarlyState state;
    std::unique_ptr<rtw89::ax::Rtw8852aDma> dma;
    std::unique_ptr<rtw89::ax::Rtw8852aMac> mac;
    std::unique_ptr<rtw89::ax::Rtw8852aPhy> phy;
    std::string error;
    std::string failure;
    bool operation_ok = false;
    bool power_attempted = false;

    if (!open_rtl8852ae(proxy, log, error)) {
        log("rtw8852a: " + error);
        proxy.close();
        log("RESULT failed: " + error);
        return 1;
    }
    if (!rtw89::ax::read_chip_ver(proxy, state, error, log)) {
        failure = "chip version: " + error;
    } else {
        dma = std::make_unique<rtw89::ax::Rtw8852aDma>(proxy);
        power_attempted = true;
        if (!rtw89::ax::power_on(proxy, state, error, log)) {
            failure = "power_on: " + error;
        } else if (!rtw89::ax::read_efuse(proxy, state, error, log)) {
            failure = "eFuse/phycap for PHY: " + error;
        } else {
            // Read trims once, then give the firmware/DMA stage the same fresh
            // power-on state as Linux's probe-then-start sequence.  The decoded
            // state.phycap_fields/state.efuse remain available to PHY.
            log("rtw8852a: PHY: eFuse/phycap populated; power-cycling before DMA/firmware");
            std::string cycle_error;
            if (!rtw89::ax::power_off(proxy, state, cycle_error, log)) {
                failure = "power cycle after eFuse: " + cycle_error;
            } else if (!rtw89::ax::power_on(proxy, state, error, log)) {
                failure = "power_on after eFuse: " + error;
            } else if (!dma->init(state.cv, error, log)) {
                failure = "DMA init: " + error;
            } else if (!dma->load_and_start(firmware_directory, error, log)) {
                failure = "firmware download/start: " + error;
            } else {
                mac = std::make_unique<rtw89::ax::Rtw8852aMac>(proxy, *dma, state.cv);
                log("rtw8852a: starting AX MAC initialization after firmware ready");
                if (!mac->init(error, log)) {
                    failure = "MAC init: " + error;
                } else if (!mac->send_default_tables(error, log)) {
                    failure = "MAC readiness default tables: " + error;
                } else {
                    rtw89::FirmwareImage image;
                    std::string detail;
                    const auto selected = rtw89::select_firmware_for_cv(
                        firmware_directory, state.cv, image, &detail,
                        rtw89::FirmwareFamily::Rtw8852a);
                    if (selected != rtw89::FirmwareError::None) {
                        failure = "PHY firmware ELM select: " +
                                  (detail.empty()
                                       ? std::string(rtw89::firmware_error_string(selected))
                                       : detail);
                    } else {
                        // MAC consumed generic H2C seq0 (set_ofld) and seq1
                        // (default CMAC); RF pages continue at seq2.
                        phy = std::make_unique<rtw89::ax::Rtw8852aPhy>(
                            proxy, *dma, state.cv, state.phycap_fields, 2, state.efuse.xtal_k);
                        log("rtw8852a: starting AX PHY initialization (RFE=" +
                            hex4(state.efuse.rfe_type) + " CV=" +
                            std::to_string(static_cast<unsigned>(state.cv)) + ")");
                        if (!phy->init(image, state.efuse.rfe_type, error, log, stop_after)) {
                            failure = "PHY init: " + error;
                        } else {
                            operation_ok = true;
                            if (stop_after == rtw89::ax::PhyStopAfter::None) {
                                log("rtw8852a: AX PHY init sequence complete; RFK/channel/DM remain for next milestone");
                            } else {
                                log("rtw8852a: AX PHY bisect prefix complete; cleanup follows");
                            }
                        }
                    }
                }
            }
        }
    }

    if (!operation_ok) {
        if (dma) {
            log("rtw8852a: phy path failed; capturing DMA/HAXI register snapshot before cleanup");
            log(dma->describe_status());
        }
        if (mac) {
            log("rtw8852a: phy path failed; capturing AX MAC register snapshot before cleanup");
            log(mac->describe_status());
        }
        if (phy) {
            log("rtw8852a: phy path failed; capturing AX PHY register snapshot before cleanup");
            log(phy->describe_status());
        }
    }

    if (dma) {
        std::string dma_error;
        if (!dma->stop(dma_error, log)) {
            log("rtw8852a: DMA stop failed: " + dma_error);
            if (operation_ok) failure.clear();
            append_failure(failure, "DMA stop: " + dma_error);
            operation_ok = false;
        }
    }
    if (power_attempted) {
        std::string power_error;
        if (!rtw89::ax::power_off(proxy, state, power_error, log)) {
            log("rtw8852a: power_off failed: " + power_error);
            if (operation_ok) failure.clear();
            append_failure(failure, "power_off: " + power_error);
            operation_ok = false;
        } else {
            log("rtw8852a: power_off complete");
        }
    }
    proxy.close();

    if (!operation_ok) {
        if (failure.empty()) failure = "unknown AX PHY probe failure";
        log("RESULT failed: " + failure);
        return 1;
    }
    log("RESULT ok: reached phy");
    return 0;
}

int run_rx(const std::filesystem::path& firmware_directory, const rtw89::ax::Logger& log,
           std::uint8_t channel, std::uint8_t width, unsigned seconds) {
    Rtw89Proxy proxy;
    rtw89::ax::EarlyState state;
    std::unique_ptr<rtw89::ax::Rtw8852aDma> dma;
    std::unique_ptr<rtw89::ax::Rtw8852aMac> mac;
    std::unique_ptr<rtw89::ax::Rtw8852aPhy> phy;
    std::string error;
    std::string failure;
    bool operation_ok = false;
    bool power_attempted = false;

    if (!open_rtl8852ae(proxy, log, error)) {
        log("rtw8852a: " + error);
        proxy.close();
        log("RESULT failed: " + error);
        return 1;
    }
    if (!rtw89::ax::read_chip_ver(proxy, state, error, log)) {
        failure = "chip version: " + error;
    } else {
        dma = std::make_unique<rtw89::ax::Rtw8852aDma>(proxy);
        power_attempted = true;
        if (!rtw89::ax::power_on(proxy, state, error, log)) {
            failure = "power_on: " + error;
        } else if (!rtw89::ax::read_efuse(proxy, state, error, log)) {
            failure = "eFuse/phycap for PHY: " + error;
        } else {
            // Read trims once, then give the firmware/DMA stage the same fresh
            // power-on state as Linux's probe-then-start sequence.  The decoded
            // state.phycap_fields/state.efuse remain available to PHY.
            log("rtw8852a: PHY: eFuse/phycap populated; power-cycling before DMA/firmware");
            std::string cycle_error;
            if (!rtw89::ax::power_off(proxy, state, cycle_error, log)) {
                failure = "power cycle after eFuse: " + cycle_error;
            } else if (!rtw89::ax::power_on(proxy, state, error, log)) {
                failure = "power_on after eFuse: " + error;
            } else if (!dma->init(state.cv, error, log)) {
                failure = "DMA init: " + error;
            } else if (!dma->load_and_start(firmware_directory, error, log)) {
                failure = "firmware download/start: " + error;
            } else {
                mac = std::make_unique<rtw89::ax::Rtw8852aMac>(proxy, *dma, state.cv);
                log("rtw8852a: starting AX MAC initialization after firmware ready");
                if (!mac->init(error, log)) {
                    failure = "MAC init: " + error;
                } else if (!mac->send_default_tables(error, log)) {
                    failure = "MAC readiness default tables: " + error;
                } else {
                    rtw89::FirmwareImage image;
                    std::string detail;
                    const auto selected = rtw89::select_firmware_for_cv(
                        firmware_directory, state.cv, image, &detail,
                        rtw89::FirmwareFamily::Rtw8852a);
                    if (selected != rtw89::FirmwareError::None) {
                        failure = "PHY firmware ELM select: " +
                                  (detail.empty()
                                       ? std::string(rtw89::firmware_error_string(selected))
                                       : detail);
                    } else {
                        // MAC consumed generic H2C seq0 (set_ofld) and seq1
                        // (default CMAC); RF pages continue at seq2.
                        phy = std::make_unique<rtw89::ax::Rtw8852aPhy>(
                            proxy, *dma, state.cv, state.phycap_fields, 2, state.efuse.xtal_k);
                        log("rtw8852a: starting AX PHY initialization (RFE=" +
                            hex4(state.efuse.rfe_type) + " CV=" +
                            std::to_string(static_cast<unsigned>(state.cv)) + ")");
                        if (!phy->init(image, state.efuse.rfe_type, error, log)) {
                            failure = "PHY init: " + error;
                        } else if (!phy->set_channel(channel <= 14 ? rtw89::Band::Ghz2 : rtw89::Band::Ghz5,
                                                     channel, width, error)) {
                            failure = "channel tune: " + error;
                        } else if (!phy->configure_monitor_rx(true, error)) {
                            failure = "monitor RX configure: " + error;
                        } else {
                            log("rtw8852a: RX monitor listening channel=" + std::to_string(channel) +
                                " width=" + std::to_string(width) + "MHz seconds=" +
                                std::to_string(seconds));
                            std::string poll_error;
                            bool rx_ok = true;
                            rtw89::ax::Rtw8852aRxParser parser;
                            if (!dma->pump_c2h(poll_error)) {
                                failure = "RX pre-drain: " + poll_error;
                                rx_ok = false;
                            } else {
                                dma->take_c2h_reports();
                                dma->take_raw_rx_buffers();
                                std::uint64_t management_frames = 0, beacons = 0, probe_responses = 0;
                                std::uint64_t data_frames = 0, control_frames = 0, crc_errors = 0;
                                const auto started = std::chrono::steady_clock::now();
                                const auto deadline = started + std::chrono::seconds(seconds);
                                for (;;) {
                                    if (!dma->pump_c2h(poll_error)) {
                                        failure = "RX poll: " + poll_error;
                                        rx_ok = false;
                                        break;
                                    }
                                    // Firmware reports are already logged by the DMA layer;
                                    // discard them here so the queue does not grow during listen.
                                    dma->take_c2h_reports();
                                    for (const auto& raw : dma->take_raw_rx_buffers()) {
                                        if (!parser.feed(raw, poll_error)) {
                                            failure = "RX parser: " + poll_error;
                                            rx_ok = false;
                                            break;
                                        }
                                        for (const auto& frame : parser.take_frames()) {
                                            const auto summary = rtw89::ax::summarize_rx_frame(frame);
                                            if (summary.crc32_err) ++crc_errors;
                                            if (summary.type == 0) {
                                                ++management_frames;
                                                if (summary.beacon) ++beacons;
                                                if (summary.probe_response) ++probe_responses;
                                                std::ostringstream out;
                                                out << "rtw8852a: RX mgmt #" << management_frames
                                                    << " subtype=" << mgmt_subtype_name(summary.subtype)
                                                    << '(' << unsigned(summary.subtype) << ")"
                                                    << " bssid=" << (summary.bssid.empty() ? "--" : summary.bssid)
                                                    << " length=" << summary.length
                                                    << " pkt_size=" << frame.desc.pkt_size
                                                    << " crc_err=" << (summary.crc32_err ? 1 : 0)
                                                    << " icv_err=" << (summary.icv_err ? 1 : 0)
                                                    << " a1_match=" << (summary.addr1_match ? 1 : 0)
                                                    << " long_rxd=" << (summary.long_rxdesc ? 1 : 0);
                                                if (summary.beacon || summary.probe_response) {
                                                    out << " ssid=";
                                                    if (!summary.ssid_present) out << "<absent>";
                                                    else if (summary.ssid_hidden) out << "<hidden>";
                                                    else out << '\"' << summary.ssid << '\"';
                                                    out << " channel=" << (summary.channel >= 0
                                                                              ? std::to_string(summary.channel)
                                                                              : std::string("?"));
                                                    out << " beacon_interval=" << summary.beacon_interval
                                                        << " capability=0x" << std::hex << summary.capability
                                                        << std::dec;
                                                }
                                                log(out.str());
                                            } else if (summary.type == 1) {
                                                ++data_frames;
                                            } else if (summary.type == 2) {
                                                ++control_frames;
                                            }
                                        }
                                        if (!rx_ok) break;
                                    }
                                    if (!rx_ok) break;
                                    if (std::chrono::steady_clock::now() >= deadline) break;
                                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                                }
                                const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                                    std::chrono::steady_clock::now() - started).count();
                                const auto stats = parser.stats();
                                if (rx_ok) {
                                    std::ostringstream out;
                                    out << "rtw8852a: RX monitor summary: elapsed_ms=" << elapsed
                                        << " completed=" << stats.completed
                                        << " management=" << management_frames
                                        << " beacon=" << beacons << " probe_response=" << probe_responses
                                        << " data=" << data_frames << " control=" << control_frames
                                        << " crc_err=" << crc_errors << " raw_segments=" << stats.segments
                                        << " malformed=" << stats.malformed
                                        << " non_wifi_reports=" << stats.non_wifi_reports
                                        << " orphan=" << stats.orphan_segments
                                        << " restarted=" << stats.restarted
                                        << " truncated=" << stats.truncated;
                                    log(out.str());
                                    log("rtw8852a: RX monitor completed: beacon_received=" +
                                        std::string(beacons ? "yes" : "no") + " management_frames=" +
                                        std::to_string(management_frames) + " total_frames=" +
                                        std::to_string(stats.completed));
                                    operation_ok = true;
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    if (!operation_ok) {
        if (dma) {
            log("rtw8852a: rx path failed; capturing DMA/HAXI register snapshot before cleanup");
            log(dma->describe_status());
        }
        if (mac) {
            log("rtw8852a: rx path failed; capturing AX MAC register snapshot before cleanup");
            log(mac->describe_status());
        }
        if (phy) {
            log("rtw8852a: rx path failed; capturing AX PHY register snapshot before cleanup");
            log(phy->describe_status());
        }
    }

    if (dma) {
        std::string dma_error;
        if (!dma->stop(dma_error, log)) {
            log("rtw8852a: DMA stop failed: " + dma_error);
            if (operation_ok) failure.clear();
            append_failure(failure, "DMA stop: " + dma_error);
            operation_ok = false;
        }
    }
    if (power_attempted) {
        std::string power_error;
        if (!rtw89::ax::power_off(proxy, state, power_error, log)) {
            log("rtw8852a: power_off failed: " + power_error);
            if (operation_ok) failure.clear();
            append_failure(failure, "power_off: " + power_error);
            operation_ok = false;
        } else {
            log("rtw8852a: power_off complete");
        }
    }
    proxy.close();

    if (!operation_ok) {
        if (failure.empty()) failure = "unknown AX RX probe failure";
        log("RESULT failed: " + failure);
        return 1;
    }
    log("RESULT ok: reached rx");
    return 0;
}


int run_tx_family(const std::filesystem::path& firmware_directory,
                  const rtw89::ax::Logger& log, bool loopback, std::uint8_t channel,
                  std::uint8_t width, unsigned count, std::uint16_t rate_mbps,
                  const std::string& country,
                  const rtw89::ax::Rtw8852aMacAddress& self_mac, bool broadcast,
                  const std::string& probe_ssid, bool allow_no_echo,
                  bool qos_null, const rtw89::ax::Rtw8852aMacAddress& target_bssid,
                  bool enable_coex, std::uint16_t coex_groups,
                  rtw89::ax::Rtw8852aGrantDiag grant_diag) {
    using namespace std::chrono_literals;
    Rtw89Proxy proxy;
    rtw89::ax::EarlyState state;
    std::unique_ptr<rtw89::ax::Rtw8852aDma> dma;
    std::unique_ptr<rtw89::ax::Rtw8852aMac> mac;
    std::unique_ptr<rtw89::ax::Rtw8852aPhy> phy;
    std::string error;
    std::string failure;
    bool operation_ok = false;
    bool power_attempted = false;
    const char* grant_diag_name = grant_diag == rtw89::ax::Rtw8852aGrantDiag::WOnly ? "wonly" :
        (grant_diag == rtw89::ax::Rtw8852aGrantDiag::Scoreboard ? "scoreboard" : "none");
    {
        std::ostringstream profile;
        if (loopback) {
            profile << "rtw8852a: TX effective profile: mode=loopback coex=off grant_diag=none "
                    << "(loopback keeps legacy RX-safe path; verified TX defaults are applied to `tx` only; RX flow unchanged)";
        } else {
            profile << "rtw8852a: TX effective profile: coex=" << (enable_coex ? "on" : "off")
                    << " groups=0x" << (enable_coex ? hex8(coex_groups).substr(7) : std::string("---"))
                    << " grant_diag=" << grant_diag_name
                    << (enable_coex && coex_groups == rtw89::ax::kCoexTxDefaultGroups &&
                        grant_diag == rtw89::ax::Rtw8852aGrantDiag::WOnly
                            ? " [verified default: safe coex 0x7ef without CCA_CFG + WONLY grant]"
                            : " [explicit override/debug profile]");
            if (!enable_coex) profile << " (--no-coex; grant_diag explicit if non-none)";
            else if (coex_groups == 0) profile << " (coex writes disabled by explicit mask0)";
        }
        log(profile.str());
    }


    if (!open_rtl8852ae(proxy, log, error)) {
        log("rtw8852a: " + error);
        proxy.close();
        log("RESULT failed: " + error);
        return 1;
    }
    if (!rtw89::ax::read_chip_ver(proxy, state, error, log)) {
        failure = "chip version: " + error;
    } else {
        dma = std::make_unique<rtw89::ax::Rtw8852aDma>(proxy);
        power_attempted = true;
        if (!rtw89::ax::power_on(proxy, state, error, log)) {
            failure = "power_on: " + error;
        } else if (!rtw89::ax::read_efuse(proxy, state, error, log)) {
            failure = "eFuse/phycap for TX: " + error;
        } else {
            log("rtw8852a: TX path: eFuse/phycap populated; power-cycling before DMA/firmware");
            std::string cycle_error;
            if (!rtw89::ax::power_off(proxy, state, cycle_error, log)) {
                failure = "power cycle after eFuse: " + cycle_error;
            } else if (!rtw89::ax::power_on(proxy, state, error, log)) {
                failure = "power_on after eFuse: " + error;
            } else if (!dma->init(state.cv, error, log)) {
                failure = "DMA init: " + error;
            } else if (!dma->load_and_start(firmware_directory, error, log)) {
                failure = "firmware download/start: " + error;
            } else {
                mac = std::make_unique<rtw89::ax::Rtw8852aMac>(proxy, *dma, state.cv);
                log("rtw8852a: starting AX MAC initialization after firmware ready");
                if (!mac->init(error, log)) {
                    failure = "MAC init: " + error;
                } else if (!mac->send_default_tables(error, log)) {
                    failure = "MAC readiness default tables: " + error;
                } else {
                    if (enable_coex) {
                        log("rtw8852a: COEX stage 1/3 btc_ntfy_poweron after MAC init, before PHY reset/BB/RF tables (read-only baseline)");
                        rtw89::ax::rtw8852a_coex_poweron(proxy, log);
                    } else if (loopback) {
                        log("rtw8852a: COEX skipped for loopback (legacy RX-safe path; no poweron notify/coex_init/grant_diag)");
                    } else {
                        log("rtw8852a: COEX disabled by --no-coex (debug override): skipping poweron notify / coex_init / pre-TX confirm; grant_diag only if explicitly requested");
                    }
                    rtw89::FirmwareImage image;
                    std::string detail;
                    const auto selected = rtw89::select_firmware_for_cv(
                        firmware_directory, state.cv, image, &detail,
                        rtw89::FirmwareFamily::Rtw8852a);
                    if (selected != rtw89::FirmwareError::None) {
                        failure = "PHY firmware ELM select: " +
                                  (detail.empty()
                                       ? std::string(rtw89::firmware_error_string(selected))
                                       : detail);
                    } else {
                        phy = std::make_unique<rtw89::ax::Rtw8852aPhy>(
                            proxy, *dma, state.cv, state.phycap_fields, 2, state.efuse.xtal_k);
                        const rtw89::ax::Rtw8852aCoexRfWrite coex_rf_write =
                            [&phy](std::uint8_t path, std::uint32_t address,
                                   std::uint32_t mask, std::uint32_t data,
                                   std::string& rf_error) {
                                return phy->write_rf_register(path, address, mask, data, rf_error);
                            };
                        log("rtw8852a: starting AX PHY initialization (RFE=" +
                            hex4(state.efuse.rfe_type) + " CV=" +
                            std::to_string(static_cast<unsigned>(state.cv)) + ")");
                        bool channel_chain_ok = false;
                        if (!phy->init(image, state.efuse.rfe_type, error, log)) {
                            failure = "PHY init: " + error;
                        } else {
                            bool stage_ok = true;
                            if (enable_coex) {
                                log("rtw8852a: COEX stage 2/3 btc_ntfy_init(BTC_MODE_NORMAL) after PHY RF tables, before RFK init");
                                if (!rtw89::ax::rtw8852a_coex_init(proxy, state.efuse.rfe_type,
                                                                   coex_rf_write, error, log,
                                                                   coex_groups)) {
                                    failure = "COEX init: " + error;
                                    stage_ok = false;
                                }
                            }
                            if (stage_ok && grant_diag != rtw89::ax::Rtw8852aGrantDiag::None) {
                                log("rtw8852a: GRANT stage after coex_init, before RFK init (zero-H2C opt-in diagnostic)");
                                if (!rtw89::ax::rtw8852a_grant_diag_apply(proxy, grant_diag, error, log)) {
                                    failure = "GRANT diag: " + error;
                                    stage_ok = false;
                                }
                            }
                            if (stage_ok && !rtw89::ax::rtw8852a_rfk_init(*phy, proxy, log, error))
                                failure = "RFK init: " + error;
                            else if (stage_ok && !phy->set_channel(channel <= 14 ? rtw89::Band::Ghz2 : rtw89::Band::Ghz5,
                                                                    channel, width, error))
                                failure = "channel tune: " + error;
                            else if (stage_ok &&
                                     !rtw89::ax::rtw8852a_rfk_channel(*phy, proxy, log, error, state))
                                failure = "RFK channel: " + error;
                            else if (stage_ok && !phy->configure_monitor_rx(true, error))
                                failure = "monitor RX configure: " + error;
                            else if (stage_ok)
                                channel_chain_ok = true;
                        }
                        if (channel_chain_ok) {
                            if (enable_coex) {
                                log("rtw8852a: COEX stage 3/3 pre-TX readback confirm after set_channel/RFK/monitor");
                                rtw89::ax::rtw8852a_coex_log_status(proxy, "pre-TX confirm", log);
                                const auto cs = rtw89::ax::rtw8852a_coex_read_status(proxy);
                                const bool missing_pta = (coex_groups & rtw89::ax::kCoexGroupPtaWlTxEn) && !cs.pta_wl_tx_en;
                                const bool missing_enbt = (coex_groups & rtw89::ax::kCoexGroupGpioMux) && !cs.enbt;
                                const bool missing_pri = (coex_groups & rtw89::ax::kCoexGroupWlPriority) &&
                                    (!cs.wl_tx_resp_hi || !cs.wl_beacon_hi);
                                if (missing_pta || missing_enbt || missing_pri) {
                                    log("rtw8852a: WARNING COEX pre-TX invariant missing for an enabled group (PTA_WL_TX_EN/ENBT/WL_PRI); disabled-by-mask bits are expected to read 0");
                                } else if (coex_groups != rtw89::ax::kCoexGroupAll) {
                                    log("rtw8852a: COEX pre-TX partial-mask check: no enabled-group readback invariant missing (disabled groups intentionally skipped)");
                                }
                            } else if (loopback) {
                                log("rtw8852a: COEX pre-TX confirm skipped (loopback legacy RX-safe path)");
                            } else {
                                log("rtw8852a: COEX pre-TX confirm skipped (--no-coex debug override)");
                            }
                            if (grant_diag != rtw89::ax::Rtw8852aGrantDiag::None) {
                                rtw89::ax::rtw8852a_grant_diag_log_status(proxy, grant_diag, "pre-TX confirm", log);
                            }
                            const rtw89::ax::Rtw8852aMacAddress broadcast_mac{
                                0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
                            const bool ack_mode = !loopback && qos_null;
                            const bool probe_mode = !loopback && broadcast;
                            const bool awdl_mode = !loopback && !probe_mode && !ack_mode;
                            const auto cam_bssid = loopback || awdl_mode
                                                       ? rtw89::ax::kRtw8852aAwdlBssid
                                                       : (probe_mode ? broadcast_mac : target_bssid);
                            // Match ND rtw8922a::set_mac_address: a non-AWDL
                            // target (broadcast or directed AP BSSID) uses
                            // net_type NO_LINK=0 with TMA/BSSID=target; only
                            // loopback/AWDL uses AD_HOC=1.  We are not really
                            // associated, so do not claim INFRA CAM state.
                            const int cam_net_type = loopback || awdl_mode ? 1 : 0;
                            rtw89::ax::Rtw8852aTx tx(proxy, *dma, 8);
                            std::string tx_error;
                            bool tx_ok = true;
                            bool loopback_enabled = false;
                            auto log_mac = [&](const rtw89::ax::Rtw8852aMacAddress& m) {
                                char text[18]{};
                                std::snprintf(text, sizeof(text),
                                              "%02x:%02x:%02x:%02x:%02x:%02x",
                                              m[0], m[1], m[2], m[3], m[4], m[5]);
                                return std::string(text);
                            };
                            log(std::string("rtw8852a: TX radio mode=") +
                                (loopback ? "loopback" : (probe_mode ? "broadcast-probe" : (ack_mode ? "qos-null-unicast-ack" : "awdl-action"))) +
                                " ch=" + std::to_string(channel) + " width=" +
                                std::to_string(width) + "MHz rate=" +
                                std::to_string(rate_mbps) +
                                "Mbps count=" + std::to_string(count) +
                                " source=" + log_mac(self_mac) + " country=" + country +
                                (ack_mode ? " target_bssid=" + log_mac(target_bssid) +
                                            " ack_requested=1 no_ack=0 rts=0 cam_net_type=NO_LINK"
                                          : " (country/regulatory TPC not applied; static WW TXPWR default)"));
                            if (!tx.set_mac_address(self_mac, cam_bssid, tx_error, log, cam_net_type)) {
                                failure = "TX CAM setup: " + tx_error;
                                tx_ok = false;
                            } else if (loopback && !tx.set_mac_loopback(true, tx_error, log)) {
                                failure = "loopback enable: " + tx_error;
                                tx_ok = false;
                            } else {
                                if (loopback) loopback_enabled = true;
                                // Drop segments which arrived during CAM H2C ACK wait.
                                dma->take_raw_rx_buffers();
                                rtw89::ax::Rtw8852aRxParser parser;
                                std::string io_error;
                                if (loopback) {
                                    struct Expected {
                                        std::string name;
                                        std::vector<std::uint8_t> bytes;
                                        bool submitted = false;
                                        std::uint64_t rx_matches = 0;
                                    };
                                    std::vector<Expected> expected;
                                    expected.reserve(count * 2);
                                    for (unsigned i = 0; i < count; ++i) {
                                        const auto seq = static_cast<std::uint16_t>(i + 1);
                                        expected.push_back({"CH8-AWDL-Action",
                                            rtw89::ax::rtw8852a_build_awdl_action(self_mac, seq)});
                                        expected.push_back({"ACH0-Data-broadcast",
                                            rtw89::ax::rtw8852a_build_loopback_data(self_mac, seq)});
                                    }
                                    std::uint64_t rx_total = 0, rx_crc = 0, rx_match_crc = 0;
                                    std::uint64_t rx_unmatched = 0, rx_unmatched_logged = 0;
                                    auto process_rx = [&]() {
                                        for (const auto& raw : dma->take_raw_rx_buffers()) {
                                            if (!parser.feed(raw, io_error)) {
                                                failure = "loopback RX parser: " + io_error;
                                                return false;
                                            }
                                            for (const auto& frame : parser.take_frames()) {
                                                ++rx_total;
                                                const auto summary = rtw89::ax::summarize_rx_frame(frame);
                                                if (summary.crc32_err) ++rx_crc;
                                                bool matched = false;
                                                for (auto& exp : expected) {
                                                    if (!exp.submitted || exp.rx_matches != 0) continue;
                                                    const bool exact = frame.frame == exp.bytes;
                                                    const bool with_tail = frame.frame.size() >= exp.bytes.size() &&
                                                        frame.frame.size() <= exp.bytes.size() + 4 &&
                                                        std::equal(exp.bytes.begin(), exp.bytes.end(), frame.frame.begin());
                                                    if (!exact && !with_tail) continue;
                                                    ++exp.rx_matches;
                                                    matched = true;
                                                    if (summary.crc32_err) ++rx_match_crc;
                                                    std::ostringstream out;
                                                    out << "rtw8852a: Loopback RX matched " << exp.name
                                                        << " tx_len=" << exp.bytes.size()
                                                        << " rx_len=" << frame.frame.size()
                                                        << " match=" << (exact ? "exact" : "prefix+trailing(FCS)")
                                                        << " trailing_bytes=" << (frame.frame.size() - exp.bytes.size())
                                                        << " crc_err=" << (summary.crc32_err ? 1 : 0)
                                                        << " long_rxd=" << (summary.long_rxdesc ? 1 : 0);
                                                    log(out.str());
                                                    break;
                                                }
                                                if (!matched) {
                                                    // The loopback window stays in monitor mode; ambient
                                                    // beacons/responses also arrive.  Print a bounded
                                                    // fingerprint so rx_frames_total>matched is explainable.
                                                    ++rx_unmatched;
                                                    if (rx_unmatched_logged < 16) {
                                                        ++rx_unmatched_logged;
                                                        std::ostringstream out;
                                                        out << "rtw8852a: Loopback RX nonmatch #" << rx_unmatched_logged
                                                            << " len=" << frame.frame.size()
                                                            << " type=" << unsigned(summary.type)
                                                            << " subtype=" << unsigned(summary.subtype)
                                                            << " fc=0x" << std::hex << std::setw(4)
                                                            << std::setfill('0') << summary.frame_control
                                                            << std::dec << " crc_err=" << (summary.crc32_err ? 1 : 0)
                                                            << " long_rxd=" << (summary.long_rxdesc ? 1 : 0);
                                                        if (summary.type == 0) {
                                                            out << " mgmt=" << mgmt_subtype_name(summary.subtype)
                                                                << " bssid=" << (summary.bssid.empty() ? "--" : summary.bssid);
                                                            if (summary.beacon || summary.probe_response) {
                                                                out << " ssid=";
                                                                if (!summary.ssid_present) out << "<absent>";
                                                                else if (summary.ssid_hidden) out << "<hidden>";
                                                                else out << '"' << summary.ssid << '"';
                                                                out << " channel=" << summary.channel;
                                                            }
                                                        }
                                                        out << " prefix=";
                                                        const std::size_t shown = std::min<std::size_t>(frame.frame.size(), 48);
                                                        for (std::size_t k = 0; k < shown; ++k) {
                                                            char h[3]{};
                                                            std::snprintf(h, sizeof(h), "%02x", frame.frame[k]);
                                                            out << h;
                                                        }
                                                        if (frame.frame.size() > shown) out << "...";
                                                        log(out.str());
                                                    }
                                                }
                                            }
                                        }
                                        return true;
                                    };
                                    auto poll_loop = [&]() -> bool {
                                        if (!tx.poll(io_error, log)) {
                                            failure = "loopback TX poll: " + io_error;
                                            return false;
                                        }
                                        return process_rx();
                                    };
                                    std::size_t next = 0;
                                    while (next < expected.size() && tx_ok) {
                                        auto& exp = expected[next];
                                        const auto result = tx.transmit(exp.bytes, rate_mbps, true, tx_error, log);
                                        if (result == rtw89::ax::Rtw8852aTx::Result::Submitted) {
                                            exp.submitted = true;
                                            ++next;
                                            if (!poll_loop()) tx_ok = false;
                                            continue;
                                        }
                                        if (result == rtw89::ax::Rtw8852aTx::Result::Failed) {
                                            failure = "loopback TX submit: " + tx_error;
                                            tx_ok = false;
                                            break;
                                        }
                                        if (!poll_loop()) { tx_ok = false; break; }
                                        std::this_thread::sleep_for(1ms);
                                    }
                                    if (tx_ok) {
                                        const auto deadline = std::chrono::steady_clock::now() + 15s;
                                        do {
                                            if (!poll_loop()) { tx_ok = false; break; }
                                            const auto st = tx.stats();
                                            bool all_rx = true;
                                            for (const auto& exp : expected)
                                                if (!exp.submitted || exp.rx_matches == 0) all_rx = false;
                                            if (all_rx && st.done + st.retry_limit >= expected.size()) break;
                                            std::this_thread::sleep_for(1ms);
                                        } while (std::chrono::steady_clock::now() < deadline);
                                    }
                                    const auto st = tx.stats();
                                    const std::uint64_t target = expected.size();
                                    std::uint64_t matched_action = 0, matched_data = 0;
                                    for (const auto& exp : expected) {
                                        if (exp.rx_matches != 0) {
                                            if (exp.name.find("Action") != std::string::npos) ++matched_action;
                                            else ++matched_data;
                                        }
                                    }
                                    const bool rpp_ok = st.submitted == target &&
                                        st.done + st.retry_limit == target && st.noack_ok == target &&
                                        st.life_time == 0 && st.macid_drop == 0 && st.bad_status == 0 &&
                                        st.unexpected == 0;
                                    const bool rx_ok = matched_action == count && matched_data == count &&
                                                       rx_match_crc == 0;
                                    std::ostringstream sum;
                                    sum << "rtw8852a: Loopback summary: target=" << target
                                        << " submitted=" << st.submitted << " ch8_submitted=" << st.ch8_submitted
                                        << " ach0_submitted=" << st.ach0_submitted << " done=" << st.done
                                        << " retry_limit=" << st.retry_limit << " noack_ok=" << st.noack_ok
                                        << " life_time=" << st.life_time << " macid_drop=" << st.macid_drop
                                        << " bad_status=" << st.bad_status << " unexpected=" << st.unexpected
                                        << " polluted=" << st.polluted << " rx_action_matched=" << matched_action
                                        << "/" << count << " rx_data_matched=" << matched_data << "/" << count
                                        << " rx_frames_total=" << rx_total << " rx_unmatched=" << rx_unmatched
                                        << " rx_crc_err=" << rx_crc << " rx_match_crc_err=" << rx_match_crc
                                        << " parser_malformed=" << parser.stats().malformed;
                                    log(sum.str());
                                    const bool accept_no_echo = allow_no_echo && tx_ok && rpp_ok && !rx_ok;
                                    log(std::string("rtw8852a: Loopback result: rpp_completion=") +
                                        (rpp_ok ? "yes" : "no") + " rx_echo=" + (rx_ok ? "yes" : "no") +
                                        (accept_no_echo ? " [rx echo not required by --allow-no-echo]" : ""));
                                    if (tx_ok && !rpp_ok)
                                        failure = "loopback TX did not complete all CH8/ACH0 frames with successful no-ACK RPP";
                                    if (tx_ok && !rx_ok && !allow_no_echo)
                                        failure = "loopback RX echo missing or not byte-clean for some transmitted frames";
                                    if (tx_ok && rpp_ok && rx_ok) {
                                        operation_ok = true;
                                        log("rtw8852a: Loopback verified both CH8 management Action and ACH0 data broadcast");
                                    } else if (accept_no_echo) {
                                        operation_ok = true;
                                        log("rtw8852a: Loopback TX RPP completion accepted with rx_echo=no (--allow-no-echo); inspect Loopback RX nonmatch fingerprints");
                                    }
                                } else {
                                    std::vector<std::vector<std::uint8_t>> frames;
                                    frames.reserve(count);
                                    for (unsigned i = 0; i < count; ++i) {
                                        const auto seq = static_cast<std::uint16_t>(i & 0x0fffu);
                                        frames.push_back(ack_mode
                                            ? rtw89::ax::rtw8852a_build_qos_null(target_bssid, self_mac, seq)
                                            : (probe_mode
                                                ? rtw89::ax::rtw8852a_build_probe_request(self_mac, probe_ssid, seq, channel > 14)
                                                : rtw89::ax::rtw8852a_build_awdl_action(self_mac, seq)));
                                    }
                                    std::uint64_t rx_mgmt = 0, rx_probe_resp = 0, rx_probe_to_us = 0, rx_beacons = 0;
                                    std::uint64_t rx_data = 0, rx_control = 0, rx_crc = 0, rx_logged = 0;
                                    std::uint64_t rx_ctrl_ack = 0, rx_ack_to_us = 0, rx_ack_logged = 0;
                                    auto poll_loop = [&]() -> bool {
                                        if (!tx.poll(io_error, log)) {
                                            failure = "TX poll: " + io_error;
                                            return false;
                                        }
                                        for (const auto& raw : dma->take_raw_rx_buffers()) {
                                            if (!parser.feed(raw, io_error)) {
                                                failure = "TX RX parser: " + io_error;
                                                return false;
                                            }
                                            for (const auto& frame : parser.take_frames()) {
                                                const auto summary = rtw89::ax::summarize_rx_frame(frame);
                                                if (summary.crc32_err) ++rx_crc;
                                                if (summary.type == 0) {
                                                    ++rx_mgmt;
                                                    if (summary.probe_response) ++rx_probe_resp;
                                                    if (summary.beacon) ++rx_beacons;
                                                    if (summary.probe_response && rx_logged < 32) {
                                                        ++rx_logged;
                                                        rtw89::ax::Rtw8852aMacAddress receiver{}, source{};
                                                        if (frame.frame.size() >= 16) {
                                                            std::memcpy(receiver.data(), frame.frame.data() + 4, 6);
                                                            std::memcpy(source.data(), frame.frame.data() + 10, 6);
                                                        }
                                                        const bool to_us = frame.frame.size() >= 10 &&
                                                            std::memcmp(frame.frame.data() + 4, self_mac.data(), 6) == 0;
                                                        if (to_us) ++rx_probe_to_us;
                                                        std::ostringstream out;
                                                        out << "rtw8852a: TX window RX probe-response bssid="
                                                            << (summary.bssid.empty() ? "--" : summary.bssid)
                                                            << " receiver=" << log_mac(receiver)
                                                            << " source=" << log_mac(source)
                                                            << " to_us=" << (to_us ? 1 : 0)
                                                            << " length=" << summary.length << " ssid=";
                                                        if (!summary.ssid_present) out << "<absent>";
                                                        else if (summary.ssid_hidden) out << "<hidden>";
                                                        else out << '\"' << summary.ssid << '\"';
                                                        out << " channel=" << summary.channel
                                                            << " crc_err=" << (summary.crc32_err ? 1 : 0);
                                                        log(out.str());
                                                    }
                                                } else if (summary.type == 1) ++rx_data;
                                                else if (summary.type == 2) {
                                                    ++rx_control;
                                                    // ACK control frame: subtype13, RA at bytes4..9.
                                                    if (summary.subtype == 13 && frame.frame.size() >= 10) {
                                                        ++rx_ctrl_ack;
                                                        rtw89::ax::Rtw8852aMacAddress receiver{};
                                                        std::memcpy(receiver.data(), frame.frame.data() + 4, 6);
                                                        const bool to_us = receiver == self_mac;
                                                        if (to_us) ++rx_ack_to_us;
                                                        if (rx_ack_logged < 32) {
                                                            ++rx_ack_logged;
                                                            log("rtw8852a: TX window RX control ACK receiver=" +
                                                                log_mac(receiver) + " to_us=" + (to_us ? "1" : "0") +
                                                                " length=" + std::to_string(summary.length) +
                                                                " crc_err=" + (summary.crc32_err ? "1" : "0"));
                                                        }
                                                    }
                                                }
                                            }
                                        }
                                        return true;
                                    };
                                    std::uint64_t submitted = 0;
                                    for (const auto& frame : frames) {
                                        bool sent = false;
                                        const auto deadline = std::chrono::steady_clock::now() + 2s;
                                        while (tx_ok && !sent) {
                                            // QoS Null asks the AP for an ACK (no_ack=0).
                                            // Broadcast/Probe/AWDL remain no-ACK as before.
                                            const bool no_ack = !ack_mode;
                                            const auto result = tx.transmit(frame, rate_mbps, no_ack, tx_error, log);
                                            if (result == rtw89::ax::Rtw8852aTx::Result::Submitted) {
                                                ++submitted;
                                                sent = true;
                                                if (!poll_loop()) tx_ok = false;
                                            } else if (result == rtw89::ax::Rtw8852aTx::Result::Busy) {
                                                if (!poll_loop()) { tx_ok = false; break; }
                                                if (std::chrono::steady_clock::now() >= deadline) {
                                                    failure = "TX ring busy timeout waiting for RPP";
                                                    tx_ok = false;
                                                    break;
                                                }
                                                std::this_thread::sleep_for(1ms);
                                            } else {
                                                failure = "TX submit: " + tx_error;
                                                tx_ok = false;
                                                break;
                                            }
                                        }
                                        if (!tx_ok) break;
                                    }
                                    if (tx_ok) {
                                        const auto deadline = std::chrono::steady_clock::now() + 15s;
                                        do {
                                            if (!poll_loop()) { tx_ok = false; break; }
                                            const auto st = tx.stats();
                                            if (st.done + st.retry_limit + st.life_time + st.macid_drop +
                                                st.bad_status >= submitted) break;
                                            std::this_thread::sleep_for(1ms);
                                        } while (std::chrono::steady_clock::now() < deadline);
                                    }
                                    // Give monitor a short extra window for responses/Beacons.
                                    if (tx_ok) {
                                        const auto tail = std::chrono::steady_clock::now() + 500ms;
                                        do {
                                            if (!poll_loop()) { tx_ok = false; break; }
                                            std::this_thread::sleep_for(2ms);
                                        } while (std::chrono::steady_clock::now() < tail);
                                    }
                                    const auto st = tx.stats();
                                    const bool terminal_all = st.submitted == submitted &&
                                        st.done + st.retry_limit + st.life_time + st.macid_drop + st.bad_status == submitted &&
                                        st.life_time == 0 && st.macid_drop == 0 && st.bad_status == 0 &&
                                        st.unexpected == 0;
                                    const bool completed_noack = terminal_all && st.noack_ok == submitted;
                                    const bool completed_ack_reports = terminal_all && st.ack_requested == submitted &&
                                        st.acked + st.ack_failed == submitted;
                                    // completion_success in ACK mode means every ACK-requested frame was DONE/acked.
                                    const bool completed = ack_mode
                                        ? (completed_ack_reports && st.acked == submitted) : completed_noack;
                                    const char* mode_name = ack_mode ? "qos-null-unicast-ack" :
                                        (probe_mode ? "broadcast-probe" : "awdl-action");
                                    std::ostringstream sum;
                                    sum << "rtw8852a: TX summary: mode=" << mode_name
                                        << " target=" << count << " submitted=" << st.submitted
                                        << " ch8_submitted=" << st.ch8_submitted
                                        << " ach0_submitted=" << st.ach0_submitted << " done=" << st.done
                                        << " retry_limit=" << st.retry_limit << " noack_ok=" << st.noack_ok
                                        << " ack_requested=" << st.ack_requested << " acked=" << st.acked
                                        << " ack_failed=" << st.ack_failed
                                        << " life_time=" << st.life_time << " macid_drop=" << st.macid_drop
                                        << " bad_status=" << st.bad_status << " unexpected=" << st.unexpected
                                        << " polluted=" << st.polluted;
                                    log(sum.str());
                                    log("rtw8852a: TX window RX: management=" + std::to_string(rx_mgmt) +
                                        " probe_response=" + std::to_string(rx_probe_resp) +
                                        " probe_resp_to_us=" + std::to_string(rx_probe_to_us) +
                                        " beacon=" + std::to_string(rx_beacons) +
                                        " data=" + std::to_string(rx_data) +
                                        " control=" + std::to_string(rx_control) +
                                        " control_ack=" + std::to_string(rx_ctrl_ack) +
                                        " ack_to_us=" + std::to_string(rx_ack_to_us) +
                                        " crc_err=" + std::to_string(rx_crc) +
                                        " (RX responses are observational only; not required for TX success)");
                                    if (ack_mode) {
                                        log("rtw8852a: TX result: submitted=" + std::to_string(st.submitted) +
                                            "/" + std::to_string(count) +
                                            " completion_success=" + (completed ? "yes" : "no") +
                                            " ack_requested=1 peer_ack_required=1 acked=" +
                                            std::to_string(st.acked) + "/" + std::to_string(count));
                                        log("rtw8852a: ACK test evidence: acked=" + std::to_string(st.acked) +
                                            " ack_failed=" + std::to_string(st.ack_failed) +
                                            " retry_limit=" + std::to_string(st.retry_limit) +
                                            " rx_control_ack=" + std::to_string(rx_ctrl_ack) +
                                            " rx_ack_to_us=" + std::to_string(rx_ack_to_us) +
                                            " (RPP DONE on ACK-requested unicast maps to Linux TX_STAT_ACK; RX ACK frames are corroboration only)");
                                        if (tx_ok && completed_ack_reports && st.acked > 0) {
                                            operation_ok = true;
                                            log("rtw8852a: TX ACK test PASS: peer ACK confirmed by RPP for " +
                                                std::to_string(st.acked) + "/" + std::to_string(count) +
                                                " directed QoS Null frames" +
                                                (st.acked == count ? "" : " (partial ACK confirmation)"));
                                        } else if (tx_ok && completed_ack_reports) {
                                            failure = "ACK test: no peer ACK confirmed (acked=0/" +
                                                std::to_string(count) + ", ack_failed=" + std::to_string(st.ack_failed) +
                                                ", retry_limit=" + std::to_string(st.retry_limit) +
                                                ", life_time=" + std::to_string(st.life_time) + ")";
                                        } else if (tx_ok) {
                                            failure = "ACK test: TX did not complete successfully; see acked/ack_failed/retry_limit/life_time";
                                        }
                                    } else {
                                        log(std::string("rtw8852a: TX result: submitted=") +
                                            std::to_string(st.submitted) + "/" + std::to_string(count) +
                                            " completion_success=" + (completed ? "yes" : "no") +
                                            " ack_requested=0 peer_ack_required=0");
                                        if (tx_ok && completed) {
                                            operation_ok = true;
                                            log("rtw8852a: TX frames completed as no-ACK transmissions (broadcast/group; no peer ACK expected)");
                                        } else if (tx_ok && !completed) {
                                            failure = "TX did not complete every frame with successful no-ACK RPP (done+retry_limit)";
                                        }
                                    }
                                }
                            }
                            if (loopback_enabled) {
                                std::string off_error;
                                if (!tx.set_mac_loopback(false, off_error, log)) {
                                    if (failure.empty()) failure = "loopback disable: " + off_error;
                                    operation_ok = false;
                                }
                            }
                        }
                    }
                }
            }
        }
    }


    if (!operation_ok) {
        // Print the real error before any diagnostic dump.  stdout/log are
        // flushed per line by the logger, so a later snapshot or cleanup
        // fault can never hide why the TX path failed.
        log("rtw8852a: tx path failed before cleanup: " +
            (failure.empty() ? std::string("unknown TX error") : failure));
        if (dma) {
            log("rtw8852a: tx path failed; capturing DMA/HAXI register snapshot before cleanup");
            log(dma->describe_status());
        }
        if (mac) {
            log("rtw8852a: tx path failed; capturing AX MAC register snapshot before cleanup");
            log(mac->describe_status());
        }
        if (phy) {
            log("rtw8852a: tx path failed; capturing AX PHY register snapshot before cleanup");
            log(phy->describe_status());
        }
    }

    if (dma) {
        std::string dma_error;
        if (!dma->stop(dma_error, log)) {
            log("rtw8852a: DMA stop failed: " + dma_error);
            if (operation_ok) failure.clear();
            append_failure(failure, "DMA stop: " + dma_error);
            operation_ok = false;
        }
    }
    if (power_attempted) {
        std::string power_error;
        if (!rtw89::ax::power_off(proxy, state, power_error, log)) {
            log("rtw8852a: power_off failed: " + power_error);
            if (operation_ok) failure.clear();
            append_failure(failure, "power_off: " + power_error);
            operation_ok = false;
        } else {
            log("rtw8852a: power_off complete");
        }
    }
    proxy.close();

    if (!operation_ok) {
        if (failure.empty()) failure = "unknown AX TX probe failure";
        log("RESULT failed: " + failure);
        return 1;
    }
    log("RESULT ok: reached " + std::string(loopback ? "loopback" : "tx"));
    return 0;
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    enum class Command { None, Id, Efuse, Fw, Mac, Phy, Rx, Tx, Loopback };
    Command command = Command::None;
    bool log_set = false;
    bool fw_dir_set = false;
    bool phy_stop_after_set = false;
    bool rx_option_set = false;
    bool rx_ch_set = false;
    bool rx_width_set = false;
    bool rx_sec_set = false;
    std::uint8_t rx_channel = 6;
    std::uint8_t rx_width = 20;
    unsigned rx_seconds = 10;
    bool tx_broadcast = false;
    bool tx_count_set = false;
    bool tx_rate_set = false;
    bool tx_country_set = false;
    bool tx_mac_set = false;
    bool tx_ssid_set = false;
    bool tx_allow_no_echo = false;
    bool tx_qos_null = false;
    bool tx_no_coex = false;
    bool tx_coex_groups_set = false;
    std::uint16_t tx_coex_groups = rtw89::ax::kCoexGroupAll;
    rtw89::ax::Rtw8852aGrantDiag tx_grant_diag = rtw89::ax::Rtw8852aGrantDiag::None;
    bool tx_grant_diag_set = false;
    bool tx_bssid_set = false;
    rtw89::ax::Rtw8852aMacAddress tx_bssid{};
    unsigned tx_count = 1;
    std::uint16_t tx_rate_mbps = 6;
    std::string tx_ssid;
    std::string tx_country = "CN";
    rtw89::ax::Rtw8852aMacAddress tx_mac = rtw89::ax::kRtw8852aDefaultMac;
    std::filesystem::path log_path;
    std::filesystem::path fw_dir = L"third_party/linux-firmware-rtw8922a";
    rtw89::ax::PhyStopAfter phy_stop_after = rtw89::ax::PhyStopAfter::None;
    const auto parse_unsigned = [](std::wstring_view text, unsigned long& value) {
        try {
            std::size_t used = 0;
            const std::wstring copy(text);
            const unsigned long parsed = std::stoul(copy, &used, 10);
            if (used != copy.size()) return false;
            value = parsed;
            return true;
        } catch (const std::exception&) {
            return false;
        }
    };
    for (int i = 1; i < argc; ++i) {
        const std::wstring_view arg(argv[i]);
        if (arg == L"--log") {
            if (log_set || ++i == argc) {
                std::fputs(kUsage, stderr);
                return 2;
            }
            log_path = argv[i];
            log_set = true;
        } else if (arg == L"--fw-dir") {
            if (fw_dir_set || ++i == argc) {
                std::fputs(kUsage, stderr);
                return 2;
            }
            fw_dir = argv[i];
            fw_dir_set = true;
        } else if (arg == L"--phy-stop-after") {
            if (phy_stop_after_set || ++i == argc) {
                std::fputs(kUsage, stderr);
                return 2;
            }
            const std::wstring_view stage(argv[i]);
            if (stage == L"reset") phy_stop_after = rtw89::ax::PhyStopAfter::ResetBbRf;
            else if (stage == L"bb") phy_stop_after = rtw89::ax::PhyStopAfter::BbTable;
            else if (stage == L"txpwr") phy_stop_after = rtw89::ax::PhyStopAfter::TxpwrUnit;
            else if (stage == L"bbreset") phy_stop_after = rtw89::ax::PhyStopAfter::BbReset;
            else if (stage == L"rfa") phy_stop_after = rtw89::ax::PhyStopAfter::RfPathA;
            else {
                std::fputs(kUsage, stderr);
                return 2;
            }
            phy_stop_after_set = true;
        } else if (arg == L"--ch") {
            unsigned long parsed = 0;
            if (rx_ch_set || ++i == argc || !parse_unsigned(argv[i], parsed) ||
                parsed < 1 || parsed > 177) {
                std::fputs(kUsage, stderr);
                return 2;
            }
            rx_channel = static_cast<std::uint8_t>(parsed);
            rx_option_set = true;
            rx_ch_set = true;
        } else if (arg == L"--width") {
            unsigned long parsed = 0;
            if (rx_width_set || ++i == argc || !parse_unsigned(argv[i], parsed) ||
                parsed != 20) {
                std::fputs("rtw8852aprobe: rx currently supports only --width 20\n", stderr);
                return 2;
            }
            rx_width = static_cast<std::uint8_t>(parsed);
            rx_option_set = true;
            rx_width_set = true;
        } else if (arg == L"--sec") {
            unsigned long parsed = 0;
            if (rx_sec_set || ++i == argc || !parse_unsigned(argv[i], parsed) ||
                parsed < 1 || parsed > 120) {
                std::fputs("rtw8852aprobe: --sec must be 1..120\n", stderr);
                return 2;
            }
            rx_seconds = static_cast<unsigned>(parsed);
            rx_option_set = true;
            rx_sec_set = true;
        } else if (arg == L"--allow-no-echo") {
            if (tx_allow_no_echo) { std::fputs(kUsage, stderr); return 2; }
            tx_allow_no_echo = true;
        } else if (arg == L"--broadcast") {
            if (tx_broadcast || command == Command::Loopback) { std::fputs(kUsage, stderr); return 2; }
            tx_broadcast = true;
        } else if (arg == L"--qos-null") {
            if (tx_qos_null) { std::fputs(kUsage, stderr); return 2; }
            tx_qos_null = true;
        } else if (arg == L"--no-coex") {
            if (tx_no_coex) { std::fputs(kUsage, stderr); return 2; }
            tx_no_coex = true;
        } else if (arg == L"--coex-minimal") {
            if (tx_coex_groups_set || ++i == argc) {
                std::fputs("rtw8852aprobe: --coex-minimal expects MASK once (decimal, hex 0xNNN; allowed 0..0x7ff)\n", stderr);
                return 2;
            }
            const std::wstring raw(argv[i]);
            if (raw.empty()) { std::fputs("rtw8852aprobe: --coex-minimal mask missing\n", stderr); return 2; }
            try {
                std::wstring digits = raw;
                int base = 10;
                if (digits.size() > 2 && digits[0] == L'0' && (digits[1] == L'x' || digits[1] == L'X')) {
                    digits = digits.substr(2);
                    base = 16;
                }
                std::size_t used = 0;
                const unsigned long parsed = std::stoul(digits, &used, base);
                if (digits.empty() || used != digits.size() || parsed > rtw89::ax::kCoexGroupAll) {
                    std::fputs("rtw8852aprobe: --coex-minimal mask must be 0..0x7ff (11 groups)\n", stderr);
                    return 2;
                }
                tx_coex_groups = static_cast<std::uint16_t>(parsed);
            } catch (const std::exception&) {
                std::fputs("rtw8852aprobe: --coex-minimal mask parse failed\n", stderr);
                return 2;
            }
            tx_coex_groups_set = true;
        } else if (arg == L"--grant-diag") {
            if (tx_grant_diag_set || ++i == argc) {
                std::fputs("rtw8852aprobe: --grant-diag expects exactly one of scoreboard|wonly|none\n", stderr);
                return 2;
            }
            const std::wstring_view mode(argv[i]);
            if (mode == L"scoreboard") tx_grant_diag = rtw89::ax::Rtw8852aGrantDiag::Scoreboard;
            else if (mode == L"wonly") tx_grant_diag = rtw89::ax::Rtw8852aGrantDiag::WOnly;
            else if (mode == L"none") tx_grant_diag = rtw89::ax::Rtw8852aGrantDiag::None;
            else {
                std::fputs("rtw8852aprobe: --grant-diag expects scoreboard|wonly|none\n", stderr);
                return 2;
            }
            tx_grant_diag_set = true;
        } else if (arg == L"--bssid") {
            if (tx_bssid_set || ++i == argc || !parse_mac_wide(argv[i], tx_bssid)) {
                std::fputs("rtw8852aprobe: --bssid expects aa:bb:cc:dd:ee:ff\n", stderr); return 2;
            }
            tx_bssid_set = true;
        } else if (arg == L"--count") {
            unsigned long parsed = 0;
            if (tx_count_set || ++i == argc || !parse_unsigned(argv[i], parsed) || parsed < 1 || parsed > 256) {
                std::fputs("rtw8852aprobe: --count must be 1..256\n", stderr); return 2;
            }
            tx_count = static_cast<unsigned>(parsed); tx_count_set = true;
        } else if (arg == L"--rate") {
            unsigned long parsed = 0; rtw89::ax::Rtw8852aLegacyRate rate;
            if (tx_rate_set || ++i == argc || !parse_unsigned(argv[i], parsed) || parsed > 65535 ||
                !rtw89::ax::rtw8852a_legacy_rate(static_cast<std::uint16_t>(parsed), rate)) {
                std::fputs("rtw8852aprobe: --rate must be a legacy Mbps value 1,2,5(5.5),11,6,9,12,18,24,36,48,54\n", stderr); return 2;
            }
            tx_rate_mbps = static_cast<std::uint16_t>(parsed); tx_rate_set = true;
        } else if (arg == L"--country") {
            if (tx_country_set || ++i == argc || !parse_country_wide(argv[i], tx_country)) { std::fputs(kUsage, stderr); return 2; }
            tx_country_set = true;
        } else if (arg == L"--mac") {
            if (tx_mac_set || ++i == argc || !parse_mac_wide(argv[i], tx_mac)) {
                std::fputs("rtw8852aprobe: --mac expects aa:bb:cc:dd:ee:ff\n", stderr); return 2;
            }
            tx_mac_set = true;
        } else if (arg == L"--ssid") {
            if (tx_ssid_set || ++i == argc || !parse_ascii_string_wide(argv[i], tx_ssid, 32)) {
                std::fputs("rtw8852aprobe: --ssid must be 0..32 printable ASCII bytes\n", stderr); return 2;
            }
            tx_ssid_set = true;
        } else if (arg == L"id" && command == Command::None) {
            command = Command::Id;
        } else if (arg == L"efuse" && command == Command::None) {
            command = Command::Efuse;
        } else if (arg == L"fw" && command == Command::None) {
            command = Command::Fw;
        } else if (arg == L"mac" && command == Command::None) {
            command = Command::Mac;
        } else if (arg == L"phy" && command == Command::None) {
            command = Command::Phy;
        } else if (arg == L"rx" && command == Command::None) {
            command = Command::Rx;
        } else if (arg == L"tx" && command == Command::None) {
            command = Command::Tx;
        } else if (arg == L"loopback" && command == Command::None) {
            command = Command::Loopback;
        } else {
            std::fputs(kUsage, stderr);
            return 2;
        }
    }
    const bool probe_channel_valid =
        (rx_channel >= 1 && rx_channel <= 14) ||
        rtw89::make_channel(rtw89::Band::Ghz5, rx_channel, 0, 20).has_value();
    if (command == Command::None || !probe_channel_valid ||
        (rx_channel > 14 && command != Command::Rx && command != Command::Tx &&
         command != Command::Loopback) ||
        (fw_dir_set && command != Command::Fw && command != Command::Mac &&
         command != Command::Phy && command != Command::Rx && command != Command::Tx &&
         command != Command::Loopback) ||
        (phy_stop_after_set && command != Command::Phy) ||
        (rx_option_set && command != Command::Rx && command != Command::Tx &&
         command != Command::Loopback) ||
        (rx_sec_set && command != Command::Rx) ||
        ((tx_count_set || tx_rate_set || tx_country_set) &&
         command != Command::Tx && command != Command::Loopback) ||
        ((tx_mac_set || tx_ssid_set) && command != Command::Tx &&
         command != Command::Loopback) ||
        (tx_broadcast && command != Command::Tx) ||
        (tx_allow_no_echo && command != Command::Loopback) ||
        (tx_qos_null && command != Command::Tx) ||
        (tx_no_coex && command != Command::Tx) ||
        (tx_coex_groups_set && command != Command::Tx) ||
        (tx_no_coex && tx_coex_groups_set) ||
        (tx_grant_diag_set && command != Command::Tx) ||
        (tx_bssid_set && (!tx_qos_null || command != Command::Tx)) ||
        (tx_qos_null && (!tx_bssid_set || tx_broadcast || tx_ssid_set)) ||
        (tx_ssid_set && !tx_broadcast)) {
        std::fputs(kUsage, stderr);
        return 2;
    }

    // Resolve the verified TX profile here.  Defaults apply only to the real
    // over-air `tx` command.  rx and loopback keep their previously validated
    // RX-safe path (no coex/WONLY changes).  Explicit debug flags override.
    bool effective_coex = false;
    std::uint16_t effective_groups = tx_coex_groups;
    rtw89::ax::Rtw8852aGrantDiag effective_grant = tx_grant_diag;
    if (command == Command::Tx) {
        if (tx_no_coex) {
            effective_coex = false;
            if (!tx_grant_diag_set) effective_grant = rtw89::ax::Rtw8852aGrantDiag::None;
        } else {
            effective_coex = true;
            if (!tx_coex_groups_set) effective_groups = rtw89::ax::kCoexTxDefaultGroups;
            if (!tx_grant_diag_set) effective_grant = rtw89::ax::Rtw8852aGrantDiag::WOnly;
        }
    } else { // loopback (and no other command reaches this dispatcher)
        effective_coex = false;
        effective_groups = 0;
        effective_grant = rtw89::ax::Rtw8852aGrantDiag::None;
    }

    std::ofstream log_file;
    if (log_set) {
        log_file.open(log_path, std::ios::app);
        if (!log_file) {
            std::fputs("rtw8852aprobe: could not open --log file for append\n", stderr);
            return 2;
        }
    }
    const auto started = std::chrono::steady_clock::now();
    const auto log = [&](const std::string& line) {
        const double elapsed =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
        char stamp[32]{};
        std::snprintf(stamp, sizeof(stamp), "[%8.3f] ", elapsed);
        std::printf("%s%s\n", stamp, line.c_str());
        std::fflush(stdout);
        if (log_file) log_file << stamp << line << std::endl;
    };

    if (command == Command::Id) return run_id(log);
    if (command == Command::Efuse) return run_efuse(log);
    if (command == Command::Fw) return run_fw(fw_dir, log);
    if (command == Command::Mac) return run_mac(fw_dir, log);
    if (command == Command::Phy) return run_phy(fw_dir, log, phy_stop_after);
    if (command == Command::Rx) return run_rx(fw_dir, log, rx_channel, rx_width, rx_seconds);
    return run_tx_family(fw_dir, log, command == Command::Loopback, rx_channel,
                         rx_width, tx_count, tx_rate_mbps, tx_country, tx_mac,
                         tx_broadcast, tx_ssid, tx_allow_no_echo, tx_qos_null, tx_bssid,
                         effective_coex, effective_groups, effective_grant);
}

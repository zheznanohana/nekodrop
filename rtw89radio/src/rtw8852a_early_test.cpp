// SPDX-License-Identifier: GPL-2.0-only
// Standalone offline runner for the RTL8852A early power/eFuse module.
//
//   clang++ -std=c++20 -I nekodrop-src/radiocommon/include -I nekodrop-src/rtw89radio/src \
//       nekodrop-src/rtw89radio/src/rtw8852a_early.cpp \
//       nekodrop-src/rtw89radio/src/rtw8852a_early_test.cpp -o /tmp/rtw8852a_early_test
//   /tmp/rtw8852a_early_test
//
// RegProxy is defined in radiocommon/src/proxy.cpp (Windows / driver IOCTL), so
// this file provides minimal out-of-line stubs just to satisfy the linker on
// non-Windows hosts.  rtw8852a_early_selftest() never calls them (all its IO is
// the in-process FakeProxy inside rtw8852a_early.cpp).  This file is a separate
// executable and must NOT be added to rtw89core; inside the normal Windows
// build call rtw89::ax::rtw8852a_early_selftest() from tests/rtw89_selftest.cpp
// (rtw89core already links the real RegProxy).
#include "rtw8852a_early.h"

#include <cstdint>
#include <iostream>
#include <string>

// --- linker-only RegProxy stubs (never reached by the selftest) -------------
uint8_t RegProxy::read8(uint32_t) { return 0xFFu; }
uint16_t RegProxy::read16(uint32_t) { return 0xFFFFu; }
uint32_t RegProxy::read32(uint32_t) { return 0xFFFFFFFFu; }
bool RegProxy::write8(uint32_t, uint8_t) { return false; }
bool RegProxy::write16(uint32_t, uint16_t) { return false; }
bool RegProxy::write32(uint32_t, uint32_t) { return false; }

int main() {
    std::string report;
    const int failures = rtw89::ax::rtw8852a_early_selftest(&report);
    std::cout << report;
    std::cout << (failures == 0 ? "PASS" : "FAIL") << " rtw8852a_early_selftest: " << failures
              << " failure(s)\n";
    return failures == 0 ? 0 : 1;
}

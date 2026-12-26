// SPDX-License-Identifier: GPL-2.0-only
/* Thin Realtek (10EC) adapter over radiocommon's canonical RegProxy.
 * open() keeps the original RTL8922AE (10EC:8922) match for existing callers;
 * open_for() selects another Realtek device (for example 10EC:8852), and
 * open_any() opens any Realtek register-proxy interface for identification. */
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winioctl.h>

#include "regproxy_ioctl.h"
#include "proxy.h"

class Rtw89Proxy : public RegProxy {
public:
  bool open(std::string &error) { return RegProxy::open(error, 0x10ECu, 0x8922u); }
  bool open_for(uint16_t device, std::string &error) {
    return RegProxy::open(error, 0x10ECu, device);
  }
  bool open_any(std::string &error) { return RegProxy::open(error, 0x10ECu, 0u); }
  bool batch(std::span<REGPROXY_OP> ops) { return RegProxy::batch_raw(ops); }
  bool set_close_ops(std::span<const REGPROXY_OP> ops) { return RegProxy::set_close_ops_raw(ops); }
};

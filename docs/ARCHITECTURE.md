# Architecture overview

English · [简体中文](ARCHITECTURE.zh-CN.md) · [Back to README](readme/README.en.md) · [How it works](HOW-IT-WORKS.md)

This is the **current architecture** of nekodrop `v3.0.5-alpha`. The Windows client handles interaction, Rust engines transfer files, and a separate Rust service manages the network adapter. Built-in protocols use neither Python nor a fallback engine.

[![nekodrop current architecture: a C# client controls Rust engines and a separate system service. File data travels over AWDL or the LAN.](architecture.svg)](architecture.svg)

**Solid teal lines** carry file data. **Dashed purple lines** carry commands and status events. The system service manages the adapter without handling file contents.

## How does a file reach another device?

1. **Choose a device.** Start from the radar in `nekodrop.exe`, the tray, or the Explorer context menu. The client routes the request to the appropriate engine and displays approvals, progress, and results. A relay rule can forward a received file to another engine based on the devices involved.
2. **Select the protocol.** The Rust core loads engines on demand. Each engine handles its own discovery, handshake, and transfer. [`nekodrop-transfer`](https://github.com/zheznanohana/nekodrop/tree/8e6e9910bf12f47611a750dfe57b8712c73f139d/rust/crates/nekodrop-transfer) provides shared file naming, disk space checks, progress tracking, and atomic writes.
3. **Use the appropriate network.** AirDrop uses `awdl0`, the IPv6 interface provided by `awdld` and Wintun. LocalSend, Quick Share, Huawei Share, MTA, and Xiaomi Share can use the LAN. Native Windows Wi-Fi and Ethernet bypass the radio programs shown below the LAN. In concurrent mode, a TAP adapter bridges LAN traffic to the radio.

## What manages the adapter?

The client talks over a named pipe to `NekoDropService`, which runs as SYSTEM. The service identifies the adapter, switches between concurrent and on-demand modes, manages Wi-Fi connections, monitors the radio process, and returns the adapter to Windows when needed.

The five radio backends are alternatives. The service selects one for the chipset. PCIe and CNVi adapters use a UMDF register proxy, while supported USB adapters use WinUSB. See [card compatibility](COMPATIBILITY.md) for supported modes.

## How do plugins fit in?

Built-in modules and third-party plugins share the `plugin.json` format. `PluginHost` starts third-party plugins in separate processes, exchanges JSON Lines messages, and enforces manifest permissions. The client verifies the signed [official store](https://github.com/zheznanohana/nekodrop-store) index and flags unreviewed sources. See the [module guide](MODULE-GUIDE.md) and [plugin specification](PLUGINS.md).

## Implementation and testing

Rust engines handle all six built-in protocols shown in the diagram. Interoperability with physical devices still needs verification. See [protocol routing](https://github.com/zheznanohana/nekodrop/blob/8e6e9910bf12f47611a750dfe57b8712c73f139d/rust/crates/nekodrop-core/src/transport.rs), the [Rust workspace](https://github.com/zheznanohana/nekodrop/blob/8e6e9910bf12f47611a750dfe57b8712c73f139d/rust/Cargo.toml), and the [changelog](https://github.com/zheznanohana/nekodrop/blob/8e6e9910bf12f47611a750dfe57b8712c73f139d/CHANGELOG.md).

Further reading: [Design notes](DESIGN.md) · [Client and service](CLIENT.md)

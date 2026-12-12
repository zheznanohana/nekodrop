# Architecture overview

English · [简体中文](ARCHITECTURE.zh-CN.md) · [Back to README](readme/README.en.md) · [How it works](HOW-IT-WORKS.md)

This is the **current architecture** of nekodrop `v3.0.5-alpha`. The Windows client handles interaction, Rust engines transfer files, and a separate Rust service manages the network adapter. Built-in protocols use neither Python nor a fallback engine.

```mermaid
flowchart TB
    subgraph Peers["Nearby Devices · Six Sharing Protocols"]
        direction LR
        Apple["Apple Devices<br/>iPhone · iPad · Mac<br/>Native AirDrop (AWDL + BLE)"]
        Android["Android MTA Phones<br/>OPPO · OnePlus · realme and more<br/>MTA v2 (BLE + LAN)"]
        Xiaomi["Xiaomi / HyperOS (Experimental)<br/>Xiaomi Share (LAN)"]
        QsPeer["Quick Share Devices (Experimental)<br/>Pixel · Samsung · others"]
        HwPeer["Huawei / HarmonyOS (Experimental)<br/>Huawei Share (LAN)"]
        LocalSend["Cross-Platform Peers<br/>LocalSend v2 (mTLS LAN)"]
    end

    subgraph Store["Plugin Store (GitHub)"]
        direction LR
        Official["nekodrop-store (official)<br/>Listed after review · index.json signed (ECDSA P-256)"]
        Sources["Sources you add<br/>Any module or catalog repository (not reviewed)"]
    end

    subgraph Client["User Session · nekodrop.exe (C# WPF)"]
        direction TB
        UI["User Interface<br/>Radar / List / Grid · Tray · Explorer Menu · Finder Window · Toasts"]
        Modules["Module Layer (one plugin.json format)<br/>Settings → Plugins: nekodrop's own modules on/off (modules.json)<br/>Settings → Store: install · update · from file · submit"]
        Relay["Rule-Based Cross-Ecosystem Relay<br/>One-way / two-way per-device rules"]
        subgraph Engines["Rust Protocol Core · nekodrop-core / nekodrop-transfer"]
            direction LR
            AirDropEng["AirDrop (Rust)<br/>mDNS · HTTPS 8771 · BLE Wake"]
            subgraph Host["LAN Protocols · Loaded when on, released when off"]
                direction LR
                MtaEng["MTA (Rust)<br/>BLE + LAN"]
                LsEng["LocalSend (Rust)<br/>mTLS · 53317"]
                QsEng["Quick Share (Rust)<br/>mDNS · UKEY2"]
                HwEng["Huawei Share (Rust)<br/>CoAP · DFile"]
            end
            MiEng["Xiaomi Share (Rust)<br/>Account Lyra both ways · QR fallback"]
            Plugins["Third-Party Modules (PluginHost)<br/>Own process · JSON lines<br/>Enforced permissions · Own settings"]
        end
        UI --- Modules
        UI --- Relay
        Relay <--> AirDropEng
        Relay <--> Host
        Modules -. "on/off · install" .-> Host
        Modules -. "on/off · install" .-> Plugins
    end

    subgraph NetSvc["Virtual Interfaces & System Service"]
        direction LR
        Awdl["awdl0 Virtual Interface<br/>Wintun IPv6 · awdld (OWL AWDL Stack)"]
        Lan["LAN Data Path (IPv4)<br/>nekodrop TAP Adapter<br/>or Native Windows Wi-Fi / Ethernet"]
        Svc["NekoDropService (Rust · SYSTEM)<br/>Card Catalog · Concurrent / On-Demand · Wi-Fi Manager · Watchdogs<br/>One backend per vendor: Intel / MediaTek / Realtek<br/>One chip module per chip family (launch and behaviour)"]
    end

    subgraph Driver["Pure User-Mode Radio & Hardware (No Kernel Driver by Default)"]
        direction TB
        Radio["5 User-Mode Radio Programs (C / C++ · one per chip)<br/>Intel: iwxradio (AX200~AX211 / AX203 / 9560 / BE200 / BE201)<br/>MediaTek: mtradio (MT7902 / MT7925 / MT7927) · mtkradio (MT7921 / MT7922)<br/>Realtek: devourer (RTL8852BE / CE / RTL8822CE) · rtw89radio (RTL8922AE), AirDrop only"]
        Proxy["UMDF Register-Proxy Driver (winawdl_regproxy) · WinUSB for USB cards<br/>User-Mode DMA · No Secure Boot Off / No Test Signing"]
        Nic["PCIe / CNVi / USB Wi-Fi Card<br/>MAC 0: AWDL (ch 6 / 44 / 149) · MAC 1: Router Wi-Fi Station"]
        Radio --> Proxy --> Nic
    end

    Official -->|"signature checked"| Modules
    Sources -->|"marked not reviewed"| Modules

    Apple <-->|"AWDL + BLE"| AirDropEng
    Android <-->|"BLE + LAN"| MtaEng
    LocalSend <-->|"LAN 53317"| LsEng
    Xiaomi <-->|"LAN"| MiEng
    QsPeer <-->|"LAN"| QsEng
    HwPeer <-->|"LAN"| HwEng

    AirDropEng <--> Awdl
    Host <--> Lan
    MiEng <--> Lan
    Plugins <--> Lan
    UI -.->|"JSON Named Pipe"| Svc

    Awdl <-->|"Lock-Free SHM"| Radio
    Lan <-->|"Ethernet Bridge (Concurrent)"| Radio
    Svc -->|"Card Ownership & Supervision"| Radio

    style Peers fill:transparent,stroke:#8b5cf6,stroke-width:1.5px
    style Store fill:transparent,stroke:#ec4899,stroke-width:1.5px
    style Client fill:transparent,stroke:#3b82f6,stroke-width:1.5px
    style Engines fill:transparent,stroke:#60a5fa,stroke-dasharray: 4 3
    style Host fill:transparent,stroke:#94a3b8,stroke-dasharray: 2 2
    style NetSvc fill:transparent,stroke:#10b981,stroke-width:1.5px
    style Driver fill:transparent,stroke:#f59e0b,stroke-width:1.5px
```

The system service manages the adapter without handling file contents.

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

Rust engines handle all six built-in protocols shown in the diagram. See [protocol routing](https://github.com/zheznanohana/nekodrop/blob/8e6e9910bf12f47611a750dfe57b8712c73f139d/rust/crates/nekodrop-core/src/transport.rs), the [Rust workspace](https://github.com/zheznanohana/nekodrop/blob/8e6e9910bf12f47611a750dfe57b8712c73f139d/rust/Cargo.toml), and the [changelog](https://github.com/zheznanohana/nekodrop/blob/8e6e9910bf12f47611a750dfe57b8712c73f139d/CHANGELOG.md).

Further reading: [Design notes](DESIGN.md) · [Client and service](CLIENT.md)

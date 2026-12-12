# 全景架构

[English](ARCHITECTURE.md) · 简体中文 · [返回 README](../README.md) · [工作原理](HOW-IT-WORKS.zh-CN.md)

这是 nekodrop `v3.0.5-alpha` 的**当前架构**。Windows 客户端负责交互，Rust 协议引擎负责收发，Rust 系统服务负责网卡。内置协议不依赖 Python，也不再启动旧引擎作为备用。

```mermaid
flowchart TB
    subgraph Peers["周边设备 · 六种互传协议"]
        direction LR
        Apple["Apple 设备<br/>iPhone · iPad · Mac<br/>原生 AirDrop（AWDL + BLE）"]
        Android["安卓互传联盟机型<br/>OPPO · 一加 · 真我等<br/>MTA v2（BLE + 局域网）"]
        Xiaomi["小米 / 澎湃 OS 设备（实验性）<br/>小米互传（局域网）"]
        QsPeer["Quick Share 设备（实验性）<br/>Pixel · 三星等"]
        HwPeer["华为 / 鸿蒙设备（实验性）<br/>华为分享（局域网）"]
        LocalSend["全平台设备<br/>LocalSend v2（mTLS 局域网）"]
    end

    subgraph Store["插件商店（GitHub）"]
        direction LR
        Official["nekodrop-store 官方商店<br/>PR 审核后上架 · index.json 签名（ECDSA P-256）"]
        Sources["用户添加的来源<br/>任意模块仓库 / 目录仓库（未审核）"]
    end

    subgraph Client["用户会话 · nekodrop.exe（C# WPF）"]
        direction TB
        UI["交互入口<br/>雷达 / 列表 / 网格 · 托盘 · 右键菜单 · 访达窗口 · 通知"]
        Modules["模块层（统一 plugin.json 格式）<br/>设置 → 插件：开关自带模块（modules.json）<br/>设置 → 商店：安装 · 更新 · 从文件安装 · 上传到商店"]
        Relay["跨生态规则中继<br/>按设备规则单向 / 双向转发"]
        subgraph Engines["Rust 协议核心 · nekodrop-core / nekodrop-transfer"]
            direction LR
            AirDropEng["AirDrop（Rust）<br/>mDNS · HTTPS 8771 · BLE 唤醒"]
            subgraph Host["局域网协议 · 打开才加载，关掉即释放"]
                direction LR
                MtaEng["互传联盟（Rust）<br/>BLE + 局域网"]
                LsEng["LocalSend（Rust）<br/>mTLS · 53317"]
                QsEng["Quick Share（Rust）<br/>mDNS · UKEY2"]
                HwEng["华为分享（Rust）<br/>CoAP · DFile"]
            end
            MiEng["小米互传（Rust）<br/>账号 Lyra 双向收发 · 扫码回退"]
            Plugins["第三方模块（PluginHost）<br/>独立进程 · JSON lines<br/>权限强制执行 · 自带设置项"]
        end
        UI --- Modules
        UI --- Relay
        Relay <--> AirDropEng
        Relay <--> Host
        Modules -. "开关 / 安装" .-> Host
        Modules -. "开关 / 安装" .-> Plugins
    end

    subgraph NetSvc["虚拟网络接口与系统服务"]
        direction LR
        Awdl["awdl0 虚拟网卡<br/>Wintun IPv6 · awdld（OWL 协议栈）"]
        Lan["局域网通道（IPv4）<br/>nekodrop TAP 虚拟网卡<br/>或 Windows 原生 Wi-Fi / 有线"]
        Svc["NekoDropService（Rust · SYSTEM）<br/>网卡目录 · 并发 / 按需切换 · Wi-Fi 管理 · 看门狗<br/>按厂商统一后端：Intel / MediaTek / Realtek<br/>每种芯片一个芯片模块（启动参数与运行特性）"]
    end

    subgraph Driver["纯用户态无线电与硬件层（默认零内核驱动）"]
        direction TB
        Radio["5 个用户态无线电程序（C / C++ · 按芯片选一个）<br/>Intel：iwxradio（AX200~AX211 / AX203 / 9560 / BE200 / BE201）<br/>MediaTek：mtradio（MT7902 / MT7925 / MT7927）· mtkradio（MT7921 / MT7922）<br/>Realtek：devourer（RTL8852BE / CE / RTL8822CE）· rtw89radio（RTL8922AE），仅 AirDrop"]
        Proxy["UMDF 寄存器代理驱动（winawdl_regproxy）· USB 网卡走 WinUSB<br/>用户态 DMA · 无需关闭安全启动 / 测试签名"]
        Nic["PCIe / CNVi / USB 无线网卡<br/>MAC 0：AWDL（ch 6 / 44 / 149）· MAC 1：路由器 Wi-Fi 上网"]
        Radio --> Proxy --> Nic
    end

    Official -->|"验签后列出"| Modules
    Sources -->|"标「未审核」"| Modules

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
    UI -.->|"JSON 命名管道"| Svc

    Awdl <-->|"无锁 SHM"| Radio
    Lan <-->|"以太网桥接（并发模式）"| Radio
    Svc -->|"接管 / 还卡 / 监管"| Radio

    style Peers fill:transparent,stroke:#8b5cf6,stroke-width:1.5px
    style Store fill:transparent,stroke:#ec4899,stroke-width:1.5px
    style Client fill:transparent,stroke:#3b82f6,stroke-width:1.5px
    style Engines fill:transparent,stroke:#60a5fa,stroke-dasharray: 4 3
    style Host fill:transparent,stroke:#94a3b8,stroke-dasharray: 2 2
    style NetSvc fill:transparent,stroke:#10b981,stroke-width:1.5px
    style Driver fill:transparent,stroke:#f59e0b,stroke-width:1.5px
```

系统服务管理网卡，不经手文件内容。

## 一份文件怎么到达对方？

1. **选择设备。** 在 `nekodrop.exe` 的雷达、托盘或资源管理器右键菜单中选择接收方。客户端把请求交给对应的协议引擎，显示确认、进度和结果。跨生态中继按设备规则把收到的文件交给另一个引擎。
2. **匹配协议。** Rust 核心按需加载引擎。各引擎处理自己的发现、握手和收发流程；[`nekodrop-transfer`](https://github.com/zheznanohana/nekodrop/tree/8e6e9910bf12f47611a750dfe57b8712c73f139d/rust/crates/nekodrop-transfer) 统一处理文件名、磁盘空间、传输进度和原子写入。
3. **选择网络。** AirDrop 经 `awdld` 和 Wintun 提供的 IPv6 接口 `awdl0` 收发。LocalSend、Quick Share、华为分享、互传联盟和小米互传可走局域网。使用 Windows 原生 Wi-Fi 或有线网络时，文件不经过下方的无线电程序；并发模式下，TAP 虚拟网卡负责桥接。

## 谁在管理网卡？

客户端通过命名管道与以 SYSTEM 身份运行的 `NekoDropService` 通信。服务识别网卡，切换并发或按需模式，管理 Wi-Fi 连接，监控无线电程序，并在需要时把网卡交还 Windows。

图中列出的是五个**可选后端**，不是五个同时运行的进程。服务按芯片选择后端。PCIe / CNVi 网卡通过 UMDF 寄存器代理连接用户态程序，受支持的 USB 网卡使用 WinUSB。各型号支持的模式见[网卡兼容性](COMPATIBILITY.zh-CN.md)。

## 插件如何接入？

自带模块与第三方插件共用 `plugin.json`。第三方插件由 `PluginHost` 在独立进程中启动，通过 JSON Lines 交换消息，权限受清单限制。客户端验证[官方商店](https://github.com/zheznanohana/nekodrop-store)的目录签名，并标明未经审核的第三方来源。详见[模块制作指南](MODULE-GUIDE.md)和[模块规范](PLUGINS.md)。

## 实现与验证

图中的六个内置协议均由 Rust 引擎处理。参见[协议调度](https://github.com/zheznanohana/nekodrop/blob/8e6e9910bf12f47611a750dfe57b8712c73f139d/rust/crates/nekodrop-core/src/transport.rs)、[Rust 工作区](https://github.com/zheznanohana/nekodrop/blob/8e6e9910bf12f47611a750dfe57b8712c73f139d/rust/Cargo.toml)和[更新日志](https://github.com/zheznanohana/nekodrop/blob/8e6e9910bf12f47611a750dfe57b8712c73f139d/CHANGELOG.md)。

更多细节：[底层设计](DESIGN.md) · [客户端与服务](CLIENT.md)

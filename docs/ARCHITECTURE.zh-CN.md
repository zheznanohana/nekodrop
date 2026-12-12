# 全景架构

[English](ARCHITECTURE.md) · 简体中文 · [返回 README](../README.md) · [工作原理](HOW-IT-WORKS.zh-CN.md)

这是 nekodrop `v3.0.5-alpha` 的**当前架构**。Windows 客户端负责交互，Rust 协议引擎负责收发，Rust 系统服务负责网卡。内置协议不依赖 Python，也不再启动旧引擎作为备用。

[![nekodrop 当前架构：C# 界面连接 Rust 协议核心与系统服务，文件经 AWDL 或局域网传输。](architecture.zh-CN.svg)](architecture.zh-CN.svg)

图中**青色实线**表示文件数据，**紫色虚线**表示控制指令和状态事件。系统服务管理网卡，不经手文件内容。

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

图中的六个内置协议均由 Rust 引擎处理。真机互通仍需验证。参见[协议调度](https://github.com/zheznanohana/nekodrop/blob/8e6e9910bf12f47611a750dfe57b8712c73f139d/rust/crates/nekodrop-core/src/transport.rs)、[Rust 工作区](https://github.com/zheznanohana/nekodrop/blob/8e6e9910bf12f47611a750dfe57b8712c73f139d/rust/Cargo.toml)和[更新日志](https://github.com/zheznanohana/nekodrop/blob/8e6e9910bf12f47611a750dfe57b8712c73f139d/CHANGELOG.md)。

更多细节：[底层设计](DESIGN.md) · [客户端与服务](CLIENT.md)

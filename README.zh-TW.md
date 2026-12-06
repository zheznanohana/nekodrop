<p align="center">
  <img src="app/assets/nekodrop.png" width="128" alt="nekodrop">
</p>

<h1 align="center">nekodrop</h1>

<p align="center">
  <b>使用筆電內建的無線網卡在 Windows 上原生收發 AirDrop，Wi-Fi 照常上網；<br>也支援 Android 互傳聯盟、小米互傳、Google Quick Share、華為分享、LocalSend，以及跨生態規則中繼。</b><br>
  不必外接 USB 網卡，也不必停用 Secure Boot、安裝 Linux 虛擬機器或使用 Mac。<br>
  nekodrop 也提供繁體中文（台灣）操作介面。介面慣用語與檢查清單請見 <a href="terminology.md">台灣用語指南</a>。
</p>

<p align="center">
  <a href="README.md">簡體中文</a> · 繁體中文（台灣） · <a href="README.en.md">English</a> · <a href="../../releases/latest">下載</a> · <a href="docs/ARCHITECTURE.md">全景架構（英文）</a> · <a href="docs/COMPATIBILITY.md">網卡相容性（英文）</a> · <a href="#自行新增網卡支援">自行新增網卡支援</a> · <a href="docs/SPONSOR.md">硬體補助計畫（英文）</a> · <a href="CHANGELOG.md">更新日誌（簡體中文／英文）</a>
</p>

<p align="center">
  <a href="#交流群"><img alt="QQ群 1137780084" src="https://img.shields.io/badge/QQ%E7%BE%A4-1137780084-12b7f5?logo=qq&logoColor=white"></a>
  <img alt="platform" src="https://img.shields.io/badge/platform-Windows%2010%20%7C%2011%20x64-0078d4">
  <img alt="speed" src="docs/badges/speed.zh-TW.svg">
  <img alt="protocols" src="docs/badges/protocols.zh-TW.svg">
  <img alt="card" src="docs/badges/card.svg">
  <img alt="license" src="https://img.shields.io/badge/license-GPL--2.0-blue">
  <a href="#贊助"><img alt="贊助" src="https://img.shields.io/badge/%E8%B5%9E%E5%8A%A9-%E7%88%B1%E5%8F%91%E7%94%B5%20%7C%20Buy%20Me%20a%20Coffee-946ce6"></a>
</p>

<p align="center">
  <a href="https://trendshift.io/repositories/374013" target="_blank"><img src="https://trendshift.io/api/badge/trendshift/repositories/374013/daily?language=C%2B%2B" alt="zheznanohana/nekodrop | Trendshift #4 C++ Repository of the Day" width="250" height="55"></a>
</p>

<p align="center">
  <img src="docs/demo.gif" width="760" alt="實機拍攝：iPhone 與 Windows 11 用內建 Intel AX201 網卡雙向收發原生 AirDrop，同時保持 Wi-Fi 線上">
  <br>
  <sub>實機拍攝：未裝任何 App 的 iPhone ↔ Windows 11，內建 Intel AX201，全程 Wi-Fi 線上。</sub>
</p>

## 一個軟體，打通六種互傳協定

| 生態 / 協定 | 對端裝置 | 是否免裝 App | 說明 |
|---|---|---|---|
| **Apple AirDrop**（原生 AWDL） | iPhone · iPad · Mac | ✅ 原生免裝 | 直接顯示在 Apple 的 AirDrop 傳送清單中，實測雙向 **53 MB/s**；支援「僅限聯絡人」（登入 Apple ID 或匯入 Mac 憑證）與 iOS / iPadOS 26.x |
| **Android 互傳聯盟**（MTA v2，實驗性） | 已實測：OPPO · OnePlus · realme；vivo · HONOR 待實測 | ✅ 原生免裝 | 透過同一個區域網路的 Wi-Fi 連線，以 BLE 雷達自動探索裝置並雙向高速傳檔，內建隱私脫敏 BLE 診斷掃描器（預設關閉，可在設定開啟） |
| **小米互傳**（澎湃 OS / MIUI，實驗性） | Xiaomi、Redmi、澎湃 OS／MIUI | ✅ 手機內建，免裝 App | 首次使用時，在 nekodrop 掃描 QR Code 登入小米帳號；之後透過 Lyra / mDNS 自動探索同一個區域網路內的裝置，便可從電腦直接傳送到手機，不必每次重新掃描 QR Code，也不需要 ADB 或小米電腦管家。已在 Xiaomi 12S Ultra 與 17 Pro Max 實機驗證；關閉官方 `MiPcContinuity` 後仍可傳送，手機檔案與電腦 SHA-256 一致。手機 → 電腦不使用 QR Code 的接收方式仍受澎湃 OS 的 Wi-Fi Direct 要求限制；原有 QR Code 配對接收方式則會保留 |
| **Google Quick Share**（實驗性） | Pixel · Samsung · 其他內建快速分享的 Android | ✅ 原生免裝 | 連上同一個區域網路後可雙向傳送，接收前核對兩端驗證碼；手機端接收範圍需設為「所有人」，暫不支援 Wi-Fi Direct 與聯絡人模式（預設關閉，歡迎在 [#128](../../issues/128) 回饋機型） |
| **華為分享 Huawei Share**（實驗性） | 華為 · 鴻蒙手機和平板 | ✅ 原生免裝 | 連上同一個區域網路後可雙向傳送，首次傳輸需手機選「所有人可見」；基於 [anDrop](https://github.com/TakeruF/androp) 的華為分享實現（GPL-3.0），尚未在 Windows 上用華為裝置實機驗證（預設關閉） |
| **LocalSend**（v2，實驗性） | Android · iOS · macOS · Windows · Linux | 需對端安裝 LocalSend | 跨平台備援方案，支援雙向 TLS 用戶端憑證，與 AirDrop 共用同一套雷達與傳送介面（預設關閉） |
| **跨生態規則中繼**（視覺化流向圖） | AirDrop ⇄ Android 互傳 ⇄ LocalSend 任意組合 | — | 將 Windows 電腦作為本機免設定的橋接中繼站：為各裝置設定單向或雙向轉送規則，僅規則內來源自動接收並無縫轉發（Quick Share 與華為分享暫不參與中繼） |

## 核心亮點

- **雙向 53 MB/s 極速直連**：Intel AX201 實測 846 MB 檔案約 16 秒傳完、0 丟包，連發穩定不掉線，且不干擾亮屏 iPhone 的正常 Wi-Fi（[實測數據](#速度)）。
- **單張網卡同時上網與使用 AirDrop**：Intel 與 MediaTek（MT7902／MT7925／MT7922）支援**併發模式**，一張網卡可同時連上 Wi-Fi 上網並收發 AirDrop；預設沿用原網卡 MAC 位址（路由器 DHCP 固定 IP、MAC 過濾照常生效），遇到 WPA/TKIP 混合加密等舊路由器時說明原因後自動切回 Windows Wi-Fi。
- **完全在使用者模式執行，不必額外安裝核心驅動程式**：使用 UMDF 暫存器代理驅動程式與 4 套獨立使用者模式無線電後端（Intel / MediaTek / Realtek），**無需關閉 Secure Boot、無需開啟 Windows 測試模式**，遇到問題時可一鍵切回 Windows 原廠 Wi-Fi。
- **貼近 Windows 原生操作習慣**：AirDrop 風格雷達檢視、檔案總管右鍵選單第一層 **用 nekodrop 傳送**、拖檔案、網頁連結或網頁圖片拖到螢幕邊緣的浮動視窗，即可傳送給一台或多台裝置、按 Ctrl+V 貼上檔案、截圖或文字並傳送、預設傳送裝置、Windows 分享面板、系統通知預覽與一鍵複製到剪貼簿、無法傳送檔案或資料夾時會顯示清楚的說明卡（[支援的檔案類型（英文）](docs/FILE-TYPES.md)）、一鍵清空待傳送清單。
- **實驗性高階效能開關（預設關閉）**：Intel 併發模式可選開啟 **Wi-Fi 6 (HE) 上網** 與 **資料平面加速**（64 槽位 STA RX Block Ack 重排 + 雙執行緒非同步 TAP 寫入器，多執行緒下行實測 156–200 Mbps）。
- **安裝後即可自動維護**：單一安裝檔，並內建自動更新（穩定版／預覽版更新管道可選，GitHub 下載速度不理想時可改用鏡像站，安裝前驗證 SHA-256）、服務異常自動恢復，高風險實驗功能全部預設關閉。

> 想了解用戶端、模組與外掛商店、六種協定引擎、跨生態中繼、虛擬網卡與 5 個使用者模式無線電程式的協作方式，見 **[全景架構圖（英文）](docs/ARCHITECTURE.md)** 與 [工作原理（英文）](docs/HOW-IT-WORKS.md)。

## 速度

Intel AX201、Windows 11、`v2.2.9+`，開啟高吞吐模式（HE80 + MTU 1500）實測：

| 方向 | 速度 | 測試 |
|---|---|---|
| 電腦 → iPhone | **53.00 MB/s**（50.55 MiB/s） | 846 MB 用 15.97 秒，Block Ack 確認率 99.85%，0 丟包 |
| iPhone → 電腦 | 淨傳輸 **53.28 MB/s**（50.81 MiB/s）· 端到端 49.66 MB/s | 846 MB 淨收 15.84 秒 / 總計 17.00 秒，0 丟包 |

Intel AX211（`v2.4.1+`，AX210 家族 A-MPDU 聚合修復後）電腦 → iPhone 社群實測 **約 20–58 MB/s**（此前 0.3–4 MB/s，見 [#133](../../pull/133)）。

其他已驗證參考：Realtek RTL8852CE 按需模式約 **24.5 MB/s**；MediaTek MT7902 雙向 A-MPDU 接收約 **15 MB/s**；Intel 併發模式開啟資料平面加速後多執行緒 Wi-Fi 下行實測 **156–200 Mbps**。測試方法見 [測試方法（英文）](docs/TESTING.md)。

## 支援的無線網卡

無需購買外接 USB 網卡，直接使用筆電/主機板內建 PCIe / CNVi 無線網卡。各型號按實機驗證與實測表現分為五個支援等級：

| 等級 | 判定標準 |
|---|---|
| <img src="docs/badges/tier-diamond.png" alt="Diamond" height="24"> | 同時連 Wi-Fi（併發）+ 雙向 AirDrop 穩定，且實測**收、發均達到 20 MB/s+**（附實測記錄） |
| <img src="docs/badges/tier-platinum.png" alt="Platinum" height="24"> | 同時連 Wi-Fi（併發）+ 雙向 AirDrop 穩定可用，且能正常歸還 Windows Wi-Fi |
| <img src="docs/badges/tier-gold.png" alt="Gold" height="24"> | 按需模式下雙向 AirDrop 穩定可用，且能正常歸還 Windows Wi-Fi |
| <img src="docs/badges/tier-silver.png" alt="Silver" height="24"> | 實機已跑通雙向 AirDrop，但仍有明顯已知限制或僅單機初步驗證 |
| <img src="docs/badges/tier-bronze.png" alt="Bronze" height="24"> | 驅動程式已內建並通過編譯，或僅完成韌體 / DMA 驗證，尚未與 Apple 裝置實測雙向互傳 |
| <img src="docs/badges/tier-unsupported.png" alt="Unsupported" height="24"> | 無上游韌體或無開源使用者模式驅動路徑 |

| 廠商 | 後端 | 型號 | 網路模式 | 支援等級 |
|---|---|---|---|---|
| **Intel** | `iwxradio` | AX201（常見 Qu/QuZ CNVi，如 `43F0`） · AX211（常規） | 同時連 Wi-Fi / 按需 | <img src="docs/badges/tier-diamond.png" alt="Diamond" height="24"> |
| **Intel** | `iwxradio` | AX200 · AX210 · AX203（Arrow Lake） · AX411 / Killer AX1690 · 9560 · 9462 | 同時連 Wi-Fi / 按需 | <img src="docs/badges/tier-platinum.png" alt="Platinum" height="24"> |
| **Intel** | `iwxradio` | AX201 少見 SoF/HR2 變體（[說明](docs/AX201-SOF.md)，`7AF0` + `SUBSYS_00748086`） | 同時連 Wi-Fi / 按需 | <img src="docs/badges/tier-silver.png" alt="Silver" height="24"><br><sub>需手開 149 管道 20 MHz</sub> |
| **Intel** | `iwxradio` | AX211（Meteor Lake CNVi，`8086:7E40`，Ma） | 同時連 Wi-Fi / 按需 | <img src="docs/badges/tier-silver.png" alt="Silver" height="24"><br><sub>單機已測，異管道降速</sub> |
| **Intel** | `iwxradio` | BE201（Wi-Fi 7，CNVi，`8086:A840`） | 同時上網（實驗性）/ 按需 | <img src="docs/badges/tier-silver.png" alt="Silver" height="24"><br><sub>併發大檔案卡住、重連重啟韌體</sub> |
| **Intel** | `iwxradio` | BE200（Wi-Fi 7，MLD，`8086:272B`） | 按需（暫不支援同時連 Wi-Fi） | <img src="docs/badges/tier-bronze.png" alt="Bronze" height="24"><br><sub>待實機驗證</sub> |
| **MediaTek / AMD** | `mtradio` | MT7925 / AMD RZ717 | 5 GHz 同時連 Wi-Fi / 按需 | <img src="docs/badges/tier-diamond.png" alt="Diamond" height="24"> |
| **MediaTek / AMD** | `mtradio` | MT7902 | 5 GHz 同時連 Wi-Fi / 按需 | <img src="docs/badges/tier-platinum.png" alt="Platinum" height="24"> |
| **MediaTek / AMD** | `mtkradio` | MT7922 / AMD RZ616 | 5 GHz 同時連 Wi-Fi（實驗性）/ 按需 | <img src="docs/badges/tier-gold.png" alt="Gold" height="24"> |
| **MediaTek / AMD** | `mtkradio` | MT7921 / AMD RZ608 | 按需接管 | <img src="docs/badges/tier-bronze.png" alt="Bronze" height="24"><br><sub>待實機驗證</sub> |
| **Realtek** | `devourer` | RTL8852CE | 按需接管 | <img src="docs/badges/tier-gold.png" alt="Gold" height="24"> |
| **Realtek** | `rtw89radio` | [RTL8922AE（`10EC:8922`，Wi-Fi 7；英文）](docs/RTL8922AE.md) | 僅按需接管 | <img src="docs/badges/tier-gold.png" alt="Gold" height="24"><br><sub>實測 22–33 MB/s</sub> |
| **Realtek** | `devourer` | RTL8852BE（`10EC:B852` / `B85B`） | 按需接管 | <img src="docs/badges/tier-bronze.png" alt="Bronze" height="24"><br><sub>韌體 / DMA 已驗，待Apple實測</sub> |
| 其他 | — | 高通 Qualcomm、博通 Broadcom、Intel BE211、舊款 Intel 9260 / 9560（8–9 代平臺）、USB 網卡 | — | <img src="docs/badges/tier-unsupported.png" alt="Unsupported" height="24"> |

> **晉級與降級**：任一型號在提交對應標準的實機診斷報告與速度測試紀錄後即可晉級（Bronze → Silver → Gold → Platinum → Diamond）；若出現嚴重回歸且長期無人維護，將降回對應等級。
> 未列出的無線網卡暫不支援 AWDL。完整 PCI ID、韌體版本與新增網卡支援指南見 **[網卡相容性（英文）](docs/COMPATIBILITY.md)** · **[網卡狀態與新增網卡支援（英文）](docs/CARDS.md)**。

## 自行新增網卡支援

如果你的網卡不在相容性清單中，可以參考儲存庫內建的 [**`add-wifi-card` 技能（英文）**](.agents/skills/add-wifi-card/SKILL.md)。它會帶你辨識晶片和網卡版本，判斷能否沿用現有後端，或需要移植哪些部分，再指導你建置並驗證雙向 AirDrop 和還原 Windows Wi-Fi。

1. 複製儲存庫，在程式設計助理中開啟 `nekodrop` 倉庫根目錄。技能隨原始碼提供，無需單獨安裝。

   ```powershell
   git clone https://github.com/zheznanohana/nekodrop.git
   cd nekodrop
   ```

2. 在 **裝置管理員 → 網路介面卡 → 內容 → 詳細資料 → 硬體識別碼** 複製第一條完整 ID，並準備 Windows 版本。也可以用[診斷報告（英文）](docs/SUPPORT.md#reporting-a-problem-the-diagnostic-report)取得資訊。
3. 在 Codex 中呼叫 `$add-wifi-card`，在 Claude Code 中呼叫 `/add-wifi-card`。其他助理可以直接閱讀 [英文技能說明](.agents/skills/add-wifi-card/SKILL.md)，也可以手動按照指南操作。

> 請用 `add-wifi-card` 評估並支援我的網卡。硬體識別碼是 `<完整硬體識別碼>`，系統是 `<Windows 版本和內部版本號>`。請先判斷能否沿用現有後端，並以按需模式驗證雙向 AirDrop 為目標。

實際可用範圍以目標網卡的 Windows 實機結果為準。新的晶片、匯流排或韌體介面可能需要單獨移植。如需自購網卡參與社群支援，可檢視 **[硬體支援補助計畫與收支明細（英文）](docs/SPONSOR.md)** 申請補助。

## 安裝與還原

1. 確認環境：**Windows 10 2004+ / Windows 11 x64**、受支援的無線網卡、開啟藍牙。
2. 如需指定介面語言，前往 **設定 → 一般 → 語言**，選擇 **繁體中文（台灣）**；「自動」會依 Windows 顯示語言判斷。
3. 從 **[Releases](../../releases/latest)** 下載 `nekodrop-<版本>-setup.exe` 並執行（安裝檔目前尚未購買商業程式碼簽章；若 Windows SmartScreen 彈出提示，點選「其他資訊 → 仍要執行」即可；所有執行檔皆由本開源儲存庫建置，詳見[隱私說明（英文）](docs/PRIVACY.md)）。
4. 點選系統匣中的紫色小貓，開啟 **允許接收**；將 iPhone 的 AirDrop 設為 **所有人（10 分鐘）**（或登入 Apple ID 開啟「僅限聯絡人」）。
5. 如需使用 **Android 互傳聯盟**、**小米互傳**、**Quick Share**、**華為分享**、**LocalSend** 或 **跨生態中繼**，在 **設定 → 互傳與中繼** 中按需開啟即可。（預覽版 2.7.4 起全新安裝只帶 AirDrop，先在 **設定 → 外掛** 裡啟用對應外掛；升級的使用者原有功能都保留。）

**遇到問題時可一鍵還原**：開始功能表 → **nekodrop - restore Windows Wi-Fi**，網卡會立即交還給 Windows 原廠驅動程式。更多排查見 [常見問題（英文）](docs/SUPPORT.md)。

## 介面截圖

<table>
  <tr>
    <td align="center"><img src="docs/screenshots/main-radar.png" width="260" alt="主介面：雷達"><br><sub>雷達上的附近裝置</sub></td>
    <td align="center"><img src="docs/screenshots/send.png" width="230" alt="傳送視窗"><br><sub>右鍵 → 用 nekodrop 傳送</sub></td>
    <td align="center"><img src="docs/screenshots/wifi.png" width="240" alt="Wi-Fi 視窗"><br><sub>nekodrop 自己的 Wi-Fi</sub></td>
  </tr>
</table>

更多截圖和完整功能說明：[使用指南（英文）](docs/USAGE.md)。

## 文件

> 本 README 為繁體中文（台灣）；未標示語言的技術文件連結為英文版。

| 文件 | 內容 |
|---|---|
| [台灣用語指南](terminology.md) | 操作介面用語、在地化原則與檢查清單 |
| [使用指南（英文）](docs/USAGE.md) | 所有功能、安裝細節、聯網方式、Wi-Fi 加密、僅限聯絡人、Android 互傳 / LocalSend / 中繼、更新與解除安裝 |
| [常見問題（英文）](docs/SUPPORT.md) | 常見故障排查、一鍵還原、生成脫敏診斷報告 |
| [網卡相容性（英文）](docs/COMPATIBILITY.md) · [網卡狀態（英文）](docs/CARDS.md) | 所有 PCI ID、韌體、單卡說明與新增網卡支援指南 |
| [可傳送檔案類型（英文）](docs/FILE-TYPES.md) | 檔案/資料夾傳送規則與限制說明 |
| [全景架構（英文）](docs/ARCHITECTURE.md) · [工作原理（英文）](docs/HOW-IT-WORKS.md) | 四層全景架構圖、底層原理、開發進度與從原始碼建置 |
| [致謝與程式碼來源（英文）](docs/CREDITS.md) | 貢獻者名單、上游專案與程式碼來源與授權條款 |
| [硬體支援補助計畫與收支明細（英文）](docs/SPONSOR.md) | 社群網卡支援補助規則、申請流程與收支明細 |
| [模組製作指南（英文）](docs/MODULE-GUIDE.md) · [模組規範（英文）](docs/PLUGINS.md) | 自己寫模組、權限和設定、上架外掛商店 |
| [隱私說明（英文）](docs/PRIVACY.md) | nekodrop 會連線哪些位址、傳送什麼資料 |
| [更新日誌（簡體中文／英文）](CHANGELOG.md) | 穩定版與預覽版完整變更記錄 |

## 交流群

歡迎加入 nekodrop 使用者 QQ 群，交流並分享實機測試結果：**1137780084**

<p>
  <img src="docs/community/qq-group.jpg" width="240" alt="nekodrop 使用者 QQ 群QR Code，群號 1137780084">
</p>

社群友鏈：[LINUX DO](https://linux.do/)。

## 貢獻者

[@ZyphrZero](https://github.com/ZyphrZero) 在 AX201 SoF/HR2 實機上驗證了雙向 AirDrop、不同頻寬和網路模式，見[測試紀錄（英文）](docs/AX201-SOF.md)。

感謝 [@BaiBaiAi](https://github.com/BaiBaiAi)、[@XXD051030](https://github.com/XXD051030)、[@GGBond-cer](https://github.com/GGBond-cer)、[@DaiJiequn](https://github.com/DaiJiequn)、[@sh17632](https://github.com/sh17632)、[@YiHoooong](https://github.com/YiHoooong)、[@Yanlyn](https://github.com/Yanlyn)、[@lincoo2019](https://github.com/lincoo2019)、[@CarzyBilly](https://github.com/CarzyBilly)、[@Aobing-code](https://github.com/Aobing-code)、[@Futaoj](https://github.com/Futaoj)、[@Benson5650](https://github.com/Benson5650)、[@FaithAluten](https://github.com/FaithAluten)、[@CaoLiang114](https://github.com/CaoLiang114)、[@LiGonghao3](https://github.com/LiGonghao3)、[@Zhanyuanium](https://github.com/Zhanyuanium)、[@fysdm](https://github.com/fysdm)、[@xiaohei2333](https://github.com/xiaohei2333)、[@dddd-zdf](https://github.com/dddd-zdf)、[@xiaoyueRX](https://github.com/xiaoyueRX)、[@GUOLTAI](https://github.com/GUOLTAI)、[@leod86](https://github.com/leod86)、[@jebhi](https://github.com/jebhi)，以及所有提交實機日誌和測試回饋的朋友。詳細貢獻見 [致謝](docs/CREDITS.md#contributors)。

介面翻譯（繁體中文、日語、韓語、法語、西班牙語）在 [Crowdin](https://crowdin.com/project/nekodrop) 上協作，新文案先由 AI 補齊、標為待審核，歡迎熟悉當地用語的朋友直接在網頁上校對和改譯。

歡迎在 [Issues](../../issues) 回饋問題，提交時請附上[診斷報告（英文）](docs/SUPPORT.md#reporting-a-problem-the-diagnostic-report)。

## 贊助

贊助將優先用於補助社群貢獻者自購無線網卡進行支援開發與實機測試，收支明細與申請規則公開在 **[硬體支援補助計畫與收支明細（英文）](docs/SPONSOR.md)**。

<a href="https://afdian.com/a/nanohana"><img alt="愛發電" src="https://img.shields.io/badge/%E7%88%B1%E5%8F%91%E7%94%B5-nanohana-946ce6?style=for-the-badge"></a>
<a href="https://buymeacoffee.com/nanohana"><img alt="Buy Me a Coffee" src="https://img.shields.io/badge/Buy%20Me%20a%20Coffee-nanohana-FFDD00?style=for-the-badge&logo=buymeacoffee&logoColor=black"></a>

## 授權

**GPL-2.0**（[LICENSE](LICENSE)）；打包的第三方元件保留各自的授權條款（[詳情](docs/CREDITS.md#license)）。

nekodrop 是獨立開源專案，與 Apple、Google、華為、Intel、MediaTek、Realtek 及各手機廠商無關，也未獲得其認可。AirDrop、iPhone、iPad、Mac 是 Apple Inc. 的商標；Intel 是 Intel Corporation 的商標；Quick Share、華為分享（Huawei Share）等名稱歸各自權利人所有。nekodrop 執行時會透過使用者模式代理臨時接管你的無線網卡，屬於實驗性軟體，按原樣提供，不提供任何明示或默示擔保。

## Star 趨勢

<a href="https://star-history.com/#zheznanohana/nekodrop&Date">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="https://api.star-history.com/svg?repos=zheznanohana/nekodrop&type=Date&theme=dark" />
    <source media="(prefers-color-scheme: light)" srcset="https://api.star-history.com/svg?repos=zheznanohana/nekodrop&type=Date" />
    <img alt="Star History Chart" src="https://api.star-history.com/svg?repos=zheznanohana/nekodrop&type=Date" />
  </picture>
</a>

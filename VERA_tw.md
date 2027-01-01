# VERA 卡（AppleWin 擴充卡）說明文件

本文說明本專案將 **Commander X16 的 VERA（Versatile Embedded Retro Adapter）**
晶片移植成 **AppleWin 插槽擴充卡**的規格、與 AppleWin 整合的方式、以及使用
方法。核心是 `apple2ts` 的 TypeScript 實作（`src/worker/devices/vera/`）的
C++ 移植。

> 與 VERA 相關的開發架構、建置與除錯記錄請見 `AGENTS.md`。本文件整合 VERA
> 規格、FM 實作紀錄、驗證史與 session 交接備註；舊 `VERAFM.md` 與
> `applewin-session.md` 已併入並退役。
> **註：** 本專案已與 AppleWin 上游 **master** 同步（v1.33.0.0 之後：
> Appletini ONE（slot 7）、SSI263 改良、存檔修正、spng PNG 存檔、VS2026
> 專案、CONTRIBUTING AI 政策），2027-01-01 合併。
>
> **開發模式：** 本專案之 VERA / VERAFM 擴充卡功能由人工規劃整體架構、硬體規格與測試驗證，並由 AI 工具輔助程式碼實作，符合上游 [AI Tool Use Policy](CONTRIBUTING.md#ai-tool-use-policy) 之規範。

---

> **2026-10-27 FM I/O 遷移（AI 輔助實作）：** FM 改用 `/DEVICE SELECT`，
> Slot 2 為 `$C0A0/$C0A1`，Slot 4 為 `$C0C0/$C0C1`。使用舊
> `$Cs20/$Cs21` 對映的客端程式／磁片須更新位址並重建，才能驗證 FM 播放。

## 1. 概觀

- VERA 卡可插入 **Slot 2 或 Slot 4**。
- 提供完整 VERA 顯示核心（640×480 VGA / NTSC 掃描、雙圖層、128 個精靈、
  256 色調色盤、FX 暫存器）與音效核心（16 通道 PSG + PCM FIFO）。
- 提供一條 IRQ 中斷線。
- 軟體原始碼位於 `source\VERACard\`：
  - `VERAVideo.h/.cpp` — 顯示核心（video.ts 移植）
  - `VERAAudio.h/.cpp` — 音效核心（PSG + PCM）
  - `VERASD.h/.cpp` — SD/MMC SPI 模擬
  - `VERAYM.h/.cpp` — YM2151 FM 女兒板封裝（包 `source\ymfm\`）
  - `VERACard.h/.cpp` — 插槽卡整合、IO、Update、音效緩衝、存檔

### 實作狀態

- 完整 VERA 音效已完成（PSG 已實作 16 通道 + PCM）。
- FM 女兒板（Yamaha YM2151；插座可裝真 YM2151 或 OPM2151 FPGA 替換件）已實作並完成端到端驗證，包含 `/DEVICE SELECT` I/O 遷移（2026-10-27）與 BUSY 改依 CPU cycles 計時（2027-01-01 修正）— 見 §5「FM 女兒板」。
- SD 卡 SPI（SD/MMC）已實作 — 見 §4「SD 卡 SPI」。
- 客端音樂播放（veramusic 的 Apple //e zsmstream 播放器）已驗證：TITLE.ZSM
  與 BOTHPSG.ZSM 可正常播放並乾淨地 loop，PSG、FM、PCM 都聽得到；歷史整理見 §11，詳細除錯記錄見 `AGENTS.md` → Testing。
- 本 fork 已於 2027-01-01 合併上游 v1.33.0.0 與後續修正（`83462ceb`）。Appletini ONE（slot 7）可與 VERA 共存；FM BUSY 改依 6502 cycles 計時（`31fe2f49`）恢復 60 FPS 播放 — 詳見 §10。

---

## 2. 與 AppleWin 的整合

### 2.1 IO 定址

VERA 暫存器位於所選插槽的 **Cx 區域**：`$Cs00–$CsFF`，其中 `addr & 0xff`
選定暫存器。透過 `RegisterIoHandler(slot, &IOReadC0, &IOWriteC0, &IOReadCx,
&IOWriteCx, ...)` 註冊（見 `VERACard::InitializeIO`）。

### 2.2 顯示（雙螢幕設計）

依使用者的設計理念，本實作採用「二合一」顯示：**平常顯示 Apple II 原始畫面，
只有當 VERA 軟體啟用 VERA 顯示輸出時才切換成 VERA 畫面**。

- 當 VERA 卡存在時，Video framebuffer 放大為 **680×516**
  （無邊框 **640×480**，邊框 20 寬 / 18 高）。
- `VERACard::Update()` 只在 `IsVideoOutputEnabled()` 為真時呼叫
  `UpdateDisplay()` 把 VERA 640×480 framebuffer 複製進 AppleWin framebuffer；
  否則保留 Apple II（NTSC）畫面。
- `VideoRefreshBuffer` 在 `IsVidVERAActive()` 時跳過 NTSC 重繪。
- framebuffer 為 **bottom-up**（row 0 = 底部）；VERA 與 NTSC 都用
  `(framebufferHeight - 1) - y - borderHeight` 對映。
- **上游 Appletini 共存（v1.33.0.0）：** `HasExtendedVideo()` 包含 VidHD 或
  Appletini ONE，會要求 640×400；VERA 則要求 640×480（
  `Video::GetFrameBufferBorderlessHeight` 先檢查 `HasVidVERA()`；寬度使用
  `HasVidVERA() || HasExtendedVideo()`）。VERA 輸出啟用時，
  `Win32Frame::VideoPresentScreen` 與 `Video::Video_MakeScreenShot` 會跳過
  Appletini frame，優先顯示 VERA。VERA 未啟用輸出時，Appletini 的 640×400
  canvas 會等比例置中於 640×480 viewport（上下各 40 像素黑邊）；
  `AppletiniDisplay.cpp::copyRaster` 讀 framebuffer 時同步偏移 40 列。
  `NTSC_VideoInit` 以 `!HasExtendedVideo()` 判斷 VERA-only 的橫向置中，
  避免 VidHD／Appletini 的置中重複套用。

### 2.3 IRQ

`eIRQSRC` 新增 `IS_VERA`；`VERACard::Update()` 依 `m_video.GetIRQOut()`
呼叫 `CpuIrqAssert(IS_VERA)` / `CpuIrqDeassert(IS_VERA)`。

### 2.4 音效

- 獨立的環形緩衝（`DSGetSoundBuffer` / `DSGetLock`）；
  `kDSBufferByteSize = 44100 / 60 * 3 * 2 * kNumChannels`（約 3 幀立體聲
  ≈ 50 ms），初始化時建立 **1/2 緩衝的前導量**。
- 取樣率 44100 Hz、立體聲。`UpdateSound()` 由 **DS 播放游標**驅動（不是
  CPU 時鐘）：只產生硬體實際消耗的取樣數（小數累加器），寫入速率與播放
  完全同步、零漂移。
- **混音平衡**：`mixed = (PSG + PCM) * 2 + YM`，再夾到 int16 — X16
  Developer Board 的 VERA 匯流排相對 YM2151 是兩倍（x16emu `src/audio.c`）。
  單一全音量 PSG 聲道只有滿刻度的 1/8，若 1:1 相加，PSG 會被 FM 蓋掉。

---

## 3. 顯示規格

| 項目 | 值 |
|---|---|
| framebuffer（VERA） | 640 × 480（RGBA） |
| 掃描線 / 幀 | 525（VGA） |
| 每線像素時脈 | 800（`VGA_SCAN_WIDTH`），PIXEL_FREQ = 25 MHz |
| 完整一幀週期 | 525 × 800 / 25 = **16800** |
| 圖層 | 2 |
| 精靈 | 128 |
| 調色盤 | 256 色（每色 8-bit RGB） |
| VRAM | 128 KB（0x00000–0x1FFFF），含 PSG / 調色盤 / 精靈資料區 |

### 顯示時序（AppleWin 整合）

`VERACard::Update()` 被呼叫約 **16 次 / 幀**（每次約 1000 週期的批次）。
目前做法是**依 CPU 週期即時推進**（對應 apple2ts 的 `syncVera()`）：
`VERACard::SyncVideo()` 依 `g_nCumulativeCycles` 的增量呼叫
`m_video.Step(cpuMhz, delta)`，且 `IOReadCx`/`IOWriteCx` 在**每次 VERA 暫存器
存取前**都會先 `SyncVideo()`，所以掃描線暫存器（`$08`）在當下週期就是即時值。
`g_nCumulativeCycles` 只在 CPU 批次邊界更新，因此 IO handler 會先呼叫
`CpuCalcCycles(nExecutedCycles)` 校正到精確的讀寫週期，否則掃描線探測會看到
批次化的值，增量會不均（`64/32` 而非 `32/32`）：

```cpp
void VERACard::SyncVideo()
{
    const uint64_t now = g_nCumulativeCycles;
    if (m_lastVideoCycles == 0) m_lastVideoCycles = now;
    const uint64_t delta = now - m_lastVideoCycles;
    m_lastVideoCycles = now;
    if (delta == 0) return;
    // VERA 的 25 MHz 像素時鐘與 6502 無關：用實際（依速度調整的）CPU
    // 時鐘換算週期增量，任何 Emulation Speed 下 VSYNC 都維持 ~59.5 Hz。
    const double cpuMhz = g_fCurrentCLK6502 / 1000000.0;
    const bool newFrame = m_video.Step(cpuMhz, (int)delta, false);
    if (newFrame)
    {
        m_video.Update();
        if (m_video.IsVideoOutputEnabled())
            UpdateDisplay();
    }
}
```

> 曾嘗試「每個 Apple 幀只推進完整一幀」並已回退：那會讓掃描線在幀內凍結，
> 而 SMB1 移植版的 VERA-alive 探測會連讀 3 次掃描線並要求平滑變化 — 凍結的
> 掃描線會讓探測失敗、回報 `NO VERA`。依週期推進才能讓掃描線保持活動。
>
> `cpuMhz` 必須取自 `g_fCurrentCLK6502`，不能寫死 1 MHz。本機 //e 跑 3 MHz，
> 寫死 1 MHz 會讓 VERA 掃描快三倍（VSYNC 181 Hz）；用實際時鐘才會維持
> ~59.5 Hz。

---

## 4. IO 暫存器對映

VERA 暫存器由 `addr & 0x1F` 選定（`VERAVideo::Write/Read`）。

| reg | 功能 |
|---|---|
| 0x00–0x02 | 資料/位址指標（ADDRL/ADDRM/ADDRH + INCR） |
| 0x03, 0x04 | VRAM 資料讀寫（DATA0 / DATA1） |
| 0x05 | 控制（`DCSEL`、`ADDRSEL`、bit7 = 軟體重置） |
| 0x06 | `IEN`（IRQ 致能） |
| 0x07 | `ISR`（IRQ 狀態清除） |
| 0x08 | `IRQL`（IRQ 比較線） |
| 0x09–0x0C | Composer 暫存器（依 `DCSEL` 選定） |
| 0x0D–0x13 | Layer 0 暫存器（7 bytes） |
| 0x14–0x1A | Layer 1 暫存器（7 bytes） |
| 0x1B–0x1D | PCM（0x1B 控制、0x1C 速率、0x1D FIFO 寫入） |
| 0x1E–0x1F | SD 卡 SPI：0x1E = SD_DATA、0x1F = SD_STATUS |

### Composer（DCSEL=0，offset 進入 `m_reg_composer`）

| offset | 功能（依 `render_line` 程式碼） |
|---|---|
| 0 | DC_VIDEO：bits 0–1 = out_mode（0=停用，非 0=啟用）、bit 3 = 交錯、bit 4/5/6 = Layer0/1/精靈致能 |
| 1 | 水平縮放（scale） |
| 2 | 垂直縮放（用於 eff_y 累積） |
| 3 | 邊框顏色（border_color） |
| 4 | hstart（<<2） |
| 5 | hstop（<<2） |
| 6 | vstart（<<1） |
| 7 | vstop（<<1） |
| 8+ | 色度 hscale |
| 9+ | FX 暫存器：DCSEL 2–6（位址/增量/像素位置/快取等） |

### Layer 暫存器（每層 7 bytes）

| byte | 說明 |
|---|---|
| 0 | 設定：color_depth（bits 0–1）、bitmap_mode（bit 2）、text_256c（bit 3）、mapw（bits 4–5）、maph（bits 6–7） |
| 1 | map_base（<<9） |
| 2 | tile_base（bits 0–5，<<9）、tile 寬高（bits 0–1） |
| 3 | HSCROLL 低 8 bits |
| 4 | HSCROLL 高 4 bits（`& 0xF`） |
| 5 | VSCROLL 低 8 bits |
| 6 | VSCROLL 高 4 bits（`& 0xF`） |

### SD 卡 SPI

`VERASD.h/.cpp` 實作 SD/MMC **SPI 狀態機**（apple2ts `src/worker/devices/vera/sdcard.ts`
的移植）。底層儲存為原始 512-byte-block 影像，用真實 stdio 開啟
（`fopen("r+b")` / `fseek` / `fread` / `fwrite`）。

**暫存器**（插槽區，`addr & 0x1F`；slot 2 → `$C21E`/`$C21F`）：

| reg | 名稱 | 功能 |
|---|---|---|
| 0x1E | SD_DATA | 寫入即送出一個 byte（開始傳輸）；讀取回傳收到的 byte；autotx 開啟時讀取會自動送出 `$FF` |
| 0x1F | SD_STATUS | bit 0 = SD_SEL（卡片選定 / CS）、bit 2 = SD_AUTOTX、bit 7 = SD_BUSY（byte 傳輸進行中） |

**SPI 時序：** `SPI_CLOCK_RATE_MHZ = 12`。`SpiStep(clocks)` 把 `clocks * 12`
加進 busy 計數器，累積到 `>= 10` 即完成一個 byte（模擬中約 1 CPU 週期完成一個
byte）。`VERACard::SyncSPI()` 在每次存取 VERA 暫存器（`IOReadCx`/`IOWriteCx`）與 `Update()`
時依據週期增量即時推進 SPI，因此傳輸在 1～2 CPU 週期內即可完成。Guest 程式仍應
**poll SD_STATUS bit 7** 等候傳輸完成。

**支援指令**（SPI 模式）：CMD0、CMD8、CMD9（SEND_CSD）、ACMD41（CMD55+CMD41）、
CMD12、CMD13、CMD16、CMD17、CMD18、CMD24（寫入）、CMD25（多區塊寫入）、CMD55、CMD58（READ_OCR）。
- **CMD58（READ_OCR）**：依 SD SPI 規範回傳 5 位元組 `[R1, 0xC0, 0xFF, 0x80, 0x00]`，首位元組為卡片狀態（閒置為 `0x01`，已初始化為 `0x00`）。
- **CMD24（WRITE_BLOCK）**：接收起始 token（`0xFE`）、512 位元組資料與 CRC16 後，回覆標準 Data Response Token：寫入成功回覆 `0x05`（接受），超出邊界或唯讀錯誤回覆 `0x0D`（拒絕）。
- **CMD25（WRITE_MULTIPLE_BLOCK）**：每個 `$FC` token 後接一個 512 位元組資料區塊，完成後自動前進至下一個 LBA；`$FD` 結束連續寫入。CMD24 每個區塊立即 flush，CMD25 在 `$FD` 才 flush 一次，避免 FAT32 格式化時每個 sector 都同步寫入。
- **寫入保護**：VERA SD Card 對話框提供 **Write Protected** 勾選框，設定會依 slot 保存；啟用後 CMD24/CMD25 回覆 `0x0D`，guest 可辨識 SD 為唯讀。
- **狀態重設**：實作 `ResetSpiState()`，在卸載 SD 卡或更換映像檔時自動清空 SPI 緩衝區與傳輸狀態。

**掛載 / GUI：** `Configuration -> Slots` → 選 VERA 卡 → 「Configure...」開啟
`IDD_VERA_SD_CARD`「VERA SD Card」對話框（`PageSlots.cpp`），有「Select Image...」
與「Unmount」及 **Write Protected** 勾選框。對話框**不要求** VERA 卡已裝好：選取的路徑會存到
`CConfigNeedingRestart::m_VERASDImagePath[slot]`，因此可以一次選好 VERA + SD
影像再重啟，`ApplyConfigAfterClose()` 會在卡片（重新）插入後以
`VERACard::SetSDImagePath()` 掛載。`SetSDImagePath()` 掛載影像並把路徑存到
registry（每 slot 區段，`REGVALUE_VERA_SD_IMAGE` = "SD Card Image"）；`UnmountSD()`
清除。建構子用 `GetSDImagePathFromRegistry()` 還原已存的路徑。只改 SD 影像時
立即套用（不需強制重啟）。`VERACard::Update()` 也會執行一次 `TestSDRead()`
自我測試（讀 LBA 2048，把 FAT32 開機簽名寫入 `VERA.log`）；完整協定驗證由
`test\VERATest\VERATest.cpp`（Test 7）涵蓋。

---

## 5. 音效規格

### PSG

- 16 通道，時脈 `PSG_CLOCK = 25000000 / 512`。
- 每通道：頻率、音量、左右、脈寬、波形（PWM / 鋸齒 / 雜訊）。
- 寫入位址 `0x1F9C0–0x1F9FF`（PSG 區）。

### PCM

- 4096 bytes FIFO，支援迴圈。
- 控制 / 速率 / FIFO 寫入經由 `$9F3B–$9F3D`（reg 0x1B–0x1D）。
- 支援 16-bit 線性、立體聲混音。

### FM 女兒板（YM2151）

**硬體與位址對映。** A2VERA 板（原型硬體「EV1」版）依 Michael Morrison 的
KansasFest 2026 演講與 EV1 原型，透過 `/DEVICE SELECT` 增加一顆 Yamaha
YM2151 FM 晶片。插座可裝真 YM2151 或 **OPM2151**（現代 FPGA 替換件）；兩者
模擬的都是 YM2151。

| 介面 | 舊實作（已移除） | 現行硬體對映 |
| :--- | :--- | :--- |
| Bus select | `/IO SELECT`（Pin 1，每 slot 256 bytes） | `/DEVICE SELECT`（Pin 41，每 slot 16 bytes） |
| 通用公式 | `$Cs20` / `$Cs21` | `$C0(8+s)0` / `$C0(8+s)1` |
| Slot 2 | `YM_SEL` `$C220`、`YM_DATA` `$C221` | `YM_SEL` `$C0A0`、`YM_DATA` `$C0A1` |
| Slot 4 | `YM_SEL` `$C420`、`YM_DATA` `$C421` | `YM_SEL` `$C0C0`、`YM_DATA` `$C0C1` |
| VERA 影像 / SD | `$Cs00-$Cs1F`（`$C200`／`$C400`） | 不變 |
| 暫存器名稱 | `YM_REG` / `YM_DATA` | `YM_SEL` / `YM_DATA` |

舊 `$Cs20/$Cs21` FM 對映已移除；VERA 影像與 SD 留在 Cx 區域。使用舊位址的
客端程式與磁片必須重建。C0 偏移非 0/1、讀取唯寫的 select 埠，以及停用 FM
時都使用 `IO_Null`。

**核心選擇與實作。** `source\VERACard\VERAYM.h/.cpp` 包裝 `ymfm::ym2151`
核心（`source\ymfm\`，BSD-3-Clause）。選 ymfm 而非 Nuked-OPM：Nuked 的
gate-level 模擬太重，不利流暢播放與 JS/Wasm 移植；ymfm 是 apple2ts 也採用的
最佳化核心。

- 原生 YM2151 時脈 `kYMClock = 3,579,545 Hz`，原生取樣率約 55,930 Hz
  （3,579,545 / 64）。`VERAYM::Render()` 線性重取樣成 44.1 kHz 並混入 VERA
  的 DS 音效 buffer；混音平衡 `(PSG + PCM) * 2 + YM` 見 §2.4。
- FM 改用 `/DEVICE SELECT`（Slot 2 `$C0A0/$C0A1`，Slot 4 `$C0C0/$C0C1`），
  有逐插槽 `FM Card Enabled` registry 設定與 GUI 勾選框。停用時 FM 埠為空
  插槽 `IO_Null`。
- **ZSM retrigger：** 對 `$08` 寫入 operator mask 為 0（`(val & 0x78) == 0`）
  時，`VERAYM::WriteData` 會時鐘一個原生 YM 取樣（`ClockKeyOff()`），讓緊接
  而來的 key-on 能重新起音。ymfm 只在每次產生取樣時取樣 key 狀態；少了這個
  時鐘，同一 tick 內的 key-off + key-on 會互相抵消，第一音之後的每個音都只會
  衰減。
- **BUSY 時序（2027-01-01 修正）：** `ymfm_set_busy_end(clocks)` 把 ymfm 的
  晶片時脈視窗（`32 * clock_prescale()`，OPM prescale 2 時為 64 個晶片時脈，
  約 17.9 µs）以 `g_fCurrentCLK6502 / kYMClock` 換算成絕對的
  `g_nCumulativeCycles` 截止點；`ymfm_is_busy()` 比較
  `g_nCumulativeCycles < m_busyEndCycles`（1.02 MHz 下約 19 個 6502 週期）。
  先前 BUSY 只在 `UpdateSound()` 的 `Generate()` 內推進，客端輪詢 `YM_DATA`
  bit 7 會等到下一個約 1 ms 音訊批次；FM 比重高的 x16-hero v1.03 因此掉到
  約 33 FPS。改依 CPU 週期後恢復 VSYNC 上限的播放（約 59.5 FPS），且不需關
  掉 FM。客端仍必須輪詢 `YM_DATA` bit 7（bit 7 = BUSY；保留的狀態位元由偵測
  探測程式檢查）。

**I/O 遷移（2026-10-27）。** AppleWin 分開註冊 C0 FM handler 與 Cx VERA
handler；只有 C0 的偏移 0/1 會存取 YM2151，其餘偏移與停用 FM 都用 IO_Null。
舊 Cx FM 攔截已移除，`$Cs20/$Cs21` 現在只做一般 VERA 暫存器鏡射。VERA 影像、
SD、音效時序與混音皆不變。此遷移由 AI 輔助實作；較舊的播放證據是在遷移前，
重複 FM 測試前需以新位址重建舊客端二進位檔。

**驗證與客端工具。** 端到端驗證（2026-10-16：客端初始化加 key-on 可輸出滿
刻度約 440 Hz FM 音，實時與 headless 皆通過）。自動化的 `-fm-wav-dump` 會
把混合 VERA buffer 前 20 秒（PSG + PCM + FM，立體聲 16-bit @ 44100）寫到
exe 旁的 `VERA-fm.wav`；僅在選項開啟時生效。headless `-run-cycles` 需
≥ 約 8M 週期（fmtest key-on 在約 6.2M 週期）：

```
AppleWin.exe -s2 vera -s6 diskii -d1 fmtest.po -power-on -log -run-cycles 12000000 -fm-wav-dump
```

（`fmtest.po` 沒有收進 `veramusic`；先用
`node veramusic/tools/build_fmtest_po.mjs` 建出來。）2026-10-27 新對映驗證與
2027-01-01 BUSY 修正複驗詳見 §10。

客端音樂播放用 `C:\dev\veramusic` 的 Apple //e ZSM 串流播放器
（`zsmstream.asm`，經女兒板輸出 PSG + FM + PCM），以 94 首的
`melodius.hdv` 點歌台形式交付：
`AppleWin.exe -s2 vera -s7 hdc -h1 C:\dev\veramusic\melodius.hdv -power-on`。
已用 TITLE.ZSM 與 BOTHPSG.ZSM 驗證（PSG + FM、loop seek 乾淨），非 60 Hz
檔案也正常：播放器把 ZSM header 的 tick rate 正規化成 60 Hz 輸出影格
（zsmkit 語意），所以 240 ticks/s 的 Headbanger! 以正確速度播放。PCM 串流
與 8 kHz 重新量化細節見 §11；除錯歷史見 `AGENTS.md` → Testing。

---

## 6. 在 AppleWin 中使用（命令列）

VERA 卡由命令列指定插槽：

```
AppleWin.exe -s2 vera
```

或插到 slot 4：

```
AppleWin.exe -s4 vera
```

### 搭配 Slot 7 硬碟（例如 TimePilot）

```powershell
Release\AppleWin.exe -s2 vera -s7 hdc -h1 "C:\dev\Time-Pilot\TimePilot-IIvera\TimePilot-IIvera.hdv"
```

- `-s7 hdc`：Slot 7 安裝硬碟控制器（HardDisk Controller）。
- `-h1 <image>`：Slot 7 硬碟第 1 顆影像（`-h2` 為第 2 顆）。
- 啟動後先顯示 Apple II 畫面（DOS/ProDOS），軟體啟用 VERA 後自動切到 VERA 畫面。

### 自動化測試與驗證

為了方便自動化腳本或進階除錯測試，AppleWin 支援在指定的週期後自動結束並匯出狀態：

```powershell
Release\AppleWin.exe -s2 vera -run-cycles 5000000 -vera-dump "dump.bin" -save-state "state.aws"
```

- `-run-cycles <N>`：讓模擬器執行 `N` 個 CPU 週期後自動關閉。
- `-vera-dump <檔案>`：在自動關閉時，將 128KB 的 VERA VRAM 完整傾印到指定二進位檔。
- `-save-state <檔案>`：在自動關閉時，自動儲存 AppleWin 的狀態快照。

### 圖形介面

在「Slot」設定頁的下拉選單中選擇 VERA 卡（`CT_VERA`）即可。

### 掛載 SD 影像（SD 卡 SPI）

開啟 `Configuration -> Slots`，選擇 VERA 卡（即使該 slot 原本是 empty）並對
VERA 卡按「Configure...」。「VERA SD Card」對話框可讓你 **Select Image...**
（原始 512-byte-block 影像，例如 FAT32 `.img`）或 **Unmount**。選取的影像會
掛載為 VERA SD 卡，路徑會存到 registry（每 slot），下次啟動自動還原。
可以在同一次設定好 VERA 卡與 SD 影像後一次重啟，兩者會同時生效。

---

## 7. 建置與執行

```powershell
$msbuild = "C:\Program Files\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\MSBuild.exe"
# Win32 -> Release\AppleWin.exe
& $msbuild "AppleWin-VS2022.sln" /p:Configuration=Release /p:Platform=Win32 /v:normal /nologo
# x64 -> x64\Release\AppleWin-x64.exe
& $msbuild "AppleWin-VS2022.sln" /p:Configuration=Release /p:Platform=x64 /v:normal /nologo
```

> 注意：務必經 **solution**（不要只建 `.vcxproj`），讓 `TestCPU6502` 的建置
> 順序正確。單執行緒較穩（`/m` 可能導致「0 Error 但 Build FAILED」）；
> 建置前若 `AppleWin.exe` 或 `AppleWin-x64.exe` 仍在執行會造成 LNK1104，
> 需先 `Stop-Process`。

---

## 8. 存檔（Save State）

- `SaveSnapshot` 保存 128 KB VRAM 與全部 VERA IO/Composer/Layer 暫存器。
- `LoadSnapshot` 先 `Reset(false)` 再還原 VRAM 與暫存器。
- 快照單位版本 `kUNIT_VERSION = 1`。

---

## 9. 已知限制

- VERA 時間由 CPU 週期換算，換算係數取自目前的模擬速度
  （`g_fCurrentCLK6502`）。1 MHz 與 3 MHz 下 VSYNC 都維持 ~59.5 Hz 實時，
  但執行中切換模擬速度會造成掃描相位偏移。
- CPU 批次之間（`Update()` 約每 1 ms 一次）影片時間是一次推進的。任何
  VERA 暫存器存取都會先重新同步，所以掃描線探測看到的是即時值；但真正的
  逐週期中線光柵特效仍是近似。

## 10. 驗證

### FM 對映與顯示重置檢查（2026-10-27）

Win32／x64 Release solution 建置與 CPU 前置測試成功，顯示重置回歸後 VERA
核心 smoke suite 通過 **26/26**。獨立的 handler harness 檢查兩個插槽解碼器、
BUSY 狀態、未使用埠、停用 FM、舊 VERA 別名與插槽隔離。

`C:\dev\veratest` 以新的 `/DEVICE SELECT` 埠建置兩個插槽；BASIC 啟動器與所有
FM 播放器共用有界的 BUSY 轉換探測，而不是舊的 Cx 位址 latch 特徵。
`veratest.po`、`slideshow.hdv` 與 `slideshow.hdv.zip` 已重建；31,147 個音樂
tick 全部不變。Win32 執行矩陣通過 **26/26**：兩個插槽的七個 demo 都開啟 FM，
另加選單、sprite／音效、Sonic 與停用 FM 的 slideshow；也檢查了存檔旗標、
VRAM 內容與非零 WAV 擷取。Sonic 因軟碟較長載入使用 50M cycles。slideshow QA
使用暫存 autoplay 映像，先選 CANYON 讓 FM 立即出現；交付映像仍保留 SB-INTRO
優先（其 FM 約在 114 秒進入）。x64 執行期 smoke **2/2**：Slot 2 BASIC 選單／
FM 偵測與 Slot 4 slideshow FM 播放（非零 WAV 擷取）。

`veratest/err.png` 回報的直條紋暴露 `VERAVideo::Reset` 缺少 raster cache
初始化。現在 Reset 會清空所有圖層、精靈與合成器的掃描線 buffer，並重建衍生
屬性。回歸測試驗證先繪製 Layer 1 或精靈再 Reset 後的全部 307,200 像素；核心
測試 **26/26**。兩個插槽在 RGB 模式與完整掃描線下通過 sprite／音效、Sonic、
slideshow 檢查（**8/8**，包含停用 FM 的 slideshow）。使用者的 24 行 BASIC
ABOUT 頁面已保留並重建 `veratest.po`（最長 39 字元，最後提示不換行）。實機
硬體、實際聆聽與互動控制仍需人工驗證。

### 上游 v1.33.0.0 合併與回歸驗證（2027-01-01）

已將 `origin/master`（`b25e1dba`，含上游 v1.33.0.0 與後續修正）合併進
`feat/verafm`，merge commit 為 `83462ceb`。解決衝突時保留兩張卡並避開
resource-ID 碰撞：

- 在卡片列舉、設定套用／重置與 single-instance 清單同時註冊 `CT_VERA` 與
  `CT_Appletini`。
- 將 `IDD_VERA_SD_CARD` 從 176 改為 179（Appletini 使用 176–178），並推進
  自動產生的 next resource/control ID。
- VERA 或 extended video 請求寬 640；VERA 高 480，VidHD／Appletini 高 400；
  NTSC 橫向置中改用 `HasExtendedVideo()`，避免 VidHD／Appletini 置中重複。
- VERA 輸出啟用時優先顯示 VERA；未啟用時把 Appletini 的 640×400 canvas
  無失真地置中於 640×480 viewport，截圖也套用同一規則，Appletini framebuffer
  讀取偏移 40 列。
- `Video` 建構子把 `m_hasVidVERA` 初始化為 false。

合併後驗證（Win32 使用隔離 INI，必要時另測 x64）：

| 檢查 | 結果 |
|---|---|
| Win32／x64 Release solution 建置 | 通過；CPU 前置測試通過 |
| VERA 核心 smoke suite | 26/26 |
| VERA-only TimePilot smoke（20M cycles） | 通過；640×480 截圖、產生 VRAM dump |
| Appletini-only smoke（5M cycles） | 通過；640×400 截圖 |
| VERA + Appletini 共存 | 通過；VERA 未啟用時中央 640×400 像素與 Appletini-only 完全一致、上下黑邊；VERA 啟用時顯示自己的 640×480 輸出 |
| x64 執行期 smoke：Appletini-only／VERA-only／共存 | 3/3 通過；預期截圖與 131,072-byte VRAM dump |
| FM BUSY 修正（`31fe2f49`）搭未修改的 x16-hero v1.03 HDV | frame 中位數 17,150 cycles（約 59.5 FPS），原本約 30.5k（約 33 FPS）；啟動仍回報 `YM2151 (OPM) FM CHIP FOUND` |
| BUSY 修正後 FM 音訊鏈 | fmtest WAV 峰值 ±32704（滿刻度）、非零 |

這些建置與測試不能取代實際聆聽、互動操作或實機擴充卡驗證。README／AGENTS／
VERA 的版本註記更新於 commit `feb0d7bf`。

## 11. 相關 repo 與客端工具

- `C:\dev\veramusic` — Apple II 音樂工具鏈與 ZSM 播放器。94 首的
  `melodius.hdv` 點唱機有兩層選單；`tools/build_melodius.mjs` 支援 `--list`
  與 `--autoplay <songIdx>`（後者寫出 `%TEMP%\melodius_autoplay.hdv`）。
  `fmtest.po` 是本地測試產物、不在 repo 中，可用
  `node tools/build_fmtest_po.mjs` 重建。
- Apple //e 的 `zsmstream` 播放器透過 ProDOS MLI 串流 ZSM 到雙 frame buffer
  （`FB_A=$7300`／`FB_B=$7500`），輸出 PSG + YM2151 FM + PCM，並把非 60 Hz
  header tick rate 正規化為 60 Hz 輸出影格。PCM 取樣在 companion
  `<name>.PCM` 檔（ProDOS 8 對已開啟檔案第二次 OPEN 回 `$50`），build 把 PCM
  歌曲上限設為單聲道 8,011 B/s、立體聲 16,022 B/s（8 kHz VERA rate 21），
  16-bit 樂器以抖動重新量化成 8-bit。完整除錯歷史與驗證資料見 `AGENTS.md`
  Testing。
- `C:\dev\veratest` — VERA／FM 執行矩陣使用的組譯／BASIC 工具與重建測試映像。
- `C:\dev\apple2ts` — VERA 影像、PSG、PCM 與 FM 行為的 TypeScript 參考實作。
- `C:\dev\Time-Pilot\TimePilot-IIvera\TimePilot-IIvera.hdv` — VERA + Slot 7
  HDC 的常用 smoke 磁碟
  （`Release\AppleWin.exe -s2 vera -s7 hdc -h1 ...`）。
- `C:\dev\emu\ap2\prodos243.po` — 建置客端測試映像時使用的外部 ProDOS 基底
  磁片。

## 12. Session 交接備註（2027-01-01）

- Repository 與 remote：分支 `feat/verafm`；`origin` 是上游
  `AppleWin/AppleWin`，`fork` 是 `anomixer/AppleWin`。`HEAD` 與
  `fork/feat/verafm` 同步在 `feb0d7bf`：
  - `83462ceb` — 合併上游 master（`b25e1dba`，v1.33.0.0 之後）。
  - `31fe2f49` — VERAYM BUSY 時序改以 CPU cycles 計時。
  - `feb0d7bf` — README／AGENTS／VERA 版本文件更新至 v1.33.0.0。
- 工作目錄：`C:\dev\AppleWin`；Release 輸出
  `Release\AppleWin.exe`（Win32）與 `x64\Release\AppleWin-x64.exe`（x64）。
  經 `AppleWin-VS2022.sln` 單執行緒建置，建置前先停掉執行中的 exe 以免
  LNK1104。詳見 §7 與 `AGENTS.md`。
- `Release\VERA.log` 會跨 run append；用最新 run 的 marker 過濾（VERAYM id
  在 `write YM_REG=8` 重新開始）。Release 只在 `-log` 開啟時寫入；`-log`
  對 VERA 大量 register 寫入會逐次開關檔而拖慢模擬，因此效能量測不要開
  `-log`。
- 暫存的效能剖析／除錯探測技完成後必須移出 tree；未追蹤的 QA／build 產物
  （`test_out.txt`、release ZIP／目錄、dump／WAV）不要 commit。
- Commit／PR 政策：不要加入 bot／工具署名（`Co-Authored-By` 或
  "Generated with ..."）；主要使用者以繁體中文溝通。
- 歷史 veramusic 工作（2026-10-22 至 2026-10-23）：TITLE.ZSM 雜音／loop 修正、
  FM retrigger、X16 混音平衡、PCM 串流驗證與 8 kHz PCM build 上限皆已在
  `veramusic` repo 完成；AppleWin 端只需要 VERA 記錄過濾。詳細記錄與重現方式
  見 `AGENTS.md`。

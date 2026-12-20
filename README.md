# LegionM410Control

A tiny, standalone, dark-mode Windows utility (~300 KB, zero external dependencies) for configuring the **Lenovo Legion M410 Wireless RGB Gaming Mouse** (`17EF:6198` 2.4 GHz receiver and `17EF:6197` USB cable) without installing Lenovo Accessories and Display Manager (LADM).

## Features
- **Live Battery & Firmware Status:** Percentage, charging state, connection mode (USB cable / 2.4 GHz receiver), and firmware version.
- **Active DPI Stage Switcher:** 5 quick-switch pills showing each stage's configured DPI and indicator color.
- **DPI Stage Editor (`100 – 16,000 DPI`, step `100`):** Smooth sliders and native RGB color pickers for all 5 stages.
- **Polling Rate:** `125 Hz`, `250 Hz`, `500 Hz`, and `1000 Hz`.
- **RGB Lighting:** Effect mode (`Wave`, `Static`, `Breath`, `Neon`, `Dynamic`, `Off`), brightness (`0–4`), speed (`0–4`), rainbow toggle, direction toggle, and custom RGB color picker.
- **Safe Read-Modify-Write:** Always reads the full 128-byte config block first and updates only documented fields, preserving button mappings and unknown bytes, then reads back to verify.
- **Built-in Packet Log:** Click **Log** in the header to inspect live TX/RX HID hex frames.
- **Keyboard Shortcuts:** `F5` (Refresh), `Ctrl+S` (Apply).

## Protocol Provenance
Reverse-engineered from **Lenovo Accessories and Display Manager (LADM) v2.0.1.1** (`TA_1005/LenovoAPI_Ms.dll`, `TA_1005/K510.dll`, and `ThirdPartySupportList.json`) and verified on real `17EF:6198` / `17EF:6197` hardware:
- Interface `1`, vendor collection `FF1C:0092`, 64-byte input/output reports (`Report ID 0x04`).
- `byte[1..2]` = 16-bit LE sum of `byte[3..63]`.
- Commands: `0x03` device info (34 B), `0x05` read config (128 B), `0x06` write config (128 B, magic `0x55`), `0x1A` battery, `0x2D` firmware version (64 B).
- Chunk size: `0x38` on USB cable (`17EF:6197`), `0x18` on 2.4 GHz receiver (`17EF:6198`).
- `byte[7]` = `0xFE` / `0xFF` indicates sleeping/offline.

## Building
From Windows PowerShell with MSVC x64 + Windows SDK:
```powershell
.\scripts\build.ps1 -ToolchainRoot "<path-to-msvc-and-windows-sdk>"
```
Output: `build\LegionM410Control.exe` (single static `/MT` native Win32 binary, no runtime DLLs needed).

## License
MIT — see [LICENSE](LICENSE).

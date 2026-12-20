# Legion Mouse Control

A tiny, standalone, dark-mode native Win32 utility (~316 KB including multi-size icon, ~3.0 MB private RAM, zero external dependencies) for configuring the **Lenovo Legion M410 Wireless RGB Gaming Mouse** (`17EF:6198` 2.4 GHz receiver and `17EF:6197` USB cable) without installing Lenovo Accessories and Display Manager (LADM).

## Screenshots

<p align="center">
  <img src="docs/screenshots/overview.png" alt="Legion Mouse Control Overview" width="760">
</p>

| DPI & Sensor | Lighting |
| :---: | :---: |
| ![DPI & Sensor](docs/screenshots/dpi.png) | ![Lighting](docs/screenshots/lighting.png) |

## Features
- **Four-Tab Dashboard (`Overview`, `DPI & Sensor`, `Lighting`, `Packet Log`):** Sharp dark obsidian UI with crimson Legion accents and a live top-down mouse preview.
- **Live Battery, Connection & Firmware Status:** Percentage, charging state, wireless/wired mode, device ID, and firmware version (`vX.XX`).
- **DPI Stage Editor (`100 – 16,000 DPI`, step `100`):** Switch active stages (`S1–S5`), adjust sliders or fine-step `−` / `+` buttons, and pick each stage's scroll-wheel LED color.
- **Polling Rate:** `125 Hz`, `250 Hz`, `500 Hz`, and `1000 Hz`.
- **RGB Lighting:** Effect modes (`Wave`, `Static`, `Breath`, `Neon`, `Dynamic`, `Off`), brightness (`0–4`), speed (`0–4`), rainbow toggle, direction toggle, quick presets, and custom RGB color picker.
- **Safe Read-Modify-Write:** Always reads the full 128-byte config block first and updates only documented fields, preserving button mappings and unknown bytes, then reads back to verify.
- **Built-in Packet Log:** Inspect, copy, or clear live TX/RX HID hex frames.
- **Minimize to System Tray:** Minimizing hides the app to the tray with a live battery tooltip and right-click menu (`Open`, `Refresh`, `Exit`); clicking `×` exits completely. Includes a single-instance guard.
- **Keyboard Shortcuts:** `F5` (Refresh), `Ctrl+S` (Apply), `1`–`4` (Switch tabs).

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
The icon (`assets/app.ico`) and Win32 resource file (`assets/app.res`) are pre-generated; to regenerate them with Python 3 (stdlib only):
```powershell
python .\scripts\make_resources.py
```
Output: `build\LegionMouseControl.exe` (single static `/MT` native Win32 binary, no runtime DLLs needed).

## License
MIT — see [LICENSE](LICENSE).
<p align="center">
  <img src="docs/screenshots/icon.png" width="96" height="96" alt="LightMonitor icon">
</p>
<h1 align="center">LightMonitor</h1>
<p align="center"><strong>Tiny portable Windows GUI and CLI for physical monitor control.</strong></p>
<p align="center">
  <a href="https://github.com/LightSuite/LightMonitor/releases/latest"><img src="https://img.shields.io/github/v/release/LightSuite/LightMonitor?style=for-the-badge&logo=github&label=release&color=2ea44f" alt="Latest release"></a>
  <a href="#compatibility"><img src="https://img.shields.io/badge/Windows-10%2022H2%20%7C%2011%20x64-0078D4?style=for-the-badge&logo=windows&logoColor=white" alt="Windows 10 22H2 and Windows 11 x64"></a>
  <a href="#building"><img src="https://img.shields.io/badge/C-language-00599C?style=for-the-badge&logo=c&logoColor=white" alt="C"></a>
  <a href="LICENSE"><img src="https://img.shields.io/github/license/LightSuite/LightMonitor?style=for-the-badge&color=blue" alt="MIT License"></a>
</p>

## What it is

A portable Win32 GUI + CLI that talks to your monitors over DDC/CI (VESA MCCS): hardware brightness, contrast, RGB gain, color preset and input source — plus a software color layer for what DDC/CI cannot do. No driver, no service, no admin to run portable.

## Why

Monitor OSD menus are painful, and rotation through them for every input change is worse. The standard your monitor already speaks (DDC/CI) is enough — this just drives it from the tray.

## Inspiration

The VESA MCCS/DDC-CI standard itself: the monitor already implements the protocol, no vendor tool needed.

## Features

- **Hardware (DDC/CI):** every physical monitor enumerated, capabilities discovered from the monitor string (unsupported controls get disabled, not broken), brightness/contrast, RGB gains (User 1 preset), color presets and input selection.
- **Software color:** temperature, brightness, hue, contrast and saturation applied desktop-wide by a hidden resident helper that survives closing the UI; Reset restores the previous effect.
- **Tray quick panel:** Brightness/Contrast sliders, Reset brightness & contrast (with inline confirmation), Refresh, then Open LightMonitor.
- **CLI:** `LightMonitor-cli list|features|caps`, read/write any feature or VCP code (`brightness 40`, `brightness +5`) — scriptable without the GUI.
- **Native:** single exe, follows light/dark + accent, per-user startup entry and auto-refreshed shortcuts.

## Download

From [Releases](https://github.com/LightSuite/LightMonitor/releases/latest): run `LightMonitorSetup.exe` for an all-users install (UAC once) or take the portable `LightMonitor.exe` and run it from anywhere. Uninstall from Settings > Apps.

## Usage

Starts hidden in the tray. Single-click the tray icon for the quick panel, double-click for the full window, `--window` opens it immediately. Check **Start on startup (minimized)** to also start the tray UI at sign-in; the hidden color helper always starts at sign-in so saved software color stays applied.

## Screenshots

<p align="center">
  <img src="docs/screenshots/main-window.png" alt="LightMonitor main window" width="360">
</p>

## Compatibility

Windows 10 22H2 / Windows 11 x64. DDC/CI must be enabled in the monitor OSD (many ship with it off). Laptop panels, docks, KVMs and some adapters may not expose it; unsupported controls are disabled and failures are reported, never crashed on. Software color affects the whole desktop and is not HDR-aware.

## Building

Requires MinGW-w64 `gcc`/`g++`/`windres` in `PATH`.

```powershell
.\scripts\build.bat           # full: GUI + CLI + setup
.\scripts\build.bat app-only  # iteration: GUI + CLI only, fast
```

## Author

Daniel Khadour — MIT, see [LICENSE](LICENSE).

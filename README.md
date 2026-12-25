<p align="center">
  <img src="docs/screenshots/icon.png" width="96" height="96" alt="LightMonitor icon">
</p>
<h1 align="center">LightMonitor</h1>
<p align="center">
  <strong>Tiny portable Windows GUI and CLI for physical monitor control.</strong><br>
  Brightness, contrast, RGB gain, color preset and input source over DDC/CI (VESA MCCS).
</p>
<p align="center">
  <a href="https://github.com/LightSuite/LightMonitor/releases/latest"><img src="https://img.shields.io/github/v/release/LightSuite/LightMonitor?style=for-the-badge&logo=github&label=release&color=2ea44f" alt="Latest release"></a>
  <a href="#compatibility-and-support"><img src="https://img.shields.io/badge/Windows-10%2022H2%20%7C%2011%20x64-0078D4?style=for-the-badge&logo=windows&logoColor=white" alt="Windows 10 22H2 and Windows 11 x64"></a>
  <a href="#building"><img src="https://img.shields.io/badge/C-language-00599C?style=for-the-badge&logo=c&logoColor=white" alt="C"></a>
  <a href="#features"><img src="https://img.shields.io/badge/Framework-Win32-24292F?style=for-the-badge&logo=windows&logoColor=white" alt="Win32"></a>
  <a href="#features"><img src="https://img.shields.io/badge/Protocol-DDC%2FCI%20%2F%20MCCS-0891B2?style=for-the-badge" alt="DDC/CI and VESA MCCS"></a>
  <a href="#features"><img src="https://img.shields.io/badge/Driver-dxva2.dll-4B5563?style=for-the-badge" alt="dxva2.dll"></a>
  <a href="LICENSE"><img src="https://img.shields.io/github/license/LightSuite/LightMonitor?style=for-the-badge&color=blue" alt="MIT License"></a>
</p>
<p align="center">
  <a href="#screenshot">Screenshot</a> ·
  <a href="#features">Features</a> ·
  <a href="#download">Download</a> ·
  <a href="#usage">Usage</a> ·
  <a href="#command-line-tool">CLI</a> ·
  <a href="#compatibility-and-support">Compatibility</a> ·
  <a href="#building">Building</a>
</p>

A tiny, portable Windows GUI for controlling the physical settings of a monitor over DDC/CI (VESA MCCS).

It talks to the monitor through the display's I2C/DDC channel using `dxva2.dll`; the portable app needs no driver, service, installer, or administrator privileges. An optional self-contained installer is included for an all-users install.

## Screenshot

<p align="center">
  <img src="docs/screenshots/main-window.png" alt="LightMonitor main window" width="360">
</p>

## Features

- **Monitor (hardware)** section over DDC/CI:
  - Compact **Monitor** selector listing every physical monitor on the system; the selected monitor is saved per user under `HKCU\Software\LightMonitor` and its values and controls are re-read when you switch.
  - Capabilities discovery from the monitor's MCCS capabilities string: controls the monitor does not advertise are disabled instead of failing silently.
  - Brightness and contrast sliders with live updates.
  - RGB gain controls (enabled when the monitor advertises them and the color preset is **User 1**).
  - Color preset selection (`6500 K`, `7500 K`, `9300 K`, `User 1`) and input source selection (`HDMI-1`, `VGA`) when supported by the monitor.
- **Driver (software)** section applied to the desktop color pipeline, with no DDC/CI:
  - Color temperature (`4000-10000 K`), brightness (`-100` to `100`), hue (`-30` to `30`), contrast (`0-200`) and saturation (`0-200`), with a **Reset** button.
  - Values are saved per user and kept applied by a small hidden resident helper process (`LightMonitor.exe --service`), so closing or quitting the window does not restore the color. **Reset** restores the previous fullscreen effect, and the next value change starts the helper again.
  - Affects the entire desktop (all monitors), not just the selected monitor, and is not HDR-aware.
- Starts in the notification area by default (no window in front). Single left-click opens the original compact panel (324 px wide): header with version, monitor name and status, hardware Brightness and Contrast sliders, **Reset brightness & contrast** (resets both hardware sliders to 50 and turns the same button into an **Are you sure?** Yes/No confirmation; software color reset stays in the full window), and rows for **Open LightMonitor** and **Refresh**. Double-click opens the full window with every advanced control (RGB gains, presets, input, software color sliders, startup). Right-click opens the tray menu with a **Show quick panel** toggle and **Quit** (when disabled, left-click does nothing).
- The hidden color helper always starts at sign-in so saved software color stays applied. The **Start on startup (minimized)** checkbox also starts the tray UI minimized at sign-in (per-user, no admin required).
- Only one LightMonitor window runs at a time: launching the app again restores the existing window (even if it was hidden at sign-in or minimized to the tray) instead of opening another one.
- Creates or refreshes **LightMonitor** shortcuts on both the desktop and the Start Menu on launch (no admin required). Also available as a self-contained Win32 installer (`LightMonitorSetup.exe`) styled like LightCleaner: its **SYSTEM CHECK** card detects the active video driver, physical monitor and DDC/CI response (including zero-handle drivers and retries), installs for all users to `%ProgramFiles%\LightMonitor` after UAC (continuing automatically), creates Start Menu and optional Desktop shortcuts (launched with `--window` so the main window opens in front), registers in Windows Settings > Apps, and finishes with a single **Finish** button that launches LightMonitor unelevated with `--window`. The portable exe stays available.
- Portable single executable with a matching command-line tool.
- Light and dark Windows 11-style UI.

## Download

Download the latest build from [Releases](https://github.com/LightSuite/LightMonitor/releases/latest). Run `LightMonitorSetup.exe` to install it for all users with shortcuts and an entry in Windows Settings > Apps (Windows asks for administrator rights), or use the portable `LightMonitor.exe` directly.

## Usage

Run `build\LightMonitor.exe`:

1. On first launch, LightMonitor creates desktop and Start Menu shortcuts pointing to the current executable with `--window` so the main window opens in front; launching the exe directly starts in the notification area. Use `LightMonitor.exe --window` to open the full window immediately.
2. Left-click the tray icon to open the compact panel: drag Brightness and Contrast (live DDC/CI updates, mouse wheel also works), press **Reset brightness & contrast** and confirm **Yes** to set both hardware sliders to 50, **Refresh** to re-read the monitor, or **Open LightMonitor** for the full window. Right-click the tray icon for the **Show quick panel** on/off toggle and **Quit**; double-click for the full window with all advanced controls.
3. In the full window, pick a display in the **Monitor** dropdown if you have more than one physical monitor. LightMonitor reloads its values and supported controls.
4. Move a slider to change the setting on the physical monitor. Changes are applied automatically.
5. Select a color preset or input source from the dropdowns when the monitor supports them.
6. Check **Start on startup (minimized)** to also start the tray UI minimized when you sign in. The hidden color helper starts at sign-in either way.
7. Close or minimize the window to keep it running in the system tray. Quitting the UI leaves the color helper running; **Reset** stops it and restores the previous effect.
   - Left-click the tray icon to open the quick panel (does nothing when Show quick panel is off).
   - Double-click the tray icon to restore the main window.
   - Right-click the tray icon for the tray menu: Show quick panel on/off and Quit.

RGB gain sliders only take effect when the monitor's color preset is set to **User 1**.

## Command-line tool

`build\LightMonitor-cli.exe` exposes the same DDC/CI layer from a terminal:

```text
LightMonitor-cli                     show every known feature
LightMonitor-cli features            list feature names and VCP codes
LightMonitor-cli <feature>           read one feature
LightMonitor-cli <feature> <value>   write one feature (0-100, 0x hex or +5/-5)
LightMonitor-cli get <code>          read an arbitrary VCP code
LightMonitor-cli set <code> <value>  write an arbitrary VCP code
LightMonitor-cli caps                dump the monitor capabilities string
LightMonitor-cli list                list physical monitors
```

Examples:

```powershell
.\LightMonitor-cli.exe brightness 40
.\LightMonitor-cli.exe brightness +5
.\LightMonitor-cli.exe contrast 50
.\LightMonitor-cli.exe input 17
```

## Compatibility and support

| Area | Support | Notes |
|---|---|---|
| Windows | Windows 10 22H2, Windows 11 | x64 builds only; no 32-bit or ARM64 binaries |
| Monitor link | DDC/CI (VESA MCCS) over DisplayPort, HDMI, DVI-D, VGA | DDC/CI must be enabled in the monitor OSD menu |
| Multi-monitor | All display and physical monitors enumerated | Select the active monitor in the **Monitor** dropdown; selection is persisted per user |
| Capabilities | MCCS capabilities string (`GetCapabilitiesStringLength` / `CapabilitiesRequestAndCapabilitiesReply`) | Unsupported controls are disabled. If the string is missing or malformed, controls stay enabled and failures are shown in the status line |
| Hardware controls | Brightness `0x10`, contrast `0x12`, RGB gains `0x16`/`0x18`/`0x1A`, color preset `0x14`, input `0x60` | Guarded by advertised capabilities and DDC/CI replies; RGB gains only apply in the **User 1** preset |
| Software color | Whole desktop via `MagSetFullscreenColorEffect` in a hidden `--service` helper | Not per monitor and not HDR-aware; stays after UI closes/quits; Reset restores the previous effect |
| GPU drivers | AMD, NVIDIA, Intel display drivers | DDC/CI behavior varies by driver, port and adapter |
| Privileges | Standard user (portable) or UAC admin (installer) | No service or driver; portable mode needs no admin |

## Limitations

- **DDC/CI must be enabled in the monitor OSD.** Many monitors ship with it disabled, and some inputs or modes turn it off.
- **Internal laptop panels, docking stations, KVM switches and some adapters or converters** may not expose DDC/CI. Those monitors stay selectable, but reads and writes fail with a clear status message while other monitors remain usable.
- **Capabilities vary by monitor.** Not every monitor supports brightness, contrast, RGB gains, color presets or input selection. LightMonitor disables controls the monitor does not advertise; some monitors report incomplete or missing capabilities strings, in which case controls remain enabled and failures are reported in the status line.
- **GPU driver quirks.** AMD, NVIDIA and Intel drivers may expose different monitor handles or block DDC/CI on certain ports, and driver updates can change behavior. Some AMD drivers return a physical-monitor handle of 0, which LightMonitor handles.
- **Software color is whole-desktop and HDR-unaware.** `MagSetFullscreenColorEffect` applies a color matrix to the entire desktop (all monitors, not per monitor) and does not account for HDR output. It is not a per-monitor calibration and does not use `SetDeviceGammaRamp`. If the Magnification API is unavailable, the Driver (software) section is disabled.
- **x64 only.** Release binaries are built for 64-bit Windows; there is no 32-bit or ARM64 build.

## Building

Requirements: MinGW-w64 `gcc`, `g++` and `windres` available in `PATH`.

```powershell
.\scripts\build.bat
```

Build outputs:

```text
build\LightMonitor.exe
build\LightMonitor-cli.exe
build\LightMonitorSetup.exe
```

## Project structure

```text
LightMonitor\
├── build\                 generated binaries
├── docs\screenshots\      README screenshots
├── resources\
│   ├── lightmonitor.ico
│   ├── lightmonitor.rc
│   └── LightMonitorSetup.rc  installer resources and version info
├── scripts\
│   ├── build.bat
│   └── no-default-manifest.specs
└── src\
    ├── app_version.h        shared version macros
    ├── lightmonitor.c       Win32 GUI
    ├── lightmonitor-cli.c   DDC/CI command-line tool
    └── setup\               installer/uninstaller source, manifest and UI
```

## Notes

- LightMonitor starts hidden in the notification area by default and never opens a window in front on launch. Left-click the tray icon for the quick panel; right-click for Show quick panel on/off and Quit; double-click the tray icon (or launch with `--window`) for the full window.
- DDC/CI support varies between monitors and inputs. If a value does not answer, check that DDC/CI is enabled in the monitor's OSD.
- The startup entry always runs `"<current exe>" --service` to keep saved software color applied; when **Start on startup** is checked it runs `"<current exe>" --service --minimized` to also start the tray UI. It is refreshed to the current path on launch, preserving the checked state.
- The desktop and Start Menu shortcuts are refreshed on every launch to point to the current executable path with `--window`, so moving the portable folder does not leave broken shortcuts and launching from a shortcut opens the main window in front.
- Clicking **Show desktop** minimizes LightMonitor normally to the taskbar instead of hiding it to the tray.
- The app is designed to stay small and portable: all state lives in the registry under the current user; the optional self-contained installer only copies the exe, creates shortcuts and an uninstall entry (HKLM) plus optional settings cleanup, with no Windows service or driver.
- Software color uses the Windows Magnification API fullscreen color matrix (`magnification.dll`, loaded dynamically) inside a hidden resident helper process launched with `--service`. It affects the whole desktop, survives closing or quitting the UI, is always started at sign-in by the startup entry, and is restored by **Reset**.

## License

MIT. See [LICENSE](LICENSE).

## Author

Daniel Khadour

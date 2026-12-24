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

It talks to the monitor through the display's I2C/DDC channel using `dxva2.dll`; no driver, service, installer, or administrator privileges are required.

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
- Tray icon: left-click shows a Windows notification with hardware brightness/contrast and software saturation; the compact popup (brightness and contrast) is available from the tray menu.
- The hidden color helper always starts at sign-in so saved software color stays applied. The **Start on startup (minimized)** checkbox also starts the tray UI minimized at sign-in (per-user, no admin required).
- Only one LightMonitor window runs at a time: launching the app again restores the existing window (even if it was hidden at sign-in or minimized to the tray) instead of opening another one.
- Creates or refreshes **LightMonitor** shortcuts on both the desktop and the Start Menu on launch (no admin required). LightMonitor is portable; there is no installer.
- Portable single executable with a matching command-line tool.
- Light and dark Windows 11-style UI.

## Download

Download the latest portable build from [Releases](https://github.com/LightSuite/LightMonitor/releases/latest). Unzip it and run `LightMonitor.exe`.

## Usage

Run `build\LightMonitor.exe`:

1. On first launch, LightMonitor creates desktop and Start Menu shortcuts pointing to the current executable.
2. Pick a display in the **Monitor** dropdown if you have more than one physical monitor. LightMonitor reloads its values and supported controls.
3. Move a slider to change the setting on the physical monitor. Changes are applied automatically.
4. Select a color preset or input source from the dropdowns when the monitor supports them.
5. Check **Start on startup (minimized)** to also start the tray UI minimized when you sign in. The hidden color helper starts at sign-in either way.
6. Close or minimize the window to keep it running in the system tray. Quitting the UI leaves the color helper running; **Reset** stops it and restores the previous effect.
   - Left-click the tray icon to show a Windows notification with brightness, contrast and saturation values.
   - Double-click the tray icon to restore the main window.
   - Right-click the tray icon to open the compact popup or quit.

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
| Privileges | Standard user, portable | No installer, service, driver or admin rights |

## Limitations

- **DDC/CI must be enabled in the monitor OSD.** Many monitors ship with it disabled, and some inputs or modes turn it off.
- **Internal laptop panels, docking stations, KVM switches and some adapters or converters** may not expose DDC/CI. Those monitors stay selectable, but reads and writes fail with a clear status message while other monitors remain usable.
- **Capabilities vary by monitor.** Not every monitor supports brightness, contrast, RGB gains, color presets or input selection. LightMonitor disables controls the monitor does not advertise; some monitors report incomplete or missing capabilities strings, in which case controls remain enabled and failures are reported in the status line.
- **GPU driver quirks.** AMD, NVIDIA and Intel drivers may expose different monitor handles or block DDC/CI on certain ports, and driver updates can change behavior. Some AMD drivers return a physical-monitor handle of 0, which LightMonitor handles.
- **Software color is whole-desktop and HDR-unaware.** `MagSetFullscreenColorEffect` applies a color matrix to the entire desktop (all monitors, not per monitor) and does not account for HDR output. It is not a per-monitor calibration and does not use `SetDeviceGammaRamp`. If the Magnification API is unavailable, the Driver (software) section is disabled.
- **x64 only.** Release binaries are built for 64-bit Windows; there is no 32-bit or ARM64 build.

## Building

Requirements: MinGW-w64 `gcc` and `windres` available in `PATH`.

```powershell
.\scripts\build.bat
```

Build outputs:

```text
build\LightMonitor.exe
build\LightMonitor-cli.exe
```

## Project structure

```text
LightMonitor\
├── build\                 generated binaries
├── docs\screenshots\      README screenshots
├── resources\
│   ├── lightmonitor.ico
│   └── lightmonitor.rc
├── scripts\
│   └── build.bat
└── src\
    ├── lightmonitor.c     Win32 GUI
    └── lightmonitor-cli.c DDC/CI command-line tool
```

## Notes

- DDC/CI support varies between monitors and inputs. If a value does not answer, check that DDC/CI is enabled in the monitor's OSD.
- The startup entry always runs `"<current exe>" --service` to keep saved software color applied; when **Start on startup** is checked it runs `"<current exe>" --service --minimized` to also start the tray UI. It is refreshed to the current path on launch, preserving the checked state.
- The desktop and Start Menu shortcuts are refreshed on every launch to point to the current executable path, so moving the portable folder does not leave broken shortcuts.
- Clicking **Show desktop** minimizes LightMonitor normally to the taskbar instead of hiding it to the tray.
- The app is designed to stay small and portable: all state lives in the registry under the current user, and no Windows service, driver or installer is installed.
- Software color uses the Windows Magnification API fullscreen color matrix (`magnification.dll`, loaded dynamically) inside a hidden resident helper process launched with `--service`. It affects the whole desktop, survives closing or quitting the UI, is always started at sign-in by the startup entry, and is restored by **Reset**.

## License

MIT. See [LICENSE](LICENSE).

## Author

Daniel Khadour

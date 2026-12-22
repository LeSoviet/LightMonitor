# LightMonitor

A tiny, portable Windows GUI for controlling the physical settings of a monitor over DDC/CI (VESA MCCS).

It talks to the monitor through the display's I2C/DDC channel using `dxva2.dll`; no driver, service, installer, or administrator privileges are required.

## Download

Download the latest portable build from [Releases](https://github.com/LeSoviet/LightMonitor/releases/latest). Unzip it and run `LightMonitor.exe`.

## Screenshots

![LightMonitor main window](docs/screenshots/main-window.png)

## Features

- **Monitor (hardware)** section over DDC/CI:
  - Brightness and contrast sliders with live updates.
  - RGB gain controls (available while the monitor is in the **User 1** color preset).
  - Color preset selection (`6500 K`, `7500 K`, `9300 K`, `User 1`).
  - Input source selection (`HDMI-1`, `VGA`).
- **Driver (software)** section applied to the desktop color pipeline, with no DDC/CI:
  - Color temperature (`4000-10000 K`), brightness (`-100` to `100`), hue (`-30` to `30`), contrast (`0-200`) and saturation (`0-200`), with a **Reset** button.
  - Values are saved per user and applied while LightMonitor is running; the previous fullscreen color effect is restored on exit.
- Tray icon: left-click shows a Windows notification with hardware brightness/contrast and software saturation; the compact popup (brightness and contrast) is available from the tray menu.
- Optional **Start on startup (minimized)** checkbox (per-user, no admin required).
- Creates a **LightMonitor** shortcut on the desktop on launch (no admin required).
- Portable single executable with a matching command-line tool.
- Light and dark Windows 11-style UI.

## Requirements

- Windows 10 or Windows 11 (x64).
- A monitor with **DDC/CI** enabled in its own OSD menu.
- No additional runtime dependencies. `dxva2.dll` is loaded dynamically from Windows.

## Usage

Run `build\LightMonitor.exe`:

1. On first launch, LightMonitor creates a desktop shortcut pointing to the current executable.
2. Move a slider to change the setting on the physical monitor. Changes are applied automatically.
3. Select a color preset or input source from the dropdowns.
4. Check **Start on startup (minimized)** to launch LightMonitor hidden in the tray when you sign in.
5. Close or minimize the window to keep it running in the system tray.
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
- The startup entry points to the current executable path. If the folder is moved, toggle the option off and on again to refresh the entry.
- The desktop shortcut is refreshed on every launch to point to the current executable path, so moving the portable folder does not leave a broken shortcut.
- Clicking **Show desktop** minimizes LightMonitor normally to the taskbar instead of hiding it to the tray.
- The app is designed to stay small and portable: all state lives in the registry under the current user, and no background service is installed.
- Software color uses the Windows Magnification API fullscreen color matrix (`magnification.dll`, loaded dynamically). It affects the whole desktop while LightMonitor is running and is restored when the app quits.

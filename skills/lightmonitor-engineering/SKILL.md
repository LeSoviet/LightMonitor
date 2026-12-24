---
name: lightmonitor-engineering
description: Work on LightMonitor's Win32 DDC/CI GUI/CLI, tray behavior, startup entry, desktop shortcut and release packaging. Use when modifying LightMonitor source, build scripts or docs.
---

# LightMonitor Engineering

## Key Files

- `src\lightmonitor.c` - GUI and tray; all UI is custom-painted with GDI and logical DPI scaling (`S()`).
- `src\lightmonitor-cli.c` - CLI; shares DDC/CI concepts but standalone.
- `resources\lightmonitor.rc` + `resources\lightmonitor.ico` - icon resource.
- `scripts\build.bat` - gcc/windres build; outputs to `build\`.

## Behavior Contracts

- **Startup**: registry value `LightMonitor` under `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`; checked writes `"<current exe path>" --service --minimized` (helper + tray UI), unchecked writes `"<current exe path>" --service` (helper only, so saved software color stays applied). The entry is always present and refreshed to the current executable path on launch, preserving the checked/unchecked state from `HKCU\Software\LightMonitor\StartupTray`; legacy entries without that flag are migrated as checked, and the legacy `MonitorControl` value is removed on toggle.
- **Shortcuts**: `LightMonitor.lnk` in both the user's Desktop and Start Menu (`Programs`) folders, target/working dir/icon updated to current exe on every launch. The app is portable; there is no installer.
- **Resident color helper**: the UI spawns `LightMonitor.exe --service` hidden; it owns `MagSetFullscreenColorEffect`, polls saved software values from `HKCU\Software\LightMonitor`, and survives closing/quitting the UI. Single instance via `Local\LightMonitor.ColorService` mutex. Default/Reset values restore the previous effect and exit the helper; changing a software value again respawns it.
- **Single UI instance**: `Local\LightMonitor.UI` mutex. A second launch restores the existing window (including a hidden sign-in/tray instance) and exits; duplicate `--service --minimized` launches exit silently. The color helper is separate (`Local\LightMonitor.ColorService`).
- **Close**: hides to tray (WM_CLOSE hides; does not exit). Quit closes the UI only; the color helper stays alive.
- **Minimize button**: `WM_SYSCOMMAND SC_MINIMIZE` hides to tray.
- **Show desktop**: do not hide on `WM_SIZE SIZE_MINIMIZED`; the window should minimize normally to the taskbar and restore.
- **Tray**: single left click shows a Windows notification with hardware brightness/contrast and software saturation; double click restores main window; right click opens the menu (compact popup / quit).
- **Title**: `LightMonitor - <monitor name>`.
- **No admin / no install**: keep portable and per-user.
- **Spacing and text hierarchy**: use 4/8/12/16 logical px (`S()`) steps; keep >= 8 px between controls/buttons/combos, between cards, and between lists and scrollbars (center scrollbars in their gutter). Make section headers, labels, values, hints and status visually distinct with font/color; never ship flat text with no hierarchy. Inspect a screenshot of the changed window before finishing.
- **Interaction direction**: wheel up increases slider values or scrolls lists up; wheel down decreases values or scrolls down; dragging up/right increases and scrollbar thumbs move down/right with increasing offset. Never invert wheel/drag/scroll direction.

## Build & Test

```powershell
.\scripts\build.bat
.\build\LightMonitor.exe
.\build\LightMonitor-cli.exe list
```

- **Delivery (every edit/fix/feature):** stop any running instance, rebuild, relaunch `build\LightMonitor.exe`, verify the running process is the new build, and leave it open for the user to test. Source edits, build output or tests alone are not a deliverable; if it cannot be launched, report plainly which build/version remains running.
- Check window title and slider values against the physical monitor.
- Verify shortcut target/icon with the Windows shell after moving the folder.
- Verify Show desktop: window remains visible in taskbar as minimized (not hidden to tray), then restores.
- Test `--minimized` launches hidden with tray icon.
- Clean up any temporary test files; never leave personal paths in code/docs.

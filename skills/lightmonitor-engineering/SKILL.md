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
- `src\app_version.h` - single source of the app/installer version.
- `src\setup\setup.cpp` + `resources\LightMonitorSetup.rc` + `src\setup\setup.manifest` + `src\setup\ui\*` - self-contained Win32 installer/uninstaller like LightCleaner (`build\LightMonitorSetup.exe`): UAC elevation with `--auto` continuation (no second click), Program Files install, HKLM Uninstall, Start Menu + optional Desktop shortcuts, SYSTEM CHECK card detecting video driver + monitor/DDC/CI (5 retries, zero physical-monitor handles handled), and a Finish screen whose Finish button launches the installed app with `--window` unelevated via the shell token; payload RCDATA 501 = LightMonitor.exe. Built by `scripts\build.bat`.

## Context Zoom (hard method)

- **Zoom in**: smallest repro, exact call site, verify locally. For
  well-localized defects only.
- **Zoom out**: before editing shared infrastructure (DDC/CI device/handle
  registries, software-color helper state, custom-paint caches), enumerate
  every consumer and writer of the shared state and re-check invariants:
  never hold a pointer/handle into a registry across nested calls that can
  mutate it (swap/realloc/refresh — copy the value or re-fetch); cache keys
  must include every dimension that changes the artifact (DPI scale, monitor
  identity) unless provably compensated at use.
- Symptom in several surfaces at once ⇒ shared layer (zoom out); in exactly
  one place ⇒ zoom in. Full definition in the global rules and in
  `windows_tools\AGENTS.md`.
- Levels: N0 register/value · N1 GUI/CLI component · N2 DDC/CI pipeline ·
  N3 global state (registry, helper process, caches) · N4 monitor firmware,
  GPU driver, OS. Declare the level; one hypothesis + prediction at a time,
  cheapest refuting test first.
- Mandatory zoom-out triggers: 2 failed attempts at one level; a measurement
  contradicts the local code; the fix needs magic numbers/sleeps/retries or
  special cases; works isolated, fails integrated; same symptom elsewhere;
  previous fix moved the problem. After 3 zoom-outs without progress, stop
  and hand over the log.

## Behavior Contracts

- **Startup**: registry value `LightMonitor` under `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`; checked writes `"<current exe path>" --service --minimized` (helper + tray UI), unchecked writes `"<current exe path>" --service` (helper only, so saved software color stays applied). The entry is always present and refreshed to the current executable path on launch, preserving the checked/unchecked state from `HKCU\Software\LightMonitor\StartupTray`; legacy entries without that flag are migrated as checked, and the legacy `MonitorControl` value is removed on toggle.
- **Shortcuts**: `LightMonitor.lnk` in both the user's Desktop and Start Menu (`Programs`) folders, target/working dir/icon updated to current exe on every launch. The portable exe has no installer dependency; the optional self-contained `LightMonitorSetup.exe` installs for all users to Program Files.
- **Resident color helper**: the UI spawns `LightMonitor.exe --service` hidden; it owns `MagSetFullscreenColorEffect`, watches `HKCU\Software\LightMonitor` with one open key + `RegNotifyChangeKeyValue` (reloading only on change, 100 ms poll fallback if notify cannot be armed), and survives closing/quitting the UI. Single instance via `Local\LightMonitor.ColorService` mutex. Default/Reset values restore the previous effect and exit the helper; changing a software value again respawns it.
- **Single UI instance**: `Local\LightMonitor.UI` mutex. A second launch restores the existing window (including a hidden sign-in/tray instance) and exits; duplicate `--service --minimized` launches exit silently. The color helper is separate (`Local\LightMonitor.ColorService`).
- **Close**: hides to tray (WM_CLOSE hides; does not exit). Quit closes the UI only; the color helper stays alive.
- **Minimize button**: `WM_SYSCOMMAND SC_MINIMIZE` hides to tray.
- **Show desktop**: do not hide on `WM_SIZE SIZE_MINIMIZED`; the window should minimize normally to the taskbar and restore.
- **Tray**: single left click opens the original compact panel (`LightMonitorTrayFlyout`, 324 logical px wide): header with version, monitor name/status, hardware Brightness/Contrast sliders (% values), **Reset brightness & contrast** button (sets both hardware sliders to 50, transforms inline into "Are you sure?" with Yes/No; No or Escape cancels; reset only happens on Yes; software color reset stays in the full window), and rows **Open LightMonitor** and **Refresh**; it scrolls when the screen is short. Opening the panel from a single tray click never restores/shows the main window (it restores the previous hidden/iconic state after the panel closes; only the Open row or double-click opens the full window). Advanced controls stay in the full window. Setting `HKCU\Software\LightMonitor\TrayMiniLayout` (default 1) toggled by the right-click tray menu's checked "Show quick panel" item; when off, left click does nothing. Double click restores the main window. Right-click menu (native) also has Quit. Anchor the panel bottom-right of the anchor monitor work area (8 px margin, clamped); close on outside click (any mouse button-up), deactivation, capture loss, Esc and WM_CLOSE; arm dismiss handlers only after show/focus and guard against double-open.
- **Startup visibility**: normal launch starts hidden in the notification area (no window in front); `--window` shows the full window immediately; `--minimized` stays hidden for sign-in/duplicate launches.
- **Title**: `LightMonitor - <monitor name>`.
- **No admin / no install (portable app)**: the GUI/CLI stay portable and per-user; the optional `LightMonitorSetup.exe` is an all-users elevated installer with an uninstaller, no service or driver.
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
- Test normal launch starts hidden with tray icon (no foreground window), `--window` shows the full window.
- Test tray clicks: single left click opens the flyout bottom-right of the work area (8 px margin), double click opens the main window, right click shows Show quick panel toggle + Quit (toggle persisted in registry `TrayMiniLayout`); with the toggle off, left click does nothing.
- Test the compact panel: Brightness/Contrast sliders update values, Reset brightness & contrast enters inline Yes/No confirmation (No/Escape cancels; Yes sets both hardware sliders to 50), Refresh/Open rows work, Escape/click-outside closes it, single tray click never opens the main window while hidden or minimized, and the scroll path works on short screens.
- Clean up any temporary test files; never leave personal paths in code/docs.

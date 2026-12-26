# LightMonitor - Agent Guide

LightMonitor is a tiny portable Win32 GUI + CLI for controlling physical monitor settings over DDC/CI (VESA MCCS), using `dxva2.dll` dynamically. A self-contained Win32 installer styled like the rest of the Light suite is also provided (all users, UAC, `%ProgramFiles%\LightMonitor`); the app itself needs no service, driver or admin rights.

## Portable agent rules (self-contained)

This repo is self-contained: these rules apply in any clone, on any machine, with any agent tool or none. Optional user-level or workspace-level rules may add to — never replace — this block; identical wording across layers is intentional (loaders merge texts, they do not enforce precedence), so a rule needed everywhere is repeated verbatim instead of referenced.

- Precedence: explicit user request > safety/Safe testing > this file > active repo skill > memory/history (never normative).
- Safe by default (phase 1): investigation, tests, subagents, audits and docs-only work do not launch/close/kill/elevate/install/schedule apps, send synthetic input, trigger UAC, or touch the user's live session. Pure tests, static review, sandbox runs and attach-only measurement only; report what was not verified live.
- Delivery (phase 2): only the parent session, only for code changes, only with the user present or on explicit request in this session. Subagents never deliver; they hand back build + checks + what was not verified live. A phase-2 code edit ends with the local rebuild installed/running (the copy this machine actually runs) left open for the user to test, with checks reported. Docs/rules-only and audit tasks end at phase 1 with a plain report.
- Context zoom in debugging, fixes and edits (micro/macro): zoom in (micro) = smallest repro and exact call site before changing code; zoom out (macro) = who contains/controls it, who consumes the result, and shared state (caches, registries, handles, config) before editing shared infrastructure. A symptom in several surfaces ⇒ shared layer, zoom out; in exactly one place ⇒ zoom in. Enumerate every consumer/writer and re-check aliasing, cache-key completeness and cross-context reuse. Declare the level when diagnosing (not for trivial edits). This condensed form is the portable method; a fuller method in optional user-level rules may expand it when present, never contradict it.
- Git/language: never commit/push/tag/publish unless explicitly asked; Conventional Commits in English. Chat in Spanish; code, docs and artifacts in English.
- Verification/tests by phase: while iterating, compile only (use the repo's fast/skip-tests build path when one exists) and run only the pure test exe when pure logic changed. The full gate — complete build, full test set, installer/sandbox and visual checks — runs at phase-2 delivery, pre-release or release only; never run slow or invasive suites per iteration. Report actual output; if a check was not run or failed, say so plainly.

This file is the canonical home for LightMonitor invariants; the engineering skill carries task detail only.

## Commands

| Command | Purpose |
|---|---|
| `scripts\build.bat` | Build `build\LightMonitor.exe`, `build\LightMonitor-cli.exe` and `build\LightMonitorSetup.exe` (MinGW gcc/g++ + windres in PATH). `scripts\build.bat app-only` = app+CLI only, skips setup (iteration fast path) |
| `build\LightMonitor-cli.exe list` | List physical monitors |
| `build\LightMonitor-cli.exe <feature> [value]` | Read/write DDC/CI features |

## Architecture

- `src\lightmonitor.c` - single-file Win32 GUI:
  - DDC/CI layer loads `dxva2.dll` dynamically (`EnumDisplayMonitors`, `GetPhysicalMonitorsFromHMONITOR`, `DestroyPhysicalMonitors`, `GetVCPFeatureAndVCPFeatureReply`, `SetVCPFeature`, `GetCapabilitiesStringLength`, `CapabilitiesRequestAndCapabilitiesReply`). VCP reads retry up to 5 times with 80 ms spacing; a physical-monitor handle returned as 0 (some AMD drivers) is still used.
  - Enumerates all physical monitors; the compact Monitor selector persists the selected monitor in `HKCU\Software\LightMonitor` (`Monitor`) and releases handles on switch/exit. Unsupported VCP controls are disabled from the capabilities string, with safe fallback when it is unavailable.
  - Custom owner-drawn Windows 11-style UI with brightness/contrast/RGB sliders, color preset and input combos, status text.
  - Tray icon + custom-drawn compact panel (class `LightMonitorTrayFlyout`, 324 logical px wide): header with version, monitor name and status, hardware Brightness and Contrast sliders (% values), Reset brightness & contrast button (sets both hardware sliders to 50 and transforms inline into "Are you sure?" with Yes/No; Escape cancels; software color reset stays in the full window), rows Refresh and Open LightMonitor last (bottom row of every Light quick panel); scrolls when the screen is short. Single left-click opens the panel (setting `HKCU\Software\LightMonitor\TrayMiniLayout`, default 1; when off left-click does nothing); double-click opens the full window; right-click opens the native tray menu with Show quick panel (checked toggle) and Quit. Startup checkbox writes `HKCU\Software\Microsoft\Windows\CurrentVersion\Run\LightMonitor` with `"<current exe>" --service --minimized` when checked and `"<current exe>" --service` when unchecked, and validates the current exe path. The hidden color helper always starts at sign-in; the Run entry is refreshed to the current exe on launch, preserving the tray state stored in `HKCU\Software\LightMonitor\StartupTray` and creating the helper-only entry if missing. Legacy entries without that flag are migrated as checked.
  - Desktop and Start Menu (`Programs`) shortcuts `LightMonitor.lnk` are created/refreshed on every launch via `IShellLinkW` and `SHGetSpecialFolderPathW` (per-user, no admin) with argument `--window` so launching from a shortcut opens the main window in front. The portable exe stays usable without the installer.
  - Software color is owned by a resident hidden helper process (`LightMonitor.exe --service`), launched automatically by the UI when software values are active and always launched directly at sign-in by the Run entry. When startup is checked, the Run entry also starts the tray UI minimized (`--service --minimized`); the UI then ensures the helper is running. The helper holds the Magnification API fullscreen matrix, keeps `HKCU\Software\LightMonitor` open once, and reloads saved software values only when `RegNotifyChangeKeyValue` signals a change (100 ms poll fallback if the notification cannot be armed), and stays alive after the UI closes or quits. Reset/default values restore the previous fullscreen effect and exit the helper; the next software change respawns it. `Local\LightMonitor.ColorService` mutex enforces a single helper.
  - Single UI instance enforced with `Local\LightMonitor.UI` mutex: a second launch restores the existing window (even if hidden at sign-in or in the tray) and exits, except `--service --minimized` duplicates which exit silently.
  - Normal launch starts hidden in the tray (no window in front); `--window` opens the full window immediately. Close hides to tray; single left-click opens the compact quick panel (when enabled), double-click restores the main window, right-click opens the tray menu (Show quick panel on/off, Quit). Advanced controls stay in the full window.
  - `WM_SYSCOMMAND SC_MINIMIZE` hides to tray; there is intentionally no `WM_SIZE SIZE_MINIMIZED` hide handler, so Windows **Show desktop** minimizes normally to the taskbar.
  - `--minimized` is kept for sign-in/duplicate launches (hidden in the tray).
- `src\lightmonitor-cli.c` - standalone command-line tool with the same DDC/CI layer.
- `resources\lightmonitor.rc` - app icon (`lightmonitor.ico`).
- `scripts\build.bat` - compiles with `gcc -O2 -Wall -Wextra -mwindows`, links `comctl32`, `gdi32`, `user32`, `shell32`, `advapi32`, `ole32`, `uuid`.
- Version is defined in `src\app_version.h`; `resources\LightMonitorSetup.rc` derives FILEVERSION/strings from it and `src\setup\setup.manifest` mirrors the same `MAJOR.MINOR.PATCH.0` identity.
- `src\setup\setup.cpp` + `resources\LightMonitorSetup.rc` + `src\setup\setup.manifest` + `src\setup\ui\` - self-contained Win32 installer/uninstaller styled like LightCleaner (`build\LightMonitorSetup.exe`, embeds `build\LightMonitor.exe` as RCDATA 501): elevates with UAC and auto-continues install (`--auto`) without a second click, installs to `%ProgramFiles%\LightMonitor`, copies `Uninstall.exe`, registers HKLM Uninstall, creates Start Menu and optional Desktop shortcuts (with `--window`), shows a SYSTEM CHECK card detecting active video driver (`EnumDisplayDevicesW`) + physical monitor and DDC/CI response (`dxva2.dll`, retries up to 5 times, handles zero physical-monitor handles), and completes on a Finish screen whose Finish button launches the installed `LightMonitor.exe --window` unelevated via the shell token (no automatic launch before Finish). Built by `scripts\build.bat` with g++/windres; tests/build result does not require running the installer.

## Rules

- No hardcoded user paths or drive letters. Use `GetModuleFileName`, `SHGetSpecialFolderPathW`, registry `HKCU`, and repo-relative script paths.
- Never require admin. Startup and shortcut are per-user.
- Preserve the fixed-size window and standard titlebar spacing (`WS_THICKFRAME` + border hit-test).
- Window title format: `LightMonitor - <monitor name>`.
- DDC/CI failures must show a clear message and not crash.
- Keep the binary small and dependency-free; no external runtime libraries.
- Never commit, push, tag or publish releases unless the user explicitly asks.
- Keep README screenshots/docs in English.
- **Spacing scale**: use 4/8/12/16 logical px (`S()`) steps. Card padding 12-16 px; 8 px gap between cards; at least 8 px between controls, buttons or combo boxes; at least 8 px between lists and scrollbars (center scrollbars in their gutter). Never leave a control closer than 8 px to a card edge, another control, or the window edge.
- **Text hierarchy (never flat)**: every screen must visually distinguish page/section labels, control labels and values, and status/hint text using font size, weight and color. Never render titles, section headers, descriptions and status in the same style/color. For new UI elements, use the theme's primary/secondary text colors and existing fonts; status/feedback must not look like a static label.
- **Interaction direction**: mouse wheel up increases the value under the cursor (sliders/knobs) or scrolls lists toward the top; wheel down decreases the value or scrolls toward the end. Dragging up/right increases; scrollbar thumbs move down/right as the scroll offset grows. Never invert wheel, drag or scrollbar direction.
- Before finishing any UI change, capture and inspect a screenshot: check grid alignment, >= 8 px gutters, and that section headers, labels, values and status are distinguishable at a glance.

## Delivery

- **Delivery (phase 2 only, parent session with user present/on explicit request; Portable agent rules above govern):** for code changes the user receives the updated app running the latest build, ready to inspect/test; source edits, build output or passing tests alone are not a phase-2 deliverable. Subagents/docs-only tasks stop at phase 1 (build + plain report).
- Stop any running instance, rebuild with `scripts\build.bat`, relaunch `build\LightMonitor.exe`, and leave the new process open/visible for the user; verify the running instance is the new build. If it cannot be launched, report plainly which build/version remains running.

## Verification

- `scripts\build.bat` ends with `BUILD_OK`.
- Launch `build\LightMonitor.exe`, confirm title and sliders reflect monitor values.
- Confirm desktop shortcut target/icon points to the current exe.
- Confirm Show desktop minimizes to taskbar and restores (not hides to tray).
- For CLI changes test `list`, `features`, read/write of a value.

## Skills

- `skills\lightmonitor-engineering\SKILL.md` - implementation and testing guide.
- No dedicated release skill yet: packaging is `scripts\build.bat` (also builds `LightMonitorSetup.exe`); never publish/tag unless explicitly asked (global git rule).
- `docs\memory.md` - short non-normative handoff log (newest/current entries operative; promote lasting invariants into this file or a skill).

# Bloodym on Windows

Bloodym runs on Windows 10 and Windows 11 (x64). This page covers what the Windows build contains, how it differs from the Mac and Linux builds, and how to build and test it.

## Downloads

- `Bloodym-setup-win64.exe` — per-user Inno Setup installer. Installs to `%LOCALAPPDATA%\Programs\Bloodym`, no administrator rights needed. Creates Start menu entries for Bloodym (desktop app) and Bloodym (terminal), and optionally a desktop shortcut.
- `Bloodym-portable-win64.zip` — the same files as a folder; unzip anywhere and run `bloodym-gui.exe` or `bloodym.exe`. Each download has a matching `.sha256` file.

The executables are not code-signed yet. SmartScreen may show "Windows protected your PC" on first launch; choose **More info → Run anyway**. If you prefer to check the download first, compare the file hash with the `.sha256` file from the same release:

```powershell
Get-FileHash -Algorithm SHA256 .\Bloodym-setup-win64.exe
```

## What is inside

| File | Role |
| --- | --- |
| `bloodym-gui.exe` | Desktop app (Win32 + D3D12, WASAPI audio, now-playing overlay, media keys / SMTC when available) |
| `bloodym.exe` | Terminal app and headless helpers (`--replay fixtures`, `--bench`, `--growth`) |
| `bloodym-signin.exe` | Google sign-in window (WebView2, ephemeral profile) and session storage in Windows Credential Manager |
| `bloodym-unlock.exe` | Premium unlock helper (`prepare PLAYER OUT`, `unlock SCRIPT SIGNATURE PACE`) |
| `bloodym-update.exe` | Update check (`check` → `manual <version>` or `none`) and release page opener (`page`) |
| `avcodec-62.dll`, `avformat-62.dll`, `avutil-60.dll`, `swresample-6.dll` | FFmpeg n8.1 shared libraries (LGPL 3.0), loaded from the executable's folder |
| `assets/` | Fonts, solver JavaScript (`solver/lib.min.js`, `solver/core.min.js`), license texts |
| `version` | Installed version, read by `bloodym-update.exe` |

### Sign-in

`bloodym-signin.exe` refuses to run unless its parent process is `bloodym-gui.exe`. It opens `accounts.google.com` in a WebView2 window with a throwaway profile, waits until `music.youtube.com` loads, reads the cookies for that origin, and only hands over a session if `SAPISID` is present. The cookie string is saved in Windows Credential Manager as a generic credential named `Bloodym:youtube-music`; `session` prints it and `signout` deletes it. Nothing is written to disk by the helper except WebView2's temporary profile under `%TEMP%`.

### Premium unlock

`bym_jsc_unlock` embeds QuickJS-ng (MIT) and evaluates `assets/solver/lib.min.js`, the `require`/`structuredClone` shim, `assets/solver/core.min.js` and the `prepare` step in-process, then calls the solver's `sig` and `n` functions. The preprocessed player script is cached in `%LOCALAPPDATA%\Bloodym\cache\player` (or `%APPDATA%\Bloodym`). `bloodym-unlock.exe prepare` stores the raw player script for the cache, and `bloodym-unlock.exe unlock` runs the same QuickJS code from the command line. `Lock.uses_native_unlock` accepts `bloodym-unlock.exe`.

### Updates

`bloodym-update.exe check` reads `version`, asks `https://api.github.com/repos/gusquadri/bloodym/releases/latest` with WinHTTP, and prints `manual <version>` when a newer release has `Bloodym-setup-win64.exe`, otherwise `none`. `bloodym-update.exe page` opens the latest release page in the default browser with `ShellExecuteW`. The app never downloads or runs an installer on its own on Windows.

### Media keys and SMTC

`packages/gui/c/win/now_playing_win.c` implements the now-playing bridge with WinRT System Media Transport Controls (SMTC). `bym_now_open` starts a dedicated MTA thread that owns a hidden top-level window, obtains `ISystemMediaTransportControls` through `ISystemMediaTransportControlsInterop::GetForWindow`, and subscribes to `ButtonPressed` and `PlaybackPositionChangeRequested`. `bym_now_show` publishes title, artist, album, playback status, timeline position/duration and the enabled transport buttons; hardware media keys (play/pause/next/previous) and the SMTC seek bar arrive as orders in the same queue the macOS bridge uses, and the UI drains them through `NowCenter.take` (`take_remotes`). Album art is not published to SMTC yet; the in-app overlay still shows it. When SMTC cannot be created (for example on stripped-down Windows Server installs) `bym_now_open` returns `0`, the app keeps working, and the in-app controls and keyboard shortcuts remain available.

Worker-to-UI wake on Windows uses a documented fallback: Blood's Windows UI host does not watch file descriptors (`blood_ui_watch_fd` returns `0`), so `Wake.open` yields `-1/-1` and the UI runner caps its wait at the degraded-FD ceiling of 4 ms while an FD watch is declared. Worker messages and SMTC orders are therefore picked up within a few milliseconds of the next runner turn instead of through a pipe wake.

## Building

Prerequisites: Windows 10/11 x64, LLVM (`clang`, `lld-link`) on `PATH`, Visual Studio Build Tools with the Windows 10/11 SDK, PowerShell 7, and Blood `0.0.25` on `PATH` (`tools/install/install.ps1 -Version 0.0.25`).

```powershell
blood pkg fetch
pwsh scripts/ffmpeg-win.ps1     # FFmpeg n8.1 shared build into out/ffmpeg (SHA-256 pinned)
pwsh scripts/webview2-win.ps1   # WebView2 SDK 1.0.4443.33 into out/webview2 (SHA-256 pinned)
pwsh scripts/build-windows.ps1  # out/win64/ with all executables and assets
```

`scripts/package-windows.ps1` builds the portable zip (+ `.sha256`) and, if Inno Setup 6 (`ISCC.exe`) is found, `out/Bloodym-setup-win64.exe` (+ `.sha256`). `windows/bloodym.iss` is the installer script.

## Testing

```powershell
$env:PATH = "$PWD\out\ffmpeg\bin;$env:PATH"
blood test
```

`blood test` picks 198 tests on Windows and all 198 pass; 3 POSIX-only tests that need `fixtures/unlock.sh` stay skipped (`@target(os: "linux", os: "macos")`) and their Windows equivalents live in `packages/innertube/unlock_windows_tests.blood`, using the small native fixture `fixtures/unlock_fixture.c` compiled to `out/unlock-fixture.exe` by `scripts/build-windows.ps1` (the CI workflow builds it before running the suite). The Windows test runner scrubs `PATH` to `C:\Windows\System32;C:\Windows` for cacheable native tests, and the native test binaries import the four FFmpeg DLLs; those DLLs must therefore be in `System32` (or beside the test binary) for the suite to run. The CI workflow copies them there before `blood test`; the shipped executables do not rely on this because they delay-load FFmpeg and search for the DLLs beside the executable, in `..\lib`, and in `out\ffmpeg\bin`.

Quality gate on a Windows host (the dev container path is Linux-only):

```bash
GATE_ON_HOST=1 QUALITY_BASE=origin/main bash scripts/quality
```

Vendored QuickJS sources under `packages/innertube/c/quickjs/` are excluded from the comment and complexity checks.

Helper checks:

```powershell
pwsh scripts/test-update-windows.ps1   # updater contract + unlock prepare/unlock
pwsh scripts/test-signin-windows.ps1   # sign-in parent check, empty vault, usage
```

Interactive sign-in through WebView2 is manual: launch `out\win64\bloodym-gui.exe` with `bloodym-signin.exe` beside it and click the account button.

## Cleanup

`scripts/windows-cleanup.ps1` removes the build-only toolchain and temporary files installed during development (the four FFmpeg DLLs copied into `System32`, `out/win64`, `out/webview2`, `out/ffmpeg`, `%LOCALAPPDATA%\Blood\bin`, LLVM, PowerShell 7 and the Windows SDK if they were installed only for this build, plus the `%TEMP%\opencode` workspace). Run it only after you have finished verifying the build; it is destructive and requires an elevated prompt for the `System32` and Program Files removals.

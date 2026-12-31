# Windows port v1 — plan

Status: proposed · Base: PR #23 (`existinge/windows-port`, 18f03ca) merged with `origin/main` b1daf57 in this branch
Owner of execution: build agent driven by `docs/plans/windows-port-v1-megaprompt.md`

## 1. Decisions (locked by user)

| Decision | Choice |
| --- | --- |
| Base | Build on PR #23 (WASAPI sink, Win32/D3D12 GUI, path mapping, `scripts/ffmpeg-win.ps1`, 8 sink tests). Do not rewrite. |
| Scope v1 | GUI + TUI, WASAPI audio, sign-in, premium unlock, updater, portable zip + Inno Setup installer, CI, 100% tests on Windows. |
| Premium unlock | Embed QuickJS (MIT) in a C helper `bloodym-unlock.exe`; reuse `assets/solver/{lib,core}.min.js`. |
| Sign-in | `bloodym-signin.exe`: WebView2 for Google login, cookies in Windows Credential Manager (`CredWriteW`), static `WebView2LoaderStatic.lib`. |
| Updater | `bloodym-update.exe`: check GitHub releases API, print `manual <ver>` / `none`, `page` opens the release page (same contract as Linux helper). No self-update. |
| Distribution | `Bloodym-portable-win64.zip` + Inno Setup per-user installer to `%LOCALAPPDATA%\Programs\Bloodym`. Unsigned (documented SmartScreen warning). |
| Media keys | SMTC + media keys are IN v1 (`now_playing_win.c`). |
| Tests | Fix the 30 PATH failures and gate the 4 POSIX helper tests with `@target(os:)`; target 198/198. |
| Cleanup | `scripts/windows-cleanup.ps1` removes toolchain + caches after verification. |
| Contribution | Branch `docs/windows-port-plan` on fork `fazulfi/bloodym` (based on PR #23 head) → issue on `gusquadri/bloodym` + comment on PR #23. |

## 2. Current state — evidence

- `origin/main` moved to `b1daf57` (2026-12-31): PRs #16/#21 merged (Linux JSC unlock in-process via JavaScriptCoreGTK, audio thread priority, X11 hidden window, Ctrl shortcuts). PR #23 as pushed had conflicts with this in `packages/audio/c/engine.c` and `packages/gui/package.blood`; this branch merges main and resolves both (keep Linux+Windows blocks). Main's `jsc_unlock_linux.c` (330 lines) is now a real in-process JSC binding, so the Windows QuickJS helper should mirror its structure, not the old stub.
- `origin/main` at `b17422e` (base of PR #23). No Windows code on main:
  - `packages/audio/package.blood:11,16` only `linux:`/`macos:` links; no `windows:`.
  - `packages/gui/package.blood:7,8` only Linux/macOS C sources.
  - `packages/innertube/package.blood:7,8` only `jsc_unlock_linux.c` / `jsc_unlock_macos.m`.
  - `packages/gui/main.blood:17-31` `helper_path` has no `.exe`; `config_dir`/`cache_dir` use `XDG_CONFIG_HOME`/`HOME` only.
  - `packages/app/main.blood:3-7` TUI `config_dir` uses `XDG_CONFIG_HOME`/`HOME`.
  - `packages/gui/workers.blood:24-39` wake pipe uses `fcntl` + `ProcSys.pipe` (POSIX).
  - `scripts/ffmpeg:7-9` refuses anything that is not Darwin/Linux.
  - `.github/workflows/release.yml:15,75` builds only `macos-26` and `ubuntu-24.04{,-arm}`; no Windows job.
- PR #23 (existinge, 2026-12-30, 1 commit `18f03ca`, +1186/−4, 19 files, MERGEABLE/UNSTABLE) adds:
  - `packages/audio/c/sink_windows.c` (474 lines WASAPI shared-mode), `c/win/pthread*.{h,c}`, `win_time.h`, `engine.c` RSS via `K32GetProcessMemoryInfo`.
  - `packages/gui/c/win/glass_win.c` (stub), `now_playing_win.c` (stub, returns 0).
  - `packages/innertube/c/jsc_unlock_windows.c` (stub returning −1).
  - `packages/gui/main.blood` Windows config/cache paths + `.exe` helper lookup; `packages/app/main.blood` `%APPDATA%\Bloodym`; `workers.blood` early-returns for Windows wake pipe (worker→UI wake inert).
  - `scripts/ffmpeg-win.ps1` (pinned BtbN n8.1 lgpl-shared zip, SHA-256 checked), `scripts/sink_windows_test.c` (8 tests).
  - PR author's "not done": sign-in helper, premium unlock binding, updater, NSIS/MSI packaging. Tests 164/198 on Windows (30 PATH, 4 POSIX helper tests).
- Environment on this machine: Windows 11 build 26300 x64, WSL2/WSLg installed (no distro), no clang/lld-link/pwsh7 in PATH, VS 18 folder present. Aeri = `%LOCALAPPDATA%\Programs\ytm-rs\ytm-rs.exe` (Rust, Windows) — stays untouched.

## 3. Research — facts the plan relies on

- Blood 0.0.25 ships `blood-0.0.25-windows-x86_64.zip` (GitHub releases, 2026-12-27). Target `windows-x64` = `x86_64-pc-windows-msvc`, experimental, tested in CI (`docs/targets.md:17`).
- Windows build needs: Clang ≥16 + `lld-link.exe`, VS Build Tools C++ workload + Windows SDK, PowerShell 7, LF checkout (`docs/windows-bootstrap.md`). Links with lld-link against UCRT, embeds UTF-8/long-path manifest.
- FFI supports `windows: Link` and `-Wl,/SUBSYSTEM:WINDOWS`, `-Wl,/DELAYLOAD:<dll>` (`docs/guide/ffi.md:5`); PE `VERSIONINFO` + icon via `windows: Windows { icon, product, ... }` (`docs/guide/packages.md:33`).
- `pkg/ui` on Windows: Win32 + Direct3D 12 + DirectWrite, experimental (`pkg/ui/README.md:72`); `pkg/tui`/`pkg/terminal` support Windows wake channels (`pkg/tui/README.md:122`).
- Tests can be gated with `@target(os: "windows"|"linux"|"macos")` (`docs/guide/testing.md:12`).
- WebView2 Evergreen runtime is preinstalled on Win11; NuGet `Microsoft.Web.WebView2` provides `WebView2LoaderStatic.lib` (no DLL to ship). Credential Manager API: `CredWriteW/CredReadW/CredDeleteW` (`wincred.h`, `advapi32`).
- WASAPI shared mode with `AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | SRC_DEFAULT_QUALITY` already in PR #23 sink; no extra dependency beyond `ole32`.
- QuickJS (MIT, Bellard) compiles as a single C file (`quickjs.c` + `quickjs-libc` not needed) and can evaluate `lib.min.js`/`core.min.js` synchronously; ~1 MB binary growth.
- Inno Setup 6 (free, per-user `PrivilegesRequired=lowest`, `DefaultDirName={localappdata}\Programs\Bloodym`) produces a single `.exe` installer without admin.
- FFmpeg n8.1 from BtbN (`ffmpeg-n8.1-latest-win64-lgpl-shared-8.1.zip`, SHA-256 pinned in `scripts/ffmpeg-win.ps1`) ships `avcodec-62.dll`, `avformat-62.dll`, `avutil-60.dll`, `swresample-6.dll`.

## 4. Changes per area

### 4.1 Audio (PR #23 — keep, harden)
- Keep `sink_windows.c` as the only sink implementation; add `libs: ["ole32","avformat","avcodec","avutil","swresample"]` (already).
- Add `windows: Link` guard for `third_party/ffmpeg` include/lib paths; ensure `scripts/ffmpeg-win.ps1` is invoked by every Windows build script and CI.
- Red-first tests: extend `scripts/sink_windows_test.c` (already 8) with `bym_sink_latency_ms`, `bym_sink_hold/wake` and a "device removed → reopen" case mirroring `sink_macos_test.c`.

### 4.2 Premium unlock (`packages/innertube/c/jsc_unlock_windows.c` → real implementation)
- Mirror main's new `packages/innertube/c/jsc_unlock_linux.c` (330 lines, `bym_jsc_unlock` signature unchanged, 16 MB script cap, `dlopen` of JSC): on Windows use QuickJS instead of JSC.
- Vendor QuickJS under `packages/innertube/c/quickjs/` (LICENSE included, add to `THIRD-PARTY.md`).
- Implement `bym_jsc_unlock(script, sig, pace, out, cap)`: read script, evaluate `assets/solver/lib.min.js` + shim + `core.min.js` + prepare snippet, then the unlock snippet — port the exact JS snippets from `linux/bloodym-unlock` lines 9-16.
- `bloodym-unlock.exe` (or reuse `bym_jsc_unlock` from the GUI binary): verbs `prepare PLAYER OUT` and `unlock SCRIPT SIG PACE`; `Lock.uses_native_unlock` (`packages/innertube/lock.blood:114-116`) must also accept `bloodym-unlock.exe`.
- Tests: new `packages/innertube/unlock_windows_tests.blood` gated `@target(os: "windows")` running the real `bloodym-unlock.exe prepare` on a fixture player and asserting 2-line `sig\nn` output.

### 4.3 Sign-in (`bloodym-signin.exe`, C, WebView2 + Credential Manager)
- New `windows/signin.c` + `windows/CMakeLists.txt` or `scripts/build-windows-helpers.ps1`:
  - WebView2 `CreateCoreWebView2EnvironmentWithOptions` with user data folder under `%LOCALAPPDATA%\Bloodym\webview2`, navigate to `https://accounts.google.com/ServiceLogin?service=youtube&continue=https%3A%2F%2Fmusic.youtube.com%2F`.
  - On navigation finished to `music.youtube.com`, call `ICoreWebView2CookieManager::GetCookies` and build `name=value; ...` only if `SAPISID` present (same rule as `linux/bloodym-signin:52-55`).
  - Store with `CredWriteW` (target `Bloodym:youtube-music`, `CRED_TYPE_GENERIC`, persist local machine); `session` reads with `CredReadW`; `signout` deletes with `CredDeleteW`.
  - Refuse to run unless parent exe is `bloodym-gui.exe` (mirror `asked_by_bloodym()` in `linux/bloodym-signin:12-17`), print cookie to stdout, errors to stderr.
  - Static link `WebView2LoaderStatic.lib`, `ole32`, `advapi32`, `shell32`; `-Wl,/SUBSYSTEM:WINDOWS` not needed (console helper, stdout captured by `ask_helper`).
- `packages/gui/workers.blood:51-58` `ask_helper` already passes `signin|session|signout`; no Blood change needed beyond `.exe` lookup from PR #23 (`packages/gui/main.blood` helper_path).
- Tests: manual test script `scripts/test-signin-windows.ps1` (documented; cannot automate Google login).

### 4.4 Updater (`bloodym-update.exe`)
- New `windows/update.c` (WinHTTP or WinInet): `check` GETs `https://api.github.com/repos/gusquadri/bloodym/releases/latest` with `User-Agent: Bloodym`, reads `tag_name` + asset names, compares with `../version` (installed layout), prints `manual <ver>` if newer and matching arch asset exists else `none`; `page` runs `ShellExecuteW(NULL,"open",release page,...)`.
- Same output contract as `linux/bloodym-update` lines 25-40 so `packages/gui/updates.blood` needs no change.
- Test: `packages/gui/updates_windows_tests.blood` gated `@target(os: "windows")` using a local HTTP stub or injected feed env var.

### 4.5 GUI/TUI on Windows
- Keep PR #23 path mapping (`%APPDATA%\Bloodym`, `%LOCALAPPDATA%\Bloodym\cache`, `$home/assets/fonts`).
- Wake pipe: replace no-op early return with a real wake mechanism (named event or `std.sys` wake channel if Blood exposes one on Windows); if Blood 0.0.25 lacks it, document polling fallback and track upstream issue #8482.
- `now_playing_win.c`: implement SMTC via WinRT COM (`ISystemMediaTransportControlsInterop`) + `RegisterHotKey`/`WM_APPCOMMAND` for media keys; expose `bym_now_open/show/art/take` matching `packages/gui/c/now_playing.h`.
- `glass_win.c` stub stays (native Win32 title bar, DWM Mica optional in v2).
- TUI (`bloodym.exe`): verify `bloodym --demo fixtures` and interactive run in Windows Terminal; PR #23 path mapping covers config dir.

### 4.6 Packaging
- `scripts/package-windows.ps1`: build `bloodym.exe`, `bloodym-gui.exe`, helpers (`bloodym-signin.exe`, `bloodym-unlock.exe`, `bloodym-update.exe`), copy FFmpeg DLLs + `FFmpeg-LGPL.txt`, `assets/{fonts,solver,licenses}`, `version`, `LICENSE`, `THIRD-PARTY.md` into `out/Bloodym-portable-win64/`; zip to `out/Bloodym-portable-win64.zip` + `.sha256`.
- `windows/bloodym.iss` (Inno Setup): per-user install, Start Menu + optional desktop shortcut, uninstaller, `ArchitecturesInstallInDependencies` x64, `OutputBaseFilename=Bloodym-setup-win64`.
- CI installs Inno Setup via `choco install innosetup` or winget; release workflow builds zip + installer and uploads both with sha256.

### 4.7 CI
- New `.github/workflows/windows.yml`: `windows-latest`, steps: checkout (LF), install Blood 0.0.25 windows zip via `tools/install/install.ps1`, `blood pkg fetch`, `scripts/ffmpeg-win.ps1`, `pwsh scripts/build-windows.ps1`, run `scripts/sink_windows_test.c` unit tests, run `blood test` with `out/ffmpeg/bin` on `PATH`, run `--replay fixtures` smoke.
- `release.yml`: add `windows` job (`needs: mac` or independent) uploading `Bloodym-portable-win64.zip*` and `Bloodym-setup-win64.exe*` to the draft release.
- Test fixes: add `out/ffmpeg/bin` to PATH in Windows test invocation; gate `premium_tests.blood` POSIX fixture tests (`fixtures/unlock.sh`) with `@target(os: "linux"|"macos")` and add Windows equivalents; same for any helper tests invoking `sh`.

### 4.8 Docs
- README Install section: Windows 10/11 x64, portable zip + installer, WebView2 runtime note, SmartScreen note.
- `docs/windows.md` (build from source, helper build, test, packaging).
- `THIRD-PARTY.md`: QuickJS (MIT), WebView2 SDK (Microsoft license), FFmpeg entry from PR #23.

## 5. Toolchain for real build on this machine (then clean up)

Install (elevated where needed):
1. `winget` unavailable → use `choco`/direct MSI: LLVM 19+ (clang, lld-link), VS Build Tools 2022/2026 with `Microsoft.VisualStudio.Workload.VCTools` + Windows 11 SDK, PowerShell 7 MSI.
2. Blood 0.0.25 windows zip → `pwsh tools/install/install.ps1 -Version 0.0.25` (installs to `%LOCALAPPDATA%\Programs\Blood`).
3. `pwsh scripts/ffmpeg-win.ps1`; `scripts/build-windows.ps1`; `blood test`.

Cleanup (`scripts/windows-cleanup.ps1`, run after verification):
- `winget`/`msiexec /x` uninstall LLVM, PowerShell 7; VS Installer `--uninstall --vsInstallPath ...` for Build Tools; remove `%LOCALAPPDATA%\Programs\Blood`; remove `%LOCALAPPDATA%\Bloodym`, `%APPDATA%\Bloodym`; delete `out/`, `packages/audio/third_party/`, temp clone `C:\Users\faizz\AppData\Local\Temp\opencode\sec\blood`, `bloodym`, downloads.

## 6. Order of work & release

1. Fetch PR #23 branch; CI windows.yml green on PR (build + 8 sink tests + blood test 100%).
2. QuickJS unlock + tests.
3. Updater helper + tests.
4. Sign-in helper (WebView2 + Credential Manager) + manual test script.
5. SMTC/media keys + wake fix.
6. Packaging (portable zip, Inno Setup) + release.yml windows job.
7. Docs + THIRD-PARTY + cleanup script.
8. Release v1.2.0 draft; verify artifacts on clean Windows 11 VM; publish.

## 7. Constraints & risks

- No Authenticode certificate → SmartScreen "Unknown publisher"; documented; user must click "More info → Run anyway".
- Blood `windows-x64` is experimental (`docs/targets.md:17`); compiler/toolchain bugs are upstream risks — pin 0.0.25 and report to anomalyco/blood.
- WebView2 requires Evergreen Runtime (present on Win11, installable on Win10 via bootstrapper).
- FFmpeg LGPL 3.0 obligations: ship license + source link; DLLs replaceable.
- yt-dlp fallback remains optional on Windows (`resolve_ytdlp` in `packages/innertube/client.blood:421`).
- Worker→UI wake inert in PR #23; must be fixed or documented before calling GUI stable.

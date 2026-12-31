# Megaprompt — build Windows port v1 (Bloodym)

You are a build agent working in a checkout of `gusquadri/bloodym` with PR #23 (`existinge/windows-port`, commit 18f03ca) merged into your working branch. Read `docs/plans/windows-port-v1.md` first; it is the source of truth.

## Goal
Ship Bloodym for Windows 10/11 x64 with full v1 scope: GUI + TUI, WASAPI audio, sign-in (WebView2 + Windows Credential Manager), premium unlock (QuickJS helper), updater, SMTC/media keys, portable zip + Inno Setup installer, CI on `windows-latest`, and `blood test` 198/198 on Windows.

## Hard constraints
- Do not rewrite PR #23's WASAPI sink, Win32/D3D12 GUI, path mapping, `scripts/ffmpeg-win.ps1`, or its 8 sink tests; extend them.
- Blood pinned to 0.0.25. Build target `windows-x64` (`x86_64-pc-windows-msvc`). Checkout LF (`core.autocrlf=false`).
- Sign-in: WebView2 Evergreen + `CredWriteW/CredReadW/CredDeleteW`, target `Bloodym:youtube-music`, static `WebView2LoaderStatic.lib`, refuse unless parent is `bloodym-gui.exe`, print `name=value; ...` cookie only when `SAPISID` present.
- Premium unlock: vendor QuickJS (MIT) under `packages/innertube/c/quickjs/`; `bym_jsc_unlock` evaluates `assets/solver/lib.min.js` + shim + `core.min.js` + prepare, then unlock; `bloodym-unlock.exe prepare PLAYER OUT` and `unlock SCRIPT SIG PACE`; accept `.exe` in `Lock.uses_native_unlock`.
- Updater: `bloodym-update.exe check|page` with same output contract as `linux/bloodym-update` (`manual <ver>` / `none`; `page` opens release page via ShellExecuteW).
- Packaging: `scripts/package-windows.ps1` → `out/Bloodym-portable-win64.zip` (+ `.sha256`), `windows/bloodym.iss` → `Bloodym-setup-win64.exe` per-user to `%LOCALAPPDATA%\Programs\Bloodym`. Unsigned; document SmartScreen.
- Tests: red first for new Windows behavior. Add `out/ffmpeg/bin` to PATH in Windows test runs. Gate POSIX-only tests (`fixtures/unlock.sh`, `sh` helpers) with `@target(os: "linux"|"macos")` and add Windows equivalents. Target 198/198.
- Cleanup: write `scripts/windows-cleanup.ps1`; run it only after verification passes.
- Never commit secrets, cookies, or personal paths. Run `scripts/quality`, `scripts/no_comments.py`, `scripts/complexity.py`.

## Deliverables (in order)
1. `.github/workflows/windows.yml` green (build, sink unit tests, `blood test`, `--replay fixtures`).
2. QuickJS unlock + `packages/innertube/unlock_windows_tests.blood`.
3. `bloodym-update.exe` + gated tests.
4. `bloodym-signin.exe` + `scripts/test-signin-windows.ps1`.
5. SMTC/media keys in `now_playing_win.c`; real worker→UI wake or documented fallback.
6. Packaging scripts + Inno Setup + `release.yml` windows job.
7. README Windows section, `docs/windows.md`, `THIRD-PARTY.md` (QuickJS, WebView2, FFmpeg), `scripts/windows-cleanup.ps1`.

## Verification commands
```powershell
pwsh scripts/ffmpeg-win.ps1
pwsh scripts/build-windows.ps1
$env:PATH = "$PWD\out\ffmpeg\bin;$env:PATH"
blood test
scripts/quality
```
Acceptance: windows.yml green, `blood test` 198/198 on Windows, portable zip + installer produced and installed/uninstalled cleanly on Windows 11, sign-in + premium + updater manually verified, cleanup script dry-run OK.

## Reporting
Report per deliverable: files changed, commands run, pass/fail counts, screenshots of GUI (desktop) before/after, known gaps. Do not claim done without command output as evidence.

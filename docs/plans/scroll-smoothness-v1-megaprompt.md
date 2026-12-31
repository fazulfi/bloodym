# Megaprompt — scroll & motion smoothness v1 (Bloodym GUI)

You are a build agent working in a checkout of `fazulfi/bloodym` on branch `feat/smooth-scroll`, created from `windows-v1` after merging upstream `gusquadri/bloodym` `main`. Read `docs/plans/scroll-smoothness-v1.md` first; it is the source of truth.

## Goal
Make every scroll surface and every UI transition in the Bloodym GUI fully animated and display-paced (vsync) using the engine's built-in `View.spring`, so scrolling feels as smooth as a polished Rust desktop UI. No Blood toolchain changes; app-only (`packages/gui`).

## Hard constraints
- Decisions locked in `scroll-smoothness-v1.md` §1: all surfaces, `View.spring`, `motion.SETTLE` (0.3 s, bounce 0), OS notch distance unchanged (24 pt per 120-delta on this machine), trackpad/wheel deltas treated identically, all transitions via `View.spring`, memos split now, tests + frame budget + manual checklist.
- State holds targets; draw reads presented values via `v.spring(...)`. Wheel handlers only add to targets and clamp to `most` (`on.blood:224-230` math unchanged).
- Do not modify `pkg/ui`, `pkg/motion`, `pkg/gpu`, or the Blood toolchain. Do not add manual momentum, velocity, acceleration or `precise` branching.
- Memo keys must not include animated offsets; `View.spring` poisons enclosing memos, so spring calls stay outside static memos and rows/cells are memoized individually.
- Keep `stirs` exclusion for scroll messages (`on.blood:398-437`), semantic timers (AskSettled, ToastGone, AccountKept, UpdateKept, Verse) and reduced-motion behavior (engine jumps to target).
- Do not commit secrets, cookies, personal paths, or screenshots containing account data.
- Upstream conflict rule: upstream `main` semantics win (menus, queue lines, Hindi text), scroll changes re-applied on top.

## Deliverables (in order)
1. Blood 0.0.25 reinstalled locally; FFmpeg/WebView2 caches restored as needed; merged `windows-v1` baseline green (`blood test`).
2. Branch `feat/smooth-scroll` with red-first tests in `packages/gui/gui_tests.blood`: target accumulation/clamping for Scroll, SideScroll, RightScroll, Slip, lyric roll; resize/page-change clamps; `.Turn` target semantics; `sheet_stamp` independent of `s.off`/`s.right_off`.
3. Targets + `View.spring` for main sheet, side list, queue rows, shelves (`reel.blood`), lyric roll (`words.blood`); retire `flow.reel/gap` glide and words `off` glide.
4. Memo split in `draw/page.blood`, `draw/window.blood`, `draw/side.blood`, `draw/right.blood`, `draw/rack.blood`; per-row/cell memos keyed without offset.
5. Transitions via `View.spring`: page enter (`page_rev`), drawer/right panel, palette overlay, volume bar, hover/press (`QUICK` app token), toast, word hover; existing `stage` spring kept.
6. Flow `.Frame` timer switched to fixed deadline scheduling (60 Hz average, real dt, capped catch-up); scroll motion no longer depends on it.
7. Golden frames in `shots.blood` (main mid-scroll, queue mid-scroll, shelf mid-slip, palette opening, page enter) and PresentMon before/after numbers for a 10-notch burst and a continuous trackpad-style stream on this 60 Hz machine.
8. Evidence: `blood test` all green, `scripts/no_comments.py`, `scripts/complexity.py`, `scripts/quality` where applicable, manual checklist §4.4, screenshots, PresentMon CSVs/numbers; push branch and open PR against fork `windows-v1` referencing upstream.
9. Only after verification passes: run `scripts/windows-cleanup.ps1`.

## Verification commands
```powershell
blood --version
blood pkg fetch
pwsh scripts/ffmpeg-win.ps1   # only if out/ffmpeg is missing (script name: scripts/ffmpeg-win.ps1)
blood test
python scripts/no_comments.py <changed files>
python scripts/complexity.py
```
```bash
GATE_ON_HOST=1 QUALITY_BASE=origin/main bash scripts/quality
```
Manual: 1 notch, 10-notch burst, trackpad, left panel, queue, lyrics, shelves, volume, page change, palette, drawer, stage, toast, hover/press, resize during spring, reduced motion.

# Scroll & motion smoothness v1 — granular TODO

Working checklist for `docs/plans/scroll-smoothness-v1.md` (§3–§6) and `docs/plans/scroll-smoothness-v1-megaprompt.md` (deliverables 1–9). Source of truth is the plan; this file only breaks it into checkable items. Branch: `feat/smooth-scroll`.

Base state at the time this list was written: `windows-v1` = `137f34b` (merge of fork `47e9b25` and upstream `gusquadri/bloodym` `main` `1ce84a0`), `feat/smooth-scroll` branched from it with the plan docs merged (`92db0ed`). Upstream `main` moved the workspace toolchain to Blood `0.0.28` (`workspace.blood`), added the `tls` dependency (`packages/gui/package.blood`, `packages/gui/main.blood`, `packages/app/main.blood`) and newer `ui` APIs since the fork snapshot; the Windows CI/scripts still pin `0.0.25`. Confirm which toolchain the merged tree actually builds with before treating the baseline as green.

## 1. Baseline

- [ ] **T1.1 Toolchain** — install the Blood toolchain the merged tree requires (`blood --version`; plan says `0.0.25`, merged `workspace.blood` says `0.0.28` — record which one is used and whether Windows CI/scripts need bumping). Owner: `workspace.blood`, `scripts/build-windows.ps1`, `.github/workflows/windows.yml`. Accept: `blood --version` matches `workspace.blood`, `blood pkg fetch` succeeds.
- [ ] **T1.2 Restore build caches** — only if `out/ffmpeg` or the WebView2 SDK is missing after cleanup, rerun `pwsh scripts/ffmpeg-win.ps1` and `pwsh scripts/webview2-win.ps1`. Owner: `out/` (gitignored), `scripts/ffmpeg-win.ps1`, `scripts/webview2-win.ps1`. Accept: both scripts exit 0 and `out/` holds FFmpeg and WebView2.
- [ ] **T1.3 Merged baseline green** — run `blood test` on `feat/smooth-scroll` before any code change; record the count (plan baseline: 198 existing + upstream additions). Owner: `packages/gui/gui_tests.blood`, whole workspace. Accept: `blood test` exits 0; record pass/skip counts in the PR notes.
- [ ] **T1.4 Merge evidence** — record merge commit, conflict resolution (`README.md` kept upstream "Processors without AVX2" and fork "Windows" section; all Blood files identical to upstream except Windows-port hooks in `packages/app/main.blood`, `packages/gui/main.blood`, `packages/gui/package.blood`, `packages/gui/workers.blood`, `packages/innertube/{lock,package,premium_tests}.blood`). Owner: `docs/plans/scroll-smoothness-v1-todo.md` (this file) / PR description. Accept: PR notes list `137f34b` and the upstream SHA `1ce84a0`.

## 2. Red-first tests (plan §4.1, megaprompt 2)

- [ ] **T2.1 Scroll targets** — test `Scroll` accumulates into `s.off` and clamps to `[0, main_most()]`; repeated 24 pt notches land exactly on the sum. Owner: `packages/gui/gui_tests.blood`. Accept: test fails on current code (no target semantics) and passes after T3.x.
- [ ] **T2.2 Side / queue / shelf targets** — `SideScroll`, `RightScroll`, `Slip` accumulate and clamp the same way; `.Slip` with `dx` converts to `dx / step()` column units. Owner: `packages/gui/gui_tests.blood`, `packages/gui/reel.blood`. Accept: test fails red, then green after T3.x.
- [ ] **T2.3 Lyric roll target** — `roll_words(by)` adds to `words.goal_off` and clamps to `[-above, below]`; `RightScroll` while singing routes to it. Owner: `packages/gui/gui_tests.blood`, `packages/gui/words.blood`, `packages/gui/on.blood`. Accept: red then green after T3.x.
- [ ] **T2.4 Resize / navigation clamps** — resize and `go()` / `reset_page` clamp or reset the targets; existing behavior preserved. Owner: `packages/gui/gui_tests.blood`, `packages/gui/on.blood`, `packages/gui/layout.blood`. Accept: tests green before and after the refactor.
- [ ] **T2.5 Shelf `.Turn` target** — `.Turn` sets the target to `to` and `.Slip` adds to it; `slide_of` reads the target, no `gap` glide state left. Owner: `packages/gui/gui_tests.blood`, `packages/gui/reel.blood`, `packages/gui/flow.blood`. Accept: test references target semantics only; green after T3.x.
- [ ] **T2.6 Spring settle** — given target `T` and `motion.SETTLE`, presented value reaches `T` within 0.3 s + one frame and never overshoots (bounce 0); through a `motion` / `View.spring` harness if available, otherwise via golden frames (§4.2). Owner: `packages/gui/gui_tests.blood`, `packages/gui/shots.blood`. Accept: test or golden assertion exists and passes.
- [ ] **T2.7 Memo stamp independence** — `sheet_stamp` no longer changes when only `s.off` / `s.right_off` change. Owner: `packages/gui/gui_tests.blood`, `packages/gui/draw/page.blood`, `packages/gui/draw/window.blood`. Accept: red on current code, green after T4.x.
- [ ] **T2.8 Commit red** — commit the failing tests separately with a `test(gui):` message before implementation. Owner: `packages/gui/gui_tests.blood`. Accept: commit shows red tests; PR notes say which tests were red.

## 3. Targets + springs (plan §3.1, megaprompt 3)

- [ ] **T3.1 State documentation** — document `State.off`, `side_off`, `right_off`, `slid` as targets; add `words.goal_off`, `State.page_rev`; add `Msg` variants only if needed (e.g. `.WordsScroll(f32)`). Owner: `packages/gui/state.blood`. Accept: fields exist and are initialized; no behavior change yet.
- [ ] **T3.2 Wheel handlers add to targets only** — `on_scroll`, `roll_right`, `roll`, `hear` clamps keep the existing `most` math (24 pt per 120-delta notch unchanged); `on_slip` and `roll_words` call sites updated. Owner: `packages/gui/on.blood`. Accept: T2.1–T2.5 target tests green.
- [ ] **T3.3 Main sheet spring** — `draw_main` reads `let off = v.spring("off", s.off, motion.SETTLE)`; `draw_light`, `draw_blocks` take `off` as a parameter; `page.span(off, view)` uses presented `off`. Owner: `packages/gui/draw/page.blood`, `packages/gui/draw/window.blood`, `packages/gui/layout.blood`. Accept: wheel event changes target only; draw reads presented value.
- [ ] **T3.4 Side list spring** — `v.spring("side_off", s.side_off, motion.SETTLE)` inside `draw_side`; list `top = first * SIDE_ROW - presented`. Owner: `packages/gui/draw/side.blood`. Accept: side scroll glides; clamp bound still uses target.
- [ ] **T3.5 Queue rows spring** — `v.spring("right_off", s.right_off, motion.SETTLE)` inside `draw_queue_rows`; `off = min(presented, right_most)` for `ListAt.top`. Owner: `packages/gui/draw/right.blood`. Accept: queue scroll glides; lyrics reading container untouched.
- [ ] **T3.6 Shelf target spring** — `reel.blood` `slid` becomes target; `draw_rack` computes `let off = v.spring("slip:" + key, s.slide_goal(key), motion.SETTLE)`; `.Turn` sets target directly; retire `flow.reel` / `flow.gap` glide path. Owner: `packages/gui/reel.blood`, `packages/gui/draw/rack.blood`, `packages/gui/flow.blood`. Accept: T2.5 green; no `gap` glide state remains.
- [ ] **T3.7 Lyric roll spring** — `draw_song_words` uses `v.spring("verse_off", s.words.goal_off, motion.SETTLE)`; `roll_words` writes `goal_off`; `step_words` keeps only verse-centering glide (`at`); `words_moving` updated. Owner: `packages/gui/words.blood`, `packages/gui/draw/words.blood`, `packages/gui/on.blood`. Accept: T2.3 green; no `off` glide back to 0.
- [ ] **T3.8 No manual motion, no toolchain edits** — confirm no velocity/momentum/acceleration/`precise` branching was added and `pkg/ui`, `pkg/motion`, `pkg/gpu` are untouched. Owner: `packages/gui/**` only. Accept: `git diff --stat windows-v1..HEAD` lists no toolchain paths; grep for `precise` / `velocity` in the diff is empty.
- [ ] **T3.9 Commit targets + springs** — commit with a `feat(gui):` message; all §4.1 target tests green. Owner: `packages/gui/**`. Accept: `blood test` green.

## 4. Memo split (plan §3.2, megaprompt 4)

- [ ] **T4.1 Main sheet split** — outer `stack("main")` + `v.begin_memo("sheet_chrome", chrome_stamp)` for offset-independent chrome only; spring call, `draw_light` and `draw_blocks` outside that memo. Owner: `packages/gui/draw/page.blood`. Accept: scrolling does not re-record chrome.
- [ ] **T4.2 Row / cell memos** — inside the list, wrap each visible row/cell in `begin_memo("row:<block>:<rev>", row_stamp)` where `row_stamp` excludes offset. Owner: `packages/gui/draw/page.blood`, `packages/gui/draw/rows.blood`. Accept: cached row subtrees reused while only list placement changes.
- [ ] **T4.3 Side / right / rack memos** — keep existing panel memos keyed on non-animated bits only, move spring calls outside them, memoize rows/cells the same way. Owner: `packages/gui/draw/window.blood`, `packages/gui/draw/side.blood`, `packages/gui/draw/right.blood`, `packages/gui/draw/rack.blood`. Accept: no memo key includes an animated offset.
- [ ] **T4.4 Stamp cleanup** — `sheet_stamp` drops `bits(s.off)`, `bits(s.right_off)`, the `s.flow.stamp()` reel part; keeps `s.stirs, look.rev, w, h, scale, side_w`; right memo key drops `bits(s.right_off)`. Owner: `packages/gui/draw/page.blood`, `packages/gui/draw/window.blood`. Accept: T2.7 green.
- [ ] **T4.5 Keep `stirs` exclusion** — verify scroll messages still do not bump `s.stirs` (`on.blood` `is_scroll`). Owner: `packages/gui/on.blood`. Accept: non-scroll memos stay valid during scroll; test or code review note.
- [ ] **T4.6 Before/after frame-time note** — measure frame times before and after the split (see T7.x for the PresentMon procedure); record both. Owner: PR description. Accept: two numbers with method and build flags recorded.

## 5. Transitions (plan §3.3, megaprompt 5)

- [ ] **T5.1 `QUICK` token** — app-local spring token in `packages/gui` (e.g. `Spring{duration: 0.12, bounce: 0.0}` enter / `0.10` exit), not a toolchain change. Owner: `packages/gui/theme.blood` or `packages/gui/flow.blood` (wherever `motion.SETTLE` is imported today). Accept: token exists and is used by hover/press springs only.
- [ ] **T5.2 Page enter** — `page_rev` bumped in `reset_page` / `go` / `arrive` / `wander`; `draw_main` uses `let turn = v.spring("page", s.page_rev.f32, SETTLE)`; new content fades/slides in over 0.3 s (enter half only, no cross-page snapshot). Owner: `packages/gui/state.blood`, `packages/gui/on.blood`, `packages/gui/draw/page.blood`. Accept: page change animates; golden "page enter" frame differs across ticks.
- [ ] **T5.3 Stage** — existing `stage` spring (`draw/window.blood`) kept unchanged. Owner: `packages/gui/draw/window.blood`, `packages/gui/draw/stage.blood`. Accept: no diff to the `stage` spring call.
- [ ] **T5.4 Side panel** — existing `Flow` spring (`side_x`, `PULL=190, DRAG=19`) stays for width; its tick moves off the 16 ms timer (T6.x); side labels keep fading with `open`. Owner: `packages/gui/flow.blood`, `packages/gui/draw/side.blood`. Accept: panel slide paced by deadline-scheduled `.Frame`, not timer drift.
- [ ] **T5.5 Drawer / right panel** — `v.spring("drawer", if s.panel() == .Hidden { 0.0 } else { 1.0 }, SETTLE)` drives content opacity + x offset; width stays layout-immediate. Owner: `packages/gui/draw/right.blood`, `packages/gui/layout.blood`. Accept: drawer open/close animates; no reflow during slide.
- [ ] **T5.6 Palette overlay** — `v.spring("palette", if s.core.palette is .Some(_) { 1.0 } else { 0.0 }, SETTLE)` drives `draw_behind` opacity and row highlight. Owner: `packages/gui/draw/over.blood`. Accept: palette opens/closes smoothly; golden "palette opening" frame differs across ticks.
- [ ] **T5.7 Shelf `.Turn`** — covered by T3.6 target spring. Owner: `packages/gui/draw/rack.blood`, `packages/gui/reel.blood`. Accept: shelf slide animates end to end.
- [ ] **T5.8 Volume bar** — `v.spring("volume", if s.core.play.muted { 0.0 } else { s.core.play.volume.to_f32() / 100.0 }, SETTLE)` for fill width; hover thickness/knob radius via `v.spring("bar_hot", ...)`. Owner: `packages/gui/draw/bar.blood`. Accept: volume wheel/drag and hover animate.
- [ ] **T5.9 Hover / press** — drive hovered-state styles from `v.spring("hot:<id>", hot.f32, QUICK)` in `kit.blood` helpers (`hot`, `icon`, `round`, row hover). Owner: `packages/gui/draw/kit.blood`, `packages/gui/draw/rows.blood`. Accept: hover/press colors transition instead of switching instantly.
- [ ] **T5.10 Toast** — `v.spring("toast", s.toast_open.f32, SETTLE)` for opacity/translate. Owner: `packages/gui/draw/over.blood`, `packages/gui/on.blood`. Accept: toast enters/exits smoothly; `ToastGone` 2600 ms stays semantic.
- [ ] **T5.11 Word hover** — `v.spring("word_hot", hot.f32, QUICK)` in `draw/words.blood`. Owner: `packages/gui/draw/words.blood`. Accept: lyric word hover color transitions.
- [ ] **T5.12 Semantic timers untouched** — `AskSettled` 160 ms, `ToastGone` 2600 ms, `AccountKept` / `UpdateKept` 4000 ms, `.Verse` wait remain timers. Owner: `packages/gui/on.blood`, `packages/gui/updates.blood`, `packages/gui/words.blood`. Accept: diff shows no change to those delays.
- [ ] **T5.13 Commit transitions** — commit with a `feat(gui):` message; reduced-motion behavior still jumps straight to target (engine `View.spring` handles it). Owner: `packages/gui/**`. Accept: `blood test` green; manual check with reduced motion on.

## 6. Flow timer (plan §3.4, megaprompt 6)

- [ ] **T6.1 Deadline scheduling** — keep `next_at_ns` in `Flow`; schedule `cmds.after(max(0, next_at_ns - now), .Frame)` and advance `next_at_ns += 16_666_667` with clamped catch-up; `next_frame` keeps real dt capped at 0.034 s. Owner: `packages/gui/flow.blood`, `packages/gui/on.blood`. Accept: average cadence 60 Hz; no drift against vsync.
- [ ] **T6.2 Flow consumers trimmed** — after T3.6, `Flow` keeps only the side-panel spring (`side_x`), spill visuals (`spot/age/left`) and side grip; `busy()` updated; `Flow.stamp()` no longer carries reel state. Owner: `packages/gui/flow.blood`, `packages/gui/on.blood`, `packages/gui/draw/side.blood`. Accept: no scroll motion calls `.Frame`; grep confirms `reel`/`gap` fields removed.
- [ ] **T6.3 Timer not removed** — keep `.Frame` for the remaining Flow consumers; removing it entirely is out of scope for v1. Owner: `packages/gui/flow.blood`. Accept: `.Frame` still exists and is only driven by the deadline schedule.
- [ ] **T6.4 Commit flow timer** — commit with a `feat(gui):` message. Owner: `packages/gui/flow.blood`, `packages/gui/on.blood`. Accept: `blood test` green; side panel slide still works.

## 7. Goldens + perf (plan §4.2, §4.3, megaprompt 7)

- [ ] **T7.1 Golden captures** — add frames for main mid-scroll (spring in flight), queue mid-scroll, shelf mid-slip, palette opening, page enter. Owner: `packages/gui/shots.blood`. Accept: frames exist and are committed (or generated deterministically in test runs, per existing `shots.blood` convention).
- [ ] **T7.2 Golden assertions** — assert frames differ across consecutive ticks and settle to the same final frame as today. Owner: `packages/gui/shots.blood`, `packages/gui/gui_tests.blood`. Accept: test green; final frames match pre-change baseline.
- [ ] **T7.3 Perf build** — build with `--opt 3` for measurement. Owner: `out/bloodym-gui.exe` (gitignored), `scripts/build-windows.ps1`. Accept: release binary built from `feat/smooth-scroll`.
- [ ] **T7.4 Baseline recording** — record PresentMon (or equivalent) baseline on this machine (60 Hz, AMD iGPU) before the change: 10-notch burst (1200-delta in ~150 ms) and continuous trackpad-style stream. Owner: PR description / evidence files (no account data). Accept: baseline CSV/numbers captured.
- [ ] **T7.5 After recording + pass check** — repeat T7.4 on the final build; pass = p95 frame interval ≤ 16.7 ms during scroll, no run of > 2 consecutive intervals > 25 ms, no dropped-present pattern tied to wheel events. Owner: PR description. Accept: before/after numbers and pass/fail recorded.

## 8. Quality gates (plan §4.4, §5.8, megaprompt 8)

- [ ] **T8.1 `blood test` all green** — 198 existing (plus upstream additions) + new tests on Windows. Owner: whole workspace. Accept: exit 0; paste counts.
- [ ] **T8.2 `scripts/no_comments.py`** — run on changed files. Owner: `scripts/no_comments.py`, changed files. Accept: zero violations.
- [ ] **T8.3 `scripts/complexity.py`** — run the complexity gate. Owner: `scripts/complexity.py`, changed Blood files. Accept: zero violations on touched functions (keep new helpers under CCN 6 / 40 lines / depth 3).
- [ ] **T8.4 `scripts/quality`** — run `GATE_ON_HOST=1 QUALITY_BASE=origin/main bash scripts/quality` where applicable on Windows. Owner: `scripts/quality`, PR notes. Accept: gate passes or the skipped parts are listed with the reason.
- [ ] **T8.5 Manual checklist §4.4** — 1 notch (smooth ~0.3 s glide, lands 24 pt), 10-notch burst (no overshoot), trackpad stream, left panel, queue, lyrics, each shelf (horizontal wheel / shift+wheel), volume wheel, page change, palette open/close, drawer open/close, stage toggle, toast, hover/press, volume drag, resize during spring, page switch mid-scroll, reduced motion jumps to target. Owner: `packages/gui/**`, screenshots/evidence. Accept: every box ticked with real screenshots where relevant; no account data in screenshots.
- [ ] **T8.6 Evidence bundle** — collect `blood --version`, test counts, script outputs, PresentMon CSVs/numbers, manual checklist, screenshots. Owner: PR description. Accept: all linked/attached in the PR.

## 9. PR + docs (plan §3.5, §5.9, megaprompt 8)

- [ ] **T9.1 README / docs note** — no user-facing flag; add a note about smoother scrolling only if a visible behavior (keyboard/scroll distance) changed. Owner: `README.md`, `docs/windows.md`, `docs/architecture.md`. Accept: docs either unchanged or accurately describe a visible change.
- [ ] **T9.2 Push branch** — push `feat/smooth-scroll` to fork `origin`. Owner: git. Accept: `git ls-remote origin refs/heads/feat/smooth-scroll` shows the final HEAD.
- [ ] **T9.3 Open PR** — open PR against fork `windows-v1` and reference upstream `gusquadri/bloodym`; attach evidence from T8.6. Owner: PR description. Accept: PR open, description contains merge SHA, red-first commit, test counts, perf numbers, checklist.
- [ ] **T9.4 Update build queue** — mark the plan `active`/`done` in `docs/plans/README.md` in the same PR that ships it (queue rules). Owner: `docs/plans/README.md`. Accept: row status and notes match reality.

## 10. Cleanup (plan §5.9, megaprompt 9)

- [ ] **T10.1 Cleanup only after verification** — run `scripts/windows-cleanup.ps1` only after T8.1–T8.6 and T9.3 pass; never before. Owner: `scripts/windows-cleanup.ps1` (do not run from this worker). Accept: cleanup executed after the PR is verified; post-cleanup `blood --version` / `git status` noted in the PR.
- [ ] **T10.2 Clean working tree** — finish on `feat/smooth-scroll` with no uncommitted changes and no conflict markers. Owner: git. Accept: `git status` clean, no conflict markers remain in tracked files, `git log --oneline -5` shows merge + red + feature commits.

## Out of scope (do not add)

- Blood toolchain / `pkg/ui` changes (engine `on_pan` spring for `Kind.Scroll`, Windows precise-wheel flags, app-visible Tick msg).
- Touchpad momentum synthesis, scroll acceleration curves, keyboard/scrollbar smooth scrolling beyond existing key handlers.
- macOS/Linux-only behavior changes (code stays shared; springs are cross-platform).
- Removing the `.Frame` timer entirely.

# Scroll & motion smoothness v1 — Bloodym GUI

Status: proposed · Base: fork `fazulfi/bloodym` `windows-v1` (`47e9b25`) merged with upstream `gusquadri/bloodym` `main` (`1ce84a0`) · Owner of execution: build agent driven by `docs/plans/scroll-smoothness-v1-megaprompt.md`

## 1. Decisions (locked by user)

| # | Decision | Choice |
|---|----------|--------|
| 1 | Scope | Every scroll surface: main page, left panel, right panel/queue/lyrics, horizontal shelves, queue rows |
| 2 | Animation engine | Built-in `View.spring` (display-link / vsync paced); no Blood toolchain change |
| 3 | Wheel feel | Fully animated, display-paced UI at the bar of a polished Rust desktop UI; no instant jumps anywhere |
| 4 | Touchpad / precise deltas | Treated the same as wheel: every delta goes to the target, the spring follows; no `precise` detection, no manual momentum |
| 5 | Distance per notch | Follow the OS setting (24 pt per 120-delta notch on this machine); do not rescale |
| 6 | Spring token | `motion.SETTLE` (0.3 s, bounce 0) for scroll and transitions |
| 7 | Transition scope | All UI transitions: scroll, page change, panel open/close, shelf slide, queue, volume bar, hover/press, toast — all via `View.spring` |
| 8 | Memo / perf | Split memos now: static parts stay memoized, only offset-dependent content is redrawn per frame |
| 9 | Acceptance | Unit tests + frame-time budget (≤ 16.6 ms @ 60 Hz during scroll) + manual checklist (1 notch, 10-notch burst, trackpad, drag) |
| 10 | Branching | Merge upstream `main` into fork `windows-v1` first, then branch `feat/smooth-scroll` |
| 11 | Toolchain | Reinstall Blood 0.0.25 locally to build, test and capture real screenshots; cleanup afterwards |

## 2. Current state — evidence

### 2.1 Measured on this machine (read-only)

- `SPI_GETWHEELSCROLLLINES` (104) = 3 → engine emits 3 × 8 = 24 pt per 120-delta notch; `SPI_GETWHEELSCROLLCHARS` (105) = 0; mouse wheel settings 106 = 400, 107 = 0, 108 = 3.
- `NtQueryTimerResolution`: min 15.625 ms, max 0.5 ms, current 15.625 ms (no app raised it).
- Display: AMD Radeon integrated, 1920 × 1080, 60 Hz.
- Engine: `blood` v0.0.25 (`427981f4d5a53da52eaa1f70b75170bd23c2de46`), `pkg/ui` at that tag.

### 2.2 Engine (Blood 0.0.25, `pkg/ui`)

- `pkg/ui/win/shell_win.c:1797-1812` `ui_win_wheel_delta_pt`: `(delta / WHEEL_DELTA) * units * 8.0` pt; fractional deltas preserved. `shell_win.c:2395-2405` `WM_MOUSEWHEEL` → `EV_SCROLL`; `:2419-2422` `WM_MOUSEHWHEEL`; the Windows host never sets `WHEEL_PRECISE` or wheel phases (`pkg/ui/window/core.blood:478-500`), so `ui.Input.Wheel.precise` is always false on Windows.
- `pkg/ui/view.blood:2698-2704` `View.spring(name, target, token) -> f32`: sprung value per draw, driven by display-link `EV_TICK` (`pkg/ui/step.blood:602, 4245-4249`), and deliberately poisons the enclosing memo (`v.memo_poisoned = true`).
- `pkg/motion/motion_tokens.blood:9` `SETTLE = Spring{duration: 0.3, bounce: 0.0}`.
- `pkg/ui/win/d3d12_win.c:3665` `Present(swapchain, 1, 0)` → vsync present; Windows shell emits `EV_TICK` at native VSync (`shell_win.c:2252-2265`).
- `pkg/ui/slab/fenwick.blood:221` `ListAt.top: f32` (fractional offset supported, points).
- `pkg/ui/gpu/encode.blood:55-61` `pick_state_color`: explicit `Style.bg` / `hover_bg` / `pressed_bg` are picked exactly per state (no cross-fade), so engine hover/press states switch instantly.
- `pkg/ui/win/shell_win.c:5932` `blood_ui_watch_fd` returns 0 → Runner polls worker messages at `DEGRADED_FD_WAIT_MS = 4` (`pkg/ui/app/spec.blood:191`).

### 2.3 App (`packages/gui`, fork `windows-v1`; wheel code identical on upstream `main` `1ce84a0`)

- Wheel input is forwarded raw: `draw/kit.blood:177-179` `rolls` → `.Send(dy)`; handlers at `draw/page.blood:61`, `draw/top.blood:49`, `draw/side.blood:75`, `draw/right.blood:78`, `draw/stage.blood:34`, `draw/words.blood:100`, `draw/rack.blood:35-36` (horizontal `.Slip{by: dx / r.step()}`), `draw/bar.blood:190` volume.
- Offsets are set instantly per event: `on.blood:224-230` `roll(off, by, most) = clamp(off + by, 0, most)`; `on_scroll` writes `s.off`, `s.side_off`, `s.right_off`, `s.slip(...)`, `s.roll_words(by)` directly. No interpolation, no velocity, no momentum.
- Only animated frame clock is a self-rescheduled 16 ms timer: `flow.blood:143-146` `cmds.after(std.time.millis(16), .Frame)`; `on.blood:406` `.Frame => s.next_frame()`; `next_frame` dt from wall clock, fallback 0.016 s, capped 0.034 s. On this machine the timer resolution is 15.625 ms and the panel is 60 Hz, so the cadence is unlocked from vsync and drifts. The app has no `.Tick` msg (`state.blood` `Msg`), so `EV_TICK` is unused by app code.
- `flow.blood` (147 lines) is the only motion engine: `Flow{ticking, last_ns, time, side_x, side_v, grip, surge, spot, age, left, reel, gap}`, `Flow.busy() = side_x > 0 || spot != "" || reel != ""`, side panel spring `PULL=190, DRAG=19`, spill timers, `Flow.glide(dt)` shelf gap `gap *= exp(-dt*11)`.
- Memo invalidation during scroll: `draw/page.blood:30,41-43` `sheet_stamp = stamp([s.stirs, look.rev, bits(s.off), bits(s.w), bits(s.h), bits(s.scale), bits(s.side_w()), s.flow.stamp(), s.slips])`; `bits(s.off)` changes on every wheel event → the whole sheet subtree (light gradient + virtual list + visible rows/covers) is re-recorded per event. Memos exist only at `draw/window.blood:31,36` (side, right) and `draw/page.blood:30` (sheet); right memo also includes `bits(s.right_off)`.
- Instant-offset spots outside the main page:
  - Side panel list: `draw/side.blood` `ListAt.top = first * SIDE_ROW - side_off` driven by `side_off` (instant), panel width `side_x` already sprung by Flow.
  - Queue rows: `draw/right.blood` `ListAt.top = first * QUEUE_ROW - off` with `off = min(right_off, right_most)` (instant). Reading lyrics use the engine `v.scroll(...)` container with no app offset; singing lyrics use `words.at/off`.
  - Shelves: `reel.blood` `slide_of = clamp(slid + gap, 0, most)`; `.Slip` writes `slid` instantly, only the leftover `gap` of a `.Turn` glides (`Flow.glide`).
  - Lyric roll: `words.blood` `roll_words(by)` sets `words.off = clamp(off + by, -above, below)` instantly; `step_words` then glides `at` toward the goal (pull `1 - exp(-dt * 8.5)`) and `off` back to 0 only when `rolled_ns == 0`.
  - Volume: `draw/bar.blood:190` `.VolumeBy` applied instantly; hover thickness 3 → 6 and knob radius 9 → 14 switch instantly (`draw/bar.blood`).
  - Palette overlay: `draw/over.blood` overlay and row highlight switch instantly.
- Existing `v.spring` usage: only `draw/window.blood:8-9` (`aim` with 0.02 s token, `stage` with `motion.SETTLE`). No scroll offset uses it.
- Other timers: `on.blood:195` 160 ms `AskSettled`, `on.blood:371` 4000 ms `AccountKept`, `on.blood:444` 2600 ms `ToastGone`, `updates.blood:40` 4000 ms `UpdateKept`, `words.blood:96` `.Verse`.

### 2.4 Problems (with numbers)

| # | Problem | Evidence | Effect |
|---|---------|----------|--------|
| P1 | Main, side, queue, shelf and lyric offsets jump by a full 24 pt per notch (or raw trackpad delta) with no interpolation | `on.blood:224-230`, `reel.blood` `slip`, `words.blood` `roll_words` | Visible stepping; "kasar" |
| P2 | The only frame clock is a 16 ms timer unlocked from the 60 Hz display and from the 15.625 ms Windows timer tick | `flow.blood:143-146`, measured timer 15.625 ms / 60 Hz | Uneven frame spacing, beat/drift against vsync; dt cap 0.034 s slows motion under hitches |
| P3 | Every wheel event changes `bits(s.off)` / `bits(s.right_off)` in memo keys | `draw/page.blood:41-43`, `draw/window.blood:31,36` | Full sheet / panel re-record per event; burst scrolling spends frame budget on rebuilds |
| P4 | Windows host never reports precise/phases | `shell_win.c:2395-2405`, `core.blood:478-500` | No native touchpad momentum/rubber-band; app must feel good from plain deltas alone |
| P5 | Non-scroll transitions are instant: page change content swap, palette overlay, volume fill, hover/press styles, lyric roll | `on.blood` `go/reset_page`, `draw/over.blood`, `draw/bar.blood` | Even with smooth scroll the UI still feels abrupt between states |
| P6 | `flow.side_x` spring is stepped by the same 16 ms timer | `flow.blood:143-146` | Panel slide inherits P2 jitter |

## 3. Design

### 3.1 Targets vs presented values

- State keeps **targets**: `s.off`, `s.side_off`, `s.right_off`, `slid` map, plus new `words.goal_off`. Wheel handlers only add to targets and clamp to `most` (unchanged math, so OS notch distance stays 24 pt).
- Draw reads **presented** values through `View.spring`, scoped by widget id:
  - main sheet: `let off = v.spring("off", s.off, motion.SETTLE)` in `draw_main`; `draw_light` and `draw_blocks` take `off` as a parameter; `page.span(off, view)` uses presented `off`.
  - side list: `v.spring("side_off", s.side_off, motion.SETTLE)` inside `draw_side`.
  - queue rows: `v.spring("right_off", s.right_off, motion.SETTLE)` inside `draw_queue_rows`.
  - shelves: `reel.blood` `slid` becomes the target; `draw_rack` computes `let off = v.spring("slip:" + key, s.slide_goal(key), motion.SETTLE)`; the `flow.reel/gap` glide path is retired (target already holds the destination; `.Turn` sets the target directly).
  - lyric roll: `v.spring("verse_off", s.words.goal_off, motion.SETTLE)` in `draw_song_words`; `step_words` keeps only the verse-centering glide (`at`), `roll_words` writes `goal_off`.
- Non-draw callers that need a clamp bound (`main_most`, resize clamp, `go()` reset, `hear` clamp) keep using the target; springs settle to the clamped target, so no overscroll is possible with bounce 0.
- No manual velocity, momentum, acceleration or `precise` branching (decision 4, 5). Every delta is added to the target; `View.spring` provides the motion; `bounce: 0` guarantees no rubber-band overshoot.

### 3.2 Memo split (P3)

- `View.spring` poisons any memo that encloses it, so the sheet memo must not contain the spring call.
- Restructure `draw_main`:
  1. outer `stack("main")` + `v.begin_memo("sheet_chrome", chrome_stamp)` for offset-independent chrome only (static background, top gradient base if constant);
  2. the spring call and offset-dependent content (`draw_light`, `draw_blocks`) outside that memo;
  3. inside the list, wrap each visible row/cell in `begin_memo("row:<block>:<rev>", row_stamp)` where `row_stamp` excludes offset, so during scroll the cached row subtrees are reused while only list placement changes.
- `draw_side` / `draw_right` / `draw_rack`: keep the existing panel memos keyed on non-animated bits only, move the spring calls outside them, and memoize individual rows/cells the same way.
- `sheet_stamp` drops `bits(s.off)`, `bits(s.right_off)`, `s.flow.stamp()` (reel part) and keeps `s.stirs, look.rev, w, h, scale, side_w`; anything that truly depends on the presented offset lives outside the memo.
- `stirs`: scroll messages are already excluded from bumping `s.stirs` (`on.blood:398-437` `is_scroll`), so scrolling does not invalidate non-scroll memos.

### 3.3 Transitions (P5, decision 7)

All via `View.spring(..., motion.SETTLE)` unless noted:

- **Page change**: add `State.page_rev` (bumped in `reset_page`/`go`/`arrive`/`wander`). `draw_main` computes `let turn = v.spring("page", s.page_rev.f32, SETTLE)`; content opacity/offset = `turn - floor(turn)` style enter (new page fades/slides in over 0.3 s). Old page content is replaced on the same draw, so only the enter half is animated (no cross-page snapshot kept).
- **Stage**: existing `stage` spring (`draw/window.blood:9`) stays.
- **Side panel open/close**: existing Flow spring (`side_x`, `PULL=190, DRAG=19`) stays for layout-dependent width, but its tick moves off the 16 ms timer (see 3.4). Side labels already fade with `open` (`draw/side.blood`).
- **Drawer / right panel**: animate content opacity + x offset with `v.spring("drawer", if s.panel() == .Hidden { 0.0 } else { 1.0 }, SETTLE)` (panel state is `s.under: core.Drawer` + `s.panel()`, `state.blood:86`, `layout.blood:200`); width itself stays layout-immediate to avoid reflow during the slide.
- **Palette overlay**: `v.spring("palette", if s.core.palette is .Some(_) { 1.0 } else { 0.0 }, SETTLE)` drives `draw_behind` opacity and row highlight.
- **Shelf `.Turn`**: target spring (3.1) covers it.
- **Volume bar**: `v.spring("volume", if s.core.play.muted { 0.0 } else { s.core.play.volume.to_f32() / 100.0 }, SETTLE)` for fill width (`draw/bar.blood:168-173`); hover thickness/knob radius via a spring on the hovered bit (`v.spring("bar_hot", ...)`).
- **Hover/press**: engine state colors are picked exactly (`pkg/ui/gpu/encode.blood:55-61`), so drive hovered-state styles from `v.spring("hot:<id>", hot.f32, QUICK)` in `kit.blood` helpers (`hot`, `icon`, `round`, row hover). `QUICK` is an app-local token in `packages/gui` (e.g. `Spring{duration: 0.12, bounce: 0.0}` enter / `0.10` exit), not a toolchain change.
- **Toast**: `v.spring("toast", s.toast_open.f32, SETTLE)` for opacity/translate.
- **Word hover color**: `v.spring("word_hot", hot.f32, QUICK)` in `draw/words.blood`.
- Keep timers that are semantic (AskSettled 160 ms, ToastGone 2600 ms, AccountKept/UpdateKept 4000 ms, Verse wait); they are not animation clocks.

### 3.4 Frame clock (P2, P6)

- `View.spring` is paced by the engine's `EV_TICK` at native VSync, so all spring-driven motion is display-paced without a toolchain change.
- The remaining Flow consumers after 3.1 are the side-panel spring (`side_x`), spill visuals (`spot/age/left`) and the side grip. They still need `keep_flowing`/`.Frame`.
- To stop the 16 ms timer drifting against 60 Hz: replace the reschedule-from-now pattern with a next-deadline calculation — keep a `next_at_ns` in `Flow`, schedule `cmds.after` for `max(0, next_at_ns - now)` and advance `next_at_ns += 16_666_667` (clamped catch-up), so average cadence is 60 Hz and dt reflects real elapsed time. `next_frame` already uses real dt (capped 0.034 s).
- Target: no scroll-related motion depends on the `.Frame` timer. If Flow's remaining consumers are migrated later, the timer can be removed entirely (out of scope for v1).

### 3.5 Files touched (expected)

- `packages/gui/state.blood`: `Msg` additions only if needed (e.g. `.WordsScroll(f32)` if lyric roll moves off `RightScroll`), `State.off/side_off/right_off` documented as targets, `words.goal_off`, `page_rev`, `slid` semantics.
- `packages/gui/on.blood`: `on_scroll`, `roll_right`, `go`, `reset_page`, `arrive`, `wander`, `hear` clamps, `on_slip`, `roll_words` call.
- `packages/gui/flow.blood`: deadline-based `.Frame`, remove `reel/gap` glide, `busy()` update.
- `packages/gui/reel.blood`: `slip/turn/slide_of` target semantics.
- `packages/gui/words.blood`: `goal_off`, `roll_words`, `step_words`, `words_moving`.
- `packages/gui/draw/{page,window,side,right,rack,bar,over,words,kit,blood}.blood`: springs, memo split, presented offsets.
- `packages/gui/gui_tests.blood`, `packages/gui/shots.blood`: new tests and golden frames.
- `docs/windows.md` / README: no user-facing flag; note the smoother scrolling only if a visible behavior (keyboard/scroll distance) changes.

### 3.6 Out of scope

- Blood toolchain / `pkg/ui` changes (engine `on_pan` spring for `Kind.Scroll` containers, Windows precise-wheel flags, app-visible Tick msg).
- Touchpad momentum synthesis, scroll acceleration curves, keyboard/scrollbar smooth scrolling beyond existing key handlers.
- macOS/Linux-only behavior changes (code stays shared; springs are cross-platform).

## 4. Tests and acceptance

### 4.1 Red-first unit tests (`packages/gui/gui_tests.blood`)

1. `Scroll` accumulates into `s.off` and clamps at 0 / `main_most()`; repeated notches of 24 pt land exactly on the sum.
2. `SideScroll`, `RightScroll` (queue) and `Slip` accumulate and clamp the same way; `.Slip` with `dx` converts to `dx / step()` column units.
3. `roll_words(by)` adds to `words.goal_off` and clamps to `[-above, below]`; `RightScroll` while singing routes to it.
4. Resize and `go()` / `reset_page` clamp/reset targets (existing behavior preserved).
5. Shelf `.Turn` sets target to `to` and `.Slip` adds to it; `slide_of` reads the target (no `gap` glide state left).
6. Spring settle: given target T and `motion.SETTLE`, the presented value reaches T within 0.3 s + one frame and never overshoots (bounce 0) — test through `motion`/`View.spring` harness if available, otherwise via golden frames.
7. `sheet_stamp` no longer changes when only `s.off` / `s.right_off` change.

### 4.2 Golden frames (`shots.blood`)

- Capture: main page mid-scroll (spring in flight), queue mid-scroll, shelf mid-slip, palette opening, page enter. Assert frames differ across consecutive ticks and settle to the same final frame as today.

### 4.3 Performance budget

- Build `--opt 3`; scroll main page with a 10-notch burst (1200-delta in ~150 ms) and a continuous trackpad-style stream; record with PresentMon (or equivalent) on this machine (60 Hz, AMD iGPU).
- Pass: p95 frame interval ≤ 16.7 ms during scroll, no run of > 2 consecutive intervals > 25 ms, no dropped-present pattern tied to wheel events. Compare against the current build baseline (record before/after numbers in the PR).

### 4.4 Manual checklist

- [ ] 1 wheel notch on main page: smooth ~0.3 s glide, no jump, lands 24 pt.
- [ ] 10-notch burst: target accumulates, motion stays continuous, no overshoot at top/bottom.
- [ ] Trackpad two-finger scroll: follows deltas smoothly, same feel as wheel.
- [ ] Left panel, queue, lyrics, each shelf (horizontal wheel / shift+wheel), volume wheel.
- [ ] Page change, palette open/close, drawer open/close, stage toggle, toast, hover/press, volume drag.
- [ ] Window resize during a spring; page switch mid-scroll; reduced-motion setting jumps straight to target.
- [ ] `blood test` on Windows: all green (198 existing + new tests).

## 5. Execution order

1. Toolchain: reinstall Blood 0.0.25 (`tools/install/install.ps1 -Version 0.0.25` from a Blood checkout) + verify `blood --version`; FFmpeg/WebView2 caches in `out/` are gone after cleanup → rerun `pwsh scripts/ffmpeg-win.ps1` and `pwsh scripts/webview2-win.ps1` as needed for builds.
2. Git: `git fetch https://github.com/gusquadri/bloodym.git main`, merge `FETCH_HEAD` into `windows-v1` on the fork, resolve conflicts (`state.blood`, `on.blood`, `draw/kit.blood`, `draw/page.blood`, `layout.blood` — menu/queue additions from upstream), run `blood test` to confirm the merged baseline is green, push `windows-v1` to fork.
3. Branch `feat/smooth-scroll` from merged `windows-v1`.
4. Write failing tests 4.1 (targets/clamps/stamps) first; commit red.
5. Implement 3.1 targets + `View.spring` for main, side, queue, shelves, lyric roll; make 4.1 tests green.
6. Implement 3.2 memo split; test 7 green; measure frame times before/after.
7. Implement 3.3 transitions + 3.4 frame deadline; golden frames 4.2.
8. Run `blood test` (all), `scripts/no_comments.py`, `scripts/complexity.py`, `scripts/quality` (GATE_ON_HOST=1 on Windows where applicable), manual checklist 4.4 with real screenshots, PresentMon numbers 4.3.
9. Push branch to fork, open PR against fork `windows-v1` (and reference upstream `gusquadri/bloodym`), attach evidence. Run `scripts/windows-cleanup.ps1` only after verification passes.

## 6. Constraints and safeguards

- No toolchain (`pkg/ui`, `pkg/motion`, `pkg/gpu`) modifications; app-only.
- Keep OS notch distance (24 pt here) and `most` clamps unchanged.
- Do not remove `stirs` exclusion for scroll messages.
- Keep `motion.Reduced` / `.Instant` behavior: springs jump straight to target when reduced motion is on (engine already does this in `View.spring`).
- Do not commit personal paths, screenshots with account data, or cookies.
- Any conflict with upstream `main` UI code resolves in favour of upstream semantics (menus, queue lines, Hindi text), with scroll changes re-applied on top.

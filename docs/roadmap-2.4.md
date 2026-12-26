# NiOn v2.4 Roadmap — "daily driver" set

> Status: **Shipped in 2.4.0; later 2.4.x releases are fixes on that set** · Target: NiOn 2.4.0 ·
> Baseline at writing: 2.3.18. Current release: see `release/manifest/NION_VERSION`.
> Source of the proposals: `nion-review-2026-12-13.md` (audit of 2026-12-13).
>
> The owner approved exactly seven of the twenty proposals: **1, 2, 3, 4, 6, 8, 9**.
> Everything else in that review is **not** in scope — see §4.

## 0. Why this release exists

NiOn is about to become the owner's daily browser. Today every feature in the
browser is reachable only if you never leave it: there is no way in from another
browser, and no way back to where you were when you left. This release closes
that gap, nothing else. Each item below had to pass the same three filters as
v2.1 (Tor-only, fail-closed, 4 GB ceiling); nothing here opens a socket, weakens
the fail-closed state machine, or adds a runtime dependency.

## 1. Ordered work

Order is by "value per risk", not by number size. Each item ships with the
fail-closed test from §2 before the next one starts.

### #1 — Import bookmarks from Firefox / Chrome (Netscape HTML) — **highest value**

**Measured today.** `src/bookmark-transfer.c:15` defines
`NION_BOOKMARK_EXPORT_FORMAT 1` and the importer accepts *only* that format
(`GKeyFile` with `[Export] format=1`). A `bookmarks.html` from Firefox, Chrome,
Brave or Vivaldi is therefore rejected outright. Moving to NiOn today means
losing the whole bookmark list.

**Shape.**
- New pure parser in `bookmark-transfer.c`:
  `nion_bookmarks_parse_netscape(const gchar *html, gsize len, …)` producing the
  same `NionBookmarkEntry` array the v1 importer already produces, so the UI and
  the dedupe path do not change.
- Detect the format by content, not by file name: `<DL><p>` / `<DT><A HREF=`
  markers → Netscape; otherwise fall through to the existing `GKeyFile` path.
- Folder nesting: **flatten, keep the folder name as a title prefix** in the
  first iteration. Re-creating the tree needs a folder model in
  `bookmarks.c`, which is a separate change and not part of #1.
- Bounds (must be enforced, not documented): file size cap, max entries, max
  title/URI bytes already used by `NION_MAX_SAVED_URI_BYTES`.
- Entities (`&amp;`, `&#39;`) must be decoded; a title that still contains
  `&amp;` is a visible bug.

**Tests.** Pure parser, no browser: Fedora/Chrome fixture, folder nesting,
entities, malformed file (unclosed `<DL>`), 0-byte file, and a v1 file that must
still take the old path. Mutation targets: accept any file, drop the entity
decode, drop the size bound.

**Rejected shortcut.** Do not shell out to a browser or read its SQLite
(`places.sqlite`, `Bookmarks`). It breaks the "no filesystem sprawl" rule,
needs a new dependency, and fails whenever the browser is running.

### #2 — Restore scroll position per tab

**Measured today.** `src/session.c:121-130` persists exactly three per-tab facts:
`muted`, `pinned`, `uri`. Nothing about position, so "restore session" gives you
the tab back at the top of the page.

**Shape.**
- Persist `scroll_y` per tab (integer px) plus the URI it belongs to. Guard:
  restore **only** if the restored URI equals the saved URI at load time; a
  redirect or a different page must not be scrolled to a stale offset.
- Save on a debounce, not on every scroll event (the file is rewritten on every
  save; 4 GB RAM machine, and `session.c` already has a `schedule_save`
  mechanism to reuse).
- Restore after `load-changed == FINISHED`, clamped to the real document height;
  WebKit reports the scroll of the main frame only — subframes are out of scope.
- Crash recovery path (`session.c:281`) already restores URI/pinned/mute; scroll
  numbers must go through the same validation as the URI, i.e. a corrupt number
  is dropped silently and the tab opens at the top.

**Tests.** Round-trip in the session unit test; a saved offset with a *different*
URI must not be applied; negative/absurd offsets must be clamped, not trusted.

### #3 — Safer: no JavaScript on plain `http://` pages

**Measured today.** The per-site JS gate exists (`src/per-site.c`), and
`README.md` states that Safer keeps JavaScript available on all sites. Tor
Browser's Safer level disables JS on non-HTTPS origins; NiOn does not.

**Shape.**
- One new predicate in `src/per-site.c`: policy in force = `SAFER` **and** the
  top-level URI scheme is `http` → JS off, regardless of the per-site
  allow-list.
- `SAFEST` (JS off everywhere) and `STANDARD` (current behaviour) unchanged.
- The gate must be evaluated where the current JS policy is already applied
  (same place the per-site setting is read), so there is exactly one decision
  point — no second copy in `webview.c`.
- Onion services over `http://` are a real case: nickname `.onion` hosts are
  plain HTTP but are *not* the mixed-content risk the rule targets. Decision:
  apply the rule to `http://` including `.onion` (that is what Tor Browser
  does), and say so in the docs rather than silently special-casing.

**Tests.** Truth table for {STANDARD, SAFER, SAFEST} × {`https`, `http`,
`http://*.onion`} × {per-site allow, per-site deny}. Mutation targets: gate
reads only the per-site value; scheme compared case-sensitively (`HTTP://`
must not bypass).

### #4 — Reader controls (font size / column width / theme)

**Measured today.** `src/reader.c` (87 lines) attaches one static stylesheet
from the GResource `reader.css` and nothing else; there is no user control over
type size, measure, or palette.

**Shape.**
- Three persisted values (`reader_font_px`, `reader_measure_em`,
  `reader_theme` = light/dark/sepia) in `settings.c`, with hard bounds and
  fallback to defaults on any unparsable value.
- Pure function `nion_reader_css_with(const NionReaderPrefs *p)` that appends a
  generated override block to the resource CSS. Keeping it pure is what makes it
  testable without a browser.
- Re-apply on change: `nion_reader_set_enabled(tab, TRUE)` already removes all
  style sheets first (`remove_all_style_sheets`), so re-toggling is the
  supported reset path — do not add a second attachment path.
- ≤ 3 controls, in the existing menu section. No new dialog.

**Tests.** CSS generated from inputs (bounds, defaults, injection: a theme string
is an enum, never a free-form string pasted into CSS).

### #6 — Save the current tabs as a named group, reopen later

**Measured today.** The strip is `GtkNotebook` (`src/tabs.c`), so there is no
concept of a group. A full tab-group UI means rewriting the strip.

**Shape (deliberately the cheap 80%).**
- "Save open tabs as…" → name + array of URIs, stored in its own file next to
  the session file, read through the same URI validation as `session.c:273`.
- "Open group" → opens the URIs as new tabs, nothing restored beyond URIs.
- Pinned tabs: skipped when saving a group (they are part of the *session*, not
  of a reading set) — documented, not silent.
- No drag-and-drop, no colours, no collapsed strip. If the owner wants the real
  Firefox-style grouping later, that is a different, larger change.

**Tests.** Save/read round-trip, invalid URI in the file is dropped (not opened),
group name is display-only (never a path component — a group named `../../x`
must not escape).

### #8 — Onion client authorization (`ClientOnionAuthDir`)

**Measured today.** `hidServAuth` / `ClientOnionAuthDir` = **0 hits** across the
repo. NiOn therefore cannot open an onion service that requires a key.

**Shape.**
- `ClientOnionAuthDir` must point at a directory NiOn controls, inside
  `tor_dir` (the same place `--DataDirectory` already is, `src/tor-core.c:634`),
  with mode `0700` and files `0600`. Tor requires the exact
  `<onion-hostname>:descriptor:x25519:<base64 secret>` line format.
- Import path: the user picks a `*.auth_private` file; NiOn validates the line
  shape and the base64 length **before** writing, and refuses anything with
  more than one line or a hostname that is not a valid v3 address.
- Reload semantics: Tor reads the directory at startup. Changing it at runtime
  has no effect until restart — the UI must say "takes effect after restart",
  not silently do nothing.
- Fail-closed rule: if the directory cannot be created with the right mode, the
  feature stays off; never start Tor with the option pointing at a world-readable
  path.
- Scope: this item is only worth doing if the owner actually holds a private
  onion service key. **Confirm before implementing.**

**Tests.** Line validator (good/bad hostname, wrong key length, multi-line file,
trailing newline), directory mode assertion, and "feature off ⇒ argument absent
from the tor argv" (the argv is already assembled in one place).

### #9 — Fix the README claim about transports

**Measured today.** `README.md:164` says NiOn "supports every transport its
verified Tor Expert Bundle ships", while `src/bridge.c:52-54` says "exactly what
the verified bundle ships -- nothing more" and `src/bridge.c:55-60` accepts only
`obfs4`, `webtunnel`, `meek_lite`, `conjure`. The bundled lyrebird 0.10.0 *does*
advertise `snowflake` as a client transport (measured 2026-12-13: `CMETHOD
snowflake` on request; `SMETHOD-ERROR … ServerFactory not implemented` for the
relay role), so the README overstates what NiOn enables.

**Shape.** Reword to the truth: NiOn enables four transports; the bundle carries
a fifth that NiOn deliberately does not expose, with a one-line reason. No code
change. `TESTING.md:12` already tests that `snowflake` is refused — keep it.

## 2. Definition of done for every item

Each item is only done when all four hold:

- [ ] behaviour is covered by a test that fails when the behaviour is reverted
      (mutation check, not a text grep — see the lesson in `jeannesbryan-myid`'s
      "uji teks tidak bisa membedakan cabang hidup dari mati");
- [ ] `scripts/test-fail-closed.sh` still green, plus the private-window suites
      that touch the same module;
- [ ] `CHANGELOG.md` entry states the user-visible change and, if a bound or a
      default changed, the old and the new value;
- [ ] memory impact is measured, not assumed: the 4 GB ceiling is a hard
      constraint for #2 and #6 (both add persisted state).

## 3. Suggested release slicing

| Release | Content | Rationale |
|---|---|---|
| 2.4.0 | #1, #3, #9 | all three are small, self-contained, and are what makes the browser usable as a daily driver on day one |
| 2.5.0 | #4, #2 | quality-of-life while reading; #2 touches session save/restore, so it gets its own cycle |
| 2.6.0 | #6, #8 | both add new persisted state / runtime files; #8 only if the owner has a key to use |

## 4. Explicitly NOT in this roadmap

Approved-by-nobody, and listed here so it does not creep back in:

- items 5 (local `!bang`) and 7 (hide cookie banners) from the review — the owner
  approved 1,2,3,4,6,8,9 only;
- every item in §D of the review (PiP, download pause/resume, Tor circuit view,
  per-site circuit isolation, letterboxing, password manager, extensions,
  page translation) — each was rejected with a measured reason;
- Snowflake integration. Decision 2026-12-13: **not needed**. NiOn never
  contributes to the Tor network (no `ORPort`/`BridgeRelay`/`ServerTransportPlugin`
  anywhere in `src/`), and the bundled lyrebird cannot act as a Snowflake proxy
  even if asked.

## 5. Security track — separate decision, not a feature

**WebKitGTK 2.52.6 is in the bundle and `WSA-2026-0007` (2026-11-18) lists 26
CVEs for WebKitGTK "before 2.54.0 / 2.54.3"**, including `CVE-2026-113897`
(Web Content sandbox breakout, CVSS 10.0). Ubuntu marks `webkit2gtk` on noble
**"Vulnerable, fix deferred"** and states it can no longer update stable releases
to 2.54.x, so waiting produces nothing.

Open option (needs an owner decision, and a measurement we have not made yet):
one timeboxed CI job (≥ 4 vCPU / 16 GB + ccache) building WebKitGTK 2.54.4 from
source inside `ubuntu:24.04` (glibc floor stays 2.39), cancel if it exceeds
5 hours. **Not attempted on the laptop**: 4 cores / 4 GB RAM / ~2 GB free cannot
link a 94 MB `libwebkitgtk`.

Interim mitigation, available today: Security Level **Safer/Safest** for sites
you do not know.

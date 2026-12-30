# Changelog

## 2.5.0 — Stable

A feature release. The bundled Tor runtime did not change: Expert Bundle
16.0.4, Tor daemon 0.4.9.18. WebKitGTK stays on the 2.52.6 baseline already
recorded in the release manifest.

### Bookmark folders

Bookmarks now keep a folder path separate from the title. A Netscape import
from Firefox, Chrome, Brave, Vivaldi or Safari stores `Favorites / Reading`
as the folder and leaves the page title alone. Older profiles without a
`folder` key load as unfiled; titles that already contain ` / ` are not
split. The bookmarks window groups by folder, search matches the folder,
and **Move** sets or clears the path. The folder is display text only and
is never used as a filesystem path. Export format stays 1 and writes an
optional `folder` key that older NiOn ignores.

### HTTPS-only

HTTPS-only is on by default. A clearnet `http://` address is upgraded to
`https://`, and a failed upgrade or a bad certificate is refused with
**Plain HTTP was refused**. There is no Continue on that path. Turning
HTTPS-only off in Preferences or the menu restores the previous warning,
whose Continue still allows plain HTTP for that tab. `.onion` addresses
stay on HTTP. A Private Window copies the setting and cannot change it.

### Fixed

- Return in **Save Tabs as Group** no longer crashes. The entry's activate
  signal was connected swapped, so the handler treated the text entry as
  the application.

### Verified in a real window

Measured on 2026-12-31 (WIB) with the local build, WebKitGTK 2.52.6 and Tor
daemon 0.4.9.18, against a real Tor circuit:

- Wikipedia `Anonymity` loaded, the wheel moved the page, and `session.ini`
  recorded `scroll-y=1314`. After a restart the same article opened at that
  position, on the **Psychological effects** section, not at the top.
- Reader Mode restyled that article. **Larger Text** and the dark theme
  changed the page, and `preferences.ini` recorded `font-px=21` and
  `theme=dark`.
- **Save Tabs as Group** opened, Return saved `Reading` with the Wikipedia
  address, and **Open Tab Group** listed `Reading — 1 tab`.
- With HTTPS-only on, `http://neverssl.com/` ended on **Plain HTTP was
  refused** and did not offer Continue.

## 2.4.2 — Stable

A bug-fix release. The bundled Tor runtime did not change: Expert Bundle
16.0.4, Tor daemon 0.4.9.18. WebKitGTK stays on the 2.52.6 baseline already
recorded in the release manifest.

### Fixed

- Reader preferences are read from `preferences.ini` before the key file is
  freed. The previous order used the file after `g_key_file_free`.
- Local-network blocking now treats a trailing dot, short IPv4 (`127.1`),
  decimal (`2130706433`), hex (`0x7f000001`) and octal (`0177.0.0.1`) forms as
  the same destinations as `localhost` and `127.0.0.1`.
- **Try Tor again** from a Private Window restarts the owner's Tor, the same
  way New Identity already did.
- A crash of the replacement Tor during New Identity or a bridge restart is
  reported. The wait handler now ignores only a stale child, not every exit
  while `tor_switching_identity` is set.
- Session restore no longer persists the Suspended placeholder of a discarded
  tab, and a restored address wins when the opaque WebKit state disagrees.
- HTTPS upgrade brackets IPv6 hosts and keeps userinfo.
- History, the reading list and autocomplete refuse addresses the navigation
  gate would refuse, including `about:blank` as a stored visit.
- Download history destinations must stay inside the download directory.
- New Identity and a bridge restart move WebKit to the dead SOCKS endpoint
  before the old Tor is stopped.
- Stopping Tor releases the child process and its log stream.
- Profile writes create files already at mode 0600.
- Smaller UI and storage fixes: find Enter advances the match counter, Reader
  stays off home/error/suspended pages, fullscreen hides the link preview,
  Reader status does not hide a Tor error, Private Windows copy the bootstrap
  summary, bookmark rename looks the entry up by URI, preferred-onion load
  uses the full URI gate, HTTP origin keys use port 80 when the URI omitted
  it, and a `ClientTransportPlugin` path is quoted for torrc.

## 2.4.1 — Stable

A regression fix and one addition.

### Fixed: the mouse wheel did not scroll a page

2.4.0 declared `on_webview_scroll` as `void`, but
`GtkEventControllerScroll::scroll` is a `gboolean` signal. GTK reads the return
register of a `void` handler as the signal's answer, and what it found there was
treated as `TRUE`: the controller claimed every wheel event and WebKit never saw
it. Dragging the scrollbar still worked because that is not a scroll event.

Measured before changing anything, with a minimal GTK4 + WebKitGTK 6 window and
six wheel clicks from `xdotool`:

| setup | events at handler | `window.scrollY` after |
|---|---|---|
| no scroll controller | 0 | 264 |
| controller + `void` handler (2.4.0) | 6 | 0 |
| controller + `gboolean` handler returning `FALSE` | 6 | 264 |
| controller + handler returning `TRUE` | 6 | 0 |

The handler now returns `gboolean` and `FALSE` on every path: it only schedules
the position measurement, it never needs to claim the event. `webview.h` carries
the same signature. `scripts/test-scroll-memory-stage1.sh` now requires that
signature and compiles a `-fsyntax-only` probe that assigns the handler to a
`gboolean`-returning pointer with `-Werror=incompatible-pointer-types`, so a
`void` declaration cannot come back unnoticed.

### New: the destination of a hovered link

While the pointer rests on a link, its address is shown in a line above the Tor
status bar. It comes from WebKit's own `mouse-target-changed` signal and
`WebKitHitTestResult` (`context_is_link` + `get_link_uri`); no JavaScript or
injected listener is involved, and a background tab cannot overwrite the
visible tab's line.

The line is cleared when the pointer leaves the link, when the tab changes, and
when a navigation starts: a hint must not outlive the page it described. It is a
separate widget from the Tor status label, so Tor state is never replaced by a
hover hint.

What it displays is display text, not a navigation decision: NiOn's protocol and
local-network rules still decide what a click may load. The rules live in
`src/link-preview.c`, which has no GTK or WebKit and no network code:

- NULL, empty or whitespace-only input shows nothing;
- control characters (newlines, tabs, DEL, C1 controls) become spaces, so a link
  attribute cannot break the single bottom line, and `https://a\nb` does not
  silently read as `https://ab`;
- invalid UTF-8 is repaired with the Unicode replacement character before it
  reaches the label;
- surrounding whitespace is trimmed;
- an address longer than 512 characters is cut to the bound on a character
  boundary (not a byte boundary) and ends in an ellipsis.

`scripts/test-link-preview-stage1.sh`: 23 checks over those rules (also under
AddressSanitizer), wiring assertions, and six mutations, all caught: control
characters kept, whitespace not trimmed, bound off by one, ellipsis dropped,
empty input shown, invalid UTF-8 not repaired.

### Verified in a real window

Measured on 2026-12-24 (WIB) with the local build, WebKitGTK 2.52.6 and Tor
daemon 0.4.9.18 against a real Wikipedia page:

- wheel scrolling moved the page and the settled position was written to
  `session.ini` as `scroll-y=710` (in the standalone GTK4 + WebKitGTK probe, the
  `void` handler of 2.4.0 left `window.scrollY` at 0 after the same six clicks);
- hovering a link logged
  `link-preview visible=yes text=https://en.wikipedia.org/wiki/Anonymity`, and
  moving the pointer off the link logged `link-preview visible=no`;
- a screenshot of the running window shows the address line above the Tor
  status line.

The scroll signature probe was checked the other way too: declared `void`, the
same `-fsyntax-only` compile fails on `-Werror=incompatible-pointer-types`.

## 2.4.0 — Stable

NiOn 2.4.0 is the first release since 2.3.18. It ships all seven items the owner
approved on 2026-12-13, which were built as 2.3.19 through 2.3.25 and never
released on their own.

### Scope, stated plainly

`docs/roadmap-2.4.md` §3 sliced the work across three releases: #1, #3 and #9 in
2.4.0; #4 and #2 in 2.5.0; #6 and #8 in 2.6.0. That slicing did not survive
contact with the work: each item needed its own guarded version bump to be
tested in isolation, so 2.3.19, 2.3.20, 2.3.21, 2.3.22, 2.3.23, 2.3.24 and
2.3.25 each carry exactly one item, and this release collects them.

Nothing in the slicing was a promise about behaviour, and no item was added
beyond the seven. 2.5.0 and 2.6.0 therefore have no assigned content left; that
is a decision for the owner, not a gap this release quietly fills.

### What is in it

| Item | Feature | Version |
|---|---|---|
| #9 | the README stops claiming every bundled transport is exposed | 2.3.19 |
| #3 | Safer stops running JavaScript on unencrypted `http` pages | 2.3.20 |
| #4 | Reader text size, column width and theme | 2.3.21 |
| #1 | import bookmarks from Firefox, Chrome, Brave, Vivaldi | 2.3.22 |
| #2 | a restored tab opens where you left it | 2.3.23 |
| #6 | save the open tabs as a named group, reopen later | 2.3.24 |
| #8 | onion services that require client authorization | 2.3.25 |

Each of the seven has its own `scripts/test-*-stage1.sh` guard, and every one of
those guards was checked with mutations that are required to fail. The detail
stays in the per-version entries below, which are unchanged.

### What this release does not claim

Three of the seven have been verified at the decision layer and the wiring layer,
not in a real window against a real Tor circuit: scroll restore (#2), the Reader
dialog (#4) and the tab group dialog (#6). Their logic and their persistence are
tested; their appearance under a running session is not.

## 2.3.25 — Development

NiOn can now open onion services that require client authorization. Tor reads a
directory of `*.auth_private` files at start-up; NiOn previously never passed
`ClientOnionAuthDir`, so those services were unreachable.

### Importing a key

☰ → **Import Onion Client Key…** takes one `*.auth_private` file, whose single
line must be

```text
<56-character v3 address>.onion:descriptor:x25519:<base64 secret>
```

and is validated **before** anything is written:

| check | why |
|---|---|
| exactly one non-empty line | silently keeping the first line of a multi-key file would drop keys without saying so |
| 56 base32 characters (`a-z`, `2-7`) + `.onion` | a typed address with `1`, `0`, `8` or `9` is refused here, not by Tor at start-up |
| second field `descriptor`, third `x25519` | anything else is not this key type |
| secret decodes to exactly 32 bytes | a 16- or 33-byte secret is a start-up failure otherwise |

### Where it goes

`~/.local/share/nion/tor/onion-auth` (inside `tor_dir`), created with mode
**0700**; the key file is created with **0600** and the mode is re-applied on
every write, because an existing file keeps its mode through `O_TRUNC`.

**Fail-closed:** if the directory carries any group/other permission bit, NiOn
does not use it — Tor is started without the option rather than with a path other
users can read. Same when the directory holds no validated key: an empty option
would only make Tor start and then fail.

The Tor argument vector moved into `src/tor-argv.c` so the one rule this feature
needs is testable: **the option is absent when the feature is off**.

Tor reads the directory only at start-up, so the status line says
`takes effect after NiOn restarts` instead of letting the user retry the same
session and conclude the key is wrong. A Private Window may use keys that already
exist (otherwise protected services would be unreachable where they matter most)
but cannot import one.

### Tests

`scripts/test-onion-auth-stage1.sh`: 53 checks (also under AddressSanitizer) —
address length and charset ("one character too long, every character valid
base32" is the case that isolates the length rule), the two fixed fields, secret
length, multi-key refusal, directory mode, file mode including re-application, and
the argument vector. Seven mutations, all caught: length unchecked, charset
unchecked, secret length unchecked, multi-key truncated, world-readable directory
accepted, mode not re-applied, option added unconditionally.

> Two test bugs of mine were caught by the tools rather than by review:
> AddressSanitizer found a one-byte heap overflow in my own fixture construction,
> and the "file created with the umask" mutation survived because the following
> `chmod` sets the final mode either way — so it is not listed, and the mutation
> now targets the `chmod` with a pre-loosened existing file.

## 2.3.24 — Development

Named sets of tabs, deliberately the cheap 80%: a name and a list of addresses.
There is no tree, no colour and no drag-and-drop, and the tab strip is untouched
(it is a `GtkNotebook`; real grouping would mean rewriting it).

- ☰ → **Save Tabs as Group…** stores the addresses of the open tabs under a name.
  Saving the same name again replaces that group, so a group is a name for a set
  rather than a growing pile of near-copies.
- ☰ → **Open Tab Group…** lists the saved groups with how many tabs each holds;
  **Open** opens all of them as new tabs, **Delete** removes the group.
- **Pinned tabs are left out**, and the dialog says so: they belong to the
  session, not to a reading set.
- A **Private Window refuses to save groups** — `tab_groups_file` is NULL there,
  so a private window cannot write its addresses anywhere.

### What a group is not

- The name is **display text only**. It is never a path component and never a key
  in the file, so a group called `../../escaped` creates nothing outside the
  storage directory. The test asserts the directory still holds exactly one file.
- Addresses are validated with the same predicate the address bar uses **both
  when the group is written and when it is read**. A hand-edited file cannot make
  NiOn load something it would otherwise refuse.
- A group that ends up with **no usable address is dropped and counted**, never
  offered as an entry that opens nothing.
- A file from a newer NiOn is refused rather than guessed at; a missing file is an
  empty list, not an error.

### Tests

`scripts/test-tab-groups-stage1.sh`: 41 checks (also under AddressSanitizer) over
names, the round trip, both validation directions, a hand-edited file, and the
no-path rule; plus wiring (menu reachable, pinned excluded, all addresses opened,
private windows refused). Six mutations, all caught: name bound removed, control
characters kept, write-side validation removed, read-side validation removed,
empty groups kept, missing file treated as an error.

> One assertion exists because a mutation survived without it: removing the
> write-side validation changed nothing observable, because the reader validates
> too and hid it. The harness now reads the written file as text and asserts the
> refused address is not in it. A guard covered by another guard still needs its
> own evidence.

## 2.3.23 — Development

A restored tab opens where you left it. The session file used to keep the URI,
the mute flag and the pinned flag per tab, so restoring a session gave every tab
back at the top of its page.

### How it behaves

- The position is measured **once a scroll settles** (900 ms after the last wheel
  or touch event, the same debounce idea the session save already used), never on
  every event: session.ini would otherwise be rewritten dozens of times a second.
- It is written **beside the address it was measured on**, and only when that pair
  still matches — a tab that navigated without a new measurement keeps its old
  pair rather than pairing a stale number with a new page.
- It is applied **once**, at `WEBKIT_LOAD_FINISHED`, only for a load that produced
  a page (`!load_failed && !error_page && !home_page`).
- It is refused when the page that finished loading is a **different address**:
  a redirect, a consent wall or a scheme upgrade opens at the top rather than at
  an offset measured somewhere else.
- Positions are bounded to 10,000,000 and clamped again **inside the script**
  against the real document height, so a page that shrank since the session was
  saved still opens sensibly. Negative numbers are not positions.
- The script contains one bounded integer and nothing else, so there is no path
  from the session file into JavaScript syntax.

Measured facts on the code that is not observable from outside, and therefore
asserted in part 2 of the test instead of guessed at: measurements are debounced,
an older pending measurement is cancelled, the tab frees its state and its pending
source, and the session reader puts the number through `nion_scroll_clamp()`
before using it.

### Tests

`scripts/test-scroll-memory-stage1.sh`: 46 checks over the address rule, the
bounds, the generated script and the parsing of what a page answers (also under
AddressSanitizer), plus wiring assertions. Five mutations, all caught: position
applied to any address, bounds removed, unbounded script, trailing garbage
accepted ("12px" must not become 12), infinity accepted.

> One mutation was removed after it was measured rather than assumed: removing
> either zero-guard changes nothing, because zero is refused twice (a fast path
> before the string work, and again after the clamp). A mutation that cannot fail
> proves nothing, so it is not in the list; the behaviour is still asserted.

## 2.3.22 — Development

Bookmarks can come from another browser. Until now `bookmarks.html` — the file
Firefox, Chrome, Brave and Vivaldi export — was refused outright, because the
importer only understood NiOn's own `[Export] format=1` file. Moving to NiOn
therefore meant losing the whole list.

### What is accepted

| source | shape | notes |
|---|---|---|
| Firefox / Waterfox / Iceweasel | `<DT><H3>Folder</H3>` + `<DL>` | `ID` attributes ignored, `<DD>` description text skipped |
| Chrome / Chromium / Brave / Vivaldi | same, with `ADD_DATE` | Thai/CJK titles and percent-encoded URIs kept as-is |
| Safari | `<H3 FOLDED>` (value-less attribute), empty folder names | a file that ends without `</DL>` still imports |
| NiOn export | `[Export] format=1` | unchanged, still the only file NiOn writes |

The format is decided by **content**, never by extension: a NiOn export named
`.html` still takes the old path, and a browser export named `.txt` still parses.

### Rules, and where they live

- **One validator.** The URI/title validation moved into
  `nion_bookmark_add_entry()`, shared by both formats, so a rule added for one
  applies to the other. The existing mutation test was moved with it.
- **Folders are flattened**, kept as a `Folder / Title` prefix. Deeper than 32
  frames the prefix stops growing and the bookmark is kept — refusing a whole file
  over a decorative prefix would lose real entries.
- **Titles are bounded** at `NION_MAX_BOOKMARK_TITLE_CHARS` (240) after the prefix
  is added, and cut on a UTF-8 boundary.
- **Entities are decoded** (`&amp;`, `&lt;`, `&#38;`, `&quot;`, …) in both titles
  and HREFs; percent escapes in a URI are **not** decoded, because that would
  change the address the browser opens.
- **Entries over the cap are counted** (`over_limit`) and the report says the file
  was truncated, instead of a partial import looking complete.
- **A `javascript:` bookmark is refused** by the same predicate the address bar
  uses.
- **Nothing is read from the other browser's database** and nothing touches the
  network: no SQLite, no subprocess. A file the user exports is the interface.

The import dialog now names the formats and offers `.ini` / `.html` / `.htm`.

### Tests

Fixtures are **real exports**, not hand-written ones
(`tests/fixtures/bookmarks/README.md` says where each came from): a Firefox
profile file shipped on an ISO, a Safari export, and a Chrome/Google export with
`&amp;` in an HREF and Thai titles. Two derivations are labelled as derived: one
adds entities to titles (no real sample had one), one nests 40 folders to reach
the depth bound.

`scripts/test-netscape-import-stage1.sh`: 60 checks (also under
AddressSanitizer) plus wiring, then seven mutations — all caught: detection
disabled, routing removed, entities left undecoded, folder prefix dropped, title
cap removed, over-cap entries uncounted, URI validation dropped.

> Two mistakes of mine, both caught by the fixtures rather than by review: my
> first expectation for the folder-depth test was 32 separators, but the 240-char
> title cap cut at 22 — the depth bound was invisible until the fixture used
> short folder names. And the first hostile-URI test copied 47 bytes from a
> 29-byte literal, writing garbage into the tag; the "parser bug" was the test.

## 2.3.21 — Development

Reader Mode stops being one fixed page. Text size, column width and theme are
now adjustable from ☰ → **Reader Text**, and remembered between sessions:

| control | values | default |
|---|---|---|
| text size | 14–32 px, steps of 2 | 19 px |
| column width | 26–60 em, steps of 4 | 38 em |
| theme | light / dark / sepia | light |

Out-of-range values are replaced by the default when the preferences are read,
not clamped to the nearest edge: a file edited by hand that says `font-px=1`
means "I do not know", not "the smallest text that exists". The same bounds are
applied when the stylesheet is built, so a caller that skips the sanitiser still
cannot put 4000px text on a page.

The theme is an enum, never a string from disk, so nothing a user or a file
supplies can reach CSS syntax. The generated block is appended to the resource
stylesheet; the attachment path is unchanged (`remove_all_style_sheets`, then
attach), so `nion_reader_refresh()` re-renders an open page through the same
code the toggle uses and cannot switch Reader on by itself.

Changing a value writes the preferences immediately (no-op in a Private Window,
which keeps them in memory) and reports the new state in the status bar:
`● READER — 21px text, 42em column, dark theme`.

`scripts/test-reader-prefs-stage1.sh` links the real src/reader.c: 87 checks over
bounds, identifiers, palettes and the generated sheet, also under
AddressSanitizer, plus wiring assertions (one attachment path, seven registered
actions, menu entries, persisted keys, Private Window refusal). Six mutations, all
caught: font bound dropped, column bound dropped, stylesheet trusting its caller,
palette ignored, measure written as px, theme parser accepting unknown ids.

## 2.3.20 — Development

Safer stops running JavaScript on pages that are not encrypted. Until now the
level was weaker than its name: `README.md` said Safer "keeps JavaScript ...
available", and a plain `http://` page ran every script it shipped.

### What the level does now

| level | `https://` | plain `http://` (incl. `.onion` over http) |
|---|---|---|
| Standard | per-site rule | per-site rule |
| Safer | per-site rule | **off, always** |
| Safest | off + explicit exceptions | off + explicit exceptions |

The rule is one predicate in `src/per-site.c`
(`nion_safer_blocks_javascript_for_uri`) and is applied inside
`nion_site_javascript_enabled_for_uri`, the function every caller already reads.
There is no second copy in the view layer, so the engine and the site panel
cannot disagree.

`http://x.onion/` is covered, deliberately. The hop between Tor and the onion
service is unencrypted, so it is the same risk; a per-site "allow" rule cannot
buy JavaScript back at Safer. An address that cannot be parsed counts as
unencrypted and is blocked. Internal schemes (`about:`, `data:`, `file:`,
`nion:`) are unaffected because their scheme is not `http`.

### The switch no longer lies

At Safer on a plain `http` page, the site JavaScript switch used to flip, save a
rule that changed nothing, and report "JAVASCRIPT ENABLED FOR THIS SITE". It now
springs back, the status bar says `SAFER LEVEL BLOCKS JAVASCRIPT ON PLAIN HTTP`,
and the site panel's JavaScript line says `Disabled by Safer level — plain http
page`.

### Tests

`scripts/test-safer-http-js-stage1.sh` compiles the real `src/per-site.c` and
runs `{Standard, Safer, Safest} x {https, http, HTTP://, http .onion, https
.onion, about:, data:, file:, nion:, unparsable} x {no rule, allow, deny}`
— 124 checks, also under AddressSanitizer — then asserts the single decision
point, the honest UI, and the documents. Six mutations, all caught: gate
removed, gate firing at every level, unparsable treated as encrypted, `.onion`
over http exempted, every scheme blocked, gate attached to the wrong level.

> Measured while writing the test: GLib's `g_uri_parse` lowercases the scheme
> (`HTTP://EXAMPLE.COM/` parses as `http`), so a mutation that only makes the
> comparison case-sensitive is *unobservable*. It is not in the mutation list,
> because a mutation that cannot fail says nothing. `HTTP://` is still an input
> in the table, so a future refactor that replaces parsing with substring
> matching is caught.

## 2.3.19 — Development

A documentation claim that was not true, and a test so it cannot become untrue
again. No code changed in this release.

### README said NiOn supports every transport in the Tor Expert Bundle

The bridge section read "NiOn supports every transport its verified Tor Expert
Bundle ships". That was wrong, and measurably so. The bundled lyrebird 0.10.0 also
advertises Snowflake:

```text
$ printf 'CMETHODS\n' | env TOR_PT_MANAGED_TRANSPORT_VER=1 \
    TOR_PT_CLIENT_TRANSPORTS=snowflake,obfs4 lyrebird
CMETHOD snowflake socks5 127.0.0.1:35007
CMETHOD obfs4 socks5 127.0.0.1:38229
```

`src/bridge.c` enables four transports and never Snowflake, which is why
`TESTING.md` step 4 requires a `snowflake` bridge line to be **refused**. The
README now says four, names the binaries, and explains the exclusion in one
line. The same binary cannot be a Snowflake volunteer proxy either —
`SMETHOD-ERROR snowflake ServerFactory not implemented`, while `obfs4` returns a
normal `SMETHOD` — so NiOn was never quietly donating bandwidth.

Nothing user-visible changed; the document just stopped overstating.

### The claim is now locked to the code, in both directions

`scripts/test-docs-stage5.sh` (already in `release-preflight.sh`) reads the
transport table out of `src/bridge.c` and asserts that the README Bridges section
names every transport and every binary in it. It also fails if the overstatement
comes back, if the Snowflake explanation disappears, or if `src/bridge.c` ever
*gains* Snowflake — that last one names both files that must change together.

The parser fails closed: if the table cannot be found (pattern went stale), the
check reports "parsed 0 transport(s) … expected at least 4" instead of passing on
an empty list. Six mutations were applied to a throwaway copy — restored
overstatement, deleted explanation, dropped transport, wrong binary name,
Snowflake added to the code, renamed table — and all six turned the check red
while the unmutated copy stayed green.

## 2.3.18 — Stable

The bundled Tor daemon was one security release behind.

### Tor Expert Bundle 16.0.3 → 16.0.4 (Tor 0.4.9.17 → 0.4.9.18)

`release/manifest/TOR_BROWSER_VERSION` and `release/manifest/TOR_DAEMON_VERSION`
still pinned the 16.0.3 bundle, which carries Tor 0.4.9.17. Tor 0.4.9.18 was
published on 2026-12-02, and 16.0.4 is the first Expert Bundle to ship it.

Three of its fixes matter to a browser that never runs a relay:

- **bug 41497** — v3 onion addresses must actually name version 3. Otherwise
  someone can hand out dozens of spellings of the same address, each claiming a
  different version, and use them later to tell users apart.
- **bug 41321** — with `SafeLogging` set, a malformed hsv3 authentication key
  file could copy key fragments into the log.
- **TROVE-2026-074** — the P-224 TLS group is now optional, which only bites a
  daemon built against OpenSSL 4.x; this bundle still links OpenSSL 3.5.10
  (16.0.3 carried 3.5.9).

The `sekhmet` directory authority replaces `bastet` (ticket 41495). No line of
NiOn's own code changed for this release.

### Provenance, measured rather than asserted

`scripts/fetch-tor-runtime.sh` verifies the archive before it replaces the
runtime, and the result was checked by hand as well:

- sha256 `a5ac5838df392c793e98170ff86b4de01d85e9ac11a6471e5c8b6b60c83fc6c7`,
  identical to the line in the project's `sha256sums-signed-build.txt`;
- GPG `Good signature from "Tor Browser Developers (signing key)"`, subkey
  `022DA248432D2A0E0F54E65E316C1FACD62D07D9`, primary fingerprint
  `EF6E286DDA85EA2A4BA7DE684E2C6E8793298290` (the pinned fingerprint);
- `runtime/tor/tor --version` reports `Tor version 0.4.9.18 (git-5c3821948ec0b73c)`;
- `runtime/tor/MANIFEST.ini` records the new source URL, and
  `scripts/release-preflight.sh` re-checks that manifest against the runtime it
  actually finds before an artifact is published.

## 2.3.17 — Stable

An AppImage whose contents depended on which optional packages the build machine had installed.

### GIO modules were copied with a glob over the host directory

`scripts/build-appimage.sh` shipped the GIO modules with
`for mod in "$GIO_MODULE_DIR"/*.so`. Every module the build host happened to
have went into the artifact.

The two builds of 2.3.16 show what that means in practice. Built on a desktop
host with gvfs installed, the AppImage carried six modules: the four below plus
`libgioremote-volume-monitor.so` and `libgvfsdbus.so`, and the ELF dependency
pass pulled their shared library `libgvfscommon.so` after them. The same commit
built on the `ubuntu-24.04` CI runner carried four. The artifact published from
CI was 159744 bytes smaller compressed than the one validated locally, and no
build recipe could turn one into the other.

The module set is now a closed list, declared in the build script:
`libgiognutls.so` (TLS), `libgiolibproxy.so` and `libgiognomeproxy.so` (proxy
resolution) and `libdconfsettings.so` (GSettings storage). gvfs is excluded on
purpose: it backs remote virtual filesystems, which a Tor-only browser does not
use, and nothing links against it.

The build no longer degrades quietly. A missing module stops the build and is
named in the error, `gio-querymodules` is required rather than optional, the
generated cache must list every shipped module, and the shipped directory must
contain exactly the declared set.

`scripts/test-appimage.sh` now holds the built artifact to that contract: exact
set, a cache entry and backend kind per module, `dlopen` with `RTLD_NOW`, and no
unresolved symbols. Run against the 2.3.16 AppImage it fails on the two gvfs
modules, which is what the guard is for.

## 2.3.16 — Stable

A release date that was not the date of the release.

### The AppStream release date was a literal nobody updated

`data/io.github.jeannesbryan.Nion.metainfo.xml.in` carried
`date="2026-11-01"` as a literal. It was not the date 2.3.14 shipped
(2026-12-01) and it was not the date 2.3.15 shipped (2026-12-08), so every
AppStream consumer — GNOME Software, `appstreamcli`, the software center on
every distribution that packages this — has been told the wrong date for two
releases running.

It survived the validators for a simple reason: `appstreamcli validate` checks
that a date is well formed, never that it is true. The build printed `PASS`
while shipping last month's date.

The date is now a release fact in `release/manifest/RELEASE_DATE`, substituted
into the template by meson exactly like `@NION_VERSION@`, and checked three
ways: `scripts/manifest.sh` refuses a malformed value, an impossible calendar
date (`2026-02-30`) and a date in the future before any script runs; meson
refuses a value that is not a plausible `YYYY-MM-DD` at configure time; and
`scripts/build-appimage.sh` refuses to finish if the metainfo it just installed
does not carry the manifest date for the version being built.

`scripts/release-preflight.sh` additionally compares the date with the date of
the commit the release tag points at, so a release cannot advertise a day that
no artifact backs up. Untagged development trees say so instead of passing
silently.

`scripts/test-release-date-stage1.sh` proves the guard fails closed: ten values
that must be refused (unpadded `2026-2-8`, month 13, day 00, `2026-02-30`,
day-month-year order, `tomorrow`, trailing text, an empty file, two lines, a date
400 days out) each have to be rejected, and valid values have to load, so a
harness that simply always fails cannot pass. 19 assertions in total.

Documentation: `README.md` and `BUILDING.md` carry the 2.3.16 name.

### A page that never loaded was given a resource number

`test-page-resources-stage1.sh` had been failing on and off since 2.3.14, and
the failure was recorded as a race. It is not a race. Measured 2026-12-09 with a
stand-in Tor that never answers on its SOCKS port, the window delivers this
sequence every time:

```
load-changed event=0 uri=https://example.com/
load-failed  event=0 uri=https://example.com/ (Could not connect to proxy server)
load-changed event=3 uri=                     ← LOAD_FINISHED, empty address
page-resources uri= summary=1 request to 1 host.
```

The document request is counted at `LOAD_STARTED`, `LOAD_COMMITTED` never
arrives, so the page's own host stays unknown — and `LOAD_FINISHED` still fires,
with no address at all. The panel then answered "1 request to 1 host." for a
page that never existed, which is the single claim this feature must not make.
`LOAD_FINISHED` is not evidence that a page exists.

The rule is now the same as for a fresh report: **no page host, no number.**
`nion_page_resources_summary()` and `nion_page_resources_other_hosts()` return
the not-measured answer while the page host is unknown, so the panel and the
debug line cannot disagree. The counts are not thrown away: a navigation that
does commit still reports them, classified, because naming the page only renames
it.

Evidence, in both directions:

- before: the window test failed with `FAIL: a page that never loaded was given a
  number: page-resources uri= summary=1 request to 1 host.` (3 of 3 runs, and
  the same line in the shipped test)
- after: `page-resources uri= summary=Not measured yet.` (3 of 3 runs, no
  `xdotool` focus needed either way — the window does not have to be focused for
  the debug line to be written)
- unit: 53 checks, including a new one that replays the measured sequence, plus
  the counter-check that the same counts are reported and classified once
  `set_page_uri` names the page, so the guard cannot swallow a real measurement
- mutations: two new ones — restoring the old summary branch, and listing hosts
  without a page host — are both caught by the unit tests

The old behavior was documented as a feature: `docs/spike-v2.3.14-resource-report.md`
called "2 requests to 2 hosts" a neutral reading, and the unit test asserted it.
Both are corrected, because neutral is not the same as harmless: a number that
looks like knowledge and describes nothing is what this report exists to avoid.

## 2.3.15 — Stable

Two statements that were not true, in the two places a browser is trusted most:
its launcher, and its error page.

### The AppImage threw away `NION_TOR_BINARY`

`packaging/AppRun` wrote its own value into `NION_TOR_BINARY` unconditionally.
`NION_TOR_BINARY=/bin/false ./NiOn-2.3.14-x86_64.AppImage` therefore still
started the bundled Tor and bootstrapped to 100%. Nothing failed and nothing
warned: the run simply measured something else than the person running it
intended, and that belief already cost one wrong conclusion
(`docs/spike-v2.3.14-resource-report.md`, section 5).

The bundled Tor is still the default and still the only runtime this artifact
ships. A preset value is now honoured, announced on stderr, and checked: a value
that is not executable stops the start with exit code 2 instead of falling back
to the bundled Tor without a word. `NION_ALLOW_SYSTEM_TOR` is still cleared, so
the C side cannot reach for a system tor.

Measured on the installed 2.3.14 AppImage: with the old AppRun the override was
ignored and `tor` ran; with the fixed AppRun in the same extracted tree the app
reports "using NION_TOR_BINARY=/bin/false instead of the bundled …" and no Tor
starts. The development build always honoured the variable, which is why the bug
looked like "it works here".

### An interrupted onion load is not an unavailable onion service

A v3 .onion page was reported as

> Onion service unavailable — Tor is connected, but the onion service could not
> be loaded. Operation was cancelled

for a service that answered in 6.9 s through the same Tor. WebKit reported the
load as cancelled (`g-io-error-quark/19`, `G_IO_ERROR_CANCELLED`) while the page
was still provisional, but `nion_load_error_is_navigation_interruption` only
recognised WebKit's own cancelled code, so a cancellation was classified as a
verdict about the site. Measured 2026-12-02: 1 of 3 cold attempts; the other two
loaded normally.

**The cause is WebKitGTK's main-resource preconnect timeout, measured on
2026-12-04 — not Tor, and not NiOn.** `NetworkProcess::preconnectTo()` starts a
`PreconnectTask` for the address being navigated to with a hard 10 s limit
(`PreconnectTask::start(…, 10_s)`). A Tor rendezvous to a v3 onion service that
takes longer than those 10 s makes `PreconnectTask::didTimeout()` call
`NetworkLoad::cancel()`, which reaches `NetworkDataTaskSoup::cancel()`; the
connection it cancels is the one the page's own request is waiting on, so the
page ends with `G_IO_ERROR_CANCELLED` — the error quoted above.

How that was established, rather than guessed: the cancellation's stack was
resolved with the `webkit2gtk` 2.52.6 debug symbols and reads
`PreconnectTask::didTimeout()` → `NetworkLoad::cancel()` →
`NetworkDataTaskSoup::cancel()` → `g_cancellable_cancel()`; the cancelled
cancellable is pointer-identical to the one `soup_session_preconnect_async()`
received for the page's own URL; and the cancel lands 9.1–9.3 s after the load
starts, i.e. 10 s after the preconnect, on every attempt that failed. Controls
in the same session: the same address through the same bundled Tor with
`curl --socks5-hostname` answered 6 of 6 (1.6–5.7 s), so the service and the
proxy were healthy; and a stalled SOCKS proxy held open past 80 s still did not
produce this error, so it is not a fixed resource-load timeout either.

Measured frequency with a warm Tor and back-to-back cold profile launches
(25 natural runs; a forced-failure control and 2 runs that exited before
loading are excluded): 18 loaded cleanly on the first attempt; 7 hit a
cancellation, of which the single retry rescued exactly 1 (run 74) and 6 ended
on the honest error page. So one retry recovers roughly one run in seven — the
damage depends on how slow the rendezvous is on that attempt, which is why the
bug looked like "1 of 3" on 2026-12-02 and like "every other run" on 2026-12-04.

What NiOn can and cannot do about it: the preconnect is WebKit's, no GTK API
exposes it, and a preconnect cancellation taking the live main resource with it
is WebKit behaviour. What is fixed here is the conclusion NiOn drew from such a
cancellation, plus the single retry it already allowed.

A cancellation is now an interruption in either domain. The single retry NiOn
already allowed still happens; when that retry is spent and the page has still
not arrived, the error page says what was observed ("Tor is connected. NiOn
asked for this address twice and the page did not arrive. Reload to try again")
instead of blaming the service.

### Added

- `NION_TAB_DEBUG=1 NION_DEBUG_FILE=<path>` writes the load event sequence and
  the exact domain/code/message of every load failure to a file. stdout cannot
  be used for this: NiOn's own lines are block-buffered once they leave a
  terminal, so a live log showed nothing while the interesting event happened.
- `scripts/test-apprun-tor-override-stage1.sh`: builds a throwaway APPDIR whose
  `nion` is a stub that records the environment AppRun hands it, then checks the
  default, the honoured override, the announcement, the refusal, and
  `--appimage-diagnose`. Four mutations put the old behaviours back; all four
  are caught.
- `tests/load_error_test.c`: GIO cancelled is an interruption, GIO timed-out is
  still a page failure, so the domain is not accepted wholesale.

### Measured, not assumed

- The same onion through the same Tor: 200 in 6.9 s (8543 bytes).
  torproject.org's onion: 200 in 8.0 s (25724 bytes). Both via
  `--socks5-hostname` on NiOn's own SOCKS port, so the service was never down.
- The first attempt's failure is not reproducible on demand: 1 of 3 cold runs
  failed. It is treated as a real error path anyway, because it is the path the
  user sees when it happens.
- A fake Tor that says "Bootstrapped 100%" and then accepts SOCKS connections
  without ever answering held a page load open for 80 s without any
  cancellation, so the earlier failure was not a timeout that a fixed delay can
  reproduce. That experiment is not shipped as a test: it would only pin the
  absence of a timeout.

### Why the retry limit stays at 1

The obvious next question, once a cancellation was understood as an interruption,
is whether more retries would rescue more loads. It was measured instead of
argued about. Three binaries were built from the same commit, differing only in
the retry limit (`1`, `2`, `3` in `src/webview.c`), and ran 40 cold launches each
— 120 runs — against the same warm Tor on 2026-12-08.

Six of the 120 loads (5%) were cancelled. The single retry that already exists
rescued four of them; two ended on the honest page (1.7%). Raising the limit
rescued none of them, and the reason is in the timing rather than in the
statistics: every attempt was separated by ~10.37 s, which is the preconnect
ceiling itself, not the 350 ms retry delay. A second retry is therefore not a
fresh draw but the next attempt inside the same slow window — it cannot widen
the chance, only the wait. What the limit does change is how long a failing load
takes to admit it: the error page appeared at 39 s with a limit of 2 and at 48 s
with a limit of 3, +10.4 s per extra attempt. The limit stays at 1, which is also
why the error page's "asked for this address twice" remains literally true.

The base rate is not stable between days (2026-12-04: 7 of 25 runs cancelled;
2026-12-08: 6 of 120), so the conditional chance of a second cancellation is a
property of how long the bad window lasts on that day, not of the retry
mechanism. The interval between attempts is what is stable, and that is what the
decision was made on.

## 2.3.14 — Stable

A name that says where it goes, and a page that says who it talked to.

Two features, and one of them had to start by admitting the previous attempt was
measuring the wrong thing.

### The address bar states the destination

An international or imitating address already had a border and a tooltip. A
warning that appears only when the pointer rests on the address bar is not there
at the moment someone decides to type a password, which is the only moment it
matters. There is now one line under the toolbar, always visible while such an
address is in the bar:

> This name is not what it looks like: аpple.com is written with Latin + Cyrillic
> in one label, and it resolves to xn--pple-43d.com.

The wording lives in `src/idn-banner.c`, away from GTK, because it makes factual
claims and those have to be testable without a display. Two rules are asserted
rather than intended: the line always names the ASCII form that will actually be
resolved, and it never calls the site malicious. NiOn compared strings; it did
not investigate anything, and a claim it cannot support is worse than silence.

An ordinary ASCII host still shows nothing at all, which is tested in both
directions: the real-window test opens `example.com` and asserts no banner, then
opens the Cyrillic name and asserts the sentence names `xn--pple-43d.com`.

### What a page asked for

The Site Information panel now reports the requests a page issued and the hosts
they went to:

> Page resources: 30 requests, 4 from 3 other hosts.
> Other hosts: intake-analytics.wikimedia.org, meta.wikimedia.org,
> thumb.wikimedia.org.

Two limits are stated in the panel instead of being implied. Blocked requests are
not counted, because a blocked request never reaches the signal and its absence
is not observable. Bytes and content types are not claimed, because at signal
time the response does not exist yet. Requests embedded as `data:` or `blob:`
URLs are not counted either: they have no host and never touch the network, and
including them would inflate a number that is supposed to describe hosts. A page
that has not loaded reports "Not measured yet." rather than a zero, since a zero
would read as "this page asked for nothing".

### The correction this release is built on

2.3.14 was previously attempted and withdrawn, and the reason recorded was that
subresource requests do not reach NiOn's handler; the blame was put on WebView
configuration, with a bisect as the next step. That was wrong.

Every window test at that time used a stand-in Tor that printed
`Bootstrapped 100% (done): Done` and slept. NiOn believed Tor was up, so
navigation was allowed, but nothing could leave the machine. The only request
that ever existed was the document, and it failed. `total=1` was a truthful count
of a page that never loaded; the feature was declared broken because the test
could not load a page.

Measured this time with the bundled Tor and a real page: 27 requests, then 30 on
a reload, naming three Wikimedia hosts. No WebView setting suppresses the signal,
and no bisect was needed. The rule this adds: a zero is only evidence if the
thing being counted had a chance to happen.

A real defect was also caught by the unit tests, in the first draft of the
summary. Before the page's own host was known, the module reported every request
as coming from "other hosts" ("2 requests, 2 from 2 other hosts"); "other" is a
comparison and there was nothing to compare against. The read is neutral until the
host is known, and classification is computed when the numbers are read rather
than frozen as each request arrives, which also removes the `LOAD_STARTED`
ordering trap that the earlier attempt hit.

### Added

- `src/idn-banner.c` / `.h`: the on-screen sentence for an international or
  imitating address, GTK-free.
- `tests/idn_banner_test.c`: 49 checks over plain hosts, an encoded imitation, a
  unicode imitation, a legitimate international name, an encoded harmless name,
  and degenerate verdicts. Verdicts come from the real detector.
- `scripts/test-idn-banner-stage1.sh`: module tests with AddressSanitizer,
  no-GTK and no-network checks, wiring checks (widget built and placed, text from
  the shared verdict, visibility driven by the sentence, cleared before the update
  can bail out), a real-window run in both directions, and five mutations.
- `src/page-resources.c` / `.h`: per-page request counting by host, GTK-free.
- `tests/page_resources_test.c`: 46 checks over empty reports, single-host pages,
  third-party separation, forgiving host comparison, embedded `data:`/`blob:`
  URLs, order independence, reset on navigation, singular wording, the host-list
  cap, and a page host that only arrives at commit.
- `scripts/test-page-resources-stage1.sh`: module tests with AddressSanitizer,
  purity checks, wiring checks (signal connected, reset per navigation, host at
  commit, freed with the tab, panel reads the tab on screen), a real-window run
  asserting that a page which never loaded is reported as not measured, and six
  mutations.

### Known, pre-existing

Two `Gtk-CRITICAL ... gtk_widget_measure: assertion 'for_size >= -1' failed` lines
appear at startup. They are present in the released 2.3.13 binary as well
(measured by rebuilding that source and running it), so they are not from this
release, and they are recorded rather than filtered away silently.

## 2.3.13 — Stable

A bookmarks list that can leave the machine, and only when asked.

Bookmarks lived in one flat file inside the profile. That is the right place for
them, but it means a reinstall, a new machine, or a mistake loses the list with no
way to keep a copy. The answer here is deliberately not sync: NiOn has no account,
no cloud and no network path in this feature, and the README's promise stays true.
Export writes one file the user chooses; import reads one file the user chooses.
Nothing else moves.

An import file is untrusted input that can rewrite a list the user cannot get
back, so most of the work is refusal and honest counting:

- the declared format must be one this build understands, so a file from a newer
  NiOn is refused rather than guessed at;
- a `bookmarks.ini` storage file is refused with "this is not a bookmark export"
  instead of importing nothing and looking like it worked;
- the size is bounded before the file is parsed, not after;
- every address goes through the same validation the address bar uses, so
  `javascript:` cannot enter the list through an import;
- duplicates are left alone, so importing the same file twice is harmless;
- entries the list limit pushes out are counted as left out.

Then it reports what happened, in numbers: "Imported 1 bookmark. 1 already
present. 1 address was not valid, skipped." A partial import that reads like a
complete one is the failure this feature exists to avoid.

Two mistakes were caught while building it, both worth recording. The first
version stored a title it had just freed, which left the entry pointing at
released memory and turned into a double free; the round-trip test caught it, and
a passing "3 entries" count would not have. And the first mutation for "storage
file treated as export" removed a `return` rather than the check, which made
`g_key_file_free` run twice: the mutation was "caught" by a crash I had
introduced, teaching nothing. The mutation now drops the check instead.

### Added

- **Export…** and **Import…** in the bookmarks window, using a local file only.
- `src/bookmark-transfer.c` / `.h`: the export/import format, refusal rules and
  import statistics, GTK-free so they can be tested headless.
- `tests/bookmark_transfer_test.c`: 33 checks over round trip, newer-format
  refusal, storage-file refusal, missing and oversized files, invalid addresses,
  the entry limit, and an empty export.
- `scripts/test-bookmark-transfer-stage1.sh`: module tests, AddressSanitizer,
  no-GTK check, wiring checks (both buttons connected, both paths reached, every
  skip reported, the import saved and the toolbar refreshed), a no-network check,
  and five mutations. All caught.

Verified in a real window: exporting produced a 171-byte file with `format=1`,
`count=2` and both entries; importing a mixed file reported
`added=1 duplicate=1 invalid=1` and left the saved list with three entries, the
duplicate untouched and the invalid address refused.

## 2.3.12 — Development

A reference that cannot lie.

Twenty-eight actions have accelerators. The start page named three of them, and
the rest were discoverable only by opening the menu and reading its right-hand
column. There was no place to look up what NiOn can do from the keyboard.

The obvious implementation is also the one that rots: copy the keystrokes into a
documentation table, and it drifts the first time an action is rebound. So the
table here stores no keystrokes at all. It stores which action each row
describes and how to word it; the window asks GTK for that action's accelerator
when it draws. A rebound action updates the window without anyone editing it, and
a row can never advertise a key that does nothing.

The test compares the table against `src/main.c` in both directions: every row
must name a bound action, and every bound action must have a row. It caught its
own feature immediately, in the least useful way possible: `F1` opened the list
but the list did not mention `F1`. The reference did not document itself.

`GtkShortcutsWindow` was the first choice and is not usable here. GTK 4.10
deprecated its constructors and GTK 4.14 ships only the type and container
symbols, so linking `gtk_shortcuts_window_new` fails outright. Rather than depend
on a removed API or demand a newer GTK, the window is built from plain widgets
and `GtkShortcutLabel` still renders each key in the platform's own style.

### Added

- **Keyboard Shortcuts** in the menu and on **F1**: 28 rows in six sections
  (Tabs, Navigation, Page, Data and privacy, Library, Window), with keys rendered
  by GTK from the live accelerator registration.
- `src/shortcuts.c` / `.h`: the table, GTK-free so it can be compared against
  `main.c` without a display.
- `tests/shortcuts_test.c`: 173 checks over both directions of the comparison,
  duplicate rows, unknown sections, titles that spell out a keystroke, and index
  bounds.
- `scripts/test-shortcuts-stage1.sh`: table tests, AddressSanitizer, no-GTK
  check, a real-window check that F1 opens the window and draws at least 28 rows,
  and four mutations. All caught.

### Fixed

- `scripts/test-privacy-dashboard-stage1.sh` now compiles `memory-report.c` with
  the dashboard, since the Memory tile words itself through that module. The
  suite caught this the moment 2.3.11 added the tile, which is what a suite is
  for.

## 2.3.11 — Development

Memory you can see, and memory you can reclaim.

NiOn has tuned WebKit for a 4 GB machine since 2.1: it caps the working set,
polls every two seconds, and suspends background tabs after five minutes of
idleness. None of that was visible. The user could not tell whether it was
working, and when about to open something heavy there was no way to ask for it
early, because the sweep only fires after five idle minutes.

The start page now has a Memory tile fed by a real reading: resident memory of
NiOn and the web processes it spawned, summed over the process tree read from
`/proc`. The tile names what it measured, because resident memory is not "free
RAM" and calling it that would be a different and wrong claim. When the reading
fails the tile says "Not measured", on the same principle as "Requests blocked":
a reassuring figure nobody took is worse than an honest gap.

`Free Memory Now` (Ctrl+Shift+M) runs the same suspension immediately, ignoring
only the idle timer. Every other safety is kept: the tab being read, pinned tabs,
the start page, error pages, crashed pages, audio-playing tabs and tabs that are
already suspended are all left alone.

Two things were caught while building this, both by refusing to trust the first
green result:

The parent field of `/proc/<pid>/stat` has to be counted from the last `)`,
because the command name sits inside parentheses and may contain them. The test
fixture was written as `comm (S) ppid`, which is not what the kernel produces, so
the tree silently failed to form while the test still looked plausible. The
fixture now matches the real format, and a process named `WebKitWebProces(s)
helper (x)` is covered explicitly.

`nion_suspend_background_tabs` first counted every tab it *attempted*. But
`nion_tab_discard` refuses audio-playing tabs and tabs without a real URI, and
returns silently. The action would have reported "3 suspended" after doing
nothing. It now counts only tabs whose state actually flipped.

Verified against a live process tree: `ps` reported 2104 kB for a process and the
module reported 2154496 bytes, which is 2104 kB. A non-existent pid yields 0, and
the tile then says "Not measured".

### Added

- **Memory tile on the start page** with the measured resident memory of the
  browser and its page processes, plus how many open tabs are suspended.
- **Free Memory Now** in the menu and on Ctrl+Shift+M, which suspends every
  background tab immediately and reports how many it actually suspended.
- `src/memory-report.c` / `.h`: `/proc` tree measurement and the tile wording, as
  a GTK-free module so the parsing can be tested against a fixture.
- `tests/memory_report_test.c`: 20 checks over tree summation, odd command names,
  missing processes, unreadable status files, size formatting, and the two
  wording rules.
- `scripts/test-memory-stage1.sh`: module tests, AddressSanitizer, no-GTK check,
  wiring checks (tile, action, shortcut, menu row, and every suspend guard), and
  four mutations. All caught.

Known gap, stated rather than glossed: the end-to-end suspension path needs a
page that actually loads, which the fake-Tor harness used for window tests cannot
provide. The guards are enforced by source checks and the action is proven
reachable by keyboard in a real window; a suspension of a live page is verified
by hand, not by an automated window test.

## 2.3.10 — Development

"1 tabs" was never true.

The tab overflow menu described a single open tab as "1 tabs", and a filtered
list of one as "0 of 1 tabs match": the noun stayed plural and the verb never
agreed. The sentence was built at the call site in `tabs.c`, where nothing could
exercise it, which is how this survived three releases of eye tests.

The wording now lives in `src/tab-count-label.c`, a GTK-free module, for the
same reason `find-label.c` exists: the wording is the part that drifts, and a
harness can link a plain glib file and check it instead of reading the code and
hoping. One helper decides the word, one decides the verb, and every branch goes
through them, so a future sentence cannot reintroduce "1 tabs" on its own.

The debug line now prints the heading it drew. Counting rows cannot tell whether
the sentence above them reads "1 tabs" — the filtered menu drew exactly two rows
either way. The window test asserts the text that reached the window.

### Fixed

- **A single tab is no longer described as "1 tabs".** The overflow menu says
  "1 tab", and a filtered list of one says "1 of 1 tab matches".
- The hidden-tab heading agrees with its own count for the same reason.

### Added

- `src/tab-count-label.c` / `.h`: the heading wording as a GTK-free module, so
  the singular/plural rules have one home and one test.
- `tests/tab_count_label_test.c`: 15 checks across one tab, no tabs, filtering,
  hidden tabs and the precedence between the last two.
- `scripts/test-tab-count-label-stage1.sh`: module tests, AddressSanitizer,
  no-GTK check, wiring check, and four mutations (always-plural, verb never
  agrees, filter reports the total, filtering ignored). All caught.
- `scripts/test-tab-filter-stage1.sh` now reads the heading from the real
  window, and its source check rejects any local rebuild of the sentence. That
  check first fired on its own comment, then on the debug line; both were false
  positives, so it now strips comments and looks for the construction call
  rather than for words.

## 2.3.9 — Development

One shortcut, printed once.

GtkMenuButton draws the accelerator registered for an action in its own column,
right-aligned, without being asked. NiOn's menu labels also spelled the same
shortcut out in the text, so every entry with a shortcut showed it twice:
"History (Ctrl+H)" on the left and "Ctrl+H" on the right. It cost nothing to
read but it looked careless, on a menu where four entries did it at once.

The labels now carry the name only, and the accelerator remains the single
source of truth for what the shortcut is. That makes the registration load
bearing: if an action lost its accelerator, the menu would silently show no
shortcut at all. `scripts/test-menu-labels-stage1.sh` therefore checks both
halves, and binds them structurally rather than by searching for the keystroke
anywhere in `main.c`. The first version of that check did search loosely, and a
mutation walked straight through it: an accelerator still defined but bound to a
different action passed. The check now resolves each action to the array it is
actually bound to, and refuses a keystroke that lives in an array nobody uses.
Three mutations, all caught.

### Fixed

- **Shortcuts are no longer printed twice in the menu.** `History`,
  `Save for Later`, `Reading List` and `Data Saver for this tab` name only the
  action; the accelerator column supplies the keystroke.

### Added

- `scripts/test-menu-labels-stage1.sh`: asserts that no menu label spells out a
  shortcut, that each of those four actions is still bound to an accelerator,
  and that no menu row was lost while removing the text. Mutations cover a label
  that spells the shortcut out, an accelerator bound to the wrong action, and a
  dropped menu row.

## 2.3.8 — Development

A dashboard that does not contradict itself.

Every release since 2.3.6 has promised that the start page only states what NiOn
measured. An eye test on 2.3.7 found the page breaking that promise in the one
place it matters most: a private window reported **Tor: Connected** and, three
tiles below, **Network path: Not active — No proxy is configured yet because Tor
has not started**.

The proxy was configured. A private window browses through the same local proxy
as any other window; `nion_private_sync_from_owner` copies the port and applies
it, and WebKit's own error page in that window named the proxy it could not
reach. The contradiction came from the start page, which dropped the port
whenever the window was private, so the dashboard's "no address was recorded"
branch was reached while Tor was running.

The unit tests stayed green throughout, because the module was correct and the
caller handed it wrong facts. The tests covered the module; nobody tested the
sentence the window actually printed. That is why this release adds a window
test that opens a real private window and asserts the route text that reached
the page, not the number of tiles that were drawn.

Dropping the private check alone would have left a quieter lie behind: a
connected Tor with no recorded address would still have been blamed for "not
having started". The dashboard now separates the two cases and says the route
was not measured, keeping the no-fallback promise in either state.

### Fixed

- **Private windows no longer claim Tor has not started.** `src/ui.c` no longer
  withholds the proxy address from private windows, so an ephemeral window's
  start page states the route it actually uses, exactly as an ordinary window
  does.
- **A connected Tor is no longer blamed for a missing measurement.**
  `src/privacy-dashboard.c` gains a separate branch for "Tor is up but the proxy
  address was not recorded": it says the route was not measured instead of
  naming the wrong cause, and still states that no direct connection is used.

### Added

- `tests/privacy_dashboard_test.c`: two behavioural tests. A private window with
  a known proxy must report a measured "Tor only" route with its address, and a
  connected Tor without an address must not be accused of not having started.
- `scripts/test-privacy-dashboard-stage1.sh`: a source-level check that the
  proxy address is never filtered on window privacy, and a real-window check
  that opens a private window (Ctrl+Shift+P) and asserts the network-path text
  that reached the page. Two mutations re-introduce the exact bugs, and both are
  caught.
- `NION_TAB_DEBUG` now reports the rendered network-path value, because "ten
  tiles were drawn" cannot tell whether any of them still says the wrong thing.

## 2.3.7 — Stable

A data saver that blocks requests instead of hiding things.

The obvious way to save data is a stylesheet that hides images. It saves nothing:
by the time CSS hides an image the bytes have already been downloaded, so the
page costs exactly as much and merely looks cheaper. NiOn blocks the requests
themselves, through WebKit's resource-type filter, so the bytes never travel.
That is the only thing worth calling a data saver on a slow connection.

Three resource types are blocked: image, media and font. Scripts and stylesheets
are deliberately left alone, because blocking those changes what a page does
rather than what it costs, and a broken page is not data saved: it is a page the
user has to reload without the feature.

The choice is per tab, because "this page is heavy" is a property of a page, not
of a session. Turning it on reloads the tab, since a filter only affects requests
made after it is applied, and the choice is re-applied on every navigation for
the same reason. A tab tracks two flags, not one: what the user asked for and
what the WebView actually has. They differ when the rules failed to compile or
the tab is showing an internal page, and that difference is what stops the UI
from reporting a saving that is not happening.

When the rules cannot compile, the toggle refuses and says so in the status line
rather than flipping a switch that does nothing.

### Added

- **`src/data-saver.c`**: the rules as WebKit content-blocker JSON, the per-tab
  toggle, and the apply/remove logic, using the same filter store, the same
  remove-then-add pattern and the same private-window borrowing as the existing
  content blocker.
- **Menu entry and Ctrl+Shift+D**, offered in every window including a private
  one, with the label following the current tab's state and saying "unavailable"
  when the rules failed.
- `scripts/test-data-saver-stage1.sh`: rule assertions, wiring assertions, two
  mutations, an internal-page refusal check in the real window, and the part that
  matters, described next.

### Measured, not assumed

"Compiling a filter" only proves the JSON parsed. The test therefore loads a real
page that references an image, a web font and a video, and counts what a real
server received:

- control run, filter off: the document, the image and the font all arrive.
- filtered run: the document arrives, the image and the font never do.

The control is what makes the result mean anything. Without it, "nothing reached
the server" could equally mean the harness never loaded a page, and an earlier
attempt at this measurement did in fact produce exactly that false comfort when
one of the two test servers had not come up; the failure was invisible because
nothing checked the server was listening. The script now waits for each port to
answer before using it.

The mutations are judged by the same measurement rather than by the source text:
weakening the rules until the image arrives, or narrowing them to images only
until the font arrives, must both bring a request back.

Not measured, and stated as such: the video (media) case is blocked by the same
rule as the image and the font but is not separately asserted, because the
harness page has no autoplay and the request timing is unreliable.

### Bundled Tor moves to the 16.0.3 Expert Bundle (Tor 0.4.9.17)

The runtime NiOn ships had been 16.0.1 (Tor 0.4.9.16) since 2.2.4. A higher
number was never a reason to move: 16.0.2 exists for Android only, so for two
weeks the latest Linux bundle genuinely was the one we already had, and checking
the archive per platform was the only way to know that. 16.0.3 is the first Linux
bundle since, and it carries Tor 0.4.9.17.

What the upgrade buys a client is small, and saying so is more useful than
implying otherwise. 0.4.9.17 is an emergency release aimed mostly at relays; on
the client side it adds TROVE-2026-075, refusing a RESOLVED cell whose hostname is
invalid, plus a latent relay assertion that cannot trigger without a relay's
consensus position. Nothing in it changes how a single browsing session behaves.
It is bundled anyway because a browser that pins a daemon should not keep pinning
an old one.

Verification was done against the artifact and not the release page. The tarball
was signed by the fingerprint already pinned in the manifest (EF6E...8290, the
same key that signed 16.0.1), and the unpacked binary reports
`Tor version 0.4.9.17 (git-a00b3e0bd288e9ae)`. Its libc requirement is 2.17, far
below the 2.39 floor the AppImage already needs, so the upgrade does not narrow
which systems can run NiOn.

No source changes: this release is the previous source tree with a newer daemon
inside it.

## 2.3.6 — Development

The start page now reports what the browser is actually doing about privacy.

The governing rule is that every figure on it comes from something NiOn really
knows. A privacy page showing a plausible "1,482 trackers blocked" that was never
counted is worse than no page at all: it teaches the reader to trust a number
that means nothing. So where NiOn does not measure something, the dashboard says
so in words instead of inventing a value. "Requests blocked: Not counted" is a
worse-looking line than a big number and a more honest one, and it is what makes
the other tiles worth believing.

Tiles are built from state the browser already keeps: Tor state and bootstrap
percentage, the local SOCKS address actually in use, third-party cookie policy,
whether the content filter loaded, the security level, per-site overrides,
temporary permission grants, how much history and reading list exist on disk, and
how many tabs are open or suspended.

Two things it deliberately does not soften:

- A failed Tor reports "Unavailable" and says in the same sentence that a failed
  connection is never replaced by a direct one. A failure that reads as fine
  would undo the whole point of a fail-closed browser.
- A filter list that failed to load reports "Not active", not "Active". Claiming
  a protection is running when it is not is the one lie this page cannot afford.

A private window is handled by absence rather than by zero: it reports that no
site overrides are kept and that nothing from this window is written, instead of
"0 history entries", which would read as a measurement of a store that does not
exist there.

### Added

- **`src/privacy-dashboard.c`**: a GTK-free module that turns a facts struct into
  tiles with a value, an explanation, and an honesty marker. Every tile is either
  KNOWN, UNKNOWN, or UNAVAILABLE, and the summary counts only the tiles that
  carry a value.
- **Dashboard on the start page**, replacing the three hardcoded tiles, with
  attention states drawn distinctly. Tile text is escaped before it reaches the
  HTML.
- `scripts/test-privacy-dashboard-stage1.sh`: 50 behavioural checks linked
  against the production module, the same run under AddressSanitizer, wiring
  assertions (page renders the module, text escaped, module freed, private window
  keeps no counts), six mutations, and a real-window pass that renders the start
  page and reads the tile count the page actually logged.

### Notes

- Two mistakes of mine, both caught by the harness rather than by review: the
  window pass first never launched the app at all (a rewrite dropped the call, so
  the log file did not exist), and the "private window claims disk writes"
  mutation survived because the assertion only looked for the word "Nothing" and
  accepted "Nothing unusual". Both are fixed; the assertion now requires the
  specific claim.
- The window pass verifies the rendered page through a debug line the renderer
  emits, because the page itself is not written to disk. A tile built correctly
  and then dropped by a format-string mistake still leaves the user without a
  dashboard, and nothing else in the suite would notice.

## 2.3.5 — Development

Address bar homograph protection, computed on this machine.

Cyrillic "а" (U+0430) and Latin "a" are different characters that look the
same, so "аpple.com" with a Cyrillic first letter is a different host from
"apple.com" while reading identically. The address bar now says so.

Everything is decided from the address itself: the ASCII form of a name is well
defined (IDNA/punycode), and characters belong to scripts. Nothing is fetched, no
reputation service is asked, and no part of the address leaves the browser. That
is the only kind of protection this browser can honestly offer, and it is the
kind that keeps working with no network.

Two signals are used. First, Latin beside Cyrillic or Greek inside a single label
is the classic construction, because those scripts look alike and are not written
together. Second, a label written entirely in another script where every
character has a Latin lookalike reads as Latin while resolving elsewhere, which
the first signal alone would miss. Every label is examined, not only the first,
because an imitation can sit under a plain-looking subdomain.

The other direction matters just as much. A legitimate international name must
not be accused, or the warning becomes noise people learn to skip. Japanese
writes Han beside Hiragana and Katakana, Korean writes Han beside Hangul, and
Russian is Cyrillic throughout: all of those are a notice, not an accusation.
Only a script mix that should not occur, or a label built from lookalikes, is
called suspicious. A plain ASCII host produces nothing at all.

Two things the window test found that reading the source would not have:

- **The address bar holds the punycode form.** WebKit normalizes a homograph URL,
  so the bar reads "xn--pple-43d.com" and the Cyrillic letter is nowhere in the
  text. Analyzing only the ASCII form reported a harmless "encoded name" for an
  active imitation. The decoded name is now analyzed with the same rules, which
  is what actually catches it in the product.
- **Only the loaded page was inspected.** On a failed or blocked load the page
  never arrives, and that is exactly when an imitation matters: an attacker does
  not need their page to render for the name to be believed. The notice now
  follows the address bar as it is typed.

### Added

- **`src/idn-guard.c`**: a GTK-free module that extracts the host from an address
  and returns a verdict (plain, encoded, or international; safe, notice, or
  suspicious) with the ASCII form, the decoded form, the scripts involved and one
  sentence of explanation. The ASCII form comes from GLib's punycode
  implementation, and the tests check it against published vectors rather than
  against whatever the code produces.
- **Address bar notice**: an international address is outlined, a suspected
  homograph is outlined harder, and the tooltip carries the sentence and the
  ASCII form. Colour is never the only signal.
- **Site information row** ("Address name"), hidden for ordinary hosts so a
  normal page shows the same panel as before.
- `scripts/test-idn-guard-stage1.sh`: 91 behavioural checks, wiring assertions
  (notice reaches the address bar, panel row hidden for plain hosts, every label
  examined), six mutations including the two that matter most (ASCII letters not
  counted as Latin, and every IDN treated as suspicious), and a real-window pass
  that opens the app on a plain address and then on a Cyrillic one and checks
  both directions in the log.

### Fixed

- **ASCII letters were not recorded as Latin script.** The first version only set
  a flag for them and left the script mask alone, so "Cyrillic letter plus Latin
  letters" looked like a single-script label and the classic attack passed
  unnoticed. The unit test caught it before any UI existed; a mutation now guards
  it permanently.

## 2.3.4 — Development

The tab list can be filtered, so thirty open tabs stop being a wall.

The overflow menu names every open tab, which is enough for three and useless
for thirty: finding one of them meant reading the whole list. It now has a field
at the top. Typing narrows the list live, the heading says how many of how many
survived, and a query that matches nothing says so instead of showing an empty
box that looks broken.

Every word of the query must match, and each word may match either the tab title
or its address. Requiring all of them is what makes typing narrow: with "any
word" the list would sometimes grow as you typed, and a filter that moves in both
directions is a filter nobody trusts. Matching is case-folded with
g_utf8_casefold, so a title in another script behaves the way a reader expects
rather than only working for ASCII.

The field sits above the scroll area and outside the container that is rebuilt on
every keystroke, so a rebuild can never destroy the widget being typed into. Each
time the menu opens it starts from the full list: keeping a stale filter would
silently hide tabs from someone who opened the menu to find one, which is the
exact problem the menu exists to solve.

Escape in the field empties it, and on an already empty field it closes the menu.
GtkSearchEntry only clears, so without that the key everyone reaches for left the
menu looking stuck open.

### Added

- **`src/tab-filter.c`**: a GTK-free matching module (active-query test,
  case-folded per-term matching across title and address).
- **Filter field** in the overflow menu, with a live heading
  ("3 of 14 tabs match") and an explained empty result.
- `scripts/test-tab-filter-stage1.sh`: 40 behavioural checks linked against the
  production `src/tab-filter.c`, wiring assertions (field outside the rebuilt
  container, reset on open, keyboard reachable from the field), five mutations,
  and a real-window pass that types into the actual GTK menu with xdotool and
  watches the row count narrow.

### Notes

- The window pass found two things a source-level test could not: a filtered row
  still activates and switches tabs (tab 0 to tab 1), and reopening the menu
  really does restore the full list after the filter held text when it closed.
- NiOn already logs two GTK criticals about `GtkImage` sizing during the first
  layout of a window. Measured against an unmodified build of the previous
  commit, so they are pre-existing and unrelated to this change; the new test
  asserts its own run reports none, which is the property that matters here.

## 2.3.3 — Development

Pages can be saved for later and read with no network at all.

The obvious way to build this is to keep a copy of the page. That copy would
keep its images, stylesheets and frames too, so opening it later would quietly
try to fetch them, and "saved for offline reading" would be a label rather than a
fact. A browser whose entire premise is that nothing leaves without Tor should
not ship an offline feature that needs the network to look right.

So a saved page is text. Choosing Save for Later takes the title, the address and
the page text, with the scripts, styles, frames and navigation chrome stripped
out, and stores that. Reading it back draws the text in a GtkTextView rather than
in a WebView, so opening a saved page cannot issue a request even by accident.
The reading window says plainly that images are not kept, because leaving that
unsaid would make the first read feel broken.

Saving the same address twice refreshes the entry instead of adding a second
copy: the newer extraction may hold the full article where the first save caught
a page that had only half loaded. Newest saves come first. The list is capped,
each entry is capped, and the file is rewritten atomically so a crash mid-save
cannot corrupt a list that was fine.

A Private Window gets no reading list at all, and no file path to one. What
someone saves while browsing privately is precisely the trail the window exists
to avoid, so the refusal is explicit as well as structural, and the menu does not
offer the actions in that window.

A page that yields almost no text is refused rather than saved: a login wall or
an error page is not reading material, and an entry that disappoints when opened
is worse than a clear "nothing worth saving here".

### Added

- **`src/reading-list.c`**: the store (GKeyFile written atomically), the same
  URI gate the history store uses, whitespace normalization with UTF-8-safe
  truncation, a word count, a worth-saving threshold, and a byte-exact parser for
  the payload the page returns.
- **Save for Later** (Ctrl+Shift+S) and **Reading List** (Ctrl+Shift+B), with menu
  entries shown only where they can work.
- **The offline reader**: a transient window with the saved text, its address,
  when it was saved, and how many words.
- `scripts/test-reading-list-stage4.sh`: 80 behavioural checks linked against the
  production `src/reading-list.c`, the same run under AddressSanitizer, wiring
  assertions (text-only reader, private window has no store, gate applied to save
  and load, no accelerator collisions), and ten mutations, each required to fail.

### Fixed

- **A leak in the text normalizer**, found by the sanitizer build of the new
  test: hitting the entry size cap broke out of the loop before the current line
  was freed. The mutation check for the payload parser had to be judged under
  AddressSanitizer too, because dropping its length check reads outside the
  buffer rather than returning a different value: a wrong return value can be
  asserted on, undefined behaviour cannot.

## 2.3.2 — Development

Tor is slow by nature, and NiOn used to hide that behind a single percentage.
Now it says what Tor is doing.

The bootstrap log line carries both facts:

```
Bootstrapped 45% (requesting_descriptors): Asking for relay descriptors
```

NiOn keeps only the number before this change, so a bootstrap that sat at 45%
for half a minute looked exactly like a browser that had stopped working. The
wording in the status line, on the start page, and in the tooltip of every
waiting tab is now Tor's own sentence, taken from the line it just printed.
That is deliberate: a private table of phase names in NiOn would go stale the
first time Tor renamed a phase, while the text that Tor sends cannot describe
Tor incorrectly.

A tab opened while Tor is still bootstrapping now shows a small spinner and a
tooltip explaining that it is waiting, instead of a blank page that could not be
told apart from a hang. It disappears on its own when Tor connects.

A failed or timed-out bootstrap used to leave no way forward: browsing stayed
blocked, which is correct, but the only escape was quitting the browser. The
start page and the Tor error page now offer "Try Tor again". It stops the failed
daemon before starting a new one, so a retry can never leave two Tor processes
racing for the same SOCKS port, and it refuses to run while Tor is healthy or
still working. Like every other action that changes the machine's state, it
needs a click: a page cannot trigger it.

### Added

- **`src/tor-status.c`**: a GTK-free module that parses Tor's bootstrap lines
  (percentage, tag, description), classifies the phase, and phrases the status
  line, the tab label and the blocked-navigation explanation. Unknown phases
  deliberately say nothing rather than guessing.
- **`nion_retry_tor()`** in `src/tor-core.c`: a deliberate restart after a
  failure, reusing the port-conflict and corrupt-state recovery path.
- **Waiting-tab indicator**: a spinner in the tab strip plus a tooltip that
  names the current phase, refreshed on every Tor state change and whenever a
  tab is created.
- `scripts/test-tor-status-stage3.sh`: 108 behavioural checks whose fixtures are
  log lines captured from the bundled Tor binary (0.4.9.16), wiring assertions
  (phase reaches the UI, retry cannot stack daemons, retry needs a gesture,
  no bypass phrasing), and seven mutations, each required to fail.

## 2.3.1 — Development

The address bar now completes what you type without asking anyone else about it.

Every other browser that suggests as you type sends the partial query somewhere
before you press Enter, which tells a third party what you were considering
reading even if you then change your mind. NiOn does not. The candidates are the
local history store, the bookmark list, and the tabs that are already open in
this window, and there is no code path from a keystroke to the network. A miss
returns nothing at all, which is the honest answer: NiOn does not know the page
you are thinking of, and it will not go and ask.

Ordering is decided by how the address was typed. An address whose beginning
matches comes first, then an address with the query somewhere inside it, then a
title where every word matches. Inside one tier an open tab outranks a page you
visited, which outranks a bookmark, and a more recent visit outranks an older
one. Ties fall back to the order the candidates were collected in, so the list
does not reshuffle between keystrokes and a row does not move out from under the
pointer. One row per address: the same page is often a tab, a history entry and
a bookmark at once, and three copies of it would only push the other matches off
a list capped at eight rows.

Only `http` and `https` addresses are ever offered, through the same gate the
history store already uses. A suggestion therefore cannot hand the address bar a
scheme NiOn refuses to browse, and the same rule is applied to bookmarks and to
open tabs rather than to history alone.

The list is drawn under the toolbar, not floated over the page. An overlay
popover above an accelerated WebKitGTK view flickers badly on lightweight X11
window managers, which is why the site information panel is a separate window;
reusing that lesson cost a strip of vertical space while the list is open and
saved a class of rendering bugs this machine cannot even photograph.

Filling the address bar from code is separated from typing. Switching tabs or a
page finishing a load writes the bar through one setter, and that setter
suppresses the list, so the browser never appears to be completing an address
nobody typed.

### Fixed

- **A use-after-free in the suggestion model, found before the model was wired
  to anything.** `nion_autocomplete_suggest()` ranked a candidate collection and
  then released it, but the ranked array only borrowed the items it returned, so
  the caller was handed pointers into freed memory. The collection's free
  function destroyed every item on unref. `suggest()` now returns an array that
  owns its items, and the ownership contract is checked under AddressSanitizer
  rather than by reading the code.

### Added

- **Address bar autocomplete** (`src/autocomplete.c`): a GTK-free ranking model
  (prefix, substring, title terms; source priority; recency; per-URI dedupe;
  result cap) plus a collector that reads history, bookmarks and open tabs
  through the history URI gate.
- **Suggestion list** in `src/ui.c`: a `GtkRevealer` and `GtkListBox` under the
  toolbar, opened by typing, navigated with the arrow keys, activated by click
  or Enter, dismissed by Escape, by an empty result, or by clicking the page.
  Each row shows the title, the address, and where the suggestion came from.
- `nion_set_address_text()`: the single entry point for filling the address bar
  from code, so a programmatic fill can never open the list.
- `scripts/test-autocomplete-stage2.sh`: 49 behavioural checks linked against
  the production `src/autocomplete.c`, the same run repeated under
  AddressSanitizer, wiring assertions that forbid writing the address bar
  outside the setter, and nine mutations (duplicate rows, flattened prefix tier,
  single-term title match, history gate dropped, bookmark gate dropped, open tab
  gate dropped, reversed recency, reversed source priority, borrowed result),
  each required to fail.

## 2.3.0 — Development

Local browsing history, and four modules that had been wired to nothing since
the 2.0.0 modularization.

History is a local file and nothing else. It is not synced, never leaves the
device, records only `http` and `https` pages, and refuses every other scheme
instead of trying to be clever about it. Entries are deduplicated by address, so
revisiting a page moves its row to the front and increments a counter rather
than appending another copy; the store is capped at 2000 entries and anything
older than 90 days is dropped, both on load and on every write, so the file
cannot grow without bound. A page that reports its title after the load finished
gets its placeholder replaced, but a title that was already good is never
overwritten by a later worse one.

Three rules decide where the history is *not* written. A Private Window never
receives the history path at all, so even a mistaken call inside the module
cannot record private browsing; the module also refuses on `is_private`
explicitly, because the guard should not depend on the missing path staying
missing. New Identity deletes the store, since a "new identity" that keeps the
old URL trail only renames the old one. "Forget This Site" drops that host's
entries along with the per-site rules and permissions, because a forget that
leaves the address behind is not a forget.

The window lists what was visited with the time and visit count, searches over
title and address, opens a row in a new tab through the normal Tor-gated path,
and can delete one entry or clear everything behind a confirmation. `Ctrl+H`
opens it. A Private Window has no menu entry, because it has no history to show.

### Fixed

- **Four modules had callback hooks that nothing ever filled in.** Bookmarks,
  downloads, settings and site-data each kept a `cb` struct and a
  `nion_<module>_set_callbacks()` hook, but `main.c` never called the hook, so
  every pointer stayed NULL and the thunks silently returned a NULL tab or
  dropped the status text. Measured on the 2.2.6 binary:
  `objdump -d build/nion | grep -c 'call.*nion_bookmarks_set_callbacks'` was 0.
  The user-visible consequences: the bookmark star was permanently insensitive
  and Ctrl+D, "Bookmark Current Page" and "Open" in the bookmarks window did
  nothing; download "Retry" always answered "no active tab"; the site switches
  read a NULL tab and showed the wrong state, and clearing a site's data never
  reloaded it; preference changes never refreshed the controls. The new
  `scripts/test-module-callbacks-stage1.sh` requires every declared hook to be
  called from `main.c` and every registered struct to be fully initialised, and
  it carries a built-in mutation check so a detector that stops detecting fails
  loudly. Run against the 2.2.6 tree it reports exactly those four modules.

### Added

- **History store** (`src/history.c`): atomic `history.ini` in the profile,
  2000 entry cap, 90 day retention, dedupe on revisit, http/https only,
  corrupt-file quarantine, and one gate (`nion_history_uri_is_recordable`) that
  every stored address passes through.
- **History window**: search, open, delete one, clear all with confirmation,
  `Ctrl+H`, and a menu entry that is absent in Private Windows.
- `scripts/test-history-stage1.sh`: 60 behavioural checks linked against the
  production `src/history.c`, plus wiring assertions and four mutations
  (private recording, no expiry, clear leaving the file, non-http accepted),
  each required to fail.

### Changed

- `NION_MAX_HISTORY`, `NION_MAX_HISTORY_FILE_BYTES`, `NION_HISTORY_RETENTION_DAYS`
  and `NION_HISTORY_FORMAT` live in `src/types.h` next to the other profile limits.

## 2.2.6 — Stable

A session that came back with the right shape and the wrong addresses, a tab
strip that could not name its own tabs, the find bar position counter, and three
Onion-Location gaps found by comparing NiOn against what Brave and Tor Browser do
with the same header.

The session bug was the one worth the release. A restored tab is a shell: its
address waits in the tab until Tor finishes bootstrapping, and the startup save
runs inside that window. The save path resolved addresses by hand and never asked
the tab for its pending one, so every tab was written without an address. Closing
or crashing before bootstrap finished replaced the whole session with blank tabs,
while the tab count, the active index and the pinned and mute flags all came back
correctly. A four-tab session seeded with three URLs was measured coming back as
four tabs with zero addresses. Both recording paths now go through one helper that
owns all four address sources, so a caller cannot forget one of them again.

The tab strip had the opposite problem: nothing was lost, but nothing could be
found. Past the point where tabs stop fitting, GTK 4 scrolls the strip and gives
the off-screen tabs no way to be identified, so tab 12 of 14 meant clicking an
arrow and reading until it appeared. The strip now has a menu that lists every
open tab, marks the current one and the ones the strip cannot show, and jumps to
whichever row is activated.

### Changed

- **The find bar reports the position, not just the total.** It used to say
  "17 matches" and leave you guessing where you were; it now says "3 of 17".
  WebKit exposes only a total through `found-text`, never which match is
  selected, so the position is tracked in `NionApp`. Two details matter:
  `found-text` also fires for next/previous, so a flag distinguishes a fresh
  search from a step (without it the counter would snap back to 1 on every
  click), and the wraparound is done by hand to match WebKit's own
  `WRAP_AROUND`, so stepping past the last match shows "1 of 17" instead of
  "18 of 17". When WebKit stops counting at `G_MAXUINT` the label reads
  "3 of 1000+" rather than pretending to a precision the browser does not have.

  One behaviour was found only by running the browser, and would have shipped
  as a visible bug: on WebKitGTK 2.52.6, `found-text` reports `match_count` as
  **1** for a next/previous step, no matter how many matches the document has.
  Measured on the start page: a fresh search for "Tor" reported 5, then the
  first step reported 1. Assigning that straight to the total made the counter
  flip to "1 of 1" on the very first click, destroying the feature the moment
  it was used. The total is now accepted only from a search that started fresh.
  The wiring test asserts that rule, and reintroducing the bug fails it.

### Added

- **`src/find-label.c` plus `scripts/test-find-label-stage8.sh`, 22 checks.**
  The formatting and stepping rules were pulled out into a glib-only file so a
  harness can compile the production source and exercise it, instead of the
  rules being buried in GTK callbacks that only a human clicking a window can
  reach. The script also asserts the wiring that a harness cannot see: the
  fresh-search flag is set and consumed, both step handlers go through the
  shared helper, closing the bar clears the state, and the old "N matches"
  wording is gone. Verified red first: dropping the clamp, dropping the
  forward wraparound, removing the fresh-search flag, and restoring the old
  label format each make the script fail.

### Fixed

- **The advert is only honoured on a 2xx document response.** NiOn read the
  `Onion-Location` header from whatever the main resource returned, including a
  404 or 500. Error handlers routinely reuse the site template, so a missing
  page could still advertise its `.onion` twin and send a reader from a page
  that does not exist to one that may not either. `webkit_uri_response_get_status_code()`
  is now checked before the header is read, and the HTML meta fallback sits
  behind the same gate so it cannot slip through on an error page.

### Changed

- **The onion badge carries a drawn onion mark instead of a bare text label.**
  The mark is drawn with cairo rather than shipped as an asset, because an asset
  would need a meson install rule plus an icon-theme lookup that has to survive
  the AppImage mount. Rendered at the real 14 px and magnified to check, three
  thin concentric arcs antialias into one muddy band and the gaps made it look
  like a bucket; a single inner arc landed as a smudge. A solid silhouette with
  a pointed top is what stays crisp, so that is what shipped. The word "Onion"
  stays next to it, which is what makes the badge readable.

### Added

- **`scripts/test-onion-location-stage7.sh`, 6 checks.** Guards the status gate
  (including the ordering rule that the status is read before the header and
  that the meta fallback sits after the gate), the drawn mark, and the safety
  rules that must survive: https clearnet only, valid `.onion` candidate, and
  preferred-onion persistence only from fresh detection. Verified red first:
  removing the 2xx gate, removing the `page_ok` gate, and restoring the bare
  text button each make the script fail.

### Fixed

- **A restored session keeps its addresses before Tor bootstraps.** A tab brought
  back at startup is a shell: its address waits in `tab->restore_uri` until Tor is
  ready and navigation starts. `src/session.c` resolved the address itself and
  never consulted that field, while `src/tabs.c` already did, so the save that runs
  immediately after restore wrote every tab without a `uri=` line. Measured before
  the fix: four tabs seeded with three URLs returned as `tab-count=4` with zero
  addresses. Closing or crashing inside the bootstrap window (5 to 20 seconds on
  this host) then replaced all restored tabs with blank ones, and the tab count,
  active index, pinned and mute flags all survived, which is what made the damage
  easy to miss. Both recording paths now resolve addresses through
  `nion_tab_recorded_uri()`, which owns the four sources (display override, live
  WebView, pending restore, suspended tab). Verified against a real Tor bootstrap
  as well: two public addresses stayed in `session.ini` after the pages loaded,
  WebKit history blobs included. A session file pointing at `127.0.0.1` is still
  refused by the Tor-only policy and becomes a blank tab, which is the correct
  outcome and was confirmed by tracing the file rather than assumed.

- **`scripts/test-session-restore.sh`.** Drives the real binary instead of grepping:
  seeds a four-tab session (one pinned, one muted, one blank), runs NiOn with
  `NION_TOR_BINARY=/bin/false` so Tor never becomes ready, waits for the startup
  save to appear, then asserts every address and flag survived. Verified red first:
  removing the pending-restore branch, letting `about:blank` through, and preferring
  the live address over the pending one each make it fail.

### Added

- **The tab strip reports every tab, not just the visible ones.** An overflow
  control at the end of the strip opens a menu listing all open tabs, with the
  current tab and the tabs the strip cannot show both marked, pinned and suspended
  markers preserved, and `Ctrl+Shift+A` as a shortcut that does not depend on
  seeing the button. A restored tab that never finished loading has no title, so
  those rows show the host of the address they were restored from instead of
  "New Tab".

  Which tabs are hidden is measured, not estimated. Measured on GTK 4 with the real
  layout at 1100 px: a tab that does not fit is not allocated at all and reports
  width 0, while visible tabs report real bounds. The first implementation compared
  each label's right edge against the notebook width minus a guessed arrow-width
  constant; the guess was unnecessary and wrong, reporting 0 hidden while only 6 of
  14 tabs were on screen. Hidden now means "no allocated area".

  Two bugs surfaced only by running it. `gtk_notebook_set_action_widget()` owns a
  single slot per pack type, so adding the overflow button and then the new-tab
  button meant the second call destroyed the first: the menu still built its rows,
  but popping it up hit a freed object and only a `Gtk-CRITICAL` showed for it. And
  a popover attached only with `gtk_widget_set_parent()` had no surface to open
  against (the parent lookup returned NULL), so it is a `GtkMenuButton`, the same
  pattern the download rows already use.

- **`scripts/test-tab-overflow.sh`.** Asserts the structure, then drives the real
  window: three tabs (nothing hidden, one row each), fourteen tabs (hidden >= 1, one
  row each, and activating a row must land on a tab the strip cannot show), and no
  `Gtk-CRITICAL` during the run. Verified red first: forcing the hidden count to 0,
  restoring the second action-widget call, dropping the tab switch, and leaving the
  popover un-rebuilt on open each make it fail. The toolbar button itself is not
  driven end to end, because synthetic clicks do not reach this widget tree here
  (mouse events are dropped even for the new-tab button); its show handler is held
  by a static assertion, and that gap is recorded in the test rather than left
  silent.

## 2.2.5 — Stable

A false error page, and a Tor bump that brings the daemon to 0.4.9.16.

Following a link into `https://jeannesbryan.my.id/nostr` showed "Website
unavailable through Tor / Frame load interrupted", and only a manual reload
opened the page. The site is not at fault. Its directory URL is answered with a
301 to the trailing-slash form, and that redirect downgrades the scheme to
`http://`. NiOn's HTTPS-first rule then ignores the `http://` policy decision
and starts the `https://` twin, which is exactly what it should do.

What went wrong is the bookkeeping. WebKitGTK 2.52 reports the frame it just
dropped as `WEBKIT_POLICY_ERROR_FRAME_LOAD_INTERRUPTED_BY_POLICY_CHANGE`, and
the load-failed handler only knew `WEBKIT_NETWORK_ERROR_CANCELLED` as a
non-failure. So a healthy `https://` load, already in flight, was replaced by an
error page built from an error that described NiOn's own upgrade.

Both codes are now classified in one place, `src/load-error.c`, which the test
harness compiles from the production source. The classification had to be moved
before any error page is built, so the ordering is asserted too: calling the
helper with anything other than the real error object compiles cleanly and
silently restores the bug.

Tor runtime: Expert Bundle 16.0.1, daemon 0.4.9.15 to 0.4.9.16. The release
notes for 0.4.9.16 are mostly directory-authority work, but this bundle is the
first one that carries it, and staying on 0.4.9.15 meant missing the 0.4.9.13
and 0.4.9.14 security releases as well.

## 2.2.4 — Stable

Reader Mode, bound to Ctrl+Alt+R and available from the menu. It attaches a user
style sheet to the tab rather than rewriting the page, so it survives navigation
until it is switched off and leaves the site untouched when it is. The sheet
hides navigation, asides and footers, then gives the remaining text a serif face
at a readable measure.

Ctrl+Shift+R was the first binding, and it did nothing: hard reload already owned
that combination, and a duplicate accelerator loses silently. Found only by
running the app and pressing the key, which is why the guard test now compares
the two accelerator strings instead of just checking that a binding exists.

## 2.2.3 — Stable

Security release for the bundled Tor runtime. No source changes: every line
below is a version bump and its verification, so the 2.2.0/2.2.1/2.2.2 behaviour
guarantees are untouched.

### Updated dependencies

- **Tor runtime moved to Expert Bundle 16.0:** Tor daemon 0.4.9.14 →
  **0.4.9.15**. The 0.4.9.15 ChangeLog (2026-10-28) opens with "This is another
  security release that includes new DoS defenses against large volumes of
  directory requests received by relays", and closes its summary with "This
  release primarily affects relays so please upgrade as soon as possible."
  That framing matters for reading the risk honestly: NiOn runs Tor as a
  client (`ClientOnly 1`), never as a relay, so the new `DoSBeginDirRate*`
  defences do not add client-side protection. What does touch a client:
  - **TAP keys are gone from microdescriptors.** Directory authorities now
    require the `DESC_NO_TAP` / `MICRODESC_NO_TAP` capabilities, so **Tor
    0.4.8 and earlier no longer work on the network at all**. NiOn ships
    0.4.9.x and was already unaffected, but anyone pinning an older runtime
    would have found it unable to build a circuit.
  - **Scheduler ordering bugfix (`smartlist_pqueue_remove`, bug 41428,
    bugfix on 0.2.2.7-alpha).** Schedulers for circuits within a channel and
    for channels on the internet connection could serve items out of order,
    temporarily starving higher-priority circuits. This is a client bug, not a
    relay one.
  - Corrected handling of the middle-only flag at directory authorities
    (bug 41457, bugfix on 0.4.9.14, so a direct follow-up to what 2.2.2
    shipped), a conflux/control-port `ATTACHSTREAM` fix (bug 41454) and an
    onion-service control-port memory leak in `HSPOST` (bug 41455). Neither of
    the last two applies to NiOn: it opens no control port, by design.
- **Why "15 → 16" looks bigger than it is:** Expert Bundle 16.0 rides a major
  Tor Browser release (Firefox ESR 153, a redesigned Settings surface), but
  NiOn never takes the browser from that bundle. It takes `tor/` and
  `pluggable_transports/` only, so none of the Firefox-side changes are
  reachable from NiOn's GTK 4 + WebKitGTK UI. The bundle's own layout is
  unchanged (flat: `data/ debug/ docs/ tor/ pluggable_transports/`), so
  `TOR_RUNTIME_LAYOUT` stays at 2.
- **Deliberately not bumped:** GTK, GLib and WebKitGTK. None of them is pinned by
  this repository — the release AppImage is built inside the pinned
  `ubuntu:24.04` container and takes those libraries from there, so their
  versions are an artifact of the build image, not of a manifest value.
  `GTK_TESTED_VERSION` / `GLIB_TESTED_VERSION` / `WEBKITGTK_TESTED_VERSION` are
  records of what the current release was verified against, not requests.
  Raising WebKitGTK to 2.54 would mean moving the build image and re-checking
  both the glibc floor promise and the 4 GB memory target first.

### Verification

- Expert Bundle 16.0 fetched through `scripts/fetch-tor-runtime.sh`, which
  reported a **Good signature** from `Tor Browser Developers (signing key)`
  (primary fingerprint `EF6E286DDA85EA2A4BA7DE684E2C6E8793298290`, matching
  `TOR_SIGNING_FINGERPRINT`), sha256
  `cc950ebe9acb80188325c3a2cd8817def7dd7237d6fdcd861bb87b234a0cb2fd`, and a
  bundled daemon reporting `Tor version 0.4.9.15 (git-4d8efff53a86670b)`.
- The signature is made by subkey `022DA248432D2A0E0F54E65E316C1FACD62D07D9`,
  which is newer than the subkey that signed 15.0.26. It is a subkey of the
  pinned primary key, not a replacement for it — worth stating because a
  keyring that only carried the older subkey would report a failure that is
  not a compromise.
- The bundled 0.4.9.15 was also run directly, outside NiOn, before this
  release: it bootstrapped from an empty `DataDirectory`, `check.torproject.org`
  returned `{"IsTor":true,"IP":"204.8.96.68"}`, a clearnet page loaded with
  HTTP 200, and a Tor v3 onion service loaded with HTTP 200 in 4.5 s. No
  warnings were logged.
- `--verify-config` accepts NiOn's exact torrc in both shapes: direct
  (`ClientOnly`, `SafeSocks`, `ClientRejectInternalAddresses`,
  `ClientDNSRejectInternalAddresses`) and bridge mode
  (`UseBridges` + `ClientTransportPlugin obfs4 exec …/lyrebird`). No obsolete
  options were reported, so 16.0 does not invalidate any stored bridge set.
- Bridge transports still shipped by the bundle: `lyrebird` (obfs4,
  webtunnel, meek_lite) and `conjure-client` — all four transports remain
  available.

## 2.2.2 — Stable

Security release for the bundled Tor runtime. No source changes: every line
below is a version bump and its verification, so the 2.2.0/2.2.1 behaviour
guarantees are untouched.

### Updated dependencies

- **Tor runtime moved to Expert Bundle 15.0.26:** Tor daemon 0.4.9.13 →
  **0.4.9.14**. This is not a routine bump — the 0.4.9.14 ChangeLog opens with
  "Another week, another security release... We strongly recommend upgrading as
  soon as possible" and carries **TROVE-2026-067** (the `MiddleOnly` flag was
  ignored on non-authority relays, so a client could use a MiddleOnly relay for
  a role it was not meant to hold in onion-service circuits) and
  **TROVE-2026-062** (a router descriptor was treated as unexpired even after
  its family certificate had expired), plus a conflux/LINK bug that could
  trigger a fatal assertion on relays. Both Troves affect onion-service paths,
  which is precisely what NiOn is built to use.
- **Correction to 2.2.1's note:** that entry said 15.0.24 was the newest release
  and that there was no 15.0.25. Both statements were true when written; they
  are not true now. 15.0.25 and 15.0.26 have since been published, and
  15.0.24 has been removed from `dist.torproject.org` (HTTP 404). It remains
  available from `archive.torproject.org`, which is the host
  `fetch-tor-runtime.sh` actually uses, so a clean clone can still fetch 15.0.24
  if a checkout pins it. Do not "fix" that script by pointing it at `dist`.
- **Deliberately not bumped:** GTK, GLib and WebKitGTK. None of them is pinned by
  this repository — the release AppImage is built inside the pinned
  `ubuntu:24.04` container and takes those libraries from there, so their
  versions are an artifact of the build image, not of a manifest value.
  `GTK_TESTED_VERSION` / `GLIB_TESTED_VERSION` / `WEBKITGTK_TESTED_VERSION` are
  records of what the current release was verified against, not requests.
  Raising WebKitGTK to 2.54 would mean moving the build image and re-checking
  both the glibc floor promise and the 4 GB memory target first.

### Verification

- Expert Bundle 15.0.26 fetched through `scripts/fetch-tor-runtime.sh`, which
  reported a **Good signature** from `Tor Browser Developers (signing key)`
  (primary fingerprint `EF6E286DDA85EA2A4BA7DE684E2C6E8793298290`, matching
  `TOR_SIGNING_FINGERPRINT`), sha256
  `19cf18726eecb362e0f21d27afa9ea9efe5da928bfdfbb1ceb5fe54519e87f4a`, and a
  bundled daemon reporting `Tor version 0.4.9.14`.
- The bundled 0.4.9.14 was also run directly, outside NiOn, before this release:
  it bootstrapped to 100%, `check.torproject.org` returned
  `{"IsTor":true,"IP":"192.42.116.94"}`, a clearnet page loaded with HTTP 200,
  and a Tor v3 onion service loaded with HTTP 200. No warnings were logged.
- Bundle layout is unchanged (flat: `data/ debug/ docs/ tor/
  pluggable_transports/`), so `TOR_RUNTIME_LAYOUT` stays at 2.

### Upgrade note: stale Tor cache can trip the bootstrap timeout

Measured while testing this release's AppImage on the build machine, and worth
knowing before reporting a hang:

| Tor `DataDirectory` | time from 0% to 100% |
|---|---|
| fresh (empty) | **47 s** |
| a copy of an 18-day-old profile | **200 s** |

The old profile carried an unused `cached-microdescs` file of 22 MB dated nine
days earlier plus a 20 MB `.new` from an interrupted run. NiOn's fail-closed
bootstrap guard gives Tor **120 seconds** and then stops it, so an installation
with a cache in that state can hit the timeout even though nothing is wrong
with Tor itself. Deleting `cached-microdescs`, `cached-microdescs.new` and
`cached-microdesc-consensus` from the Tor data directory clears it — those are
download caches, not user data: cookies, logins, bookmarks and per-site rules
live elsewhere in the profile and are untouched. Tor re-fetches them on the next
start. This is a pre-existing condition, not a change in 2.2.2; the timeout
value is deliberately left alone because it is a fail-closed guard.

## 2.2.1 — Stable

Dependency refresh only. No source changes: every line below is a version bump
and its verification, so the 2.2.0 behaviour guarantees are untouched.

### Updated dependencies

- **Tor runtime moved to the current Tor Browser release:** Expert Bundle 15.0.23 → **15.0.24**, Tor daemon 0.4.9.12 → **0.4.9.13**. Checked against `dist.torproject.org` (15.0.24 is the newest release; there is no 15.0.25) and fetched with the usual GPG verification against the pinned signing key. Tor 0.4.9.14 exists as a standalone daemon release but is not what the bundle ships, and the manifest must describe the bundle — `fetch-tor-runtime.sh` refuses to proceed unless the bundled `tor --version` matches, so the pair cannot silently drift.
- **Deliberately not bumped:** GTK, GLib and WebKitGTK. None of them is pinned by this repository — the release AppImage is built inside the pinned `ubuntu:24.04` container and takes those libraries from there, so their versions are an artifact of the build image, not of a manifest value. `GTK_TESTED_VERSION` / `GLIB_TESTED_VERSION` / `WEBKITGTK_TESTED_VERSION` are records of what the current release was verified against, not requests. Raising WebKitGTK to 2.54 would mean moving the build image and re-checking both the glibc floor promise and the 4 GB memory target first.

### Verification

- `scripts/fetch-tor-runtime.sh` fetched Expert Bundle 15.0.24, verified its signature, and reported the bundled daemon as `Tor version 0.4.9.13`.

## 2.2.0 — Stable

### Censorship circumvention (bridges)

- **Bridges / pluggable transports:** a new **Bridges (Censorship Circumvention)…** dialog (menu ☰) reaches the Tor network through bridges — unlisted relays that disguise Tor traffic — for networks where Tor is blocked outright. NiOn bundles the pluggable transports already; this release adds the configuration on top.
- **Every transport the verified bundle ships:** `obfs4`, `webtunnel` and `meek_lite` (via `lyrebird`) plus `conjure` (via `conjure-client`). The dialog lists which ones the running build actually provides.
- **Fail-closed:** with bridge mode enabled, an empty list, a malformed line, or a missing transport makes NiOn refuse to start Tor altogether. It never silently falls back to a bridge-less Tor connection — the exact outcome a user in a censored network is trying to avoid.
- **Validated bridge lines:** a line must name a bundled transport and is rejected outright if it contains control characters or torrc keywords, so a stored line cannot inject an extra Tor directive into NiOn's torrc.
- **No new attack surface:** bridges are pure torrc; NiOn still opens no Tor control port.
- **Routing change, not identity change:** applying a new bridge set restarts Tor through the normal fail-closed path while keeping cookies, logins and per-site rules — unlike **New Identity**, which is deliberately still available next to it.
- Bridge settings persist in `bridges.ini` (0600, size- and entry-capped, corrupt state quarantined and never partially applied); Private Windows inherit them and never write them.

### Release engineering

- **Supported C library floor is now enforced, not just documented:** `scripts/check-glibc-floor.sh` reads the required `GLIBC_*` symbol versions out of every ELF in the AppDir and in the finished AppImage, and fails the build when the requirement exceeds `release/manifest/GLIBC_FLOOR` (2.39). This turns the 2.1.0 `GLIBC_2.43 not found` loader failure into a build-time error.
- **The AppImage explains itself instead of dumping loader errors:** `AppRun` records the required glibc in `usr/lib/nion/GLIBC-REQUIRED` and, on an older system, prints the two versions plus concrete options instead of one raw loader error per bundled library.
- **Cross-distribution smoke test is now wired in:** `scripts/test-appimage-containers.sh` extracts and starts the AppImage inside the pinned floor image (Ubuntu 24.04), Debian stable and Fedora. It runs from `release-preflight.sh` and, with `NION_REQUIRE_CONTAINER_TEST=1`, from CI where it is mandatory. The check existed since 2.1.0 but was never called — which is why the broken artifact shipped.
- **Pinned container release builds:** `scripts/build-release-container.sh` builds the AppImage inside the pinned release environment (`ubuntu:24.04`), verifies the image's glibc is at or below the floor *before* building, and re-checks the artifact afterwards. Works with rootless `podman` or `docker`.
- **CI verifies its own environment:** the release workflow refuses to run on a runner whose glibc is newer than the supported floor, since that would silently produce an unsupported AppImage.
- **Release baseline now describes reality:** the documented baseline is the pinned build environment — GTK 4.14.5, WebKitGTK 2.52.6, GLib 2.80.0, glibc 2.39 (Ubuntu 24.04 LTS / Linux Mint 22.x) — instead of version numbers that no shipped artifact was ever built against.

### Dependencies

- **Tor runtime updated to the current Tor Browser release:** Expert Bundle 15.0.19 → **15.0.23**, Tor daemon 0.4.9.11 → **0.4.9.12**. Both are downloaded from the Tor Project and verified against the pinned signing key (`EF6E286DDA85EA2A4BA7DE684E2C6E8793298290`) at build time. The bundle still ships `lyrebird` and `conjure-client`, so all four bridge transports remain available.
- The GTK/GLib/WebKitGTK/libsoup versions are unchanged by design: they come from the pinned release environment (GTK 4.14.5, WebKitGTK 2.52.6, GLib 2.80.0) so that the AppImage keeps working on systems at the documented glibc 2.39 floor. Chasing newer upstream GNOME/WebKit releases here would mean dropping the floor.

### Bug fixes and maintenance

- **The repository can be built from a clean clone again.** `.gitignore` ignored all of `/release/`, which swallowed `release/manifest/` — the files `meson.build` and every script read their version from. A fresh clone could not configure, fetch Tor, or produce a source archive. The rule now ignores only the generated archives.
- **Corrupt configuration no longer reaches Tor:** a bridge file that fails validation is quarantined and bridge mode falls back to disabled-with-no-bridges rather than starting with a partial set.
- Removed the obsolete `WarnUnsafeSocks 1` option from the generated torrc **and** from `scripts/diagnose-tor.sh`; Tor 0.4.9 reports it as obsolete and skips it, so it only added log noise. `SafeSocks` — the actual protection — remains.
- Replaced the deprecated `gtk_css_provider_load_from_data()` with `gtk_css_provider_load_from_string()` where GTK ≥ 4.12 provides it, keeping the GTK 4.10 compatibility path.
- Stopped calling the deprecated, no-op `webkit_settings_set_enable_hyperlink_auditing()`, which produced a warning on every tab in WebKitGTK ≥ 2.52; the call is kept for older WebKit where it still honours the setting.
- The About dialog now reports bridge mode, the C library floor, and the dependency baseline.
- The 2.1.0 feature regression suites no longer pin the release version, so a version bump cannot silently retire them; release-specific metadata assertions live in `test-hardening-stage3-<version>.sh`.
- Added `scripts/test-bridges-stage1.sh` and `scripts/test-hardening-stage3-2.2.0.sh`. The bridge suite drives the real validator and torrc builder through a new in-binary self-check (`NION_BRIDGE_SELFCHECK=1`) instead of grepping for them, and asserts behaviourally that the generated torrc contains no control-port or injected SOCKS directive.

# Changelog

## 2.1.0 — Stable

### Privacy & anonymity

- **Tor New Identity (circuit rotation + clean slate):** a single action (menu ☰ → New Identity, `Ctrl+Shift+U`, or the Start Page button) stops the bundled Tor, rotates its guard state aside for fresh circuits, wipes every per-site behavioral rule (zoom, JavaScript overrides, content-blocking exceptions, autoplay allowances) and all temporary permissions across the normal window and every open Private Window, asynchronously purges cookies/storage/caches through WebKit's data manager (gated so the new circuit never sees stale site data), then restarts Tor through the fail-closed path — every window rides `connecting → bootstrapping → ● TOR CONNECTED`. Deliberately adds no Tor control-port surface.
- **Strict HTTPS:** clearnet `http://` navigation is auto-upgraded to its `https://` twin before anything loads. Only when a site genuinely has no HTTPS or serves an invalid certificate does NiOn refuse the silent downgrade and surface an explicit plain-HTTP warning (per-tab, per-origin temporary allowance preserved). `.onion` services are never upgraded — plain HTTP by design, end-to-end inside Tor.
- **Onion-Location memory:** a freshly advertised Onion-Location is remembered per clearnet site (`preferred-onion.ini`, 0600, size/entry-capped, quarantine-on-corruption), so repeat visits can open the `.onion` twin in a new tab with one click even when the page stops advertising. Forget Site and New Identity clean-slate both drop the mapping.
- **Privacy Dashboard Start Page:** the internal home page now mirrors live state — Tor connection status, current Security Level, active tab count, and a live "Discarded" count — and carries a user-gesture-gated **↻ New Identity** button (`nion://new-identity`).

### Memory & performance (4 GB friendly)

- **Background Tab Discard (auto-suspend):** a background tab idle past 5 minutes is softly unloaded — its heavy page is released from the shared WebKit web process by swapping to a tiny internal "💤 Suspended" document while the lightweight tab shell, strip entry, title, pinned and mute state survive. Clicking the tab (or switching to it) revives it through the normal Tor-gated loader. A 💤 chip marks suspended tabs, the 15-second sweep only ever touches non-current / non-pinned / non-audio / real-URI tabs, and session restore persists the *real* URI (never the placeholder). Verified safe against WebKitGTK's shared-process model: tabs share one WebProcess, so discard unloads rather than killing (a kill would take sibling tabs down).
- **Always-on memory-pressure shedding:** native `WebKitMemoryPressureSettings` are installed before the first network session — a 1.5 GB working-set cap with 0.33/0.50 release thresholds, kill disabled, and a 2-second poll (WebKit's default is 30 s) so memory freed by a discard returns to the OS within seconds. No Preferences toggle: every NiOn user gets the optimized lightweight experience by default.

### Hardening

- HTTPS-first and escape-guard invariants preserved through all of the above; `.onion` and Tor-internal HTTP are excluded from strict-HTTPS upgrade; double failure-callbacks (TLS + load-failed) are suppressed so the plain-HTTP refusal appears exactly once.

## 2.0.0 — Stable

### Modular architecture

- Completed the decomposition of the former single-file `src/main.c` (~10.8k lines, then the whole of `src/`) into focused modules, each with a matching `.h` interface and a one-directional dependency policy.
- `src/types.h` — shared types/constants; `src/util.c` — pure helpers; `src/navigation.c` — URI/protocol predicates.
- `src/per-site.c`, `src/permission.c`, `src/privacy.c`, `src/content-filter.c` — leaf site/permission/privacy/content-filter state.
- `src/tor-core.c`, `src/network.c` — bundled-Tor subprocess lifecycle, dead-SOCKS fail-closed routing, and download wiring; decoupled from the UI through a `NionTorCallbacks` status/error/progress surface.
- `src/session.c`, `src/tabs.c`, `src/webview.c`, `src/bookmarks.c`, `src/downloads.c`, `src/settings.c`, `src/site-data.c` — session/tabs/webview/bookmarks/downloads/preferences/site-data feature domains.
- `src/app.c` — application lifecycle (dirs, sandbox, Tor-state coordination, close/shutdown, private windows); UI touchpoints injected via `NionAppLifecycleCallbacks`.
- `src/ui.c` — core chrome (toolbar/window builder, remaining actions, dialogs, find/zoom/print, status/title/progress/control synchronizers); main.c tab/status/action-table implementations injected via `NionUiCallbacks`.
- `src/main.c` is now the coordinator core (~600 lines): entry point, `on_activate` callback registration, GAction table, webview-creation hub, and security glue (content filter / onion-location / fail-closed policy).
- Kept the security invariants intact through the refactor: fail-closed Tor routing, Private Window isolation, all-permissions-denied baseline, URI protocol boundary, and local-network lock-down are unchanged and still covered by the static/runtime suites.
- Centralized static test greps on `src/*` (recursive over `.c`/`.h`) so the suite stays meaningful after extraction; every code-location guardrail is green.
- Retired the "god file"; see `docs/split-main-c-plan.md` for the full module map and extraction record.

# 1.8.0 — Stable

This release focuses on vital memory safety improvements, stability fixes, and Tor process lifecycle enhancements.

## Bug Fixes & Improvements
* **WebKit Context Memory Safety:** Fixed potential fatal crashes (Segmentation Faults) and internal WebKit status corruption by removing manual destruction on the default WebKit context during application teardown.
* **Compilation Error Fix:** Resolved build errors (`expected 'gpointer' but argument is of type 'int'`) caused by type mismatches inside `g_clear_object` macros.
* **Tor Process Lifecycle:** Refactored background Tor process cleanup to ensure `SIGTERM` signals are properly delivered and memory objects are safely unreferenced, preventing GLib dangling pointers.
* **Code Refactoring:** Streamlined `nion_free_private_app_idle` cleanup routines to strictly adhere to GObject memory management best practices.

## 1.7.0 — Stable

- Finalized **Security Levels & Escape Guards** after the Stage 1/2 runtime validation cycle.
- Kept minimum API requirements at GTK 4.10 and WebKitGTK 2.40 instead of unnecessarily raising distro compatibility requirements.
- Added centralized stable dependency-baseline metadata for GTK 4.22.4, WebKitGTK 2.52.5, and GLib 2.88.2; About and AppImage `BUILD-INFO` expose baseline/actual runtime provenance separately.
- Final release guidance prefers stable GTK/GLib branches over GTK 4.23.x / GLib 2.89.x development branches.
- Added a final 1.7.0 hardening regression guard and integrated it into release preflight.
- Completed final audit of Security Levels, external-protocol escape boundary, popup/new-window user-gesture enforcement, normal/private persistence, Tor fail-closed behavior, content/tracking protection, crash recovery, Site Information sizing, and manifest/source-archive integrity.

- Added **External Protocol Guard**: HTTP/HTTPS stay inside NiOn; selected non-web schemes require a direct user gesture plus an explicit Cancel/Open Anyway warning before the desktop handler can run.
- Kept `file:`, `javascript:`, `data:`, `blob:`, `about:`, and `nion:` out of desktop delegation.
- External-protocol requests without a user gesture are blocked at WebKit policy level, and the confirmation explicitly states that external applications are outside NiOn's Tor guarantee.
- Added popup/new-window defense in depth: `NEW_WINDOW_ACTION` and the WebView `create` callback both require `webkit_navigation_action_is_user_gesture()`, while user-clicked `target=_blank` continues to open in a related NiOn tab.
- Kept automatic JavaScript window opening disabled at every Security Level.
- Added Stage 2 static regression coverage and release-preflight integration.
- Added global **Security Levels**: Standard, Safer, and Safest.
- Standard preserves NiOn 1.6.0's existing privacy baseline; levels only tighten settings and never re-enable WebRTC, WebGL, WebAudio, JavaScript clipboard access, or automatic JavaScript popups.
- Safer disables page-controlled fullscreen and blocks all autoplay by default while keeping JavaScript and permission-gated MediaStream available.
- Safest additionally disables JavaScript and MediaStream by default.
- Expanded per-site JavaScript persistence to support explicit enable exceptions required by Safest while remaining backward-compatible with format-1 disabled-site rules.
- Security Level is persisted in Preferences, inherited by Private Windows, shown in Site Information/Privacy Audit, and applied to all open tabs when changed.
- Changing level revokes temporary permissions, stops camera/microphone capture, reloads active website tabs, and keeps Tor/fail-closed routing unchanged.

## 1.6.0 — 2026-07-27

### Reliability & Site Privacy

- Added per-tab WebKit web-process crash recovery using `WebKitWebView::web-process-terminated`. A terminated/crashed WebProcess no longer has to take the NiOn UI down with it: the affected tab shows a local recovery page, preserves the original URL, distinguishes memory-limit termination, and can recreate the page through the normal Tor-gated navigation path. Synthetic crash-page WebKit session state is never persisted; normal session recovery keeps the original URL instead.
- Added **Forget This Site…** as a deliberate superset of the existing **Clear Data for This Site…** operation. It removes targeted WebKit website data plus saved site zoom, JavaScript override, content-blocking exception, autoplay exception, temporary permission grants/capture, and matching temporary HTTP allowance. Bookmarks, download history, and downloaded files are intentionally preserved.
- Added **Forget This Site…** to both the main menu and Site Information.
- Kept the 1.5.0 Site Information transient-window width/scroll fixes and bounded long-URL wrapping.
- Added 1.6.0 regression guards for WebProcess recovery and per-site forgetting, re-ran historical feature regressions, and promoted 1.6.0 metadata to Stable.

## 1.5.0 — 2026-07-26

### Lightweight Content Blocking

- Added a deliberately small bundled JSON ruleset for common third-party advertising/tracking endpoints. Rules are compiled and enforced by WebKit's native `WebKitUserContentFilterStore` / `WebKitUserContentManager` pipeline; NiOn does not add an extension engine, daemon, or background list updater.
- Blocking is on by default for normal web pages and intentionally excludes top-level document blocking to reduce breakage.
- Added a **Content blocking** switch and status row to Site Information. Normal per-site disable exceptions persist in bounded atomic `~/.config/nion/content-blocking.ini`; Private Window exceptions remain memory-only.
- Added content-blocking exception clearing to Browsing Data for both normal and private contexts.
- Gave each WebView its own `WebKitUserContentManager` so per-tab/site filter state remains isolated while popup/new-window WebViews still use WebKitGTK 6 `related-view` and inherit the opener's Tor-backed network session.
- Embedded the ruleset in the NiOn GResource and added a dedicated Stage 1 regression test plus release-preflight coverage.

### Tracking & Media Protection

- Enabled WebKit Intelligent Tracking Prevention (ITP) by default on NiOn network sessions. The existing strict third-party-cookie option remains available as an explicit alternative and disables ITP to avoid WebKit's documented policy supersession.
- Added native WebKit autoplay protection using `WebKitWebsitePolicies`: audible autoplay is blocked by default while muted autoplay is allowed.
- Added a per-site **Allow autoplay with sound** control. Normal exceptions persist in bounded/atomic `~/.config/nion/autoplay.ini`; Private Window exceptions are memory-only.
- Applied autoplay policy at WebKit navigation-policy acceptance time with `webkit_policy_decision_use_with_policies()` and added autoplay-exception clearing to Browsing Data.

### Site Information reliability

- Replaced the Site Information `GtkMenuButton`/`GtkPopover` overlay entirely with a plain toolbar `GtkButton` that opens a transient Site Information window. This avoids popover-over-WebKit compositing, which continued to flicker on the tested lightweight X11 desktop even after earlier child/refresh fixes. The final 1.5.0 window is compact, resizable, and vertically scrollable so it remains usable on small displays.
- The transient window keeps the existing TLS/Tor/mixed-content/permission/JavaScript/content-blocking information and now also reports tracking-protection and autoplay state.

### Final hardening & release

- Added a bounded `GtkScrolledWindow` to Site Information so its growing security/privacy controls cannot force the transient window off-screen.
- Re-audited content filtering, ITP/strict-cookie mode, autoplay policy, JavaScript/permission controls, normal/private state separation, Tor fail-closed handling, popup/context-menu paths, recovery/data controls, and centralized release metadata.
- Promoted 1.5.0 release metadata to Stable. Feature development is paused after 1.5.0; subsequent work is maintenance and bug fixes unless the roadmap is explicitly reopened.

## 1.4.0 — 2026-07-26

### Site Controls

- Upgraded the existing deny-all permission handler into an explicit privacy-first gate for camera, microphone, geolocation, and notifications. Supported permissions remain blocked by default and can be allowed temporarily per origin for the lifetime of the current NiOn window; grants are never written to disk.
- Kept WebRTC peer connections disabled while allowing MediaStream permission requests to reach NiOn's camera/microphone gate. Screen/display capture and unscoped permission classes remain blocked.
- Added per-site JavaScript enable/disable controls to Site Information. Normal rules persist in bounded `~/.config/nion/site-javascript.ini`; Private Window rules are memory-only and never read the normal rule store.
- Added Site Information permission status rows and a reset action that revokes temporary grants and stops matching camera/microphone capture.
- Permission grants are revalidated against the requesting origin and Tor-ready state before approval; Tor failure revokes temporary grants and stops active capture.

### Recovery & Data Controls

- Added explicit unclean-shutdown recovery with **Restore Tabs** and **Start Fresh** choices. Unclean sessions are never auto-navigated before the user decides.
- Unclean recovery deliberately skips opaque WebKit session-state blobs and rebuilds from bounded URL/tab metadata first, reducing startup crash-loop risk while retaining malformed/oversized session quarantine.
- Upgraded the former all-or-nothing global clear into **Browsing Data…**, with selective clearing for cookies/site storage, Web cache, saved zoom, per-site JavaScript rules, and temporary permissions.
- Kept **Clear Data for This Site…** as the narrower per-site operation and provided equivalent early-clear controls for ephemeral Private Window state.
- Fixed the Site Information popover flashing closed by keeping a stable `GtkImage` child and updating only the image instead of resetting the `GtkMenuButton` child.

### Hardening & reliability

- Fixed Home navigation history: entering NiOn's synthetic Home/New Tab page now retains a strong reference to the active WebKit back/forward item, keeps Back enabled, and returns to that exact page when Back/`Alt+Left` is used.
- Re-audited Tor fail-closed navigation, private-session ephemerality, temporary permissions, per-site JavaScript isolation, crash recovery, data clearing, pinned/session state, downloads, `target=_blank`, and GTK4 context-menu invariants.
- Promoted 1.4.0 release metadata to Stable and added a final hardening/release regression guard.

## 1.3.0 — 2026-07-26

### Tabs & Private Browsing

- Added pinned tabs with a dedicated left-side block, session persistence, bulk-close protection, closed-tab recovery, and a visible `📌` marker.
- Added **New Private Window** (`Ctrl+Shift+P`) backed by a dedicated ephemeral WebKit network session while continuing to use NiOn's shared bundled Tor runtime and fail-closed routing.
- Private Window does not persist cookies/site data, WebKit credentials, tab/session restore, pinned state, per-site zoom, private download history, or private recently-closed tabs after the window closes.
- Bookmarks and the selected search engine remain intentionally global between normal and private windows.
- Added private download handling: history/source URLs stay memory-only, desktop completion notifications are suppressed, active downloads are cancelled on Private Window close/Tor failure, and tracked partial files are cleaned where possible. Completed files intentionally remain on disk.
- Closing an individual private tab requires confirmation; private bulk-close actions use a single confirmation.
- Added runtime verification that the private WebKit session is truly ephemeral and that persistent credential storage is disabled; Private Window creation fails closed if those invariants are not met.
- Expanded **Privacy & Leak Audit** to report private-session persistence boundaries and intentional user-export/global exceptions.

### Runtime fixes

- Fixed `target="_blank"`, `window.open()`, and related new-view handling for WebKitGTK 6 by constructing popup WebViews with the `related-view` property while preserving opener settings/content policies.
- Fixed page-context-menu crashes on WebKitGTK 6 / GTK4 by using the current `context-menu` signal signature without the removed `GdkEvent` parameter.
- Corrected context-menu ownership handling so NiOn does not free WebKit-owned menu lists and manages custom menu-item references safely.
- Added regression checks for related-view handling, context-menu ownership, and the GTK4/WebKitGTK 6 context-menu callback signature.

### Documentation and release cleanup

- Promoted 1.3.0 to Stable release metadata and AppStream `stable` status.
- Reworked `README.md` to focus on NiOn as a product: features, capabilities, privacy model, strengths, limitations, shortcuts, profile behavior, and concise run/build guidance.
- Consolidated AppImage, Tor-runtime, upgrade, repository, and release-process guidance into the remaining core documentation.
- Removed obsolete/duplicative Markdown files and made historical feature tests independent of `ROADMAP.md`.
- Kept the centralized `release/manifest/` as the single source of truth for NiOn/Tor/AppImage release-critical values.

## 1.2.1 — Version & Dependency Manifest

- Added `release/manifest/` as the canonical source for NiOn release version, AppImage architecture, bundled Tor pins, release status, and minimum GTK/WebKitGTK versions.
- Meson now reads the canonical version directly and generates C/About version macros from manifest values.
- Converted AppStream metadata to a build-time template so the current release version/type is manifest-driven.
- AppImage/source archive naming, Tor fetch/repair validation, runtime metadata, and development runtime checks now consume the same manifest.
- GitHub Actions release tags/assets are manifest-driven and reject tag/version mismatches.
- Added `test-manifest-1.2.1.sh` and expanded release preflight to detect release-critical version drift.
- Kept NiOn 1.2.0 Stage 1–6 browser behavior and profile formats unchanged.

## 1.2.0 — Stage 6: Bookmark Search

- Added a native GTK search field to the existing Bookmarks window without changing `bookmarks.ini` or creating a separate index/database.
- Search filters saved bookmarks live by both title and URL.
- Matching is case-insensitive, Unicode-aware for valid UTF-8 text, and supports multiple whitespace-separated terms; every non-empty term must match either the title or URL.
- Added live result-count feedback and a dedicated no-results message while preserving the existing no-bookmarks placeholder.
- Typing while the Bookmarks window is active can feed the search field through GTK search key capture; the temporary query is cleared when the window is closed.
- Open, Rename, Delete, duplicate protection, `Ctrl+D`, and the toolbar bookmark toggle continue to operate on the same bounded local bookmark store.
- No network requests, Tor configuration, session format, cookie state, download history, or site-zoom state are added or changed by bookmark search.

## 1.2.0 — Stage 5: Download Improvements

- Added a compact per-download **⋮** actions menu without widening the existing Downloads row layout.
- Completed files can be opened with the desktop's registered local file handler.
- **Open Containing Folder** launches the local parent directory without sending it through WebKit or Tor.
- **Copy Download Link** copies the original WebKit download request URI to the system clipboard.
- Failed downloads can be retried with a fresh `webkit_web_view_download_uri()` request on the active NiOn WebView, preserving NiOn's Tor-proxied WebKit network session and fail-closed behavior.
- Retry is only offered for genuine **Failed** history entries; user-cancelled downloads are not treated as failures.
- Download history now optionally stores a bounded `source-uri` field so Copy Link and Retry survive a NiOn restart. Existing history without this field remains backward-compatible.
- Source-dependent retry accepts only NiOn-valid HTTP(S) addresses and is blocked while bundled Tor is unavailable.
- No changes to cookie/session persistence, bookmark storage, site zoom, TLS/mixed-content handling, or the saved-tab session format.

## 1.2.0 — Stage 4: Site & Connection Information

- Added a compact site-information button and popover beside the Onion-Location area for normal web pages.
- The popover reports the host, website connection type, bundled-Tor route state, mixed-content state, and complete current address.
- HTTPS pages read WebKit TLS information after navigation commits; certificate verification remains strict and the network session explicitly uses `WEBKIT_TLS_ERRORS_POLICY_FAIL`.
- Tor v3 `.onion` pages are identified separately so a plain-HTTP onion is not falsely labeled as HTTPS.
- Added WebKit `insecure-content-detected` handling for insecure active/run content and insecure displayed content.
- A mixed-content event changes the site-information icon to a warning icon and surfaces a `MIXED CONTENT DETECTED` status for the active tab.
- Mixed-content flags reset on each new navigation and remain per-tab; switching tabs therefore shows the selected page's own state.
- Home/New Tab and internal error pages keep the site-information control disabled.
- No proxy-routing, cookie/session persistence, bookmark, download, or site-zoom format changes in this stage.

## 1.2.0 — Stage 3: Per-Site Zoom Memory

- Page zoom now persists per HTTP(S) hostname and Tor v3 `.onion` hostname across tabs and NiOn restarts.
- HTTP and HTTPS on the same hostname intentionally share one zoom preference; explicit non-default ports remain separate site keys.
- Existing `Ctrl++` / `Ctrl+=`, `Ctrl+-`, and `Ctrl+0` controls remain the UI for zoom.
- `Ctrl+0` returns the active page to 100% and removes its stored site-specific override instead of persisting a redundant default value.
- Stored zoom is applied when navigation commits, so redirects use the destination site's remembered value.
- New Tab/Home and internal error pages always render at 100% and never create a site-zoom record.
- Added bounded, atomic `~/.config/nion/site-zoom.ini` persistence with mode `0600`, a 1 MiB file limit, at most 2048 remembered sites, and quarantine of malformed/oversized state.
- No Tor proxy/fail-closed, cookies, bookmarks, downloads, or session-format changes in this stage.

## 1.2.0 — Stage 2: Page Actions

- Improved WebKit's page context menu without replacing its context-sensitive editing/media actions.
- Relabeled WebKit's new-window link/image actions as **Open Link in New Tab** and **Open Image in New Tab**; they continue through NiOn's existing `WebView::create` handler, so new content stays inside NiOn.
- Relabeled the WebKit image download action as **Save Image**; downloads continue through NiOn's Tor-proxied WebKit download pipeline and Downloads history.
- Kept WebKit's native Copy Link Address, Copy Selection, editing, spelling, and media context actions intact.
- Added **Print / Save as PDF…** to the page context menu and hamburger menu.
- Added `Ctrl+P` for printing the active page with `WebKitPrintOperation`. The system print dialog can use the platform's Print to File/PDF option where available.
- New Tab remains intentionally non-printable.
- No Tor, cookie, session, bookmark, or profile-format changes in this stage.

## 1.2.0 — Stage 1: Tab Recovery & Tab Context Menu

- Added `Ctrl+Shift+T` to reopen recently closed web tabs.
- Kept a bounded in-memory stack of the 10 most recently closed reopenable HTTP(S) tabs; blank/New Tab pages are not recorded.
- Reopened tabs preserve their URL and muted state without pretending to restore the full back/forward history.
- Added a right-click tab context menu with Reload, Duplicate Tab, Mute/Unmute Tab, Close Tab, Close Other Tabs, and Close Tabs to the Right.
- Closing the final tab still keeps NiOn alive by creating a fresh New Tab.
- Bulk tab-close actions feed the same bounded reopen stack, so accidental closes can be recovered in reverse order.
- No Tor/network/profile format changes in this stage.

## 1.1.0 - 2026-07-25

### Stable

- Added HTTPS-First handling for clearnet with an explicit warning before plain-HTTP clearnet navigation.
- Added simple persistent local bookmarks plus an address-bar bookmark toggle and `Ctrl+D`.
- Added per-site browsing-data clearing without intentionally clearing unrelated sites.
- Added per-tab audio playback indication and mute/unmute.
- Kept the 1.0.0 profile layout and AppImage upgrade path compatible.
- Updated AppImage/release packaging metadata and GitHub Actions for the 1.1.0 release.

## 1.1.0 — Stage 4: Tab Audio Indicator & Mute

- Added a compact per-tab audio button driven by WebKit's `is-playing-audio` property.
- Clicking the audio button toggles only that tab's `is-muted` state.
- The button icon changes between speaker and muted states and exposes matching tooltips.
- Saved per-tab mute state in `session.ini` so restored tabs keep their intended mute state without affecting other tabs.
- Removed the redundant **Bookmark This Page** item from the hamburger menu; the toolbar bookmark button and `Ctrl+D` remain available.
- Completed the four planned NiOn 1.1.0 stages.

## 1.1.0 — Stage 3: Clear Data for This Site + Bookmark Toolbar

- Added a bookmark icon button immediately beside the address bar and before the hamburger menu.
- The bookmark icon automatically follows the active tab/URL and switches between unbookmarked and bookmarked states.
- Clicking the bookmark icon toggles the current URL in `bookmarks.ini`.
- Blank/New Tab and internal error pages remain non-bookmarkable and keep the toolbar bookmark button disabled.
- Bookmark state is refreshed on tab switches, URI changes, bookmark additions, and bookmark deletion.
- Added **Clear Data for This Site…** with a confirmation dialog for the active HTTP(S) host.
- Site-specific clearing uses WebKit website-data fetch/remove APIs rather than clearing the whole profile.
- Matching records include the current host and a parent-domain record when WebKit groups a subdomain under that domain; unrelated/third-party records are not deliberately selected.
- Successful site-data clearing reloads the active page without cache so cookie/storage changes become visible immediately.
- Kept the existing global **Clear Browsing Data…** action unchanged.

## 1.1.0 — Stage 2: Simple Bookmarks

- Added `Ctrl+D` to bookmark the current clearnet or `.onion` page.
- Added **Bookmark This Page** and **Bookmarks** entries to the NiOn menu.
- Added a local Bookmarks window with Open, Rename, and Delete actions.
- Bookmarks persist in `~/.local/share/nion/bookmarks.ini`.
- Duplicate URLs are ignored instead of creating repeated entries.
- Added bounded bookmark profile loading and quarantine for oversized/malformed bookmark files.
- Kept bookmarks deliberately local and flat: no folders, tags, accounts, sync, or cloud services.

## 1.1.0 - Unreleased

### Stage 1 — HTTPS-First for clearnet

- Clearnet addresses without an explicit scheme continue to resolve to HTTPS first.
- Added an interstitial warning before top-level plain-HTTP clearnet navigation is allowed.
- The warning explains that Tor still carries traffic to an exit relay, while plain HTTP does not provide HTTPS protection between the exit relay and the clearnet website.
- `http://` Tor v3 `.onion` addresses remain allowed without the clearnet HTTP warning.
- Choosing **Continue** allows plain HTTP for that clearnet origin in the current tab until the tab commits to a non-HTTP page; this avoids repeated prompts for same-site links, reloads, and form submissions.
- Choosing **Cancel** leaves the current page in place and does not issue the blocked HTTP navigation.
- No profile-format change. Cookies, saved sessions, downloads history, and 1.0.0 profiles remain compatible.

## 1.0.0 - 2026-07-25

### Stable

- Promoted the feature-frozen 0.11.0 release-candidate code line to NiOn 1.0.0 Stable without introducing a new browser feature family.
- Finalized release metadata, desktop integration, AppStream information, icon packaging, and version strings for 1.0.0.
- Added GPL-3.0-or-later licensing for NiOn source code plus third-party runtime notices.
- Added a release-quality `.gitignore` so build output, AppImage artifacts, downloaded Tor runtime files, tools, crash files, and editor state do not pollute the repository.
- Reworked the README for the public repository and added `BUILDING.md`, `UPGRADING.md`, `SECURITY.md`, `GITHUB_RELEASE.md`, and repository metadata suggestions.
- Renamed the RC preflight/test documentation to stable release validation and retained the fail-closed/profile recovery test suite.
- AppImage builds now include NiOn license/notices in the AppDir and run metadata validation when the relevant host tools are available.
- Added a GitHub Actions release workflow for tag-driven x86_64 AppImage builds and GitHub Release asset upload.
- Documented the stable profile path and 0.11.0 → 1.0.0 upgrade behavior. No profile-format bump is introduced by 1.0.0.

## 0.11.0 - 2026-07-25

### Release Candidate

- Feature freeze: no new browser feature family was introduced.
- Strengthened fail-closed behavior after Tor failure by moving WebKit to a dead loopback SOCKS endpoint and rejecting new HTTP/HTTPS navigation in policy code while Tor is offline.
- Added bounded/corruption-aware loading for preferences, saved sessions, and download history. Malformed or oversized NiOn-owned profile files are quarantined with `.corrupt-...` suffixes instead of being retried forever.
- Added a SQLite-header sanity check for the persistent cookie database before WebKit opens it; obviously invalid cookie DB/WAL/SHM files are quarantined.
- Bounded opaque WebKit tab-session snapshots and total session-state budget while preserving URL fallback recovery.
- Capped persistent download history to the newest 500 finished/failed/cancelled records.
- Increased session-save debounce from 250 ms to 750 ms to reduce repeated session serialization during busy tab activity.
- Normalized NiOn data/config/cache/Tor directories to mode `0700` where possible.
- Refined Tor corruption detection so ordinary mentions of cached consensus/microdescriptor files no longer count as corruption without a damage/parse/read failure indicator.
- Tor state recovery now reports a hard failure when its quarantine directory cannot be created.
- AppImage packaging removes Tor Expert Bundle debug-symbol directories from the production AppDir and uses safer temporary files in diagnostics.
- Removed the desktop file's unimplemented `%u`/HTTP(S) handler advertisement; internal About links continue opening inside NiOn.
- Added `rc-preflight.sh`, `test-profile-recovery.sh`, `test-fail-closed.sh`, and `RC_TESTING.md`.

## 0.10.0 Hotfix 1 - 2026-07-25

- Fixed a C17 compile failure in Find in Page by forward-declaring the `found-text` and `failed-to-find-text` callbacks before `nion_new_tab()` connects them.
- No behavior or profile-format changes.

## 0.10.0 - 2026-07-25

### Browsing Essentials

- Removed the unreliable Tor Circuit viewer and removed its private Tor ControlPort configuration. NiOn now reserves only its SOCKS listener.
- Added Find in Page with `Ctrl+F`, live searching, match count, next/previous controls, Enter/Shift+Enter navigation and Escape to close.
- Added per-tab page zoom with `Ctrl++`, `Ctrl+-`, `Ctrl+0` and Zoom controls in the hamburger menu.
- Added hard reload / cache-bypass with `Ctrl+Shift+R`.
- Added `F11` fullscreen mode; browser chrome is hidden while the window is actually fullscreen and restored on exit.
- Added a persistent default search-engine preference with DuckDuckGo, Brave Search and Startpage choices.
- Kept the 0.9.0 AppImage packaging baseline and internal About repository-link handling.

## 0.9.0 - 2026-07-25

### AppImage Engineering

- Replaced the thin/developer AppImage builder with a final AppDir-oriented packaging pipeline.
- Bundles the NiOn executable and the verified Tor Expert Bundle runtime.
- Explicitly discovers and bundles WebKitGTK 6 WebKitWebProcess/WebKitNetworkProcess and WebKitGPUProcess when present.
- Added recursive ELF dependency deployment while deliberately leaving glibc and host graphics-driver libraries to the target system.
- Added GIO runtime module deployment for TLS/proxy backends where available.
- Added a small WebKit subprocess spawn-path shim for distro builds with compile-time absolute helper paths.
- Keeps WebKitGTK 6's mandatory WebProcess sandbox enabled and exposes the read-only AppImage mount to that sandbox before any WebProcess is created.
- Added final AppRun environment setup, root desktop/icon links, AppStream metadata and package build provenance.
- Added AppImage diagnostics, profile-path replacement checks and optional container loader smoke tests.
- Repository links in About NiOn now open inside NiOn rather than the operating system's default browser.

## 0.8.0 - 2026-07-25

### Browser UX & Tor Integration

- Added Onion-Location discovery from the standardized HTTP response header and equivalent HTML `meta http-equiv="onion-location"` declaration.
- Onion-Location is accepted only from HTTPS clearnet pages and must point to a valid HTTP/HTTPS Tor v3 `.onion` URL.
- Added an address-bar Onion badge; clicking it opens the advertised onion site in a new tab.
- Added a Tor Circuit viewer backed by NiOn's private loopback ControlPort with cookie authentication.
- Circuit snapshots show Guard / Middle / Exit roles for clearnet, and Guard / Middle / Rendezvous for onion circuits when available, plus relay nickname, IP and Tor GeoIP country code.
- Added paired dynamic ControlPort selection (`127.0.0.1:19150-19169`) alongside the SOCKS port range.
- Closing the final tab now creates a clean blank/New Tab page instead of terminating NiOn.
- Added close confirmation when one or more nonblank website tabs remain open. All-blank sessions close directly.
- Expanded About NiOn with author, repository, runtime status and GTK/WebKitGTK/libsoup/GLib versions.
- Added Exit to the hamburger menu.
- Added a dedicated persistent Downloads window with `Ctrl+J`.
- Download history records completed, failed and cancelled downloads across NiOn restarts and supports Clear Downloads.
- Added a Home button next to Reload to return the current tab to NiOn's blank/New Tab page.

## 0.7.0 - 2026-07-24

- UI polish, NiOn icon integration, cleaner toolbar/tab layout, keyboard navigation, improved new-tab page and About dialog.

## 0.6.0 - 2026-07-24

- Bundled Tor Expert Bundle runtime lifecycle.
- Added runtime repair to avoid loading debug-symbol objects as shared libraries.

### 1.3.0 Stage 1 Fix 4
- Fixed the remaining immediate crash when opening a web-page context menu on WebKitGTK 6 / GTK4.
- Corrected the `WebKitWebView::context-menu` callback signature by removing the GTK3-era `GdkEvent` parameter. On WebKitGTK 6 that extra argument shifted `hit_test_result` and `user_data`, allowing an invalid `NionTab` pointer to be dereferenced.
- Added a regression guard for the WebKitGTK 6 signal signature.

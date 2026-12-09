# Spike Report — Per-page resource report

> Date: 2026-11-28 · Environment: WebKitGTK **2.52.6**, GTK 4.14.5, GLib 2.88.2
> Purpose: decide whether NiOn can tell the user what a page actually loaded,
> *before* promising the feature.
> Probe source: `/tmp/spike-resource/probe.c` (throwaway, not committed).

---

## Executive summary

| Question | Answer |
|---|---|
| Can `webkit_web_resource_get_children` give a resource tree? | **NO — not exported** at 2.52.6 |
| Is there another way to learn what a page loaded? | **YES — the `resource-load-started` signal** |
| Does it report the right count? | **YES — 4/4 on a fixture with known subresources** |
| Can it distinguish third-party hosts? | **YES — `127.0.0.1` and `localhost` counted separately** |
| Is MIME type available at signal time? | **NO — the response is not there yet** |

**Verdict: FEASIBLE**, with one design change and two honest limits.

The original plan ("walk the resource tree") is impossible: WebKitGTK 2.52.6
exports only five `webkit_web_resource_*` symbols, and `get_children` is not one
of them:

```
webkit_web_resource_get_data
webkit_web_resource_get_data_finish
webkit_web_resource_get_response
webkit_web_resource_get_type
webkit_web_resource_get_uri
```

The replacement is the `WebKitWebView::resource-load-started` signal, which *is*
registered on this build (`g_signal_lookup(...) != 0`), even though no C symbol
named `resource_load` exists — which is why `nm` alone gave the wrong answer and
a running probe was needed.

## 1. Probe results

### Fixture with a known answer

`page.html` + `style.css` + `pic.png` + `second.png` — exactly four resources.

```
SIGNAL resource-load-started: ADA
LOADING file:///tmp/spike-resource/site/page.html
RESOURCE 1: uri=.../page.html
RESOURCE 2: uri=.../style.css
RESOURCE 3: uri=.../pic.png
RESOURCE 4: uri=.../second.png
LOAD FINISHED: resources=4
```

4 of 4, in the order a browser would fetch them. Not a subset, not a guess.

### Third-party detection

A page loading from `file://` plus `http://127.0.0.1:8811` plus
`http://localhost:8811`:

```
HOST 127.0.0.1 x1
HOST localhost x1
HOST  x2          <- the file:// ones, no host
resources=4
```

Two different host strings reported separately, which is what a first-party /
third-party split needs.

## 2. Limits, stated rather than discovered later

1. **MIME type is not available at signal time.** `webkit_web_resource_get_response`
   returns NULL when the signal fires (every line above says
   `mime=(no response yet)`). A report must therefore be built from the URI and
   its host, and must not claim a content type it never saw.
2. **Only what WebKit actually requested is counted.** A resource served from
   cache without a network request may not appear. The count is "resources WebKit
   asked for in this load", not "bytes on the wire" — and the wording must say so.

## 3. Anti-finding: a bug in the probe, not the API

The first probe run segfaulted on its first resource. ASAN pointed at one line:

```
AddressSanitizer: SEGV on unknown address 0x000000000001
  #0 on_resource_load_started probe.c:62
```

Cause: the probe stored `GINT_TO_POINTER(1)` in a hash table and then wrote
`(*n)++`, dereferencing address 0x1. The API was fine; the probe was wrong. Worth
recording because "the API crashes" would have been the wrong conclusion from the
same evidence, and it would have killed a workable feature.

## 4. Decision

Implement with:
- per-tab counters updated from `resource-load-started`;
- first-party = same host as the page, third-party = anything else, both counted;
- wording that names what was measured ("N resources requested, M from other
  hosts") and never claims bytes, MIME types, or blocked counts;
- a reset on each new load, so the number describes *this* page, not the session.

Blocked-request counts remain out of scope, as they always were: the user content
filter API has no hit callback, and reimplementing one means an interceptor.


---

## 5. Update: the feature works in isolation, not yet inside NiOn

Implementation was attempted, then withdrawn. Recording why, because the gap is
the useful part.

**In a standalone probe** the signal reported 4 of 4 resources for
`file:///tmp/.../page.html` (document, CSS, two images) and separated
`127.0.0.1` from `localhost`.

**Inside NiOn** the same fixture reported `total=1 first=0 third=0` — only the
document, and not even classified as first-party.

One real bug was found and fixed along the way: the page host was captured at
`LOAD_STARTED`, where `webkit_web_view_get_uri()` may still hold the previous
URL, so the page's own document was counted as coming from elsewhere. Moving the
host capture to `LOAD_COMMITTED` did not change the outcome, so that was not the
whole story.

Also ruled out by measurement, not assumption: the `http://127.0.0.1` variant
fails because NiOn's strict-HTTPS upgrade sends the request to a server that only
speaks HTTP, so that test was not measuring the feature at all.

What remains unexplained: subresource requests do not reach the handler inside
NiOn the way they do in a bare probe. The difference must be in how NiOn's
WebView is configured (content filter, data saver, security level) or in how
`resource-load-started` behaves once those are attached. Finding it is the next
step, and it needs a bisect of the WebView settings, not more reading.

**Decision:** the code was reverted rather than shipped disabled. A tile that
says "1 resource requested" while a page loaded four would be exactly the kind of
false statement every other part of this project is built to avoid. This
document is kept so the next attempt starts from the evidence instead of the
assumption.

---

## 6. Correction (2026-12-01): the cause was the test, not the WebView

The section above blamed NiOn's WebView configuration for hiding subresource
signals. That was wrong, and the way it was wrong is worth more than the feature.

**What was measured this time.** The real bundled Tor (`runtime/tor/tor`
0.4.9.17) was started through the normal `NION_TOR_BINARY` path, and NiOn loaded
`https://en.wikipedia.org/wiki/Tor` with the counting signal connected. Result:

```
page-resources uri=https://en.wikipedia.org/wiki/Tor summary=27 requests, 2 from 2 other hosts.
```

A second run of the same page reported 30 requests and named
`intake-analytics.wikimedia.org`, `meta.wikimedia.org`,
`thumb.wikimedia.org`. The signal fires inside NiOn exactly as it does in the
bare probe. No WebView setting suppresses it, so the bisect planned above was
never needed.

**Why the earlier run said 1.** Every previous window test used a stand-in Tor
that only printed `Bootstrapped 100% (done): Done` and then slept. NiOn believed
Tor was connected, so the address bar worked and navigation was allowed, but no
request could leave the machine: the connection was refused at the SOCKS port.
The only request that ever existed was the document itself, and it failed. The
number `total=1 first=0` was a truthful count of a page that never loaded. The
feature was declared broken because the test could not load a page.

**The rule this adds to the project.** A zero is only evidence if the thing being
counted had a chance to happen. Before concluding that a signal does not fire,
prove that the conditions for it to fire were met: here, that a page actually
arrived. A stand-in for a network service is fine for testing what NiOn does when
the network is absent, and is actively misleading for testing what NiOn does when
it is present.

**What shipped instead of a bisect.** `src/page-resources.c` counts requests per
host and is GTK-free, so the counting rules are tested headless (46 checks) while
the wiring is checked separately. Two limits are stated in the panel itself
rather than implied: the report counts requests WebKit issued (blocked requests
never reach the signal, so their absence is not observable), and it says nothing
about bytes or content types, because at signal time no response exists.

A real defect was caught by the unit tests during this attempt, in the first
draft of the summary: with the page's own host not yet known, the module reported
every request as coming from "other hosts" (2 requests, 2 from 2 other hosts).
"Other" is a comparison, and there was nothing to compare against. The read is
now neutral — "Not measured yet." — until the host is known, and the
classification is computed when the numbers are read instead of being frozen as
each request arrives, which also fixes the `LOAD_STARTED` ordering problem
recorded above.

> "Not measured yet." until the host is known was later found to be too weak,
> not too strong: `LOAD_FINISHED` also arrives for a navigation that never
> commits (measured 2026-12-09, a load that dies at the SOCKS proxy delivers
> event=3 with an empty address and no `LOAD_COMMITTED` at all), so a neutral
> count was still a count for a page that never existed. Since then the rule is
> the one in `src/page-resources.c`: no page host, no number — see CHANGELOG
> 2.3.16.

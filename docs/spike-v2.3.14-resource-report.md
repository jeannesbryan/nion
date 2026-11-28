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

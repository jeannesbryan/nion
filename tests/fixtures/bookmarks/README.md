# Bookmark fixtures

These files are **not written by hand**. Learned the hard way elsewhere: a fixture
built by the same person who wrote the parser proves only that the two agree, and
a real export indented its lines with four spaces, which the hand-made one did not.

| file | where it came from | why it is here |
|---|---|---|
| `firefox-profile.html` | `StamusNetworks/Clear-NDR-ISO`, `staging/etc/iceweasel/profile/bookmarks.html` — a real Firefox profile file shipped on an ISO | `<DD>` description text, `ID` attributes, H3 folders, nested `<DL>`, two spaces before an attribute |
| `safari-export.html` | `ZigaoWang/zigzag`, `ZigzagTests/Fixtures/safari-bookmarks.html` | real Safari export: `<H3 FOLDED>` attribute without a value, an empty folder name, tab indentation, `<HTML>` wrapper, a file that ends without `</DL>` |
| `chrome-google-export.html` | `stxapps/brace-client`, `designs/file-samples/GoogleBookmarks.html` — a real Chrome/Google export | `&amp;` inside an HREF, percent-encoded UTF-8, Thai titles, `ADD_DATE` on both folders and links |
| `derived/chrome-entities.html` | copied from `chrome-google-export.html`, two titles changed | no real sample in this set had an entity in a *title*, so this one is derived, and says so. Named and numeric references, plus `&quot;` |
| `derived/safari-40-folders.html` | copied from `safari-export.html`, wrapped in 40 nested folders | the folder-depth bound has to be tested, and no real export nests that deep |

Everything else the tests need (a NiOn v1 export, an empty file, a text file that
is not a bookmark file) is produced at test time by the real exporter or by the
test itself, not stored here.

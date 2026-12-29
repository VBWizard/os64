# PAGE_ICON.md: a page's icon

yonder asks for a page's icon as other browsers do, shows it at the left of
the address field, and gives it to a Favorite saved from the page. The request
is the half that matters off the glass: a server that sees a page read in full
and no request for its icon sees something no other browser does.

The Chrome 159 column is 165 rows captured headless over our own pages, the
Firefox 161 paragraph 12. Showing the icon in a task bar or a menu of the
desktop is not this document's.

## 1. What Chrome does, and yonder's answer

"Same" means yonder does what the Chrome column says.

### The request: when, and with what lines

| case | Chrome 159 | yonder |
|---|---|---|
| when it goes | 2 to 4 ms after the window's `load`, never before, however early the link was parsed. A slow picture, script or sheet holds it back with `load` | right after its own `load` has fired. That `load` waits for frames and sheets but not for a picture (DOM_D7.md) or an `async` script still out, so on a page with a slow one of those the icon goes out earlier than Chrome's |
| left before `load` | never asked | same |
| `window.stop()` before `load` | never asked | **not matched**: yonder has no `window.stop`, so the page's script fails there and `load` fires (DEBTS.md) |
| `location.replace` during the parse | only the second page's | same |
| a page in a frame | the root page's alone | same |
| scripts off; a 404 or 500 page; plain text, JSON, XML, SVG, a picture as a page | asked as for any page (`/favicon.ico` when there is no link; an SVG document's own XHTML `link` counts) | same |
| lines | exactly an `img`'s, in an `img`'s order: `Sec-Fetch-Dest: image`, `no-cors`, `Referer`, cookies, the picture `Accept`, three client hints (six when the site asked for more), except the priority: **`u=1, i`** where an `img` has `u=2, i` | same, through the picture's own door; `WAY_DEST_ICON` is a picture in everything but the priority |
| over plain http | the same without `Sec-Fetch-*`, hints and priority | same |
| another site's icon | `cross-site`, `Referer` cut to the origin, no strict or lax cookies | same, the picture's rules |
| `crossorigin`, `referrerpolicy` on the link | **ignored**, both | same |
| the page's `Referrer-Policy`, header or meta | obeyed | same |
| `Set-Cookie` on the answer | kept | same |
| a sandboxed page (CSP `sandbox`) | `cross-site`, no `Referer`, only `SameSite=None` cookies | same, `request_origin` and `request_referrer` say so already |

### Which address

| case | Chrome 159 | yonder |
|---|---|---|
| no usable link | `/favicon.ico` of the page's origin | same |
| `rel` | any `rel` holding the word `icon`, any case: `shortcut icon`, `alternate icon`. Not `shortcut` alone, `apple-touch-icon` (with or without `-precomposed`), `mask-icon`, `fluid-icon`: those leave `/favicon.ico` | same |
| where | links in `head` only; one in `body` is not read, nor when changed later | same |
| empty `href`; `<base>`; `disabled` | not a link; obeyed; ignored | same |
| `media` | one that does not match is left out | same, by the sheet's media judge |
| `type` | an unknown type is still asked for | same |
| several links | see the rule below: often **more than one request** | same |
| a manifest | its request and its own icon are asked for too | **not matched**: yonder reads no manifest (DEBTS.md) |

**The rule for several.** It wants a picture for 16 and for 32 pixels. Each link gets a
number, the mean of its marks for the two:

| the icon's size `c` against the wanted `d` | mark |
|---|---|
| equal | 1 |
| larger, under 128 | .5 + .4 d/c |
| 128 or more | .05 · 128/c |
| 16 wanted as 32 | .6 (measured only as lying between .58 and .70) |
| otherwise smaller | .4 c/d |

A link with several sizes takes its best per wanted size. With no `sizes`, `any`, or a
`sizes` that is not `NxN`, it scores 1. A size that is not square is placed last of the
equal ones; the captures do not fix its mark. Links are tried from the highest mark
down, **the last in the document first among equals**. Each picture that arrives is
marked again by its real size (an SVG counts as exact), the best is kept (a tie keeps
the one already shown), and the walk stops when the next link's mark is not above it.

This reproduces both captured ladders of 34 sizes exactly, in either document order, and
all 13 "got this size, then that link" rows; they are `tools/test_icon_host.c`'s cases.

### The answer

| case | Chrome 159 | yonder |
|---|---|---|
| 404 | nothing shown, **no fall back to `/favicon.ico`**, the next link tried; that address is not asked for again, by any page or Reload, until a hard reload or a restart | same |
| 500, bytes that do not decode, an HTML answer | nothing shown, next link tried; asked for again by the next page | same |
| wrong `Content-Type`, `nosniff`, `Content-Disposition: attachment` | shown: the bytes decide | same |
| a redirect, also to another site | followed; kept under the address first asked for | same |
| `Cross-Origin-Resource-Policy: same-origin` from afar; `require-corp` pages | asked for, not shown | **not matched**: yonder reads neither header for any picture. The request is the same; the icon shows where Chrome's does not. DEBTS.md |
| `http:` icon on an https page | not asked for at all (an `img`'s is asked for over https instead) | same: refused, `prohibits_mixed` |
| CSP `img-src` that forbids it | not asked for; reported twice, before and at `load` | **not matched**: yonder obeys a page's fetch policy for no picture (DEBTS.md) |
| report-only policy | asked for, reported twice | the request is the same, no report; the same row |
| `data:` icon | no request | same |
| `blob:` icon | none; shown | same, through the page's blob store |

### Again

| case | Chrome 159 | yonder |
|---|---|---|
| a second page of the site, a new tab, the same icon | **not asked for**, whatever the first answer's cache lines said (`no-store` too) | same: section 3's table |
| the same in a second yonder window, its own program | (its new tab or window does not ask) | **differs**: that window has a table of its own, so it asks once too, through the page cache |
| the same far icon under another host's page | asked for again, unless the page cache has it fresh | same: the table's key holds the page's origin |
| Back, Forward | not asked for | same, the table has it |
| Reload | asked for again, as an ordinary request: a fresh copy in the page cache answers it, an `ETag` makes it conditional | same |
| hard reload | asked for with `Cache-Control: no-cache` | yonder has no hard reload |
| the link's `href` changed by script after `load` | the new one asked for within 5 ms; two changes in one task ask once, for the last; ten changes 50 ms apart ask ten times | same |
| a link added after `load` | asked for; shown only if better than the one shown | same |
| the link removed | nothing asked for, the picture stays | same |
| `location.hash`, `pushState` | nothing | same |
| after a restart | an icon kept on disk is not asked for; a 404 is | **differs**: the table is memory only (section 3), so an icon is asked for once a run. The page cache on disk (CACHE.md), when it is on, answers one still fresh without a request |

### Pages that are not a site's, and the settings

| case | Chrome 159 | yonder |
|---|---|---|
| a `file:` page with a link | asked for: `cross-site`, no `Referer`, only `SameSite=None` cookies | same |
| a `file:` page without one | nothing; no `/favicon.ico` | same |
| a page from the network whose link names a `file:` | not captured | not read, by the rule for every file a page names (`way_file_refused`), and the page's record says so |
| `about:blank`, also with a link added | nothing | same |
| a `data:` page, with a link or without | nothing | same |
| a `blob:` page | with a link, asked for: `same-origin`, cookies, no `Referer`; without one, nothing | yonder opens no `blob:` address as a page (BLOB_URLS.md) |
| a load that failed | nothing | same: yonder's page about it is its own |
| yonder's own pages (start, Settings, history) | - | nothing asked; the plain `file` picture |
| `document.open` and `write` over a loaded page, a new link in it | the new link was not asked for in 1.8 s and the old picture stayed | same: no new `load` of the navigation, and the links are read at the end of a task only while the document is the one that loaded |
| pictures blocked in the settings | the page's `img` is not asked for, **the icon is** | yonder has no such setting |
| cookies blocked | asked for, without `Cookie` | `cookies = off`: the same, the jar answers as for any request |

**What bounds one request**: the bytes take a picture's cap and deadline; an ICO's or a
raster picture's pixels take libimage's; an SVG icon is drawn at 24 x 24 at most, on the
pool, under the caps every SVG picture has, so a huge or slow one holds one worker and
nothing on the page's thread. Leaving the page cancels it.

**Firefox 161** (headless, over http on localhost) asks, after the page's
pictures, for the link's icon or for `/favicon.ico`, with its own `img` lines except
**`Priority: u=6` where its `img` has `u=4, i`**. So the Firefox preset sends `u=6`; yonder's
own agent does as it does for pictures.

## 2. How it runs

- `apps/yonder/icon.c`, pure: a link's mark, the order of the walk, the mark of a picture
  that came, what to ask for next. No page, no network.
- `apps/yonder/icon_job.c`, on the pool: one address fetched as a picture is
  (`yonder_picture_job_t`), decoded, marked, and drawn at 16 and 24 pixels. The window is
  handed those two and nothing that has to be decoded, scaled or drawn as SVG.
- `apps/yonder/page_icon.inc`, on the window's thread: the page's links, the walk's steps,
  the table, and what the address field shows.
- **After `load`** the links are read again only when `head`'s own children or a `link`'s
  or `base`'s attributes have changed, once at the end of the turn.

**The states of the page's icon**

| state | goes to | on what |
|---|---|---|
| WAITING (before `load`) | CHOOSING | `load` fired |
| | gone, with nothing asked | the page is left |
| CHOOSING | SHOWN | the table has it, or it is a picture in hand and no better link is left |
| | ASKING | a link not known: one job |
| | NONE | no link left and nothing came |
| ASKING | CHOOSING | the job is reaped: a picture, a 404, or a failure |
| | gone, the job cancelled and its product freed | the page is left. `generation` is the page's identity, as a picture's is |
| SHOWN, NONE | CHOOSING | the links changed. The picture shown stays until a better one comes |

One job at a time per page. Links that change while a job is out cancel it and start the
walk over. What a cancelled job would have brought is seen by no one and remembered by
nothing, so a slow icon left behind is asked for again by the site's next page.

**What the page record says** is one line: `icon: shown, 32x32, network, <address>; 2 of 3
asked for; 1 gave nothing, the last: HTTP 500`, the counts being those of the links the
page has now. Its request is in the network record as
`icon`, and its answer's time on the window's thread under `the title and icon`
(YONDER_DIAGNOSTICS.md).

## 3. Where it is kept, and what is decoded

- **A table in the window's memory**, keyed by the page's origin and the icon's address: the
  two small pictures (3.3 KB together), or that there is none (404). 128 entries, the one
  used longest ago leaving first: under half a megabyte of pictures, and the addresses,
  which are short but for a page that means them not to be (8 KB each at most). A failure
  other than a 404 is not kept. A page of an opaque origin keeps nothing.
- **No list of the sites visited goes to `/home`.** The one icon written there is a
  Favorite's own: its 16 pixel picture, in `favorites.html`'s `ICON` attribute as a `data:`
  PNG, where other browsers put it. It is saved while the address in the editor is still
  the page's, and pressing the star again and saving brings a Favorite up to date.
- **Formats**: what `<img>` decodes, ICO among them (`libimage/ico.c`): each size is drawn
  from the smallest picture of an ICO that fills it, else from its largest.

**Where it shows**: at the left of the address field, 16 or 24 pixels as the head buttons'
pictures are, and on a Favorite's button on the bar. The Favorites menu's lists have words
only. When a page has no icon, or it cannot be read, the icon set's picture of a file stands
there, so the address field does not move. While a page has not yet found its own, the icon
of the page before it stays when both are one site's, so it does not blink on the way.

A bar button's picture is decoded on the window's thread when the Favorites are read, so
`yonder_icon_read` takes a PNG of at most 128 by 128 in 64 KB of text, and any other picture
leaves the button the icon set's.

## 4. Cost

On the page's thread: reading `head`'s links once at `load` and after a task that changed
them, submitting a job, and copying 3.3 KB when it is reaped. Drawing copies
at most 24 x 24 pixels when the row is painted for its own reasons. Nothing is allocated
per frame. A page whose site has an icon in the table costs a lookup.

## 5. How it is proved

`tools/test_icon_host.sh` holds icon.c to the captured ladders. The scripts host's `icon`
group (`tools/test_yonder_icon.inc`) runs the page's side: which pages ask and when, the
walk, the table, links that change, a page left with its request out, what is drawn, and
a Favorite's picture written and read back. `/tests/pages/icon.html` is the page to try by hand; its steps are on it.

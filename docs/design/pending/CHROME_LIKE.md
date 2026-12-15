# CHROME_LIKE.md — what a script sees, under the Chrome agent

*Modern Web arc. The brief is Fable's (batch 1); this note is the design
and, per item, the record of what was built. The state of every row,
inside the batch and past it, is `CHROME_LIKE_TRACKER.csv` beside this
file (`tools/TRACKERS.md` is its format).*

## 1. Why

A sign-in page that had taken yonder began refusing it with "This browser
or app may not be secure", with yonder's code unchanged, from any network
and under any of its agents. Chris ruled on 2026-12-15: **under the Chrome
agent, yonder behaves like Chrome in whatever a script can see.** A page
told "Chrome" by the User-Agent line, and by the client hints beside it,
that then finds a navigator, a set of functions and a window no Chrome has
is right not to believe it; this arc removes the differences, one at a
time, in the order a script is likely to meet them.

## 2. The two lines

1. **A site's check runs untouched.** Nothing here recognises a site's
   script, feeds it answers, changes what it computes, or takes its token
   apart, and no site's script is read to find out what it asks.
2. **Nothing site-specific.** Everything added is what Chrome itself does,
   keyed on yonder's agent, for every site. No host name appears in code,
   comments, commits, documents or test pages.

## 3. The method

The kit's `probe.html` is one page that asks a browser everything a
script can see of it and reports it as JSON. The reference is a capture of
Chrome 158 on Windows; yonder under its Chrome agent is captured the same
way, in QEMU, and `compare.py` lists where the two differ. That list is the
worklist; each row of the tracker is one of its sections.

Values come from the reference capture, never from memory, and only the
browser's own constants are taken from it: plugin names, brand lists, the
shapes of objects, the text a function prints. What the capture says about
the machine it ran on (its screen, GPU, fonts, core count, memory) is that
machine's, and none of it is copied here. Where the capture cannot say
(what a function returns, an exact algorithm), Chromium's own source is
read, and each item below names the file it was checked against.

A batch runs one item at a time: one commit, its own host test with the
expected values from the reference, then one run of the sign-in bench
(a made-up address that belongs to nobody, a clean cookie jar), so that
the first item that changes the page's verdict is known.

## 4. The Chrome agent: one question

"Under the Chrome agent" is asked in one place, libway's
`way_chrome_major` (`way/origin.h`): an agent is Chrome's when it names
`Chrome/` and a major version, and the answer is that version, 0 for any
other agent. What only Chrome has asks it, in libdom and in yonder alike,
the members that were Chrome's before this arc (navigator's `productSub`
and `vendor`) among them.

The major version is also all Chrome needs to name itself to a script and
on the wire. Chromium derives the brand list (`sec-ch-ua`'s value,
`navigator.userAgentData.brands`) from it: a made-up brand beside
Chromium and Google Chrome, its name and version and the list's order
picked by the version (§ 5, CL.1). So yonder's preset holds one number
and the header is written from it.

## 5. As built

### CL.0 `navigator.webdriver` (every agent)

WebDriver's NavigatorAutomationInformation: `webdriver` is true while a
remote end drives the browser. Nothing can drive yonder remotely, so it is
false, for every agent, as every other browser says when no one drives it.
Before this the attribute did not exist, which a page reads as one
somebody removed. A getter on Navigator.prototype, named `get webdriver`,
enumerable and configurable, with the brand check every navigator member
has (`classic.c`, `C_WEBDRIVER`); the reference's `navigatorShape` gives
the same descriptor. No WPT directory in the ledger tests it (the html
idlharness does not read WebDriver's IDL).

### CL.1 The Chrome preset says 158

yonder's Chrome preset (`apps/yonder/agent.c`) holds Chrome's major
version once, `YONDER_CHROME_MAJOR`: its User-Agent is
`Chrome/<major>.0.0.0` as Chrome 158 on Windows reports itself (the
reference's `userAgent`), and its client hints are capture C1's three
lines with `sec-ch-ua`'s brand list written by `way_chrome_brand_list`
the first time a preset is asked for. The 157 string joins 154 and 156 as
an alias: a default saved as an earlier yonder's Chrome is today's.

The brand list is Chromium's (checked against
`components/embedder_support/user_agent_utils.cc`,
`GenerateBrandVersionList`, `GetGreasedUserAgentBrandVersion` and
`ShuffleBrandList`), seeded by the major version `m`:

- the made-up brand is `Not`, `c[m % 11]`, `A`, `c[(m + 1) % 11]`,
  `Brand`, over the GREASE characters `c` = `` (:-./);=?_`` (a space
  first), at version `[8, 99, 24][m % 3]`;
- the list `[made-up, Chromium, Google Chrome]` is placed by the
  `m % 6`-th of the six orders of three (`{0,1,2}`, `{0,2,1}`, `{1,0,2}`,
  `{1,2,0}`, `{2,0,1}`, `{2,1,0}`), entry `i` going to place `order[i]`.

Three Chromes hold it to what they sent: 156 (`"Not:A-Brand";v="8",
"Chromium";v="156", "Google Chrome";v="156"`, WIRE.md's captures), 157
(`"Not-A.Brand";v="99", "Google Chrome";v="157", "Chromium";v="157"`,
HTTP2.md's capture C1) and 158 (`"Chromium";v="158", "Not.A/Brand";v="24",
"Google Chrome";v="158"`, the reference's `userAgentData.brands`), in
`tools/test_way_origin_host.c`'s `chrome_agent`. yonder's host suite holds
the preset's lines byte for byte.

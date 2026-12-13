# PUBLIC_SUFFIX.md — where one site ends and the next begins

*Modern Web arc. The brief is Fable's; this note is the design and, per
slice, the record of what was built. Code: `userland/libway/suffix.c`,
`way/suffix.h`, `userland/libway/suffix_table.h`; data:
`userland/libway/psl/`.*

## 1. What the list is

The Public Suffix List (publicsuffix.org) names the endings under which
people register names: `com`, `co.uk`, and a hosting service's own domain
under which each customer gets a name of their own. A host's PUBLIC
SUFFIX is the longest such ending it has; its REGISTRABLE DOMAIN is that
suffix and one label more, and is the name of its SITE (the URL
Standard's host public suffix and registrable domain; HTML § sites). Every
other browser decides "same site" this way,
and the decisions that hang on it are the ones a site's security leans
on: which cookies a `Domain` attribute may reach, what `Sec-Fetch-Site`
says, how a CORS redirect taints.

The list is a text file. A line is read up to its first whitespace; a
blank line or one beginning `//` is no rule. A rule is one of three kinds:

| Kind | Written | Means |
|---|---|---|
| plain | `co.uk` | `co.uk` is a public suffix |
| wildcard | `*.ck` | any one label under `ck` is a public suffix (but not `ck` itself) |
| exception | `!www.ck` | `www.ck` is NOT a suffix, though a wildcard says so: its suffix is `ck` |

The list's own algorithm ("Formal algorithm") picks the PREVAILING rule:
an exception, if one matches; else the matching rule with the most
labels; else `*`, so an ending the list does not name is a public suffix
of one label. An exception's public suffix is the rule less its leftmost
label.

## 2. The two sections, and why both

The file has two sections. ICANN's holds the endings registries delegate
(`com`, `co.uk`, `kyoto.jp`). PRIVATE holds the endings companies ask to
have listed because they hand out names under their own domain: a hosting
service whose customers each get `name.<service>` asks for its domain to
be a suffix, so that two customers are two sites and cannot set cookies
for each other.

Both are taken. Browsers use both for sites and for cookies, and the
private half is the one whose absence costs most: without it two
customers of one hosting service are one site, and each can set a cookie
the other's pages receive. A library that took only ICANN's section would
answer `same-site` where every other browser answers `cross-site`.

## 3. A host, as libway receives one

The lookup compares bytes, so the table must be written in the form a
host has when it reaches libway. That form is os64's URL parser's
(`userland/libos64/url.c`, `os64_url_parse`), and read there:

- **ASCII only.** The parser's host alphabet is `A-Z a-z 0-9 - . _`;
  anything else, a byte above 0x7F included, is refused (`HOST_CHARS`).
  So a name written in another script reaches libway only as its A-label
  (`xn--` and its punycode), which a page or a person wrote that way. The
  list writes 459 rules with such labels in their own script, so the
  table holds each of those labels as its A-label. There is no IDNA
  mapping anywhere in os64 (DEBTS, "libos64's URL grammar is not the URL
  Standard's parser"), so a host written in its own script never arrives.
- **Lower case.** The parser folds a host with an ASCII fold; the list is
  lower-case. The lookup does not fold again, so a host from anywhere else
  is the caller's to fold.
- **Dots as written.** The parser keeps a trailing dot (`example.com.`), a
  leading one, and two together; it refuses an empty host.

What the lookup answers for each of those:

- **One trailing dot is the root's.** The rules are matched without it,
  and it stays in both answers: `www.example.co.uk.` has the suffix
  `co.uk.` and the site `example.co.uk.`. The dot is part of the host's
  spelling (the URL parser keeps `example.com.` and `example.com` as two
  hosts), and keeping it keeps every answer a pointer into the host.
- **Any other empty label has no answer**: a leading dot, two dots
  together, two trailing dots, a host of dots. Upstream's vectors pin
  `.com` and `.example.com` as having no registrable domain.
- **An IP literal has no answer**: whatever `way_host_is_ip` calls one
  (dotted digits; a colon, an IPv6 literal without its brackets).
- **NULL and the empty host have no answer.**

## 4. The table

Built at BUILD TIME, never checked in: `userland/tools/psl_table.py` reads
the pinned `.dat` and writes `obj/pic/libway/suffix_table.c`, which is
compiled into `libway.so` as read-only data, one copy for every process
that maps the library (`userland/libway/library.mk`).

One ROW per name (`suffix_table.h`): a rule's text less its `*.` or `!`,
with its KINDS (plain, wildcard, exception) as bits, so a name two rules
share is looked up once. A row is 32 bits: the name's offset in one
NUL-separated block of names, above three bits of kinds. Rows are in
strictly ascending byte order, which the binary search needs.

The generator refuses, by line, anything the lookup could not match as
written: a wildcard anywhere but the leftmost label, an empty label, a
byte outside lower-case letters, digits and `-` after the A-label step,
an exception of one label (it would leave no suffix), and a rule written
twice. It also refuses a file without both section markers, so a list cut
short cannot be built into a table missing its private half.

**Its size**, at the pinned list (10,601 rows): 152,147 bytes of names and
42,404 of rows, 194,611 bytes in `suffix_table.c.o`; with `suffix.c`'s 896
bytes of code, `libway.so`'s loaded text and read-only data grow by
195,607 bytes, from 135,565 to 331,172, so the table is more than the rest
of the library (the file, unstripped, from 560,256 to 758,512). It is one
copy in memory however many programs map libway, and a lookup touches
only the pages its binary searches land on.

**Why not a trie.** Most of the bytes are the labels themselves: a trie of
labels from the right (one node per distinct suffix path, each holding its
label, a length, the kinds and a child index) would hold about 140 KB,
saving a quarter for a second shape to get right. A shared-suffix
automaton (a DAFSA) would save more, and costs a generator and a decoder
of its own. Neither is built: the table is read-only and shared, and its
lookup is a binary search anyone can check. If its size becomes the
question, the automaton is the shape that answers it.

## 5. The lookup

```c
const char *way_suffix_of(const char *host);    // the public suffix, in host
const char *way_suffix_site(const char *host);  // the registrable domain, in host
```

PURE: no allocation, no lock, no system call, no clock; it reads the table
and the caller's string, never past its NUL. Each answer is a pointer into
`host`, or NULL where § 3 says there is none; `way_suffix_site` is NULL
also for a host that is itself a public suffix.

A host's candidate suffixes are its last label, its last two, and so on to
the whole host. Each is looked up by binary search, from the shortest: a
plain row makes the candidate the best match so far; a wildcard row makes
the candidate and one label more the best (when there is a label more); an
exception row ends the walk with the candidate less its leftmost label.
Walking from the shortest, each match is longer than the one before, so
the last is the longest. With no match the best is the last label, the
`*` rule. The registrable domain is the best match and the label before
it.

A host holds at most 127 labels (253 bytes, the room `OS64_URL_HOST_MAX`
leaves beside the NUL), so a lookup is at most 127 binary searches of 14
steps over the 10,601 rows, and a host as pages write them has a few.

## 6. Proof

`tools/test_way_suffix_host.sh` (and `.c`), on the host under ASan and
UBSan, against the table generated exactly as the build generates it:

- `tools/import_psl.py --check` first: the files are the pinned bytes;
- every upstream vector (`test_psl.txt`), each input taken through
  `os64_url_parse` as a host reaches libway (which folds its case), a
  label in another script turned into its A-label first, its suffix
  agreeing with its site, and its site its own site;
- each rule kind, the longest match, the default rule, a name under a
  PRIVATE-section suffix (chosen from the list's text by the script, so no
  site is named in the tree) and two such names being two sites, IP
  literals, the trailing dot and every other empty label, NULL, the empty
  host, the longest host the URL type holds and the most labels it holds;
- every answer a pointer into the host, held in a buffer of exactly its
  length so a read past its NUL is a sanitizer's report;
- the table: strictly ascending (so no name twice), each name a host's
  spelling, the names laid end to end, as many rules of each kind as the
  list writes (counted by the script, apart from the generator), and every
  row found through `way_suffix_of` with the answer its kinds give.

`tools/test_way_suffix_mutants.py` breaks the lookup, the generator and
the origins that ask the list one rule at a time, in the house format,
against this suite and `tools/test_way_origin_host.sh`.

## 7. Not built

- **SameSite cookie filtering** (ORIGIN.md ruling 4): DEBTS, "SameSite is
  recorded and not enforced for script requests".
- **The list at run time**: it changes with a build. DEBTS, "The public
  suffix list is as old as the build".
- **IDNA mapping of a host** beyond the URL parser's ASCII fold: DEBTS,
  "libos64's URL grammar is not the URL Standard's parser" (its "no
  IDNA").

## 8. Slices

| Slice | What |
|---|---|
| PS.1 | the pinned list, its build-time table, the pure lookup in libway, its suite and mutant entries; nothing calls it |
| PS.2 | `way_origin_same_site` and `way_origin_site` by registrable domain; Fetch Metadata and the redirect taint follow |
| PS.3 | the jar ignores a `Domain` that is a public suffix (RFC 6265 § 5.3 step 5) |

## PS.1, as built (2026-12-12, Opus)

- **The data.** `userland/libway/psl/`: `public_suffix_list.dat` and
  `test_psl.txt` at publicsuffix/list commit `79cdcf45`, unmodified;
  `manifest.json` (repository, commit, date, licences, each file's
  SHA-256); `README.md` (what it is, how to take a newer one, what was
  checked). `tools/import_psl.py` checks the tree offline (`--check`),
  fetches the pinned commit and refuses any other bytes (`--fetch`), and
  adopts a new commit (`--take`). THIRD_PARTY.md carries its row. The
  table's notice, MPL-2.0's pointer to the source, is
  `license/public-suffix-list-LICENSE`, installed as
  `/etc/licenses/public-suffix-list.txt` on both images.
- **The table and the lookup**, §§ 4 and 5: `userland/tools/psl_table.py`,
  `userland/libway/suffix_table.h`, `userland/libway/suffix.c`,
  `way/suffix.h`. `way_suffix_of` and `way_suffix_site` are exported from
  `libway.so`; the table's symbols are not.
- **Nothing called the lookup at PS.1**; PS.2, as built, below, says what
  does now.
- **Proof**, § 6: 42,713 checks pass, and the suite catches each entry of
  the mutant harness.

## PS.2, as built (2026-12-12, Opus)

- **One rule.** `origin.c`'s `host_site` is a host's half of its site:
  its registrable domain (`way_suffix_site`), or the host itself where it
  has none (an IP literal, a host that is a public suffix). Two hosts are
  of one site when those are equal, which is HTML's "the same host, or
  the same non-null registrable domain", because a registrable domain is
  its own registrable domain (the suffix suite proves that for every
  vector and under every rule). `way_origin_same_site` (opaque origins
  as before; tuples by scheme and `host_site`), `way_origin_site` and
  `way_partition_of` all ask it.
- **Fetch Metadata.** `way_origin_site` answers `same-origin`,
  `same-site` or `cross-site`. `WAY_SITE_UNKNOWN`, its last producer gone,
  is removed with every branch that read it: the QUIET PATH, where a
  request whose two hosts shared their last two labels (a site's sibling
  subdomains, or two names under one listed suffix) sent no `Sec-Fetch-`
  line at all, is gone. Such a request now sends all of them, in the
  places any request's take (`way_identity_lines` and the presets'
  orders are unchanged): siblings `same-site`, two names under one
  listed suffix `cross-site`.
- **The redirect-taint** (ORIGIN.md § 7) between siblings is `same-site`,
  not `cross-site`. The serialized request origin is `null` for both, as
  Fetch serializes every taint but `same-origin`, and as Chrome for
  Testing 159 and Firefox 161 send it (captured for PS.2): ORIGIN.md
  ruling 1's trigger expected the list to bring the origin back, and it
  does not.
- **The partition** (ORIGIN.md § 5) is the page's site, so the pages of
  `www.a.test` and `static.a.test` share the preflight cache's and the HTTP
  cache's entries. An entry the HTTP cache kept for a subdomain's page
  under its old partition (`https www.a.test`) is never asked for again
  and leaves by the cache's oldest-first sweep. A frame's requests are
  partitioned by the frame's site, not the top level's: DEBTS.
- **Not changed here**, each with its DEBTS row: `document.domain`'s
  setter (libdom), which does not ask the list; the SameSite filter
  (ORIGIN.md ruling 4); the jar's `Domain` check, which is PS.3's. The
  frame and opener policies ask same origin and same host, never same
  site.
- **The host suites** that link `origin.c` link `suffix.c` and the table
  beside it, generated per run by `tools/host_build.sh`'s
  `host_suffix_table`.
- **Proof.** `tools/test_way_origin_host.sh` (each class of two origins,
  the partition of each kind of host, the sibling hops' lines and taint,
  and every row of the PS.2 captures with its `Origin`); the suffix suite
  adds two names under a PRIVATE suffix cross-site to the origins and a
  partition each, and a site's site at every vector and under every rule.
  The mutant harness gains six entries over `origin.c` (and runs the
  origin suite after the suffix suite); each is found once in its file
  and builds under `-Werror`, and none has been run.

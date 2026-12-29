# libhtml

Optional streaming HTML/XML-to-shared-tree library for os64 userland. The settled scope,
reference revisions, deliberate deviations, and evidence are in
[LIBHTML.md](../../LIBHTML.md). Public declarations live in
[html.h](include/html/html.h); only consumers link against `libhtml.so`.

```c
os64_html_options_t opt = os64_html_options_default();
opt.charset = "utf-8"; /* HTTP transport label, when present. */
os64_html_parser_t *p = os64_html_parser_new(&opt);
if (!p) {
    /* Initial heap or arena allocation failed. */
    return;
}
int64_t status = os64_html_parser_feed(p, bytes, length);
/* Further feed calls can be made while status == OS64_HTML_OK. */
os64_html_document_t *doc = os64_html_parser_finish(p);
/* finish consumes p, including on refusal. Walk doc->document or doc->html;
 * head/body are nullable. Inspect doc->refusal after finish as EOF may fail. */
render(doc);
os64_html_document_free(doc);
```

For cancellation call `os64_html_parser_destroy(p)` instead of `finish`.
A supplied options object uses its values literally, including zero limits.

A host that runs scripts sets `opt.scripting`. The parse then stops at each
script, and the host does what it does with one before it resumes:

```c
static int64_t run_scripts(os64_html_parser_t *p, int64_t status)
{
    while (status == OS64_HTML_SCRIPT) {
        run(os64_html_parser_document(p), os64_html_parser_script(p));
        status = os64_html_parser_resume(p);
    }
    return status;
}

status = run_scripts(p, os64_html_parser_feed(p, bytes, length));   /* each chunk */
status = run_scripts(p, os64_html_parser_end(p));                   /* no more input */
os64_html_document_t *doc = os64_html_parser_finish(p);
```

Between two calls the tree is a document: it can be read, pinned and changed
with the verbs. A page left mid-load keeps what was built with
`os64_html_parser_abandon(p)`. While the script the parse is stopped at runs,
`os64_html_parser_write(p, utf8, len)` is its `document.write`: the text goes
into the input just before the next character and is parsed at once, and a
script it contains stops the parse, the next `resume` answering
`OS64_HTML_SCRIPT` for it, unless the host passes it by first
(`os64_html_parser_pass`). The contract is in `html.h` under THE PARSE THAT
STOPS.

A document a script made (`os64_html_create_document`) is written by a
parser of a second kind: `os64_html_parser_for_document(doc, document,
bits, &status)` builds in place in `doc`'s arena, beside the arena's own
parser and those of other documents (one per document, the caller's rule), and takes UTF-8 text with
`os64_html_parser_append` until `finish` (close) or `abandon`. It never
stops, keeps a status block of its own (`os64_html_parser_status`) instead
of the document's, and takes its limits from the arena's own parser.
`os64_html_parser_for_document_declarative` is the same parser with
declarative shadow roots allowed (`Document.parseHTMLUnsafe`'s). Inside,
every parser reaches its status, document and html element through
`p->status`, `p->root` and `p->html`, which for the parser
`os64_html_parser_new` makes are `&d->pub`, `&d->root` and `&d->html`. The
contract is in `html.h` under A DOCUMENT OF ITS OWN, WRITTEN.

An arena whose own parse is over can take another document as its own,
which is how a frame's first window keeps its about:blank's arena for the
document that arrives. `os64_html_parser_for_arrival(doc, options, &status)`
makes a new document node and a parser of the same second kind for it, with
the page parser's behaviour (sniff, prescan, scripts that stop), writing no
status of the arena's; `os64_html_document_promote(doc, p)`, before the
parser is fed, makes that document `doc->document`, the parser the arena's,
and its status the arena's, leaving the about:blank in the arena as a made
document. The promote tells the listener nothing; every change reader
answers -1. The contract is in `html.h` under AN ARRIVAL, AND THE PROMOTE.

`document.open()` on a window's document after its parse builds that
document again in the same node: `os64_html_parser_for_reopen(doc, options,
&status)` makes a parser of the same second kind for `doc->document`
itself, with the page parser's stops and a document of its own's input
(UTF-8 text by `os64_html_parser_append`, no sniff). It may be made while
the arena's own parser is open and links nothing; the host closes that
parser, empties the document (while it is reopening the verbs let the
document's element go) and promotes it, which makes it the arena's parser
and resets the status (the node and the charsets stay, and an iframe
srcdoc document stays one, in no-quirks mode); a document that
still has an element is refused the promote, and the host abandons the
reopen. The
contract is in `html.h` under A REOPEN, beside the arrival's.

Nodes and attributes are read-only views. A document is changed
through the verbs at the foot of `html.h` (create, insert, replace, remove,
attributes, text, clone, fragment parsing), which keep every rule a reader relies on; the design
is [DOM.md](../../docs/design/pending/DOM.md). Elements made by formatting
reconstruction share one list of attribute records, so a verb copies an
element's list before it first changes it. A document owns the
allocation ledger; scratch buffers are charged to the same budget and released
on finish. (Input held while a parse is stopped, and text a script writes,
are the heap's: `max_bytes` bounds both.) Document-parser node/string storage uses geometric arena chunks;
reclaimed node bodies are reused, while those chunks remain charged.
Fragment results use individually reclaimable ledger blocks, described below. A parser
needs serialized calls, and so do a document's verbs; distinct documents
share two counters (document marks and pin numbers), advanced atomically, and
nothing else. A verb refuses a node of another document; `os64_html_clone`
copies one across.

`os64_html_owns_node(doc, node)` answers ownership for a live connected or
detached node without walking the tree or changing it. Consumers use this
query rather than interpreting the library's opaque document mark.
`os64_html_hold/release` count external node holders. A removed subtree is
reclaimed as a unit when none of its nodes is held and no live snapshot pin
predates its retirement. This includes template contents, a host's shadow
root and its tree, and consumed fragment containers. A node needed after a mutation must be held beforehand;
newly created nodes never inserted remain document-owned until teardown.
Document teardown rejects outstanding node holds and snapshot pins;
consumers must release their references before freeing the document.

`core.c` owns allocations, pins and retirement, topology primitives, limits,
and the parsing API, with the stop at a script, the input held meanwhile and
the text a script writes.
`dom.c` holds the verbs that change a document, and the rules the parser
keeps once a verb has moved a node under it.
`encoding.c` selects/decodes the byte stream and preprocesses newlines.
`tokenizer.c` implements token states and character references. `tree.c`
implements insertion modes, formatting reconstruction/adoption, templates,
foreign integration, and foster parenting. `fragment.c` stages contextual parses
and copies their reachable result into document-owned ledger blocks.
`serialize.c` writes HTML without allocating or using recursion.
`serialize_xml.c` writes XML for XMLSerializer (DOM Parsing § 3.2.1, require
well-formed false), iteratively too, with a heap stack of open elements and
the namespace prefix map scoped to them; its header records where it follows
the browsers over the standard's prose.
`shadow.c` holds slot assignment, the flat tree and slotchange's marking
(docs/design/pending/SHADOW_DOM.md § 4); shadow roots themselves are
`dom.c`'s.
Reprocessing is iterative; bounded
mode delegation follows the standard's calls to another insertion mode.

Fragment parsing and serialization:

```c
int64_t status;
os64_html_node_t *fragment = os64_html_parse_fragment(doc, context,
    markup, markup_length, scripting, &status);
if (fragment)
    status = os64_html_insert(doc, context, fragment, NULL);
size_t length = os64_html_serialize(context, true, scripting, NULL, 0);
/* Allocate length + 1, then serialize into that buffer. */
```

`context` must be an element owned by `doc`; it may be detached. Parsing uses
its namespace, attributes, insertion mode and nearest ancestor form, and the
source document's quirks mode. Those context nodes are read-only during the
parse. Scripts never stop or run; `scripting` selects `noscript` behavior.
The input is UTF-8 without encoding sniffing, BOM stripping or meta charset
interpretation. Invalid UTF-8 becomes U+FFFD. NUL follows tokenizer/tree
rules: ordinary HTML text drops it, while raw text, RCDATA, attributes,
comments and foreign text replace it.

Select contexts retain D2a's insertion rules and the pinned reference corpus:
`<div>x<option>a<option>b` in a select context drops the div wrapper. Current
customizable-select parsing preserves that wrapper; adopting those rules also
changes document parsing and is separate compatibility work. The boundary is
recorded in [DEBTS.md](../../DEBTS.md) and
[DOM.md's D2b account](../../docs/design/pending/DOM.md#d2b-as-built).

The work limit is saturating `4096 + 256 * input_length`, covering parser
steps, context ancestry, copying and form-owner remapping. The fixed allowance
covers empty-input setup; the per-byte allowance gives ordinary markup room
for parser repair and copying while bounding adversarial walks. The private
`h_parse_fragment` entry point accepts an exact work limit and reports work
for failure-sweep tests. Depth follows the document's existing tree limit
from the detached fragment root; inserting the result checks the destination
depth again.

A private parser ledger and a separate result ledger share the document's
remaining arena budget. Peak storage includes both, including parser metadata
and copy scratch; a near-cap parse can refuse even when its final tree alone
would fit. Failure frees both ledgers and preserves document accounting,
version, parse diagnostics, existing form associations, landmarks and pins.
Success publishes detached owned storage and its allocation statistics;
insertion is the operation that changes the tree version.

Returned nodes pack their names and original attributes into tagged ledger
blocks. Text buffers and later private attribute records have separate blocks.
Clone and attribute COW copy inline attributes and names rather than borrow
another node's packed payload. Temporary scaffolding and unreachable parser
payloads are freed before return. Reclamation frees packed node blocks and
owned text/private attributes after holds and document pins allow it;
inline attributes are not separate allocations. Inserting a fragment consumes
its unheld container, even when empty, without changing the version for an
empty insertion. Hold the fragment if its identity must remain usable.

Serialization takes `children_only` for innerHTML and clears it for outerHTML.
Document and fragment nodes have no wrapper. It follows current WHATWG HTML
serialization: HTML void elements omit children and end tags, templates use
their contents, and only HTML raw-text parents suppress text escaping.
Attribute values escape `&`, NBSP, `<`, `>` and double quotes; ordinary text
escapes the first four. Names preserve namespace-qualified attribute spelling
and source order remains stable. The current standard escapes angle brackets
in attribute values as well as text.

The serializer allocates nothing and traverses iteratively, including template
hosts. It returns the full byte length excluding NUL, saturating at `SIZE_MAX`,
and writes at most `cap - 1` bytes plus NUL when a non-NULL buffer has nonzero
capacity. A zero capacity writes nothing. Truncation is a byte prefix and may
split a UTF-8 character; the complete output is UTF-8. Calls on a document
must be serialized with mutations of that document.

The parser implementation is project code. Entity, SVG-adjustment, and quirks
tables are generated from the imported WHATWG data under
`tools/html5lib-tests/standard/`; its license is included there. Tag enum input
is `tags.txt`. Regenerate with `tools/gen_html_tables.py`; `--check` verifies
without writing. Upstream tokenizer/tree fixtures retain their licenses and
exact bytes. Saved corpus pages retain their publishers' content; their URLs,
fetch dates, transport charset, and hashes are in `tools/html_corpus/SOURCES.json`.

Validation:

```sh
tools/test_html_host.sh
tools/test_html_dom_host.sh        # the verbs
make -j4
# Inside os64:
/tests/testrun htmltest
```

The host script checks reference provenance/inventory, exact token/tree results
with scripting off and on, chunking, every byte prefix, heap failure points,
topology/UTF-8, encoding, resource refusals, saved trees, a 30-second mutation
pass, and the parse that stops: each call's contract by hand, a parser
abandoned at every stop, and random verbs run at every stop of random
documents (`html_driver --checks <walks> [first]` runs more of those, or one).
html5lib's `tree-construction/scripted/` cases run their scripts: those that
are `document.write` of string literals are written in each script's place,
whole, a byte at a time and in random pieces, and the rest are listed in
`SKIPS.tsv` by name. `tools/test_html_write_mutants.py` breaks each rule of
`write` in turn and requires the hand cases to notice. It does not fetch
network resources or update expected results. `HTML_FUZZ_SECONDS` selects a
longer fuzz budget. `tools/update_html_fixtures.py` and
`tools/update_html_corpus.py` are explicit refresh commands; review their inputs
and regenerated expectations together. `tools/test_html_dom_host.sh` proves the
verbs: cases by hand, every allocation failed in turn, pins and retirement, and
random walks checked step by step against a second tree kept by the test,
then, in a run of its own (`--made`), the parser of a document of its own:
its status apart from the page's both ways, its elements moved into the
page and still written to, two parsers open at once, appends that allocate
only what their nodes keep, the refusal when an element it may link under
next went to another arena, the frees it guards, and every allocation failed in turn
(`--made-cost` times a 4 KiB text write with and without a listener), and
in another (`--arrival`) an arrival and its promote: the arena unchanged by
construction and given back whole by an abandon, each refusal, each field
the promote moves, the verbs that mean the arena's document with both
documents in the arena, and every allocation failed in turn, and in a third
(`--reopen`) a reopen: construction beside an open page parser changing
nothing, the emptying the verbs allow while reopening, the promote's
refusals and resets, appends and a script's writes cut at every character
against the page parser's tree, stops, writes and the end in each state,
the mode, the cut at `max_bytes`, and every allocation failed in turn.
`tools/test_html_made_mutants.py` breaks the rules of all three second
parsers, one at a time. Corpus snapshots can be regenerated
with `tools/test_html_corpus.py --driver <host-driver> --refresh-snapshots`.


Native XML input uses [html/xml.h](include/html/xml.h) and the libxml event
parser. Create/feed/finish returns an independently owned document only after
successful XML completion; failure frees the provisional tree. XML documents
have `is_xml` set and no HTML landmarks: use `os64_html_document_element`.
Names retain local spelling, prefix and namespace URI; text and CDATA
coalesce, while processing instructions stay distinct. The same holds, pins,
clones and mutation lifetime rules apply. HTML fragment parsing refuses XML
documents, and `os64_html_serialize` stays HTML serialization for them too
(only `os64_html_serialize_xml` writes XML; DEBTS.md). The supported XML
profile, resource limits and evidence are in
[XML.md](../../docs/design/pending/XML.md#native-shared-tree-as-built--2026-10-25).

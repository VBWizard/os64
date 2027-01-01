/* A TARGET THAT IS A NAME (yonder's followed.inc § A name; IFRAME.md § As
 * built, F.10.3): which frame of the page a link, a form or window.open
 * finds by it, from the page and from its frames, when it is looked up, and
 * what goes where. What the browsers do is Chrome 159's and Firefox 161's
 * (kit frames-f3/named, chrome_nt*.txt and firefox_nt*.txt), a row's name
 * saying where yonder differs. test_yonder_followed.inc has the wait
 * between the ask and the turn, and the helpers. */

/* The page's own link and form, and hands for its script. */
#define FN_PAGE "<a id=l href=/to>l</a><form id=f action=/send><input type=hidden name=q value=one>" \
    "<button id=b name=b value=1>go</button></form><script>function E(i){return document.getElementById(i)}" \
    "function W(i){return E(i).contentWindow}function F(n){var e=document.createElement('iframe');e.id=e.name=n;" \
    "document.body.appendChild(e);return e}var l=E('l'),f=E('f'),b=E('b')</script>"
#define FN_N "<iframe id=n name=n></iframe>"
#define FN_M "<iframe id=m src=/m.html></iframe>"
#define FN_MO "<iframe id=m src=https://other.test/m.html></iframe>"
#define FN_O "<iframe id=o name=n src=https://other.test/o.html></iframe>"
/* A sandbox that leaves its frame the page's origin. */
#define FN_BOXED " sandbox='allow-scripts allow-same-origin'"
/* A javascript: address that says in the page which document ran it. */
#define FN_CODE "\"javascript:void(top.document.getElementById('out').textContent='ran in '+location.href)\""
#define FN_NOT_ITS_ORIGIN "not run: a javascript: address asked of a frame by a document of another origin"

typedef struct {
    const char *name, *more, *act, *went;
    const char *lands;      /* the frame the answer is shown in, "a/c" for frame c of frame a; NULL for no frame's */
    const char *says, *log, *out;
    const char *attrs, *url;
    bool by_frame;          /* `act` is frame a's, in FW_KID */
    bool asks;              /* the person is asked for a window */
} FnRow;

static const FnRow kFnRows[]={
    /* The page's link, and where its name is found. */
    {.name="a link goes in the frame it names",.more=FN_N,.act="l.target='n';l.click()",.went="GET /to from /page",.lands="n"},
    {.name="in a hidden one",.more="<iframe id=n name=n style=display:none></iframe>",.act="l.target='n';l.click()",
     .went="GET /to from /page",.lands="n"},
    {.name="in one in a shadow tree",.act="var h=document.createElement('div');document.body.appendChild(h);"
     "h.attachShadow({mode:'open'}).innerHTML='<iframe id=n name=n></iframe>';l.target='n';l.click()",
     .went="GET /to from /page",.lands="n"},
    {.name="in one put in the page by the same task",.act="F('n');l.target='n';l.click()",.went="GET /to from /page",
     .lands="n"},
    {.name="and by the click's own listener",.act="l.onclick=function(){F('n')};l.target='n';l.click()",
     .went="GET /to from /page",.lands="n"},
    {.name="in another origin's",.url=FW_OTHER,.attrs=" name=k",.act="l.target='k';l.click()",.went="GET /to from /page",
     .lands="a"},
    {.name="in a frame of a frame",.more=FN_M,.act="l.target='g';l.click()",.went="GET /to from /page",.lands="m/g"},
    {.name="in a frame of another origin's",.more=FN_MO,.act="l.target='g';l.click()",.went="GET /to from /page",
     .lands="m/g"},
    {.name="in a sandboxed one",.more="<iframe id=n name=n sandbox></iframe>",.act="l.target='n';l.click()",
     .went="GET /to from /page",.lands="n"},
    {.name="of two of a name, in the first in tree order, a frame's frames before the next",
     .more=FN_M "<iframe id=n name=g></iframe>",.act="l.target='g';l.click()",.went="GET /to from /page",.lands="m/g"},
    {.name="whenever it was put there",.more=FN_N,
     .act="var e=document.createElement('iframe');e.id='z';e.name='n';document.body.insertBefore(e,document.body.firstChild);"
          "l.target='n';l.click()",.went="GET /to from /page",.lands="z"},
    {.name="a name's case counts, and nobody has it: a window",.more=FN_N,.act="l.target='N';l.click()",.went="",.asks=true},
    {.name="and its spaces",.more=FN_N,.act="l.target=' n';l.click()",.went="",.asks=true},
    {.name="_foo is a name like another",.more="<iframe id=n name=_foo></iframe>",.act="l.target='_foo';l.click()",
     .went="GET /to from /page",.lands="n"},
    {.name="a name of 300 letters",.act="F('n').name='x'.repeat(300);E('n').remove();var e=document.createElement('iframe');"
     "e.id='n';e.name='x'.repeat(300);document.body.appendChild(e);l.target='x'.repeat(300);l.click()",
     .went="GET /to from /page",.lands="n"},
    {.name="the page's own name before a frame's",.more=FN_N,.act="window.name='n';l.target='n';l.click()",
     .went="page GET /to from /page"},
    {.name="an area's",.more=FN_N "<map name=mp><area id=ar href=/to target=n></map>",.act="E('ar').click()",
     .went="GET /to from /page",.lands="n"},

    /* What a frame is called. */
    {.name="a frame its window.name renamed, by the new name",.more=FN_N,.act="W('n').name='new';l.target='new';l.click()",
     .went="GET /to from /page",.lands="n"},
    {.name="and not by the old",.more=FN_N,.act="W('n').name='new';l.target='n';l.click()",.went="",.asks=true},
    {.name="the name attribute set later calls it nothing",.more=FN_N,.act="E('n').name='q';l.target='q';l.click()",.went="",
     .asks=true},
    {.name="and taken away leaves its name",.more=FN_N,.act="E('n').removeAttribute('name');l.target='n';l.click()",
     .went="GET /to from /page",.lands="n"},
    {.name="with its window made as well",.more=FN_N,.act="W('n');E('n').name='q';l.target='n';l.click()",
     .went="GET /to from /page",.lands="n"},
    {.name="and with its window made after",.more=FN_N,.act="E('n').name='q';W('n');l.target='n';l.click()",
     .went="GET /to from /page",.lands="n"},

    /* A base's target. */
    {.name="the base's, for a link with none",.more=FN_N,.act="document.head.innerHTML='<base target=n>';l.click()",
     .went="GET /to from /page",.lands="n"},
    {.name="and with an empty one",.more=FN_N,.act="document.head.innerHTML='<base target=n>';l.target='';l.click()",
     .went="GET /to from /page",.lands="n"},
    {.name="and a form's empty one",.more=FN_N,.act="document.head.innerHTML='<base target=n>';f.target='';f.submit()",
     .went="GET /send?q=one from /page",.lands="n"},
    {.name="and a button's empty formtarget",.more=FN_N,
     .act="document.head.innerHTML='<base target=n>';b.setAttribute('formtarget','');b.click()",
     .went="GET /send?q=one&b=1 from /page",.lands="n"},
    {.name="_self goes in place under one",.more=FN_N,
     .act="document.head.innerHTML='<base target=n>';l.target='_self';l.click()",.went="page GET /to from /page"},
    {.name="an empty formtarget with no base goes in place",.more=FN_N,
     .act="f.target='n';b.setAttribute('formtarget','');b.click()",.went="page GET /send?q=one&b=1 from /page"},

    /* From inside a frame. */
    {.name="a frame's own name is itself",.by_frame=true,.attrs=" name=k",.act="l.target='k';l.click()",
     .went="GET /to from /k.html",.lands="a"},
    {.name="before a frame of its own",.by_frame=true,.attrs=" name=k",
     .act="var e=document.createElement('iframe');e.id=e.name='k';document.body.appendChild(e);l.target='k';l.click()",
     .went="GET /to from /k.html",.lands="a"},
    {.name="the page's name is the page",.by_frame=true,.act="top.name='me';l.target='me';l.click()",
     .went="page GET /to from /k.html"},
    {.name="a sibling",.by_frame=true,.more=FN_N,.act="l.target='n';l.click()",.went="GET /to from /k.html",.lands="n"},
    {.name="a sibling's frame",.by_frame=true,.more=FN_M,.act="l.target='g';l.click()",.went="GET /to from /k.html",
     .lands="m/g"},
    {.name="its own frame before a sibling",.by_frame=true,.more=FN_N,
     .act="var e=document.createElement('iframe');e.id=e.name='n';document.body.appendChild(e);l.target='n';l.click()",
     .went="GET /to from /k.html",.lands="a/n"},
    {.name="the page's base is not a frame's",.by_frame=true,.more=FN_N,
     .act="top.document.head.innerHTML='<base target=n>';l.click()",.went="GET /to from /k.html",.lands="a"},
    {.name="a name nobody has: a window",.by_frame=true,.more=FN_N,.act="l.target='w';l.click()",.went="",.asks=true},
    {.name="and a form's",.by_frame=true,.more=FN_N,.act="f.target='w';f.submit()",.went="",.asks=true},
    {.name="and a form's POST",.by_frame=true,.more=FN_N,.act="f.target='w';f.method='post';f.submit()",.went="",.asks=true},
    {.name="and code runs there (DIVERGENCES.md)",.by_frame=true,.act="l.target='w';l.href='javascript:void L(1)';l.click()",
     .went="",.log="1"},
    {.name="another origin's frame finds one of its own origin",.by_frame=true,.url=FW_OTHER,.more=FN_O,
     .act="l.target='n';l.click()",.went="GET https://other.test/to from https://other.test/k.html",.lands="o"},
    {.name="and passes over one of the page's: a window",.by_frame=true,.url=FW_OTHER,.more=FN_N,
     .act="l.target='n';l.click()",.went="",.asks=true},
    {.name="to the next of that name",.by_frame=true,.url=FW_OTHER,.more=FN_N FN_O,.act="l.target='n';l.click()",
     .went="GET https://other.test/to from https://other.test/k.html",.lands="o"},
    {.name="its own frame of an opaque origin",.by_frame=true,.url=FW_OTHER,
     .act="var e=document.createElement('iframe');e.id=e.name='c';e.sandbox='';document.body.appendChild(e);l.target='c';"
          "l.click()",.went="GET https://other.test/to from https://other.test/k.html",.lands="a/c"},
    {.name="the page by its name, with no press, is refused as _top is",.by_frame=true,.url=FW_OTHER,
     .more="<script>window.name='me'</script>",.act="l.target='me';l.click()",.went="",
     .says="without the person's activation"},
    {.name="a sandboxed frame finds its own frame",.by_frame=true,.attrs=" sandbox=allow-scripts",
     .act="var e=document.createElement('iframe');e.id=e.name='c';document.body.appendChild(e);l.target='c';l.click()",
     .went="GET /to from -",.lands="a/c"},
    {.name="and passes over a sibling",.by_frame=true,.attrs=FN_BOXED,.more=FN_N,
     .act="l.target='n';l.click()",.went="",.says="without allow-popups asked to open a window"},
    {.name="and is refused the window its sandbox would follow into (DEBTS.md)",.by_frame=true,.more=FN_N,
     .attrs=" sandbox='allow-scripts allow-same-origin allow-popups'",.act="l.target='n';l.click()",.went="",
     .says="a window its sandbox would follow into"},
    {.name="and with leave to escape its sandbox is asked about",.by_frame=true,.more=FN_N,
     .attrs=" sandbox='allow-scripts allow-same-origin allow-popups allow-popups-to-escape-sandbox'",
     .act="l.target='n';l.click()",.went="",.asks=true},
    {.name="a sandboxed frame finds its own frame of its own origin",.by_frame=true,.attrs=FN_BOXED,
     .act="var e=document.createElement('iframe');e.id=e.name='c';document.body.appendChild(e);l.target='c';l.click()",
     .went="GET /to from /k.html",.lands="a/c"},
    {.name="and that frame's own",.by_frame=true,.attrs=FN_BOXED,
     .act="var e=document.createElement('iframe');e.id='c';document.body.appendChild(e);var d=e.contentDocument,"
          "i=d.createElement('iframe');i.id=i.name='g';d.body.appendChild(i);l.target='g';l.click()",
     .went="GET /to from /k.html",.lands="a/c/g"},
    {.name="and sends its form there",.by_frame=true,.attrs=" sandbox='allow-scripts allow-same-origin allow-forms'",
     .act="var e=document.createElement('iframe');e.id=e.name='c';document.body.appendChild(e);f.target='c';f.submit()",
     .went="GET /send?q=one from /k.html",.lands="a/c"},

    /* Forms. */
    {.name="a form's GET",.more=FN_N,.act="f.target='n';f.submit()",.went="GET /send?q=one from /page",.lands="n"},
    {.name="a POST, body and all",.more=FN_N,.act="f.target='n';f.method='post';b.click()",
     .went="POST /send [q=one&b=1] from /page",.lands="n"},
    {.name="a POST to a hidden frame of another origin",.url=FW_OTHER,.attrs=" name=k style=display:none",
     .act="f.target='k';f.method='post';f.submit()",.went="POST /send [q=one] from /page",.lands="a"},
    {.name="a POST from a frame to its sibling",.by_frame=true,.more=FN_N,.act="f.target='n';f.method='post';f.submit()",
     .went="POST /send [q=one] from /k.html",.lands="n"},
    {.name="a button's formtarget over the form's",.more=FN_N,.act="f.target='_top';b.setAttribute('formtarget','n');b.click()",
     .went="GET /send?q=one&b=1 from /page",.lands="n"},
    {.name="which submit() does not read",.more=FN_N,.act="b.setAttribute('formtarget','n');f.submit()",
     .went="page GET /send?q=one from /page"},
    {.name="two forms to two frames both go",.attrs=" name=k",.more=FN_N,
     .act="f.target='n';f.method='post';f.submit();f.target='k';f.q.value='two';f.submit()",
     .went="POST /send [q=two] from /page, POST /send [q=one] from /page",.lands="n"},
    {.name="one form twice to one frame: the last",.more=FN_N,.act="f.target='n';f.submit();f.q.value='two';f.submit()",
     .went="GET /send?q=two from /page",.lands="n"},
    {.name="a form changed and taken out after goes as it was",.more=FN_N,
     .act="f.target='n';f.submit();f.q.value='two';f.target='_self';f.remove()",.went="GET /send?q=one from /page",
     .lands="n"},

    /* rel. */
    {.name="noopener goes in the frame",.more=FN_N,.act="l.target='n';l.rel='noopener';l.click()",.went="GET /to from /page",
     .lands="n"},
    {.name="noreferrer does, with no Referer",.more=FN_N,.act="l.target='n';l.rel='noreferrer';l.click()",
     .went="GET /to from -",.lands="n"},
    {.name="a form's noreferrer keeps it, as Chrome does",.more=FN_N,.act="f.target='n';f.rel='noreferrer';f.submit()",
     .went="GET /send?q=one from /page",.lands="n"},

    /* A place, code, and addresses no request is made for. */
    {.name="#p at a frame is the page's address, there",.more=FN_N,.act="l.target='n';l.href='#p';l.click()",
     .went="GET /page from /page",.lands="n"},
    {.name="a place in the frame's own document moves in it",.attrs=" name=k",
     .act="W('a').onhashchange=function(){W('a').L(W('a').location.hash)};l.target='k';l.href='/k.html#p';l.click()",
     .went="",.log="#p"},
    {.name="javascript: runs in the frame",.attrs=" name=k",.act="l.target='k';l.href='javascript:void L(1)';l.click()",
     .went="",.log="1",.out=""},
    {.name="as a form's action too",.attrs=" name=k",.act="f.target='k';f.action='javascript:void L(1)';f.submit()",
     .went="",.log="1",.out=""},
    {.name="a string it makes is the frame's document",.attrs=" name=k",
     .act="l.target='k';l.href='javascript:\"<p id=x>str</p>\"';l.click()",.went="",.lands="a"},
    {.name="in another origin's frame it runs nowhere, and is said",.url=FW_OTHER,.attrs=" name=k",
     .act="l.target='k';l.href='javascript:void L(1)';l.click()",.went="",.log="",.out="",.says=FN_NOT_ITS_ORIGIN},
    {.name="nor open()'s, and is said",.url=FW_OTHER,.attrs=" name=k",.act="open(" FN_CODE ",'k')",.went="",.out="",
     .says="not run: window.open gave a javascript: address to a window of another origin"},
    /* The kit's chrome_door_js.txt: a frame no script has touched has no
     * window, and none is made for it while a click or a submit is being
     * followed; open() makes it one as it looks the name up. */
    {.name="it runs in a frame no script has touched",.more=FN_N,.act="l.target='n';l.href=" FN_CODE ";l.click()",.went="",
     .out="ran in about:blank"},
    {.name="as a form's action too",.more=FN_N,.act="f.target='n';f.action=" FN_CODE ";f.submit()",.went="",
     .out="ran in about:blank"},
    {.name="and a POST's",.more=FN_N,.act="f.target='n';f.method='post';f.action=" FN_CODE ";f.submit()",.went="",
     .out="ran in about:blank"},
    {.name="and open()'s",.more=FN_N,.act="open(" FN_CODE ",'n')",.went="",.out="ran in about:blank"},
    {.name="and in one in a frame no script has touched",.more=FN_M,.act="l.target='g';l.href=" FN_CODE ";l.click()",.went="",
     .out="ran in about:blank"},
    {.name="and from a frame, in its sibling",.by_frame=true,.more=FN_N,
     .act="l.target='n';l.href=`javascript:void(top.document.getElementById('out').textContent='ran in '+location.href)`;l.click()",
     .went="",.out="ran in about:blank"},
    {.name="a string it makes there is the frame's document",.more=FN_N,
     .act="l.target='n';l.href='javascript:\"<p id=x>str</p>\"';l.click()",.went="",.lands="n"},
    {.name="in another origin's frame no script has touched it runs nowhere, and is said",.more=FN_O,
     .act="l.target='n';l.href=" FN_CODE ";l.click()",.went="",.out="",.says=FN_NOT_ITS_ORIGIN},
    {.name="nor in a sandboxed one, though its scripts are allowed",
     .more="<iframe id=n name=n sandbox=allow-scripts></iframe>",.act="l.target='n';l.href=" FN_CODE ";l.click()",.went="",
     .out="",.says="a javascript: address asked of a frame (its sandbox has no allow-same-origin)"},
    {.name="nor in a frame whose sandbox has no scripts",.more="<iframe id=n name=n sandbox=allow-same-origin></iframe>",
     .act="l.target='n';l.href=" FN_CODE ";l.click()",.went="",.out="",
     .says="a javascript: address (the sandbox has no allow-scripts)"},
    {.name="it runs in one whose sandbox allows both",.more="<iframe id=n name=n" FN_BOXED "></iframe>",
     .act="l.target='n';l.href=" FN_CODE ";l.click()",.went="",.out="ran in about:blank"},
    {.name="a frame with code for its src, born as the name after it is looked up, runs it",.more=FN_N,
     .act="var e=document.createElement('iframe');e.src=" FN_CODE ";document.body.insertBefore(e,document.body.firstChild);"
          "l.target='n';l.click()",.went="GET /to from /page",.lands="n",.out="ran in about:blank"},
    {.name="and is its own, sent to a page: that one, whose scripts run",
     .act="var e=document.createElement('iframe');e.name=e.id='n';e.src=" FN_CODE ";document.body.appendChild(e);"
          "l.target='n';l.href='/runs';l.click()",.went="GET /runs from /page",.lands="n",.out="its scripts ran"},
    {.name="of two asked of it in one task the first runs, and the second is said (DEBTS.md)",.more=FN_N,
     .act="l.target='n';l.href=" FN_CODE ";l.click();l.href='javascript:void(top.document.title=2)';l.click()",.went="",
     .out="ran in about:blank",.says="not run: a javascript: address asked of a frame that still has one to run"},
    {.name="and a page asked after it goes without it",.more=FN_N,
     .act="l.target='n';l.href=" FN_CODE ";l.click();l.href='/to';l.click()",.went="GET /to from /page",.lands="n",.out=""},
    {.name="nor in one taken away after the click",.more=FN_N,
     .act="l.target='n';l.href=" FN_CODE ";l.click();E('n').remove()",.went="",.out=""},
    {.name="a blob: address revoked at once",.more=FN_N,
     .act="l.href=URL.createObjectURL(new Blob(['<p id=x>blob</p>'],{type:'text/html'}));l.target='n';l.click();"
          "URL.revokeObjectURL(l.href)",.went="",.lands="n"},
    {.name="a data: address",.more=FN_N,.act="l.target='n';l.href='data:text/html,<p id=x>data</p>';l.click()",.went="",
     .lands="n"},
    {.name="about:blank empties the frame",.attrs=" name=k",.act="W('a').L('kept');l.target='k';l.href='about:blank';l.click()",
     .went="",.log=""},
    {.name="mailto: leaves it as it is",.attrs=" name=k",
     .act="W('a').L('kept');l.target='k';l.href='mailto:x@example.test';l.click()",.went="",.log="kept",
     .says="not navigated:"},
    {.name="an address that does not parse leaves it too",.attrs=" name=k",
     .act="W('a').L('kept');l.target='k';l.href='http://[bad';l.click()",.went="",.log="kept",.says="link refused"},

    /* Looked up as the click acts, and never again. */
    {.name="the link's target changed after its click",.attrs=" name=k",.more=FN_N,
     .act="l.target='n';l.click();l.target='k'",.went="GET /to from /page",.lands="n"},
    {.name="the link taken out after it",.more=FN_N,.act="l.target='n';l.click();l.remove()",.went="GET /to from /page",
     .lands="n"},
    {.name="the frame renamed after it",.more=FN_N,.act="l.target='n';l.click();W('n').name='z'",.went="GET /to from /page",
     .lands="n"},
    {.name="its name given to another after it",.more=FN_N,.act="l.target='n';l.click();W('n').name='z';W('a').name='n'",
     .went="GET /to from /page",.lands="n"},
    {.name="a name given after the click is too late",.more=FN_N,.act="l.target='late';l.click();W('n').name='late'",
     .went="",.asks=true},
    {.name="the frame removed after it: nothing",.more=FN_N,.act="l.target='n';l.click();E('n').remove()",.went=""},
    {.name="removed and put back: nothing, once a script has touched it (DEBTS.md)",.more=FN_N,
     .act="l.target='n';l.click();var e=E('n');W('n');e.remove();document.body.appendChild(e)",.went=""},
    {.name="a frame taken out and put back before it is a new frame, found",.more=FN_N,
     .act="W('n').name='old';var e=E('n');e.remove();document.body.appendChild(e);l.target='n';l.click()",
     .went="GET /to from /page",.lands="n"},
    {.name="and its old name is gone",.more=FN_N,
     .act="W('n').name='old';var e=E('n');e.remove();document.body.appendChild(e);l.target='old';l.click()",
     .went="",.asks=true},
    {.name="the frame removed by the click's listener is nobody",.more=FN_N,
     .act="l.target='n';l.onclick=function(){E('n').remove()};l.click()",.went="",.asks=true},
    {.name="a frame whose insertion has not come to it is no window",
     .act="var h=document.createElement('div');h.innerHTML='<iframe id=p onload=\"l.click()\"></iframe>"
          "<iframe id=q name=q></iframe>';l.target='q';document.body.appendChild(h)",.went="",.asks=true},

    /* What is aimed at a window is asked for as it acts, and leaves what
     * the page asked of itself alone. */
    {.name="a form's GET to a name nobody has: a window",.act="f.target='w';f.submit()",.went="",.asks=true},
    {.name="and to an address no window can load is the page's own",.act="f.target='w';f.action='mailto:x@example.test';f.submit()",
     .went=""},
    {.name="#p at a name nobody has: a window",.act="l.target='w';l.href='#p';l.click()",.went="",.asks=true},
    {.name="and a form's POST: a window",.act="f.target='w';f.method='post';f.submit()",.went="",.asks=true},
    {.name="and code runs in the page (DIVERGENCES.md)",.act="l.target='w';l.href='javascript:void L(1)';l.click()",.went="",
     .out="1"},
    {.name="a location, then a link to a window: both",.act="location.href='/loc';l.target='w';l.click()",
     .went="page GET /loc from /page",.asks=true},
    {.name="and to _blank: both",.act="location.href='/loc';l.target='_blank';l.click()",.went="page GET /loc from /page",
     .asks=true},
    {.name="the other way about",.act="l.target='_blank';l.click();location.href='/loc'",.went="page GET /loc from /page",
     .asks=true},
    {.name="the frame's src set after the click: the src",.more=FN_N,.act="l.target='n';l.click();E('n').src='/src'",
     .went="GET /src from /page",.lands="n"},
    {.name="and before it: the link",.more=FN_N,.act="E('n').src='/src';l.target='n';l.click()",.went="GET /to from /page",
     .lands="n"},
    {.name="its location set after: the location",.more=FN_N,.act="l.target='n';l.click();W('n').location='/loc'",
     .went="GET /loc from /page",.lands="n"},
    {.name="two links to two frames both go",.attrs=" name=k",.more=FN_N,
     .act="l.target='n';l.click();l.target='k';l.href='/two';l.click()",
     .went="GET /two from /page, GET /to from /page",.lands="n"},
    {.name="a link to a frame and then the page's own: both",.more=FN_N,
     .act="l.target='n';l.click();l.target='';l.href='/mine';l.click()",
     .went="GET /to from /page, page GET /mine from /page"},
    {.name="and the other way about",.more=FN_N,.act="l.click();l.target='n';l.href='/two';l.click()",
     .went="GET /two from /page, page GET /to from /page"},
    {.name="the asking frame removed after it: it goes",.more=FN_N,
     .act="W('a').l.target='n';W('a').l.click();E('a').remove()",.went="GET /to from /k.html",.lands="n"},
    {.name="the asking frame navigates itself as well: both",.by_frame=true,.more=FN_N,
     .act="l.target='n';l.click();location.href='/loc'",.went="GET /loc from /k.html, GET /to from /k.html",.lands="n"},

    /* window.open, by the same rule. */
    {.name="open() finds the page's frame and returns it",.more=FN_N,.act="L(open('/to','n')===W('n'))",
     .went="GET /to from /page",.lands="n",.out="true"},
    {.name="one put in by the same task",.act="var e=F('n');L(open('/to','n')===e.contentWindow)",
     .went="GET /to from /page",.lands="n",.out="true"},
    {.name="one taken out and put back in it",.more=FN_N,
     .act="var e=E('n'),o=W('n');e.remove();document.body.appendChild(e);var w=open('/to','n');L((w===W('n'))+','+(w===o))",
     .went="GET /to from /page",.lands="n",.out="true,false"},
    {.name="a frame of a frame",.more=FN_M,.act="L(open('','g')===W('m').frames[0])",.went="",.out="true"},
    {.name="from a frame, its sibling",.by_frame=true,.more=FN_N,.act="top.L(open('/to','n')===top.W('n'))",
     .went="GET /to from /k.html",.lands="n",.out="true"},
    {.name="its own name",.by_frame=true,.attrs=" name=k",.act="top.L(open('','k')===window)",.went="",.out="true"},
    {.name="the page's",.by_frame=true,.act="top.name='me';top.L(open('','me')===top)",.went="",.out="true"},
    {.name="a sandboxed frame's own frame, of its own origin",.by_frame=true,.attrs=FN_BOXED,
     .act="var e=document.createElement('iframe');e.id=e.name='c';document.body.appendChild(e);"
          "top.L(open('/to','c')===e.contentWindow)",.went="GET /to from /k.html",.lands="a/c",.out="true"},
    {.name="its own frame before a sibling's",.by_frame=true,.more=FN_N,
     .act="var e=document.createElement('iframe');e.id=e.name='n';document.body.appendChild(e);"
          "top.L(open('/to','n')===e.contentWindow)",.went="GET /to from /k.html",.lands="a/n",.out="true"},
    {.name="another origin's, one of its own origin past the page's",.by_frame=true,.url=FW_OTHER,.more=FN_N FN_O,
     .act="open('/to','n')",.went="GET https://other.test/to from https://other.test/k.html",.lands="o"},
};

/* The frame `path` names under the page. */
static Page *fn_at(const char *path) {
    Page *p=&g.page;
    char id[32];
    while (p!=NULL && *path!='\0') {
        size_t n=strcspn(path,"/");
        snprintf(id,sizeof(id),"%.*s",(int)n,path);
        p=frames_of(p,id);
        path+=n+(path[n]=='/');
    }
    return p;
}

/* How many frames of `p`'s tree show an answer (an element `x`). */
static int fn_shown(const Page *p) {
    int n=0;
    for (const Page *c=p->first_child;c!=NULL;c=c->next_sibling)
        n+=(frames_text_in(c,"x")[0]!='\0')+fn_shown(c);
    return n;
}

/* The case's page gone, and the name its window would carry to the next. */
static void fn_drop(void) {
    fw_drop();
    window_name_keep(NULL,0);
}

static void fn_documents(void) {
    fake_answer(NULL,FW_ORIGIN "/m.html",200,FI_HTML_TYPE,"<iframe id=g name=g></iframe>");
    fake_answer(NULL,"https://other.test/m.html",200,FI_HTML_TYPE,"<iframe id=g name=g></iframe>");
    fake_answer(NULL,"https://other.test/o.html",200,FI_HTML_TYPE,"<p>o</p>");
    fake_answer(NULL,FW_ORIGIN "/runs",200,FI_HTML_TYPE,
                "<p id=x>r</p><script>top.document.getElementById('out').textContent='its scripts ran'</script>");
}

static void fn_rows(void) {
    char name[256], more[2048];
    links_popups_t popups=s_popups;
    bool shadow=s_shadow_dom;
    s_popups=LINKS_POPUPS_ASK;
    s_shadow_dom=true;
    for (size_t i=0;i<sizeof(kFnRows)/sizeof(kFnRows[0]);i++) {
        const FnRow *r=&kFnRows[i];
        snprintf(more,sizeof(more),"%s%s",FN_PAGE,r->more!=NULL ? r->more : "");
        fn_documents();
        Page *a=fw_open(r->url!=NULL ? r->url : FW_ORIGIN "/k.html",r->attrs!=NULL ? r->attrs : "",FW_KID,more,true);
        fi_settle();
        fw_from=nfake_requests;
        bool told=r->by_frame ? fw_tell("frames[0]",r->act) : frames_js(r->act);
        bool waited=nfake_requests==fw_from;
        /* Asked as it acts, by the table's count: a page that goes on to
         * another takes its question with it. */
        links_counts_t c;
        memset(&c,0,sizeof(c));
        if (s_links!=NULL) links_counts(s_links,&c);
        const bool asked=c.asked==1;
        fi_settle();
        fi_settle();
        snprintf(name,sizeof(name),"named: %s",r->name);
        const Page *at=r->lands!=NULL ? fn_at(r->lands) : NULL;
        bool landed=r->lands==NULL || (at!=NULL && at!=&g.page && frames_text_in(at,"x")[0]!='\0');
        int shown=fn_shown(&g.page);
        const char *log=r->log!=NULL ? frames_text_in(frames_of(&g.page,"a"),"log") : NULL;
        bool ok=a!=NULL && told && waited && os64_streq(fw_went(),r->went) && landed && (r->lands!=NULL || r->went[0]!='\0' ||
                shown==0) && (r->says==NULL || frames_record_has(r->says)) && (log==NULL || os64_streq(log,r->log)) &&
                (r->out==NULL || os64_streq(probe_text_of("out"),r->out)) && s_pages_followed==0 && s_frames_js==0 &&
                asked==r->asks && (g.asker!=ASK_WINDOW || asked);
        if (!ok) fprintf(stderr,"%s: want [%s] in [%s], told %d, waited %d, waiting %d, landed %d, shown %d, log [%s], "
                         "asked %d, asker %d\n",name,r->went,r->lands!=NULL ? r->lands : "",told,waited,
                         (int)s_pages_followed,landed,shown,log!=NULL ? log : "(not asked)",asked,(int)g.asker);
        fw_check(ok,name);
        if (g.asker==ASK_WINDOW) bar_answered(false);
        fn_drop();
        if (s_links!=NULL) windows_table_free();
    }
    s_popups=popups;
    s_shadow_dom=shadow;
}

/* A name a frame's window.name gave it is the frame's in the next document
 * too, whatever its name attribute says: for the document's own script and
 * for a link that looks for it. */
static void fn_name_kept(void) {
    fn_documents();
    (void)fw_open(FW_ORIGIN "/k.html","",FW_KID,FN_PAGE FN_N,true);
    fi_settle();
    bool named=frames_js("W('n').name='new';W('n').location='/k.html'");
    fi_settle();
    fi_settle();
    fw_check(named && frames_js("document.getElementById('out').textContent=W('n').name+' '+W('n').location.pathname") &&
             os64_streq(probe_text_of("out"),"new /k.html"),"named: a frame's next document has the name its window.name gave it");
    fw_from=nfake_requests;
    bool told=frames_js("l.target='new';l.click()");
    fi_settle();
    fi_settle();
    fw_check(told && os64_streq(fw_went(),"GET /to from /page"),"named: and is found by it");
    fn_drop();
    if (s_links!=NULL) windows_table_free();
}

/* A name open() finds nobody for asks for a window: one nobody has, and one
 * only a frame the asker may not navigate has. */
static void fn_open_asks(void) {
    static const struct { const char *act, *name; bool other; const char *attrs; } rows[]={
        {"open('/to','w')","a name nobody has",false,""},
        {"open('/to','n')","a name only the page's own frame has, asked from another origin's",true,""},
        {"open('/to','n')","a name only a frame its sandbox keeps it from has",false,
         " sandbox='allow-scripts allow-same-origin allow-popups allow-popups-to-escape-sandbox'"},
    };
    char name[200];
    links_popups_t popups=s_popups;
    s_popups=LINKS_POPUPS_ASK;
    for (size_t i=0;i<sizeof(rows)/sizeof(rows[0]);i++) {
        (void)fw_open(rows[i].other ? FW_OTHER : FW_ORIGIN "/k.html",rows[i].attrs,FW_KID,FN_PAGE FN_N,true);
        bool told=fw_tell("frames[0]",rows[i].act);
        bool asked=g.asker==ASK_WINDOW;
        if (asked) bar_answered(false);
        fi_settle();
        snprintf(name,sizeof(name),"named: open() asks for a window for %s",rows[i].name);
        fw_check(told && asked && fw_went()[0]=='\0',name);
        fw_drop();
        if (s_links!=NULL) windows_table_free();
    }
    s_popups=popups;
}

/* With `popups = off` what the page aims at a new window goes in the page
 * itself: it is not let go for a place in the document followed after it,
 * and a place aimed there is one in this document. */
static void fn_popups_off(void) {
    static const struct { const char *act, *went, *name; } rows[]={
        {"l.target='_blank';l.click();l.target='';l.href='#out';l.click()","page GET /to from /page",
         "a _blank link, then one to a place: the first"},
        {"f.target='_blank';f.submit();l.href='#out';l.click()","page GET /send?q=one from /page",
         "a _blank form, then a link to a place: the form"},
        {"location.href='/loc';l.target='_blank';l.href='#out';l.click()","page GET /loc from /page",
         "a location, then a _blank link to a place: the location"},
        {"l.target='_blank';l.href='#out';l.click()","","a _blank link to a place alone moves in the page"},
        {"l.target='w';l.click()","page GET /to from /page","a link to a name nobody has"},
        {"f.target='w';f.submit()","page GET /send?q=one from /page","a form to one"},
        {"f.target='w';f.method='post';f.submit()","page POST /send [q=one] from /page","a form's POST to one"},
        {"l.target='w';l.href='#out';l.click()","","a link to a place at one moves in the page"},
    };
    char name[200];
    links_popups_t popups=s_popups;
    s_popups=LINKS_POPUPS_OFF;
    for (size_t i=0;i<sizeof(rows)/sizeof(rows[0]);i++) {
        (void)fw_open(FW_ORIGIN "/k.html","",FW_KID,FN_PAGE,true);
        bool told=frames_js(rows[i].act);
        fi_settle();
        snprintf(name,sizeof(name),"named: with popups off, %s",rows[i].name);
        fw_check(told && os64_streq(fw_went(),rows[i].went) && g.asker!=ASK_WINDOW &&
                 (strstr(g.page.way.url,"#out")!=NULL)==(rows[i].went[0]=='\0'),name);
        fw_drop();
        if (s_links!=NULL) windows_table_free();
    }
    s_popups=popups;
}

/* A PERSON'S PRESS on the page's own link or button, under each input and
 * with the page's scripts off: neither the lookup nor the follow is a
 * script's. */
static void fn_pressed(int input) {
    static const char *const inputs[]={"scripts off","classic","modern"};
    static const struct { const char *body, *went, *lands, *name; bool opens; } rows[]={
        {"<a href=/to target=n>l</a>","GET /to from /page pressed","n","a link",false},
        {"<a href=/to target=g>l</a>","GET /to from /page pressed","m/g","a link to a frame of a frame",false},
        {"<a href=/to target=w>l</a>","",NULL,"a link to a name nobody has, a window unasked",true},
        {"<form action=/send target=n><input type=hidden name=q value=one><button>go</button></form>",
         "GET /send?q=one from /page pressed","n","a form's button",false},
        {"<form action=/send target=n method=post><input type=hidden name=q value=one><button>go</button></form>",
         "POST /send [q=one] from /page pressed","n","a POST's button",false},
        {"<form action=/send target=w><input type=hidden name=q value=one><button>go</button></form>",
         "",NULL,"a form's to a name nobody has, a window unasked",true},
        {"<form action=/send target=w method=post><input type=hidden name=q value=one><button>go</button></form>",
         "",NULL,"a POST's to one, a window unasked",true},
    };
    char name[200], html[2048];
    for (size_t i=0;i<sizeof(rows)/sizeof(rows[0]);i++) {
        snprintf(html,sizeof(html),"<style>html,body{margin:0}a,button{display:block;width:100px;height:25px;margin:0;border:0;"
                 "padding:0}</style>%s<p id=out></p>" FN_N FN_M,rows[i].body);
        fn_documents();
        probe_modern_off=input!=2;
        frames_load_page(html,FW_ORIGIN "/page",input!=0);
        probe_modern_off=false;
        fi_settle();
        fi_settle();
        forms_place();
        fw_from=nfake_requests;
        fake_resolve=fw_answer;
        fi_ui_click(50,12);
        (void)view_turns();
        links_counts_t c;
        memset(&c,0,sizeof(c));
        if (s_links!=NULL) links_counts(s_links,&c);
        const bool opened=c.opened==1 && c.found==0;
        const bool asked=c.asked!=0 || g.asker!=ASK_NONE;
        /* The window goes before a turn starts it: what it does is the
         * windows' cases'. */
        if (s_links!=NULL) windows_table_free();
        fi_settle();
        fi_settle();
        snprintf(name,sizeof(name),"named (%s): %s pressed",inputs[input],rows[i].name);
        const Page *at=rows[i].lands!=NULL ? fn_at(rows[i].lands) : NULL;
        fw_check(opened==rows[i].opens && !asked && os64_streq(fw_went(),rows[i].went) && s_pages_followed==0 &&
                 fn_shown(&g.page)==(rows[i].lands!=NULL ? 1 : 0) &&
                 (rows[i].lands==NULL || (at!=NULL && frames_text_in(at,"x")[0]!='\0')),name);
        fw_drop();
    }
}

/* A person's press on a javascript: link or form naming a frame no script
 * has touched; with the page's scripts off nothing runs, and that is said. */
static void fn_pressed_code(int input) {
    static const char *const inputs[]={"scripts off","classic","modern"};
    static const struct { const char *body, *name; } rows[]={
        {"<a href=" FN_CODE " target=n>l</a>","a link"},
        {"<form action=" FN_CODE " target=n><button>go</button></form>","a form"},
    };
    char name[200], html[2048];
    for (size_t i=0;i<sizeof(rows)/sizeof(rows[0]);i++) {
        snprintf(html,sizeof(html),"<style>html,body{margin:0}a,button{display:block;width:100px;height:25px;margin:0;border:0;"
                 "padding:0}</style>%s<p id=out></p>" FN_N,rows[i].body);
        probe_modern_off=input!=2;
        frames_load_page(html,FW_ORIGIN "/page",input!=0);
        probe_modern_off=false;
        fi_settle();
        fi_settle();
        forms_place();
        fw_from=nfake_requests;
        fi_ui_click(50,12);
        (void)view_turns();
        fi_settle();
        fi_settle();
        snprintf(name,sizeof(name),"named (%s): %s of code pressed, at a frame no script has touched",inputs[input],rows[i].name);
        const char *out=frames_text_in(&g.page,"out");
        fw_check(os64_streq(out,input!=0 ? "ran in about:blank" : "") && fw_went()[0]=='\0' && s_frames_js==0 &&
                 frames_record_has("not run: a javascript: address")==(input==0),name);
        fw_drop();
    }
}

/* Code aimed by name where `require-trusted-types-for 'script'` holds is
 * judged as code in place is, by the document that would run it, its window
 * made for it or there already (TRUSTED_TYPES.md § 5.6, row 28; Chrome 159
 * in tools/tt_captures/chrome_hand_jsurl.txt, a link of the page aimed at
 * the frame). */
static void fn_code_judged(void) {
    #define FN_TT "require-trusted-types-for 'script'"
    #define FN_META "<meta http-equiv=Content-Security-Policy content=\"" FN_TT "\">"
    #define FN_SAME ".createPolicy('default',{createScript:function(s){return s}});"
    static const struct { const char *name, *head, *frame, *act, *out; } rows[]={
        {"in place: it runs nothing",FN_META,"","l.href=" FN_CODE ";l.click()",""},
        {"nor in the frame a link names, which no script has touched",FN_META,"","l.target='n';l.href=" FN_CODE ";l.click()",""},
        {"nor a form",FN_META,"","f.target='n';f.action=" FN_CODE ";f.submit()",""},
        {"nor open()",FN_META,"","open(" FN_CODE ",'n')",""},
        {"nor in one a script has touched",FN_META,"","W('n');l.target='n';l.href=" FN_CODE ";l.click()",""},
        {"the page's own default policy is not asked for the frame's code",FN_META,"",
         "trustedTypes" FN_SAME "l.target='n';l.href=" FN_CODE ";l.click()",""},
        {"the frame's is, and it runs",FN_META,"",
         "W('n').trustedTypes" FN_SAME "l.target='n';l.href=" FN_CODE ";l.click()","ran in about:blank"},
        {"nor in a frame whose own response asks for it","","Content-Security-Policy: " FN_TT "\r\n",
         "l.target='n';l.href=" FN_CODE ";l.click()",""},
        {"where nothing asks for them it runs in a document of an address","","X-A: b\r\n",
         "l.target='n';l.href=" FN_CODE ";l.click()","ran in " FW_ORIGIN "/n.html"},
        {"and under a page that asks, in one whose response does not",FN_META,"X-A: b\r\n",
         "l.target='n';l.href=" FN_CODE ";l.click()","ran in " FW_ORIGIN "/n.html"},
    };
    char name[200], html[2048], headers[256];
    for (size_t i=0;i<sizeof(rows)/sizeof(rows[0]);i++) {
        const bool served=rows[i].frame[0]!='\0';
        snprintf(headers,sizeof(headers),"Content-Type: text/html\r\n%s",rows[i].frame);
        if (served) fake_answer(NULL,FW_ORIGIN "/n.html",200,headers,"<p id=x>n</p>");
        /* The act is a script of the page's own: frames_js's is a
         * javascript: address of the page, which is judged too. */
        snprintf(html,sizeof(html),"%s<p id=out></p><p id=did></p>" FN_PAGE "<iframe id=n name=n%s></iframe>"
                 "<script>setTimeout(function(){%s;E('did').textContent='asked'},1000)</script>",rows[i].head,
                 served ? " src=/n.html" : "",rows[i].act);
        frames_load_page(html,FW_ORIGIN "/page",true);
        fi_settle();
        fi_settle();
        check(probe_text_of("did")[0]=='\0',"named, trusted types asked for: the frame is there before the act");
        now_ms+=1000;
        fi_settle();
        fi_settle();
        snprintf(name,sizeof(name),"named, trusted types asked for: %s",rows[i].name);
        fw_check(os64_streq(probe_text_of("did"),"asked") && os64_streq(probe_text_of("out"),rows[i].out) && s_frames_js==0,
                 name);
        fw_drop();
    }
    #undef FN_TT
    #undef FN_META
    #undef FN_SAME
}

/* A page its response sandboxes finds its own frames, of its origin or not,
 * and a frame of one of them. */
static void fn_page_sandboxed(void) {
    static const char *const names[]={"n","m","g"}, *const lands[]={"n","m","m/g"};
    char name[200], act[64];
    for (size_t i=0;i<3;i++) {
        fn_documents();
        (void)fw_open(FW_ORIGIN "/k.html","",FW_KID,FN_PAGE FN_N "<iframe id=m name=m src=/m.html></iframe>",true);
        fi_settle();
        g.page.sandbox=WAY_SANDBOX_ALL&~(uint32_t)(WAY_SANDBOX_SCRIPTS|WAY_SANDBOX_ORIGIN);
        fw_from=nfake_requests;
        snprintf(act,sizeof(act),"l.target='%s';l.click()",names[i]);
        bool told=frames_js(act);
        fi_settle();
        fi_settle();
        const Page *at=fn_at(lands[i]);
        snprintf(name,sizeof(name),"named: a sandboxed page finds its frame %s",lands[i]);
        fw_check(told && os64_streq(fw_went(),"GET /to from /page") && at!=NULL && frames_text_in(at,"x")[0]!='\0',name);
        fn_drop();
    }
}

/* The page's scripts ended by their budget while a frame a script had
 * touched, and renamed, is shown: its context's name went with them, and a
 * person's press on a link finds it by the name it was born with. */
static void fn_scripts_ended(void) {
    frames_load_page("<style>html,body{margin:0}a{display:block;width:100px;height:25px}</style>"
                     "<a href=/to target=n>l</a><p id=out></p>" FN_N,FW_ORIGIN "/page",true);
    fi_settle();
    bool told=frames_js("document.getElementById('n').contentWindow.name='z'");
    yonder_scripts_set_execution_ms(g.page.scripts,50);
    clock_step=1000;                     /* the deadline ends it */
    (void)frames_js("for(;;){}");
    clock_step=0;
    frames_turn();
    const Page *n=frames_of(&g.page,"n");
    bool ended=!scripts_live() && n!=NULL && n->frame_host!=NULL && yonder_frame_binding(n->frame_host)==NULL;
    fw_from=nfake_requests;
    fake_resolve=fw_answer;
    /* The failure said in the window has moved the view down. */
    fi_ui_click(g.view.bounds.x+50,g.view.bounds.y+12);
    (void)view_turns();
    fi_settle();
    fi_settle();
    n=frames_of(&g.page,"n");
    fw_check(told && ended && os64_streq(fw_went(),"GET /to from /page pressed") && n!=NULL &&
             frames_text_in(n,"x")[0]!='\0',"named: with the page's scripts ended, a pressed link finds a frame they touched");
    fn_drop();
}

/* With `frames` off an iframe is no window, and the page's own name is the
 * one name there is. */
static void fn_frames_off(void) {
    static const struct { const char *act, *out, *name; } rows[]={
        {"l.target='n';l.click()","","a link aimed at an iframe's name goes in place"},
        {"window.name='me';l.target='me';l.click()","","a link aimed at the page's own"},
        {"window.name='me';document.getElementById('out').textContent=open('/to','me')===window","true",
         "open() with the page's own name is the page"},
    };
    char name[200];
    for (size_t i=0;i<sizeof(rows)/sizeof(rows[0]);i++) {
        frames_load_page("<p id=out></p>" FN_PAGE FN_N,FW_ORIGIN "/page",true);
        fi_settle();
        fw_from=nfake_requests;
        bool told=frames_js(rows[i].act);
        snprintf(name,sizeof(name),"named (frames off): %s",rows[i].name);
        const bool answered=os64_streq(probe_text_of("out"),rows[i].out);
        fi_settle();
        fw_check(told && answered && os64_streq(fw_went(),"page GET /to from /page"),name);
        fn_drop();
    }
}

/* NO MEMORY: each allocation refused in turn, from a frame put in the page
 * by the task to its request, the name looked up between. The form goes
 * whole, to the frame or, one that could not be born having no name, to a
 * window, which is asked about, or not at all; nothing waits, and the heap
 * comes back. */
static void fn_refusals(void) {
    unsigned rows=0, framed=0, asked=0, left=0;
    char name[200];
    links_popups_t popups=s_popups;
    s_popups=LINKS_POPUPS_ASK;
    for (size_t cut=0;cut<=8000;cut+=cut<120 ? 1 : 41) {
        size_t before=live;
        Page *a=fw_open(FW_ORIGIN "/k.html","",FW_KID,FN_PAGE,true);
        check(a!=NULL && frames_js("setTimeout(function(){F('n');f.target='n';f.method='post';f.submit()},0)"),
              "named refusal: a submission queued");
        if (cut!=0) cut_arm(&engine_cut,attempts+cut);
        (void)script_turn();
        frames_turn();
        bool reached=cut!=0 && cut_end(&engine_cut);
        fi_settle();
        fi_settle();
        const char *was=fw_went();
        bool in_frame=os64_streq(was,"POST /send [q=one] from /page"), a_window=g.asker==ASK_WINDOW;
        if (in_frame) framed++; else if (a_window) asked++; else left++;
        snprintf(name,sizeof(name),"named refusal %zu: a form goes whole or not at all, and waits nowhere",cut);
        fw_check((in_frame ? !a_window : strstr(was,"/send")==NULL) && s_pages_followed==0,name);
        if (a_window) bar_answered(false);
        fw_drop();
        if (s_links!=NULL) windows_table_free();
        snprintf(name,sizeof(name),"named refusal %zu: the page's drop gives the heap back",cut);
        check(cut==0 || live==before,name);
        if (cut==0) { check(in_frame,"named refusal: uncut, the form goes in the frame"); continue; }
        if (!reached) break;
        rows++;
    }
    s_popups=popups;
    printf("named refusal: %u allocations refused, the first 120 each; the form went to the frame %u times, a window was "
           "asked about %u, %u did not go\n",rows,framed,asked,left);
    check(rows>0 && framed>1 && left>0,"named refusal: the sweep reached the ask's allocations");
}

static void frames_named_cases(void) {
    if (!s_frames_switch) {
        fn_frames_off();
        return;
    }
    fn_rows();
    fn_name_kept();
    fn_open_asks();
    fn_popups_off();
    for (int input=0;input<3;input++) fn_pressed(input);
    for (int input=0;input<3;input++) fn_pressed_code(input);
    fn_code_judged();
    fn_page_sandboxed();
    fn_scripts_ended();
    fn_refusals();
}

/* A WORKER'S SECURE CONTEXT IS ITS OWNER'S (WORKERS.md § Secure contexts):
 * yonder's half of it, included by test_yonder_scripts_host.c after the
 * workers' page cases, whose helpers it uses. The answers are Chrome 159's
 * and Firefox's, which agree on every row here: the frames-f3 kit's
 * chrome_f37wc_*.txt and firefox_f37wc_*.txt, and *_f37sf_*.txt for a frame
 * that owns the worker. The bytes and the errors are Chrome's in the first. */

typedef enum { SECURE_BY_PAGE, SECURE_BY_BLANK, SECURE_BY_SRCDOC, SECURE_BY_SANDBOXED } SecureOwner;
typedef enum { SECURE_AT_OWN, SECURE_AT_BLOB, SECURE_AT_DATA } SecureAddress;
static const char *const kSecureOwners[]={"page","about:blank frame","srcdoc frame","sandboxed frame"};
static const char *const kSecureAddresses[]={"its server's address","a blob: address","a data: address"};
static const char *const kSecureAsks[]={"'/own.js'","URL.createObjectURL(new Blob(['0']))","'data:text/javascript,0'"};
static const char *const kSecureTails[]={"/own.js",NULL,"data:text/javascript,0"};

/* The one worker script asked for, landed as `source`, whatever its
 * address: a blob: one's is known when it is made. */
static bool secure_land(SecureAddress at, const char *source) {
    char url[256];
    if(nscript_jobs!=1) return false;
    os64_strcopy(url,sizeof(url),script_jobs[0].job->url);
    if(at==SECURE_AT_BLOB ? strncmp(url,"blob:",5)!=0 : strstr(url,kSecureTails[at])==NULL) return false;
    return script_land(url,source);
}

/* What a worker of `owner` at `at` answers on the page at `page`: its
 * owner's isSecureContext, its own, and whether it has the members that are
 * there only in a secure context. */
static void secure_row(const char *page, SecureOwner owner, SecureAddress at, bool want) {
    char html[2048], script[1024], what[256], wanted[64];
    snprintf(script,sizeof(script),"var w=new Worker(%s);w.onmessage=function(e){"
        "parent.postMessage(isSecureContext+' '+e.data,'*')}",kSecureAsks[at]);
    snprintf(what,sizeof(what),"workers secure: %s's %s, a worker at %s",page,kSecureOwners[owner],kSecureAddresses[at]);
    snprintf(html,sizeof(html),"<p id=out>before</p><script>onmessage=function(e){"
        "document.getElementById('out').textContent=e.data}</script>%s%s%s",
        owner==SECURE_BY_PAGE ? "<script>" : owner==SECURE_BY_BLANK ? "<iframe id=a></iframe>"
        : owner==SECURE_BY_SRCDOC ? "<iframe id=a srcdoc=\"<script>"
                                  : "<iframe id=a sandbox=allow-scripts srcdoc=\"<script>",
        owner==SECURE_BY_BLANK ? "" : script,
        owner==SECURE_BY_PAGE ? "</script>" : owner==SECURE_BY_BLANK ? "" : "</script>\"></iframe>");
    probe_url=page;
    workers_page(html);
    probe_url=NULL;
    while(script_turn()) {}         /* the page's second script */
    if(owner!=SECURE_BY_PAGE) frames_scripts_settle();
    if(owner==SECURE_BY_BLANK) {
        char into[1536];
        snprintf(into,sizeof(into),"var d=document.getElementById('a').contentDocument,s=d.createElement('script');"
            "s.text=\"%s\";(d.body||d.documentElement).appendChild(s)",script);
        check(frames_js(into),what);
    }
    check(secure_land(at,"postMessage([isSecureContext,typeof crypto.subtle,typeof crypto.randomUUID,"
        "typeof CryptoKey,typeof SubtleCrypto].join(' '))"),what);
    check(workers_settle(),what);
    snprintf(wanted,sizeof(wanted),"%s %s",want ? "true" : "false",
        want ? "true object function function function" : "false undefined undefined undefined undefined");
    check(probe_text_is("out",wanted),what);
    if(!probe_text_is("out",wanted)) fprintf(stderr,"%s read [%s], wanted [%s]\n",what,probe_text_of("out"),wanted);
    workers_page_drop();
}

static void workers_secure_owner_cases(void) {
    static const char *const kPages[]={"https://fixture.test/page","http://fixture.test/page"};
    for(int page=0;page<2;page++)
        for(int at=SECURE_AT_OWN;at<=SECURE_AT_DATA;at++) {
            secure_row(kPages[page],SECURE_BY_PAGE,(SecureAddress)at,page==0);
            if(!s_frames_switch) continue;
            secure_row(kPages[page],SECURE_BY_BLANK,(SecureAddress)at,page==0);
            secure_row(kPages[page],SECURE_BY_SRCDOC,(SecureAddress)at,page==0);
        }
    /* A sandboxed frame's origin is opaque, so it starts a worker at a
     * data: address alone (worker.c script_allowed). */
    if(!s_frames_switch) return;
    secure_row(kPages[0],SECURE_BY_SANDBOXED,SECURE_AT_DATA,true);
    secure_row(kPages[1],SECURE_BY_SANDBOXED,SECURE_AT_DATA,false);
}

/* The answer of the frame `id` of `holder`, by its binding: a sandboxed
 * about:blank frame runs no script of its own and its holder may not read
 * it. */
static void secure_frame_is(Page *holder, const char *id, const char *page, bool want) {
    char what[160];
    Page *c=holder!=NULL ? frames_of(holder,id) : NULL;
    os64_dom_t *binding=c!=NULL && c->frame_host!=NULL ? yonder_frame_binding(c->frame_host) : NULL;
    snprintf(what,sizeof(what),"frames secure: %s's frame %s is %s secure context",page,id,want ? "a" : "no");
    check(binding!=NULL && os64_dom_secure_context(binding)==want,what);
}

/* A FRAME'S DOCUMENT WITH NO ADDRESS OF ITS OWN takes its holder's answer,
 * its origin opaque or not (Chrome 159's and Firefox's: the frames-f3 kit's
 * chrome_f37sf_*.txt and firefox_f37sf_*.txt, a row a frame here): made
 * with its frame (`blank` and `asked`) or by a navigation of it (the rest).
 * What a script in one finds is told to the page. */
static void frames_secure_case(const char *page, bool want) {
#define SECURE_SAYS "<script>top.postMessage(isSecureContext+' '+typeof crypto.subtle,'*')</script>"
/* A frame with no script of its own has a window once one is asked for. */
#define SECURE_ASKS "<script>for(var i=0;i<frames.length;i++)frames[i].closed</script>"
    static const char html[]="<p id=out></p><script>onmessage=function(e){var o=document.getElementById('out');"
        "o.textContent+=(o.textContent?', ':'')+e.data}</script>"
        "<iframe id=sandboxed sandbox=allow-scripts srcdoc=\"" SECURE_SAYS "\"></iframe>"
        "<iframe id=blank sandbox=allow-scripts></iframe>"
        "<iframe id=asked sandbox=allow-scripts src=about:blank></iframe>"
        "<iframe id=origin sandbox='allow-scripts allow-same-origin' srcdoc=\"" SECURE_SAYS "\"></iframe>"
        "<iframe id=holder sandbox=allow-scripts srcdoc=\"" SECURE_SAYS
        "<iframe id=sandboxed sandbox=allow-scripts srcdoc='<p>x'></iframe>"
        "<iframe id=srcdoc srcdoc='<p>x'></iframe><iframe id=blank></iframe>" SECURE_ASKS "\"></iframe>" SECURE_ASKS;
#undef SECURE_SAYS
#undef SECURE_ASKS
    const char *said=want ? "true object, true object, true object"
                          : "false undefined, false undefined, false undefined";
    probe_url=page;
    workers_page(html);
    probe_url=NULL;
    while(script_turn()) {}
    frames_scripts_settle();
    static const char *const ids[]={"sandboxed","blank","asked","origin","holder"};
    for(size_t i=0;i<sizeof(ids)/sizeof(*ids);i++) secure_frame_is(&g.page,ids[i],page,want);
    Page *holder=frames_of(&g.page,"holder");
    static const char *const inner[]={"sandboxed","srcdoc","blank"};
    for(size_t i=0;i<sizeof(inner)/sizeof(*inner);i++) secure_frame_is(holder,inner[i],page,want);
    check(probe_text_is("out",said),"frames secure: each script finds isSecureContext and crypto.subtle to agree");
    if(!probe_text_is("out",said)) fprintf(stderr,"frames secure: %s read [%s]\n",page,probe_text_of("out"));
    workers_page_drop();
}

/* The holder answers, not the page at the top: a data: document in a
 * secure page's frame is no secure context, and neither are the srcdoc and
 * the about:blank it holds, the srcdoc its script takes a frame to
 * (`went`), nor a worker it starts (Chrome 159's; Firefox calls them all
 * secure). */
static void frames_secure_held_case(void) {
    probe_url="https://fixture.test/page";
    workers_page("<p id=out></p><script>onmessage=function(e){document.getElementById('out').textContent=e.data}</script>"
        "<iframe id=data src=\"data:text/html,<p>x<iframe id=srcdoc srcdoc='<p>x'></iframe>"
        "<iframe id=blank></iframe><iframe id=went></iframe><script>frames[0].closed;frames[1].closed;"
        "frames[2].closed;document.getElementById('went').srcdoc='<p>y';"
        "var w=new Worker('data:text/javascript,0');w.onmessage=function(e){top.postMessage(e.data,'*')}</script>\"></iframe>");
    probe_url=NULL;
    while(script_turn()) {}
    frames_scripts_settle();
    check(secure_land(SECURE_AT_DATA,"postMessage(isSecureContext+' '+typeof crypto.subtle)"),
        "frames secure: a data: document's worker is asked for");
    check(workers_settle(),"frames secure: a data: document's worker comes to rest");
    check(probe_text_is("out","false undefined"),"frames secure: a data: document's worker is no secure context");
    secure_frame_is(&g.page,"data","https://fixture.test/page",false);
    Page *holder=frames_of(&g.page,"data");
    secure_frame_is(holder,"srcdoc","a data: document",false);
    secure_frame_is(holder,"blank","a data: document",false);
    secure_frame_is(holder,"went","a data: document",false);
    workers_page_drop();
}

/* THE MEMBER SET: every name reached from a worker's global, each once,
 * with its shape, so that what a blob: or data: worker has can be held to
 * what the worker at its own address has, name for name. The three run one
 * text, so its own names are in all three. */
#define SECURE_CENSUS "var rows=[],seen=new Set();(function walk(o,p){" \
    "if(o===null||(typeof o!=='object'&&typeof o!=='function')||seen.has(o))return;seen.add(o);" \
    "Reflect.ownKeys(o).forEach(function(k){var d=Object.getOwnPropertyDescriptor(o,k),n=p+'.'+String(k);" \
    "rows.push(n+' '+('value' in d?typeof d.value:(d.get?'g':'')+(d.set?'s':''))+(d.enumerable?'e':'')+" \
    "(d.configurable?'c':'')+(d.writable?'w':''));" \
    "walk('value' in d?d.value:d.get,n);walk(d.set,n)});walk(Object.getPrototypeOf(o),p+'.^')})(self,'self');" \
    "[navigator,performance,location,crypto,crypto.subtle].forEach(function(o,i){if(!o)return;" \
    "for(var at=o;at!==null;at=Object.getPrototypeOf(at))Reflect.ownKeys(at).forEach(function(k){" \
    "rows.push(i+' '+String(k))})});postMessage(rows.sort().join('\\n'))"

/* The three censuses on a page at `page`: `out` says whether a blob: and a
 * data: worker's equal the own-address worker's, how many rows that has is
 * in `count`, and the page's `members` names what is there of those only a
 * secure context has. */
static void secure_census(const char *page, const char *members) {
    static const char html[]="<p id=out>before</p><p id=members>none</p><p id=count>0</p><script>var said=[],n=0;"
        "[" /* own, blob:, data: */ "'/own.js',URL.createObjectURL(new Blob(['0'])),'data:text/javascript,0']"
        ".forEach(function(u,i){var w=new Worker(u);w.onmessage=function(e){said[i]=e.data;w.terminate();if(++n<3)return;"
        "var put=function(id,t){document.getElementById(id).textContent=t};"
        "var own=said[0].split('\\n'),less=function(a,b){return a.filter(function(r){return b.indexOf(r)<0})},"
        "differ=[1,2].map(function(k){var s=said[k].split('\\n');return less(own,s).concat(less(s,own)).slice(0,6).join('; ')});"
        "put('out',said[0]===said[1]&&said[0]===said[2]?'same':'blob: '+differ[0]+' data: '+differ[1]);"
        "put('count',own.length>1000?'many':String(own.length));"
        "put('members',['0 deviceMemory','0 userAgentData','3 randomUUID','3 subtle','4 digest','4 wrapKey']"
        ".filter(function(m){return own.indexOf(m)>=0}).join()||'none')}})</script>";
    const char *chrome=NULL;
    for(size_t i=0;i<yonder_agent_npresets();i++)
        if(way_chrome_major(yonder_agent_preset(i)->agent)!=0) chrome=yonder_agent_preset(i)->agent;
    check(chrome!=NULL,"workers secure: a Chrome agent among the presets");
    uint64_t memory=s_memory;
    s_memory=(uint64_t)16<<30;
    probe_agent=chrome; probe_url=page;
    workers_page(html);
    probe_agent=NULL; probe_url=NULL;
    check(nscript_jobs==3,"workers secure census: three workers ask for their scripts");
    while(nscript_jobs>0) {
        char url[256];
        os64_strcopy(url,sizeof(url),script_jobs[0].job->url);
        if(!script_land(url,SECURE_CENSUS)) break;
    }
    check(workers_settle(),"workers secure census: the workers come to rest");
    check(probe_text_is("out","same"),
        "workers secure census: a blob: and a data: worker have what the own-address worker has, name for name");
    if(!probe_text_is("out","same")) fprintf(stderr,"workers secure census (%s): %s\n",page,probe_text_of("out"));
    check(probe_text_is("count","many"),"workers secure census: the walk reached the global's interfaces");
    check(probe_text_is("members",members),"workers secure census: the members of a secure context alone");
    if(!probe_text_is("members",members)) fprintf(stderr,"workers secure census (%s): members %s\n",page,probe_text_of("members"));
    workers_page_drop();
    s_memory=memory;
}

/* One operation of each algorithm in a blob: worker, on the bytes 1, 2, 3,
 * against Chrome's answers for the same inputs (the kit's
 * f37jwc_worker.js), and the errors it throws. */
static void workers_secure_subtle_case(void) {
    static const char source[]=
        "var S=crypto.subtle,d=new Uint8Array([1,2,3]),said=[];"
        "var hex=function(b){return Array.from(new Uint8Array(b)).map(function(x){return x.toString(16).padStart(2,'0')}).join('')};"
        "var row=async function(n,want,f){var got;try{got=await f()}catch(e){got=e.name+(e instanceof Error?'':', another realm')}"
        "if(got!==want)said.push(n+' '+got)};"
        "var raw=function(n,a,u){return S.importKey('raw',new Uint8Array(n),a,true,u)};"
        "(async function(){"
        "await row('SHA-1','7037807198c22a7d2b0807371d763779a84fdfcf',async function(){return hex(await S.digest('SHA-1',d))});"
        "await row('SHA-256','039058c6f2c0cb492c533b0a4d14ef77cc0f78abccced5287d84a1a2011cfb81',"
        "async function(){return hex(await S.digest('SHA-256',d))});"
        "await row('SHA-384','86229dc6d2ffbeac7380744154aa700291c064352a0dbdc77b9ed3f2c8e1dac4dc325867d39ddff1d2629b7a393d47f6',"
        "async function(){return hex(await S.digest('SHA-384',d))});"
        "await row('SHA-512','27864cc5219a951a7a6e52b8c8dddf6981d098da1658d96258c870b2c88dfbcb51841aea172a28bafa6a79731165584677066045c959ed0f9929688d04defc29',"
        "async function(){return hex(await S.digest('SHA-512',d))});"
        "var want={'AES-GCM':'028ad9e9e7b7580787b35923bbbaef2009b0bc','AES-CBC':'c1b3927c67512c32e2d947e78cd3d229','AES-CTR':'67eb48'};"
        "for(let a in want)await row(a,want[a]+' 010203',async function(){var k=await raw(16,a,['encrypt','decrypt']);"
        "var p={name:a,iv:new Uint8Array(a==='AES-GCM'?12:16),counter:new Uint8Array(16),length:64},c=await S.encrypt(p,k,d);"
        "return hex(c)+' '+hex(await S.decrypt(p,k,c))});"
        "await row('HMAC','c25cf64db0f3339e7e80fbd6e0be879956a6a3d7e4987a2a4d01fb90f27b5639 true',async function(){"
        "var k=await raw(32,{name:'HMAC',hash:'SHA-256'},['sign','verify']),s=await S.sign('HMAC',k,d);"
        "return hex(s)+' '+await S.verify('HMAC',k,s,d)});"
        "await row('PBKDF2','55f1bd72253f39854eb6cd9b333f0b90',async function(){return hex(await S.deriveBits("
        "{name:'PBKDF2',hash:'SHA-256',salt:d,iterations:10},await S.importKey('raw',d,'PBKDF2',false,['deriveBits']),128))});"
        "await row('HKDF','874164ded02e54839e3036088ccd5bcf',async function(){return hex(await S.deriveBits("
        "{name:'HKDF',hash:'SHA-256',salt:d,info:d},await S.importKey('raw',d,'HKDF',false,['deriveBits']),128))});"
        "await row('AES-KW','bf3b77b5e90caa9f5009fe9626e4efe20ded75ee3b1ac0d5',async function(){"
        "return hex(await S.wrapKey('raw',await raw(16,'AES-GCM',['encrypt']),await raw(16,'AES-KW',['wrapKey']),'AES-KW'))});"
        "await row('ECDSA','true',async function(){var k=await S.generateKey({name:'ECDSA',namedCurve:'P-256'},false,['sign','verify']),"
        "p={name:'ECDSA',hash:'SHA-256'};return String(await S.verify(p,k.publicKey,await S.sign(p,k.privateKey,d),d))});"
        "await row('ECDH','true',async function(){var make=function(){return S.generateKey({name:'ECDH',namedCurve:'P-256'},false,['deriveBits'])},"
        "x=await make(),y=await make(),bits=function(p,q){return S.deriveBits({name:'ECDH',public:p.publicKey},q.privateKey,256)};"
        "return String(hex(await bits(x,y))===hex(await bits(y,x)))});"
        "await row('a name no algorithm has','NotSupportedError',function(){return S.digest('NOPE',d)});"
        "await row('no argument','TypeError',function(){return S.digest()});"
        "await row('another receiver','TypeError',function(){return S.digest.call({},'SHA-1',d)});"
        "await row('a usage the algorithm has not','SyntaxError',function(){return raw(16,'AES-GCM',['sign'])});"
        "await row('a tag that does not match','OperationError',async function(){"
        "return S.decrypt({name:'AES-GCM',iv:new Uint8Array(12)},await raw(16,'AES-GCM',['decrypt']),new Uint8Array(20))});"
        "await row('too much randomness','QuotaExceededError',function(){return crypto.getRandomValues(new Uint8Array(65537))});"
        "await row('floats','TypeMismatchError',function(){return crypto.getRandomValues(new Float32Array(4))});"
        "postMessage(said.join('; ')||'all as Chrome')})()";
    workers_page("<p id=out>before</p><script>var w=new Worker(URL.createObjectURL(new Blob(['0'])));"
        "w.onmessage=function(e){document.getElementById('out').textContent=e.data}</script>");
    check(secure_land(SECURE_AT_BLOB,source),"workers secure: the ciphers' script is landed");
    check(workers_settle(),"workers secure: the ciphers come to rest");
    check(probe_text_is("out","all as Chrome"),"workers secure: one operation of each algorithm in a blob: worker");
    if(!probe_text_is("out","all as Chrome")) fprintf(stderr,"workers secure: %s\n",probe_text_of("out"));
    workers_page_drop();
}

/* terminate() with an answer queued: the digest is done and its promise
 * waits for the worker's next task, which never comes: the worker has run
 * its script and nothing after it. That count is what says so, since the
 * page would hear nothing of a terminated worker's either way. The worker
 * holds its own turn until then, so that the answer cannot be given first. */
static void workers_secure_terminate_case(void) {
    workers_page("<p id=out>before</p><script>var heard=[],w=new Worker(URL.createObjectURL(new Blob(['0'])));"
        "w.onmessage=function(e){heard.push(e.data);w.terminate();"
        "document.getElementById('out').textContent=heard.join()}</script>");
    check(secure_land(SECURE_AT_BLOB,"crypto.subtle.digest('SHA-1',new Uint8Array(1)).then(function(){postMessage('settled')});"
        "postMessage('asked');for(;;){}"),"workers secure: the asking script is landed");
    check(workers_settle(),"workers secure: the terminated worker comes to rest");
    check(probe_text_is("out","asked"),"workers secure: the page hears nothing after it terminated the worker");
    check(javascript_record_has(": ran 1 tasks in "),
        "workers secure: a worker terminated with an answer queued runs no task to give it");
    check(javascript_record_has("1 terminated"),"workers secure: and its end is a termination");
    workers_page_drop();
}

/* A member a worker's navigator has not is told as WorkerNavigator's, and
 * a blob: worker of a secure page misses none of a secure context's. */
static void workers_secure_missing_case(void) {
    workers_page("<p id=out>before</p><script>var w=new Worker(URL.createObjectURL(new Blob(['0'])));"
        "w.onmessage=function(e){document.getElementById('out').textContent=e.data;w.terminate()}</script>");
    check(secure_land(SECURE_AT_BLOB,"postMessage([typeof navigator.usb,typeof crypto.subtle,typeof crypto.randomUUID,"
        "typeof CryptoKey].join())"),"workers secure: the reading script is landed");
    check(workers_settle(),"workers secure: the reading worker comes to rest");
    check(probe_text_is("out","undefined,object,function,function"),"workers secure: what the reading worker found");
    check(javascript_record_has("MISSING worker-member WorkerNavigator.usb (1)"),
        "workers secure: a worker's navigator is a WorkerNavigator in the record");
    check(!javascript_record_has("worker-member Navigator.") && !javascript_record_has("worker-member Crypto.") &&
          !javascript_record_has("worker-global CryptoKey"),
        "workers secure: and the record has none of a secure context's members missing");
    workers_page_drop();
}

static void workers_secure_cases(void) {
    workers_secure_owner_cases();
    if(s_frames_switch) {
        frames_secure_case("https://fixture.test/page",true);
        frames_secure_case("http://fixture.test/page",false);
        frames_secure_held_case();
    }
    secure_census("https://fixture.test/page","0 deviceMemory,0 userAgentData,3 randomUUID,3 subtle,4 digest,4 wrapKey");
    secure_census("http://fixture.test/page","none");
    workers_secure_subtle_case();
    workers_secure_terminate_case();
    workers_secure_missing_case();
}

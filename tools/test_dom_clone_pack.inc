/* WO.1, THE PACKED CLONE (clone_pack.c): a record written in one runtime,
 * packed, unpacked in another and read there. The sender's fixture is gone
 * before the receiver's is made, so nothing but the bytes crosses; every
 * pack the receiver takes is packed again and must give the same bytes
 * (the form has one spelling for each value), and only then read.
 *
 * The seam is libdom's internal calls (internal.h, which an earlier case
 * file includes). */
typedef DUnpackRefusal PackRefusal;
#define PR_NONE D_UNPACK_NONE
#define PR_TOO_LONG D_UNPACK_TOO_LONG
#define PR_HEADER D_UNPACK_HEADER
#define PR_SHORT D_UNPACK_SHORT
#define PR_VARINT D_UNPACK_VARINT
#define PR_BOUND D_UNPACK_BOUND
#define PR_TAG D_UNPACK_TAG
#define PR_TEXT D_UNPACK_TEXT
#define PR_KEY D_UNPACK_KEY
#define PR_REFERENCE D_UNPACK_REFERENCE
#define PR_VIEW D_UNPACK_VIEW
#define PR_CHILD D_UNPACK_CHILD
#define PR_SHAPE D_UNPACK_SHAPE
static const char *const kPackRules[] = {"none", "too long", "header", "short", "varint", "bound", "tag", "text",
                                         "key", "reference", "view", "child", "shape"};
#define PACK_MAX ((size_t)D_CLONE_PACK_MAX)
/* The engine both fixtures run with: the cases at the bounds hold a 16 MiB
 * buffer, a million-item record or a 200,000-deep graph. */
#define PACK_ENGINE_CAP ((size_t)384 << 20)
#define PACK_ASSERT "function ok(x,m){if(!x)throw Error(m||'assertion');}"

static JSContext *pack_task(DomFixture *f)
{
    os64_js_outcome_t outcome;
    if (os64_js_task_begin(f->runtime, OS64_JS_ABI_ID, "clone pack", &outcome) != OS64_JS_OK) return NULL;
    return os64_js_context(f->runtime, OS64_JS_ABI_ID, &outcome);
}

static void pack_task_end(DomFixture *f)
{
    os64_js_outcome_t outcome;
    os64_js_task_end(f->runtime, OS64_JS_ABI_ID, &outcome);
}

static JSValue pack_global(JSContext *ctx, const char *name)
{
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue value = JS_GetPropertyStr(ctx, global, name);
    JS_FreeValue(ctx, global);
    return value;
}

/* The pending exception's name, the exception cleared. */
static void pack_exception_name(JSContext *ctx, char *name, size_t cap)
{
    JSValue exception = JS_GetException(ctx);
    JSValue got = JS_IsObject(exception) ? JS_GetPropertyStr(ctx, exception, "name") : JS_UNDEFINED;
    const char *text = JS_IsString(got) ? JS_ToCString(ctx, got) : NULL;
    snprintf(name, cap, "%s", text != NULL ? text : "(not an error)");
    if (text != NULL) JS_FreeCString(ctx, text);
    JS_FreeValue(ctx, got);
    JS_FreeValue(ctx, exception);
}

typedef struct {
    uint8_t *bytes;            /* the harness's heap: no fixture's */
    size_t length;
    char refused[64];          /* what the write or the pack threw, or "" */
    size_t pack_allocations;   /* the binding heap's attempts during the pack */
} PackSent;

/* globalThis.v written with the transfer list globalThis.t and packed in
 * `f`'s task; on success the list detached, as a link's sender does once
 * its pack is queued. */
static PackSent pack_send(DomFixture *f)
{
    PackSent sent = {0};
    JSContext *ctx = pack_task(f);
    check(ctx != NULL, "clone pack: the sender's task opens");
    if (ctx == NULL) return sent;
    JSValue value = pack_global(ctx, "v"), list_value = pack_global(ctx, "t");
    JSValue list[8];
    uint32_t count = 0;
    JSValue length_value = JS_GetPropertyStr(ctx, list_value, "length");
    uint32_t length = 0;
    JS_ToUint32(ctx, &length, length_value);
    JS_FreeValue(ctx, length_value);
    for (; count < length && count < 8; count++) list[count] = JS_GetPropertyUint32(ctx, list_value, count);
    DClone *clone = d_clone_write(f->binding, ctx, value, list, count);
    if (clone == NULL) {
        pack_exception_name(ctx, sent.refused, sizeof(sent.refused));
    } else {
        size_t before = dom_attempts;
        uint8_t *bytes = d_clone_pack(ctx, clone, &sent.length);
        sent.pack_allocations = dom_attempts - before;
        if (bytes == NULL) {
            check(sent.length == 0, "clone pack: a refused pack has no length");
            pack_exception_name(ctx, sent.refused, sizeof(sent.refused));
        } else {
            sent.bytes = malloc(sent.length != 0 ? sent.length : 1);
            if (sent.bytes == NULL) abort();
            memcpy(sent.bytes, bytes, sent.length);
            d_clone_pack_free(bytes);
            d_clone_detach(ctx, clone, list, count);
        }
        d_clone_free(JS_GetRuntime(ctx), clone);
    }
    for (uint32_t i = 0; i < count; i++) JS_FreeValue(ctx, list[i]);
    JS_FreeValue(ctx, list_value);
    JS_FreeValue(ctx, value);
    pack_task_end(f);
    return sent;
}

/* `bytes` unpacked in `ctx`'s task. A refusal must leave no exception
 * pending; a pack taken must pack again to the same bytes, and is then
 * read, which makes a value or throws a catchable error. With `keep` the
 * value read is left in *value (the caller's), else freed. */
static PackRefusal pack_probe(DomFixture *f, JSContext *ctx, const uint8_t *bytes, size_t length, bool keep,
                              JSValue *value, bool *threw)
{
    PackRefusal refusal = {D_UNPACK_NONE, 0};
    *threw = false;
    if (value != NULL) *value = JS_UNDEFINED;
    DClone *clone = d_clone_unpack(f->binding, ctx, bytes, length, &refusal);
    if (clone == NULL) {
        check(refusal.rule > PR_NONE && refusal.rule <= PR_SHAPE && !JS_HasException(ctx),
              "clone pack: a refused pack names its rule and throws nothing");
        if (refusal.rule == PR_NONE) {
            char name[64];
            pack_exception_name(ctx, name, sizeof(name));
            fprintf(stderr, "clone pack: unpack threw %s\n", name);
        }
        return refusal;
    }
    check(refusal.rule == PR_NONE, "clone pack: a pack taken names no rule");
    size_t again_length;
    uint8_t *again = d_clone_pack(ctx, clone, &again_length);
    bool same = again != NULL && again_length == length && memcmp(again, bytes, length) == 0;
    if (!same) fprintf(stderr, "clone pack: a pack taken packs again to %zu bytes, not its own %zu\n",
                       again != NULL ? again_length : 0, length);
    check(same, "clone pack: a pack taken packs again to the same bytes");
    if (again != NULL) d_clone_pack_free(again);
    else JS_FreeValue(ctx, JS_GetException(ctx));
    JSValue read = d_clone_read(f->binding, ctx, clone);
    d_clone_free(JS_GetRuntime(ctx), clone);
    if (JS_IsException(read)) {
        *threw = true;
        check(d_exception_catchable(ctx), "clone pack: what a taken pack's read throws is catchable");
        JS_FreeValue(ctx, JS_GetException(ctx));
    } else if (keep && value != NULL) {
        *value = read;
    } else {
        JS_FreeValue(ctx, read);
    }
    return refusal;
}

/* A round trip's last half: the pack unpacked and read in `f`, the copy
 * globalThis.got for `receiver` to check. */
static bool pack_receive(DomFixture *f, const char *name, const uint8_t *bytes, size_t length)
{
    JSContext *ctx = pack_task(f);
    check(ctx != NULL, "clone pack: the receiver's task opens");
    if (ctx == NULL) return false;
    JSValue copy;
    bool threw;
    PackRefusal refusal = pack_probe(f, ctx, bytes, length, true, &copy, &threw);
    bool taken = refusal.rule == PR_NONE && !threw;
    if (!taken) fprintf(stderr, "clone pack %s: refused (%s at %zu) or threw on read\n", name,
                        (unsigned)refusal.rule <= PR_SHAPE ? kPackRules[refusal.rule] : "?", refusal.at);
    check(taken, name);
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "got", taken ? copy : JS_UNDEFINED);
    JS_FreeValue(ctx, global);
    pack_task_end(f);
    return taken;
}

enum {
    PC_BIG = 1,                /* too large for the broken-pack corpus and the sweeps */
    PC_ONE_ALLOCATION = 2,     /* the pack is one allocation of the binding's heap */
};

typedef struct {
    const char *name;
    const char *sender;        /* a function body in A returning the value; may set t, the transfer list */
    const char *refused;       /* the error A's write or pack throws, or NULL */
    const char *after;         /* run in A after the pack, or NULL */
    const char *receiver;      /* a function body in B, of got, which throws on a mismatch */
    unsigned flags;
} PackCase;

static const PackCase kPackCases[] = {
    {"clone pack: undefined", "return undefined", NULL, NULL, "ok(got===undefined)", 0},
    {"clone pack: null and booleans", "return [null,false,true]", NULL, NULL,
     "ok(got.length===3&&got[0]===null&&got[1]===false&&got[2]===true)", 0},
    {"clone pack: int32s", "return [0,-1,-2147483648,2147483647]", NULL, NULL,
     "ok(Object.is(got[0],0)&&got[1]===-1&&got[2]===-2147483648&&got[3]===2147483647)", 0},
    {"clone pack: doubles, and one an int32 holds", "return [0.5,-0,NaN,Infinity,-Infinity,2*0.5,2147483648,2**53,-1e-300]",
     NULL, NULL,
     "var w=[0.5,-0,NaN,Infinity,-Infinity,1,2147483648,2**53,-1e-300];"
     "for(var i=0;i<w.length;i++)ok(Object.is(got[i],w[i]),'number '+i)", 0},
    {"clone pack: BigInts in 64 bits and past them",
     "return [0n,-1n,2n**63n-1n,-(2n**63n-1n),-(2n**63n),2n**63n,-(2n**63n+1n),10n**999n+7n,-(10n**999n)]", NULL, NULL,
     "var w=[0n,-1n,2n**63n-1n,-(2n**63n-1n),-(2n**63n),2n**63n,-(2n**63n+1n),10n**999n+7n,-(10n**999n)];"
     "for(var i=0;i<w.length;i++)ok(got[i]===w[i],'BigInt '+i)", 0},
    {"clone pack: a BigInt of the engine's longest parse", "return 10n**310687n", NULL, NULL,
     "ok(got===10n**310687n)", PC_BIG},
    {"clone pack: a BigInt one digit longer is refused at the sender", "return 10n**310688n", "DataCloneError", NULL,
     NULL, PC_BIG},
    {"clone pack: BigInts' digits at the pack's bound",
     "var b=10n**999n,a=[];for(var i=0;i<1048;i++)a.push(b);a.push(10n**575n);return a", NULL, NULL,
     "ok(got.length===1049&&got[0]===10n**999n&&got[1048]===10n**575n)", PC_BIG},
    {"clone pack: BigInts' digits one past the pack's bound are refused at the sender",
     "var b=10n**999n,a=[];for(var i=0;i<1048;i++)a.push(b);a.push(10n**576n);return a", "DataCloneError", NULL,
     NULL, PC_BIG},
    {"clone pack: strings",
     "var r='';for(var i=0;i<300;i++)r+='ab'+i;"
     "return ['','abc','\\u00e9\\u00ff','\\u20ac','\\ud83d\\ude00','\\ud800','\\udc00','\\ud800x\\udc00','a\\0b',"
     "'\\udbff\\udfff\\ud800',r]", NULL, NULL,
     "var r='';for(var i=0;i<300;i++)r+='ab'+i;"
     "var w=['','abc','\\u00e9\\u00ff','\\u20ac','\\ud83d\\ude00','\\ud800','\\udc00','\\ud800x\\udc00','a\\0b',"
     "'\\udbff\\udfff\\ud800',r];"
     "for(var i=0;i<w.length;i++)ok(got[i]===w[i],'string '+i)", 0},
    {"clone pack: wrappers",
     "return [Object(true),Object(false),Object(1),Object(0.5),Object(-0),Object(1n),Object(2n**80n),Object('s\\u20ac')]",
     NULL, NULL,
     "var w=[true,false,1,0.5,-0,1n,2n**80n,'s\\u20ac'];"
     "for(var i=0;i<w.length;i++)ok(typeof got[i]==='object'&&Object.is(got[i].valueOf(),w[i]),'wrapper '+i)", 0},
    {"clone pack: dates", "return [new Date(5),new Date(NaN),new Date(8.64e15),new Date(-1)]", NULL, NULL,
     "ok(got[0].getTime()===5&&isNaN(got[1].getTime())&&got[2].getTime()===8.64e15&&got[3].getTime()===-1)", 0},
    {"clone pack: RegExps, each flag",
     "return [/a/d,/a/g,/a/i,/a/m,/a/s,/a/u,/a/v,/a/y,/x\\/y \\u00e9[\\ud800]/gimsy]", NULL, NULL,
     "var w=['d','g','i','m','s','u','v','y'];"
     "for(var i=0;i<8;i++)ok(got[i].flags===w[i]&&got[i].source==='a'&&got[i].lastIndex===0,'flag '+w[i]);"
     "ok(got[8].source===/x\\/y \\u00e9[\\ud800]/.source,'source');ok(got[8].flags==='gimsy','flags')", 0},
    {"clone pack: ArrayBuffers, fixed and resizable",
     "var r=new ArrayBuffer(3,{maxByteLength:16});new Uint8Array(r).set([7,8,9]);"
     "return [new ArrayBuffer(0),Uint8Array.of(1,2,3).buffer,r,new ArrayBuffer(0,{maxByteLength:0})]", NULL, NULL,
     "ok(got[0].byteLength===0&&!got[0].resizable);var u=new Uint8Array(got[1]);ok(u.join()==='1,2,3');"
     "ok(got[2].resizable&&got[2].maxByteLength===16&&new Uint8Array(got[2]).join()==='7,8,9');"
     "ok(got[3].resizable&&got[3].maxByteLength===0)", 0},
    {"clone pack: every view kind over one buffer",
     "var b=new ArrayBuffer(64);new Uint8Array(b).forEach(function(_,i,a){a[i]=i});"
     "return [new Uint8ClampedArray(b,1,2),new Int8Array(b,1,2),new Uint8Array(b,1,2),new Int16Array(b,2,2),"
     "new Uint16Array(b,2,2),new Int32Array(b,4,2),new Uint32Array(b,4,2),new BigInt64Array(b,8,2),"
     "new BigUint64Array(b,8,2),new Float16Array(b,2,2),new Float32Array(b,4,2),new Float64Array(b,8,2),"
     "new DataView(b,3,5)]", NULL, NULL,
     "var k=['Uint8ClampedArray','Int8Array','Uint8Array','Int16Array','Uint16Array','Int32Array','Uint32Array',"
     "'BigInt64Array','BigUint64Array','Float16Array','Float32Array','Float64Array','DataView'];"
     "for(var i=0;i<13;i++)ok(got[i].constructor.name===k[i]&&got[i].buffer===got[0].buffer,'view '+k[i]);"
     "ok(got[12].byteOffset===3&&got[12].byteLength===5&&got[5].byteOffset===4&&got[5].length===2);"
     "ok(new Uint8Array(got[0].buffer)[63]===63)", 0},
    {"clone pack: a view over a buffer transferred",
     "var b=Uint8Array.of(5,6,7).buffer;globalThis.sent=b;t=[b];return {b:b,u:new Uint8Array(b,1,2)}", NULL,
     "ok(sent.byteLength===0,'the sender detaches once its pack is queued')", "ok(got.u.buffer===got.b&&got.u.join()==='6,7')",
     0},
    {"clone pack: a buffer transferred, named twice and named not at all",
     "var b=new ArrayBuffer(2),c=new ArrayBuffer(4);globalThis.sent=[b,c];t=[b,c];return [b,b]", NULL,
     "ok(sent[0].byteLength===0&&sent[1].byteLength===0)", "ok(got[0]===got[1]&&got[0].byteLength===2)", 0},
    {"clone pack: a view out of its buffer when written is refused at the sender",
     "var b=new ArrayBuffer(8,{maxByteLength:16});"
     "return {b:b,get u(){b.resize(16);var u=new Uint8Array(b,8,8);b.resize(8);return u}}", "DataCloneError", NULL,
     NULL, 0},
    {"clone pack: a view reaching past its buffer's bytes as they were written",
     "var b=new ArrayBuffer(8,{maxByteLength:16});"
     "return {b:b,get u(){b.resize(16);return new Uint8Array(b,8,8)}}", NULL, NULL,
     "ok(got.b.byteLength===8&&got.b.maxByteLength===16&&got.u.buffer===got.b&&got.u.length===0)", 0},
    {"clone pack: Maps and Sets",
     "var m=new Map([[1,'a'],[{k:1},new Set([1,'2',3n])]]);m.set(m,m);return m", NULL, NULL,
     "ok(got instanceof Map&&got.size===3&&got.get(1)==='a'&&got.get(got)===got);"
     "var e=[...got.entries()][1];ok(e[0].k===1&&e[1] instanceof Set&&e[1].has(3n))", 0},
    {"clone pack: errors of every name",
     "var u=new Error('x');u.name='Custom';var s=new Error('self');s.cause=s;var n=new Error();delete n.stack;"
     "return [new Error('m'),new EvalError('e'),new RangeError('r'),new ReferenceError('f'),new SyntaxError('s'),"
     "new TypeError('t'),new URIError('u'),u,new Error('c',{cause:5}),s,n]", NULL, NULL,
     "var k=['Error','EvalError','RangeError','ReferenceError','SyntaxError','TypeError','URIError'];"
     "for(var i=0;i<7;i++)ok(got[i].name===k[i]&&got[i] instanceof globalThis[k[i]]&&typeof got[i].stack==='string',k[i]);"
     "ok(got[7].name==='Error'&&got[7].message==='x');ok(got[8].cause===5&&got[9].cause===got[9]);"
     "ok(!got[10].hasOwnProperty('message')&&!got[10].hasOwnProperty('stack'))", 0},
    {"clone pack: Blob, File and DOMException",
     "return [new Blob(['ab'],{type:'text/plain'}),new File(['xyz'],'n\\u00e9.txt',{lastModified:5}),"
     "new File([],'e'),new DOMException('m','NotFoundError')]", NULL, NULL,
     "ok(got[0].size===2&&got[0].type==='text/plain'&&got[1].name==='n\\u00e9.txt'&&got[1].lastModified===5);"
     "ok(got[2].size===0&&got[3].name==='NotFoundError'&&got[3].message==='m')", 0},
    {"clone pack: ImageData, and two over one array",
     "var a=new Uint8ClampedArray(8);a[5]=9;var i=new ImageData(2,1);i.data[0]=4;"
     "return [i,new ImageData(a,1),new ImageData(a,2)]", NULL, NULL,
     "ok(got[0].width===2&&got[0].data[0]===4&&got[1].data===got[2].data&&got[1].height===2&&got[2].data[5]===9)", 0},
    {"clone pack: arrays: holes, length, names and the last index",
     "var a=[1,,3];a.length=6;a.x='y';var b=[];b[4294967294]=1;b['4294967295']=2;return [a,b]", NULL, NULL,
     "ok(got[0].length===6&&!(1 in got[0])&&got[0][2]===3&&got[0].x==='y');"
     "ok(got[1].length===4294967295&&got[1][4294967294]===1&&got[1]['4294967295']===2)", 0},
    {"clone pack: objects: keys that look like indices, and an own __proto__",
     "var o={'1':1,'01':2,'-0':3,'\\u00e9':4,'\\ud800':5,'':6};return [o,JSON.parse('{\"__proto__\":7}')]", NULL, NULL,
     "ok(Object.keys(got[0]).join()==='1,01,-0,\\u00e9,\\ud800,');"
     "ok(got[0]['01']===2&&got[0]['\\ud800']===5&&got[0]['']===6);"
     "ok(Object.getOwnPropertyDescriptor(got[1],'__proto__').value===7)", 0},
    {"clone pack: one object twice, and cycles",
     "var o={},a={},b={a:a};a.b=b;o.self=o;return [o,o,a,b]", NULL, NULL,
     "ok(got[0]===got[1]&&got[0].self===got[0]&&got[2].b===got[3]&&got[3].a===got[2])", 0},
    {"clone pack: a hundred numbers are one allocation",
     "var a=[];for(var i=0;i<100;i++)a.push(i*1.5);return a", NULL, NULL, "ok(got.length===100&&got[99]===148.5)",
     PC_ONE_ALLOCATION},
    {"clone pack: a MessagePort is refused at the pack and stays the sender's",
     "var c=new MessageChannel();globalThis.ch=c;t=[c.port1];return 1", "DataCloneError",
     "structuredClone(0,{transfer:[ch.port1]})", NULL, 0},
    {"clone pack: a list 200,000 deep",
     "var l=null;for(var i=0;i<200000;i++)l={n:l};return l", NULL, NULL,
     "var n=0;for(var l=got;l;l=l.n)n++;ok(n===200000)", PC_BIG},
    {"clone pack: a cause chain 200,000 long",
     "var e=null;for(var i=0;i<200000;i++){var x=new Error();delete x.stack;if(e)x.cause=e;e=x}return e", NULL, NULL,
     "var n=0;for(var e=got;e;e=e.cause)n++;ok(n===200000)", PC_BIG},
    {"clone pack: values at the item bound",
     "return new Array(1048575).fill(0)", NULL, NULL, "ok(got.length===1048575&&got[1048574]===0)", PC_BIG},
    {"clone pack: one value past the item bound is refused at the sender",
     "return new Array(1048576).fill(0)", "DataCloneError", NULL, NULL, PC_BIG},
    {"clone pack: a pack at the length bound",
     "return new ArrayBuffer(16711680-12)", NULL, NULL, "ok(got.byteLength===16711668)", PC_BIG},
    {"clone pack: a pack a byte past the length bound is refused at the sender",
     "return new ArrayBuffer(16711680-11)", "DataCloneError", NULL, NULL, PC_BIG},
};
#define PACK_CASES (sizeof(kPackCases) / sizeof(kPackCases[0]))

static DomFixture pack_fixture(void)
{
    return fixture_new_capped(NULL, PACK_ENGINE_CAP);
}

static void pack_run(DomFixture *f, const char *prefix, const char *body, const char *suffix, const char *name)
{
    size_t size = strlen(prefix) + strlen(body) + strlen(suffix) + sizeof(PACK_ASSERT);
    char *source = malloc(size);
    if (source == NULL) abort();
    snprintf(source, size, PACK_ASSERT "%s%s%s", prefix, body, suffix);
    dom_script(f, source, name);
    free(source);
}

/* The broken-pack corpus and the sweeps take what the round trips sent. */
static PackSent s_pack_sent[PACK_CASES];

static void dom_clone_pack_round_trips(void)
{
    DomFixture a = pack_fixture();
    if (!fixture_ready(&a)) return;
    for (size_t i = 0; i < PACK_CASES; i++) {
        const PackCase *c = &kPackCases[i];
        pack_run(&a, "globalThis.t=[];globalThis.v=(function(){", c->sender, "})();", c->name);
        s_pack_sent[i] = pack_send(&a);
        PackSent *sent = &s_pack_sent[i];
        if (c->refused != NULL) {
            if (strcmp(sent->refused, c->refused) != 0) fprintf(stderr, "%s: threw '%s'\n", c->name, sent->refused);
            check(sent->bytes == NULL && strcmp(sent->refused, c->refused) == 0, c->name);
        } else {
            if (sent->bytes == NULL) fprintf(stderr, "%s: refused at the sender: %s\n", c->name, sent->refused);
            check(sent->bytes != NULL, c->name);
        }
        if (c->flags & PC_ONE_ALLOCATION) {
            if (sent->pack_allocations != 1) fprintf(stderr, "%s: %zu allocations\n", c->name, sent->pack_allocations);
            check(sent->pack_allocations == 1, c->name);
        }
        if (c->after != NULL) pack_run(&a, "", c->after, "", c->name);
        pack_run(&a, "", "globalThis.v=globalThis.t=globalThis.sent=globalThis.ch=undefined;", "", c->name);
    }
    fixture_free(&a);
    /* The sender's runtime is gone: only the bytes reach the receiver. */
    DomFixture b = pack_fixture();
    if (!fixture_ready(&b)) return;
    for (size_t i = 0; i < PACK_CASES; i++) {
        const PackCase *c = &kPackCases[i];
        if (s_pack_sent[i].bytes == NULL) continue;
        if (pack_receive(&b, c->name, s_pack_sent[i].bytes, s_pack_sent[i].length))
            pack_run(&b, "(function(got){", c->receiver, "})(globalThis.got);globalThis.got=undefined;", c->name);
    }
    fixture_free(&b);
}

static void dom_clone_pack_cases(void)
{
    dom_clone_pack_round_trips();
    for (size_t i = 0; i < PACK_CASES; i++) {
        free(s_pack_sent[i].bytes);
        s_pack_sent[i] = (PackSent){0};
    }
}

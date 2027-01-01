/* WO.1, THE PACKED CLONE (clone_pack.c): a record written in one runtime,
 * packed, unpacked in another and read there. The sender's fixture is gone
 * before the receiver's is made, so nothing but the bytes crosses; every
 * pack the receiver takes is packed again and must give the same bytes
 * (the form has one spelling for each value), and only then read.
 *
 * The seam is libdom's internal calls (internal.h, which an earlier case
 * file includes); the record's own shape (clone.h) is read only to say what
 * a refused allocation left in it. */
#include "../userland/libdom/clone.h"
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
#define PR_LANE D_UNPACK_LANE
#define PR_CRYPTO_KEY D_UNPACK_CRYPTO_KEY
#define PR_PICTURE D_UNPACK_PICTURE
static const char *const kPackRules[] = {"none", "too long", "header", "short", "varint", "bound", "tag", "text",
                                         "key", "reference", "view", "child", "shape", "lane", "CryptoKey",
                                         "picture"};
#define PACK_RULES (sizeof(kPackRules) / sizeof(kPackRules[0]))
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
    bool catchable;            /* whether what it threw was catchable */
    size_t pack_allocations;   /* the binding heap's attempts during the pack */
    size_t pack_engine_points; /* the engine heap's attempts during the pack */
} PackSent;

typedef enum { PACK_CUT_NONE, PACK_CUT_BINDING, PACK_CUT_ENGINE } PackCut;

/* globalThis.v written with the transfer list globalThis.t and packed in
 * `f`'s task, the pack's `at`th allocation of the heap `cut` names refused;
 * on success the list detached, as a link's sender does once its pack is
 * queued. */
static PackSent pack_send_cut(DomFixture *f, PackCut cut, size_t at)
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
        sent.catchable = d_exception_catchable(ctx);
        pack_exception_name(ctx, sent.refused, sizeof(sent.refused));
    } else {
        size_t binding_before = dom_attempts, engine_before = attempts;
        if (cut == PACK_CUT_BINDING) cut_arm(&binding_cut, dom_attempts + at);
        if (cut == PACK_CUT_ENGINE) cut_arm(&engine_cut, attempts + at);
        uint8_t *bytes = d_clone_pack(ctx, clone, NULL, &sent.length);
        cut_disarm(&binding_cut);
        cut_disarm(&engine_cut);
        sent.pack_allocations = dom_attempts - binding_before;
        sent.pack_engine_points = attempts - engine_before;
        if (bytes == NULL) {
            check(sent.length == 0, "clone pack: a refused pack has no length");
            sent.catchable = d_exception_catchable(ctx);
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

static PackSent pack_send(DomFixture *f)
{
    return pack_send_cut(f, PACK_CUT_NONE, 0);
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
    DClone *clone = d_clone_unpack(f->binding, ctx, bytes, length, NULL, &refusal);
    if (clone == NULL) {
        check(refusal.rule > PR_NONE && refusal.rule < PACK_RULES && !JS_HasException(ctx),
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
    uint8_t *again = d_clone_pack(ctx, clone, NULL, &again_length);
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
                        (unsigned)refusal.rule < PACK_RULES ? kPackRules[refusal.rule] : "?", refusal.at);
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
    const char *sender;        /* a function body in A returning the value, or a promise of it (PACK_KEPT);
                                * may set t, the transfer list */
    const char *refused;       /* the error A's write or pack throws, or NULL */
    const char *after;         /* run in A after the pack, or NULL */
    const char *receiver;      /* a function body in B, of got, which throws on a mismatch */
    unsigned flags;
} PackCase;

/* What a sender's body returned, kept as `v`: a promise's value, which its
 * task's microtasks have by the task's end. */
#define PACK_KEPT "})();if(v instanceof Promise)v.then(function(x){v=x});"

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
    {"clone pack: ImageData after its array, over part of a buffer, and over a buffer transferred",
     "var b=new ArrayBuffer(12),a=new Uint8ClampedArray(b,4,8);a[0]=7;var i=new ImageData(1,1);i.data[3]=6;"
     "t=[i.data.buffer];return [a,new ImageData(a,2),i]", NULL, NULL,
     "ok(got[1].data===got[0]&&got[1].height===1&&got[0].byteOffset===4&&got[0][0]===7&&got[2].data[3]===6)", 0},
    {"clone pack: an ImageBitmap, twice, and one transferred",
     "var d=new ImageData(2,1);d.data.set([255,0,0,255,0,255,0,128]);"
     "return Promise.all([createImageBitmap(d),createImageBitmap(d,1,0,1,1)]).then(function(b){"
     "globalThis.sent=b;t=[b[1]];return [b[0],b[0],b[1]]})",
     NULL, "ok(sent[0].width===2&&sent[1].width===0,'the sender closes what it sent once its pack is queued')",
     "ok(got[0]===got[1]&&got[0] instanceof ImageBitmap&&got[0].width===2&&got[0].height===1);"
     "ok(got[2].width===1&&got[2].height===1);"
     "var c=document.createElement('canvas'),x=c.getContext('2d');x.drawImage(got[0],0,0);x.drawImage(got[2],2,0);"
     "ok(x.getImageData(0,0,3,1).data.join()==='255,0,0,255,0,255,0,128,0,255,0,128','its pixels')", 0},
    {"clone pack: an ImageBitmap transferred and named nowhere",
     "return createImageBitmap(new ImageData(1,1)).then(function(b){t=[b];return 1})", NULL, NULL, "ok(got===1)", 0},
    {"clone pack: an ImageBitmap closed is refused at the sender",
     "return createImageBitmap(new ImageData(1,1)).then(function(b){b.close();return [b]})", "DataCloneError", NULL,
     NULL, 0},
    {"clone pack: an ImageBitmap at the length bound",
     "return createImageBitmap(new ImageData(4177917,1))", NULL, NULL, "ok(got.width===4177917&&got.height===1)", PC_BIG},
    {"clone pack: an ImageBitmap a pixel past the length bound is refused at the sender",
     "return createImageBitmap(new ImageData(4177918,1))", "DataCloneError", NULL, NULL, PC_BIG},
    {"clone pack: arrays: holes, length, names and the last index",
     "var a=[1,,3];a.length=6;a.x='y';var b=[];b[4294967294]=1;b['4294967295']=2;return [a,b]", NULL, NULL,
     "ok(got[0].length===6&&!(1 in got[0])&&got[0][2]===3&&got[0].x==='y');"
     "ok(got[1].length===4294967295&&got[1][4294967294]===1&&got[1]['4294967295']===2)", 0},
    {"clone pack: objects: keys that look like indices, and an own __proto__",
     "var o={'1':1,'01':2,'-0':3,'\\u00e9':4,'\\ud800':5,'':6};return [o,JSON.parse('{\"__proto__\":7}')]", NULL, NULL,
     "ok(Object.keys(got[0]).join()==='1,01,-0,\\u00e9,\\ud800,');"
     "ok(got[0]['01']===2&&got[0]['\\ud800']===5&&got[0]['']===6);"
     "ok(Object.getOwnPropertyDescriptor(got[1],'__proto__').value===7)", 0},
    {"clone pack: an object's own length",
     "return [{length:3},{length:{}}]", NULL, NULL,
     "ok(got[0].length===3&&typeof got[1].length==='object'&&!Array.isArray(got[0]))", 0},
    {"clone pack: one object twice, and cycles",
     "var o={},a={},b={a:a};a.b=b;o.self=o;return [o,o,a,b]", NULL, NULL,
     "ok(got[0]===got[1]&&got[0].self===got[0]&&got[2].b===got[3]&&got[3].a===got[2])", 0},
    {"clone pack: a pack the corpus samples",
     "return {s:'\\u00e9'.repeat(3000),n:[1,2,3]}", NULL, NULL, "ok(got.s==='\\u00e9'.repeat(3000)&&got.n[2]===3)", 0},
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

/* `bytes` probed (pack_probe) in a task of its own, so no deadline spans
 * more than one probe. */
static PackRefusal pack_probe_task(DomFixture *f, const uint8_t *bytes, size_t length, bool *threw)
{
    PackRefusal refusal = {D_UNPACK_NONE, 0};
    *threw = false;
    JSContext *ctx = pack_task(f);
    check(ctx != NULL, "clone pack: the probe's task opens");
    if (ctx == NULL) return refusal;
    refusal = pack_probe(f, ctx, bytes, length, false, NULL, threw);
    pack_task_end(f);
    return refusal;
}

/* ── Forged packs: each rule at its bound and one past ──────────────── */

/* Written by hand, byte by byte: a second writer of the form that shares
 * no code with the first. */
typedef struct {
    const char *name;
    const uint8_t *bytes;
    size_t length;
    int rule;                  /* PR_NONE: taken */
    size_t at;
    bool read_throws;          /* taken, and its read throws a catchable error */
} PackForged;
#define PF(name, literal, rule, at) {name, (const uint8_t *)(literal), sizeof(literal) - 1, rule, at, false}
#define PF_THROWS(name, literal) {name, (const uint8_t *)(literal), sizeof(literal) - 1, PR_NONE, 0, true}
/* "OCP1", no transfer slot, and one, two or three items. */
#define ONE "OCP1\x00\x01"
#define TWO "OCP1\x00\x02"
#define THREE "OCP1\x00\x03"
/* A CryptoKey's bytes, and P-256's order but for its last eight. */
#define KEY_8 "\x11\x12\x13\x14\x15\x16\x17\x18"
#define KEY_16 KEY_8 KEY_8
#define KEY_32 KEY_16 KEY_16
#define P256_ORDER_LESS_8 "\xff\xff\xff\xff\x00\x00\x00\x00\xff\xff\xff\xff\xff\xff\xff\xff" \
    "\xbc\xe6\xfa\xad\xa7\x17\x9e\x84"

static const PackForged kPackForged[] = {
    PF("empty", "", PR_SHORT, 0),
    PF("the magic cut", "OCP", PR_SHORT, 0),
    PF("another magic", "OCP2\x00\x01\x00", PR_HEADER, 0),
    PF("no counts", "OCP1", PR_SHORT, 4),
    PF("transfer slots past the sequence bound", "OCP1\x81\x80\x04\x01\x00", PR_BOUND, 4),
    PF("transfer slots past the bytes", "OCP1\x03\x01\x00", PR_BOUND, 4),
    PF("no items", "OCP1\x00\x00", PR_SHAPE, 5),
    PF("items past the bytes", "OCP1\x00\x02\x00", PR_SHAPE, 5),
    PF("items past the item bound", "OCP1\x00\x81\x80\x40", PR_BOUND, 5),
    PF("a number spelled long", "OCP1\x80\x00\x01\x00", PR_VARINT, 4),
    PF("a number of six bytes", "OCP1\x80\x80\x80\x80\x80\x00", PR_VARINT, 4),
    PF("a number past 32 bits", "OCP1\xff\xff\xff\xff\x1f", PR_VARINT, 4),
    PF("the largest number is read", "OCP1\xff\xff\xff\xff\x0f\x01\x00", PR_BOUND, 4),
    PF("a number cut", "OCP1\x80", PR_SHORT, 5),
    PF("undefined", ONE "\x00", PR_NONE, 0),
    PF("null", ONE "\x01", PR_NONE, 0),
    PF("false", ONE "\x02", PR_NONE, 0),
    PF("true", ONE "\x03", PR_NONE, 0),
    PF("an int32", ONE "\x04\xff\xff\xff\xff", PR_NONE, 0),
    PF("an int32 cut", ONE "\x04\x01\x02\x03", PR_SHORT, 7),
    PF("a double an int32 holds", ONE "\x05\x00\x00\x00\x00\x00\x00\xf0\x3f", PR_TAG, 6),
    PF("a double", ONE "\x05\x00\x00\x00\x00\x00\x00\xe0\x3f", PR_NONE, 0),
    PF("negative zero", ONE "\x05\x00\x00\x00\x00\x00\x00\x00\x80", PR_NONE, 0),
    PF("a NaN with a payload", ONE "\x05\x01\x00\x00\x00\x00\x00\xf8\x7f", PR_NONE, 0),
    PF("a BigInt in 64 bits", ONE "\x06\xff\xff\xff\xff\xff\xff\xff\x7f", PR_NONE, 0),
    PF("a BigInt's text: zero", ONE "\x07\x01" "0", PR_TEXT, 7),
    PF("a BigInt's text: minus zero", ONE "\x07\x02" "-0", PR_TEXT, 7),
    PF("a BigInt's text: empty", ONE "\x07\x00", PR_TEXT, 7),
    PF("a BigInt's text: a sign alone", ONE "\x07\x01" "-", PR_TEXT, 7),
    PF("a BigInt's text: a leading zero", ONE "\x07\x15" "012345678901234567890", PR_TEXT, 7),
    PF("a BigInt's text: not a digit", ONE "\x07\x14" "1234567890123456789a", PR_TEXT, 7),
    PF("a BigInt's text: int64's largest", ONE "\x07\x13" "9223372036854775807", PR_TEXT, 7),
    PF("a BigInt's text: int64's least", ONE "\x07\x14" "-9223372036854775808", PR_TEXT, 7),
    PF("a BigInt's text: one past int64", ONE "\x07\x13" "9223372036854775808", PR_NONE, 0),
    PF("a BigInt's text: one below int64", ONE "\x07\x14" "-9223372036854775809", PR_NONE, 0),
    PF("a BigInt's text cut", ONE "\x07\x15" "12", PR_SHORT, 8),
    PF("a string: an overlong pair", ONE "\x08\x02\xc0\x80", PR_TEXT, 7),
    PF("a string: an overlong pair at its top", ONE "\x08\x02\xc1\xbf", PR_TEXT, 7),
    PF("a string: an overlong three", ONE "\x08\x03\xe0\x9f\xbf", PR_TEXT, 7),
    PF("a string: an overlong four", ONE "\x08\x04\xf0\x8f\xbf\xbf", PR_TEXT, 7),
    PF("a string: past U+10FFFF", ONE "\x08\x04\xf4\x90\x80\x80", PR_TEXT, 7),
    PF("a string: a lead past F4", ONE "\x08\x04\xf5\x80\x80\x80", PR_TEXT, 7),
    PF("a string: a five-byte form", ONE "\x08\x05\xf8\x88\x80\x80\x80", PR_TEXT, 7),
    PF("a string: a stray continuation", ONE "\x08\x01\x80", PR_TEXT, 7),
    PF("a string: a sequence cut", ONE "\x08\x02" "a\xc3", PR_TEXT, 7),
    PF("a string: three cut", ONE "\x08\x02\xe2\x82", PR_TEXT, 7),
    PF("a string: four cut", ONE "\x08\x03\xf0\x9f\x98", PR_TEXT, 7),
    PF("a string: a continuation missing", ONE "\x08\x02\xc3\x28", PR_TEXT, 7),
    PF("a string: a pair as two surrogates", ONE "\x08\x06\xed\xa0\x80\xed\xb0\x80", PR_TEXT, 7),
    PF("a string: a lone high surrogate", ONE "\x08\x03\xed\xa0\x80", PR_NONE, 0),
    PF("a string: a lone low surrogate", ONE "\x08\x03\xed\xb0\x80", PR_NONE, 0),
    PF("a string: two surrogates apart", ONE "\x08\x07\xed\xa0\x80x\xed\xb0\x80", PR_NONE, 0),
    PF("a string: a low then a high", ONE "\x08\x06\xed\xb0\x80\xed\xa0\x80", PR_NONE, 0),
    PF("a string: U+10FFFF", ONE "\x08\x04\xf4\x8f\xbf\xbf", PR_NONE, 0),
    PF("a string: a NUL", ONE "\x08\x03" "a\x00" "b", PR_NONE, 0),
    PF("a string: U+FFFF", ONE "\x08\x03\xef\xbf\xbf", PR_NONE, 0),
    PF("a string past the end", ONE "\x08\x05" "ab", PR_SHORT, 8),
    PF("a key: index 2^32-1", TWO "\x11\x01" "\x00\xff\xff\xff\xff\x0f" "\x00", PR_KEY, 8),
    PF("a key: index 2^32-2", TWO "\x11\x01" "\x00\xfe\xff\xff\xff\x0f" "\x00", PR_NONE, 0),
    PF("a key: an index as text", TWO "\x11\x01" "\x01\x01" "7" "\x00", PR_KEY, 8),
    PF("a key: zero as text", TWO "\x11\x01" "\x01\x01" "0" "\x00", PR_KEY, 8),
    PF("a key: 2^32-2 as text", TWO "\x11\x01" "\x01\x0a" "4294967294" "\x00", PR_KEY, 8),
    PF("a key: 2^32-1 is a name", TWO "\x11\x01" "\x01\x0a" "4294967295" "\x00", PR_NONE, 0),
    PF("a key: a leading zero is a name", TWO "\x11\x01" "\x01\x02" "01" "\x00", PR_NONE, 0),
    PF("a key: a sign is a name", TWO "\x11\x01" "\x01\x02" "-1" "\x00", PR_NONE, 0),
    PF("a key: empty", TWO "\x11\x01" "\x01\x00" "\x00", PR_NONE, 0),
    PF("a key: a lone surrogate", TWO "\x11\x01" "\x01\x03\xed\xa0\x80" "\x00", PR_NONE, 0),
    PF("a key: an array's length, a number", TWO "\x12\x01\x01" "\x01\x06" "length" "\x04\x05\x00\x00\x00", PR_KEY, 9),
    PF("a key: an array's length, an object", TWO "\x12\x01\x01" "\x01\x06" "length" "\x11\x00", PR_KEY, 9),
    PF("a key: an object's length", TWO "\x11\x01" "\x01\x06" "length" "\x04\x05\x00\x00\x00", PR_NONE, 0),
    PF("a key of another form", TWO "\x11\x01" "\x02\x00" "\x00", PR_KEY, 8),
    PF("a key's text not the engine's", TWO "\x11\x01" "\x01\x02\xc0\x80" "\x00", PR_TEXT, 9),
    PF("a key cut", TWO "\x11\x01" "\x01", PR_SHORT, 9),
    PF("a reference with nothing made", ONE "\x10\x00", PR_REFERENCE, 7),
    PF("a reference to a transfer slot", "OCP1\x01\x01" "\x00\x00" "\x10\x00", PR_NONE, 0),
    PF("an array holding itself", TWO "\x12\x01\x01" "\x00\x00\x10\x00", PR_NONE, 0),
    PF("a reference to the next number", TWO "\x12\x01\x01" "\x00\x00\x10\x01", PR_REFERENCE, 12),
    PF("a reference forward", THREE "\x12\x02\x02" "\x00\x00\x10\x01" "\x00\x01\x11\x00", PR_REFERENCE, 12),
    PF("an object promising more than the items", TWO "\x11\x02" "\x00\x00\x00", PR_BOUND, 6),
    PF("a map's entries are pairs", TWO "\x18\x01" "\x00", PR_BOUND, 6),
    PF("a map of one entry", THREE "\x18\x01" "\x00\x01", PR_NONE, 0),
    PF("a set", THREE "\x19\x02" "\x00\x01", PR_NONE, 0),
    PF("a value incomplete at the last item", THREE "\x12\x02\x02" "\x00\x00\x11\x01" "\x01\x01" "k" "\x00",
       PR_SHAPE, 17),
    PF("an item after the value", TWO "\x00\x00", PR_SHAPE, 7),
    PF("a byte after the value", ONE "\x00\x00", PR_SHAPE, 7),
    PF("an item cut", TWO "\x11\x01" "\x01\x01" "k", PR_SHORT, 11),
    PF("a wrapper of undefined", ONE "\x13\x00", PR_TAG, 7),
    PF("a wrapper of null", ONE "\x13\x01", PR_TAG, 7),
    PF("a wrapper of an unknown kind", ONE "\x13\x09", PR_TAG, 7),
    PF("a wrapper of an object", ONE "\x13\x11\x00", PR_TAG, 7),
    PF("a wrapper of false", ONE "\x13\x02", PR_NONE, 0),
    PF("a wrapper of a string", ONE "\x13\x08\x00", PR_NONE, 0),
    PF("a wrapper of a long BigInt", ONE "\x13\x07\x13" "9223372036854775808", PR_NONE, 0),
    PF("a wrapper of a BigInt int64 holds as text", ONE "\x13\x07\x01" "5", PR_TEXT, 8),
    PF("a date of a string", ONE "\x14\x08\x00", PR_TAG, 7),
    PF("a date of a boolean", ONE "\x14\x02", PR_TAG, 7),
    PF("a date of an int32", ONE "\x14\x04\x00\x00\x00\x00", PR_NONE, 0),
    PF("a date of a double an int32 holds", ONE "\x14\x05\x00\x00\x00\x00\x00\x00\xf0\x3f", PR_TAG, 7),
    PF("a RegExp of every flag but v", ONE "\x15\xbf\x01" "a", PR_NONE, 0),
    PF_THROWS("a RegExp its constructor refuses", ONE "\x15\x00\x01" "("),
    PF_THROWS("a RegExp of both u and v", ONE "\x15\x60\x01" "a"),
    PF("a buffer of unknown flags", ONE "\x16\x02\x00", PR_TAG, 7),
    PF("a buffer whose max is below its length", ONE "\x16\x01\x02\x01\xaa\xbb", PR_BOUND, 9),
    PF("a buffer whose max is past the engine's", ONE "\x16\x01\x00\x80\x80\x80\x80\x08", PR_BOUND, 9),
    PF("a buffer whose max is the engine's", ONE "\x16\x01\x00\xff\xff\xff\xff\x07", PR_NONE, 0),
    PF("a buffer cut", ONE "\x16\x00\x03\xaa", PR_SHORT, 9),
    PF("a view over its buffer", TWO "\x17\x02\x00\x02" "\x16\x00\x02\xaa\xbb", PR_NONE, 0),
    PF("a view past a fixed buffer", TWO "\x17\x02\x00\x03" "\x16\x00\x02\xaa\xbb", PR_VIEW, 10),
    PF("a view's offset off its element", TWO "\x17\x05\x02\x00" "\x16\x00\x04\x00\x00\x00\x00", PR_VIEW, 8),
    PF("a view's offset past 2^31-1", TWO "\x17\x02\x80\x80\x80\x80\x08\x00" "\x16\x00\x00", PR_VIEW, 8),
    PF("a view's span past 2^31-1", TWO "\x17\x0b\x00\x80\x80\x80\x80\x01" "\x16\x00\x00", PR_VIEW, 8),
    PF("a view of kind 13", TWO "\x17\x0d\x00\x00" "\x16\x00\x00", PR_TAG, 7),
    PF("a view of kind 255", TWO "\x17\xff\x00\x00" "\x16\x00\x00", PR_TAG, 7),
    PF("a view reaching the pack's bound past a resizable buffer",
       TWO "\x17\x02\x00\x80\x80\xfc\x07" "\x16\x01\x00\xff\xff\xff\xff\x07", PR_NONE, 0),
    PF("a view reaching a byte further",
       TWO "\x17\x02\x00\x81\x80\xfc\x07" "\x16\x01\x00\xff\xff\xff\xff\x07", PR_BOUND, 13),
    PF("a view past a resizable buffer's max", TWO "\x17\x02\x00\x05" "\x16\x01\x00\x04", PR_VIEW, 10),
    PF("a view over a number", TWO "\x17\x02\x00\x00" "\x00", PR_CHILD, 10),
    PF("a port's slot in a pack that came by no link", "OCP1\x01\x01" "\x02\x02\x00\x00\x00" "\x00", PR_LANE, 6),
    PF("a port's slot cut", "OCP1\x01\x01" "\x02\x02\x00", PR_SHORT, 7),
    PF("a slot of flags 3", "OCP1\x01\x01" "\x03\x00\x00" "\x00", PR_TAG, 6),
    PF("a slot of flags 5", "OCP1\x01\x01" "\x05\x01\x01\x10\x20\x30\xff" "\x00", PR_TAG, 6),
    PF("a picture's slot", "OCP1\x01\x01" "\x04\x01\x01\x10\x20\x30\xff" "\x10\x00", PR_NONE, 0),
    PF("a picture's slot nothing names", "OCP1\x01\x01" "\x04\x01\x01\x10\x20\x30\xff" "\x00", PR_NONE, 0),
    PF("a picture's slot cut", "OCP1\x01\x01" "\x04\x01\x01\x10\x20\x30", PR_SHORT, 9),
    PF("a picture's slot with a colour past its alpha", "OCP1\x01\x01" "\x04\x01\x01\x10\x20\x30\x2f" "\x00",
       PR_PICTURE, 9),
    PF("a view over a picture's slot", "OCP1\x01\x02" "\x04\x01\x01\x10\x20\x30\xff" "\x17\x02\x00\x00" "\x10\x00",
       PR_CHILD, 17),
    PF("a view over a picture", TWO "\x17\x02\x00\x00" "\x1f\x01\x01\x10\x20\x30\xff", PR_CHILD, 10),
    PF("a wrapper of a picture", ONE "\x13\x1f\x01\x01\x10\x20\x30\xff", PR_TAG, 7),
    PF("a picture", ONE "\x1f\x01\x01\x10\x20\x30\xff", PR_NONE, 0),
    PF("a picture of each colour at its alpha", ONE "\x1f\x01\x02\x30\x30\x30\x30\x00\x00\x00\x00", PR_NONE, 0),
    PF("a picture of width 0", ONE "\x1f\x00\x01", PR_BOUND, 7),
    PF("a picture of height 0", ONE "\x1f\x01\x00", PR_BOUND, 7),
    PF("a picture's size cut", ONE "\x1f\x01", PR_SHORT, 8),
    PF("a picture a byte short", ONE "\x1f\x01\x01\x10\x20\x30", PR_SHORT, 9),
    PF("a picture with a byte over", ONE "\x1f\x01\x01\x10\x20\x30\xff\x00", PR_SHAPE, 13),
    /* 2^31 by 2 is 0 in 32 bits, and (2^32-1)^2 is 1. */
    PF("a picture whose pixels are none in 32 bits", ONE "\x1f\x80\x80\x80\x80\x08\x02\x10\x20\x30\xff", PR_SHORT, 13),
    PF("a picture whose pixels are one in 32 bits",
       ONE "\x1f\xff\xff\xff\xff\x0f\xff\xff\xff\xff\x0f\x10\x20\x30\xff", PR_SHORT, 17),
    PF("a picture's blue past its alpha", ONE "\x1f\x01\x01\x31\x30\x30\x30", PR_PICTURE, 9),
    PF("a picture's green past its alpha", ONE "\x1f\x01\x01\x30\x31\x30\x30", PR_PICTURE, 9),
    PF("a picture's red past its alpha", ONE "\x1f\x01\x01\x30\x30\x31\x30", PR_PICTURE, 9),
    PF("a picture's second pixel past its alpha", ONE "\x1f\x02\x01\x30\x30\x30\x30\x00\x01\x00\x00", PR_PICTURE, 13),
    PF("a view over a map", TWO "\x17\x02\x00\x00" "\x18\x00", PR_CHILD, 10),
    PF("a view over a blob", TWO "\x17\x02\x00\x00" "\x1b\x00\x00\x00", PR_CHILD, 10),
    PF("a view at 2^31 with no length", TWO "\x17\x02\x80\x80\x80\x80\x08\x00" "\x16\x01\x00\xff\xff\xff\xff\x07",
       PR_VIEW, 8),
    PF("a view over a reference to a map",
       "OCP1\x00\x04" "\x12\x02\x02" "\x00\x00\x18\x00" "\x00\x01\x17\x02\x00\x00" "\x10\x01", PR_CHILD, 19),
    PF("a view over a reference to a view",
       "OCP1\x00\x05" "\x12\x02\x02" "\x00\x00\x17\x02\x00\x00" "\x16\x00\x00" "\x00\x01\x17\x02\x00\x00" "\x10\x02",
       PR_CHILD, 24),
    PF("a view over a transfer slot", "OCP1\x01\x02" "\x00\x02\xaa\xbb" "\x17\x02\x00\x02" "\x10\x00", PR_NONE, 0),
    PF("a view with no child", ONE "\x17\x02\x00\x00", PR_BOUND, 6),
    PF("ImageData of width 0", TWO "\x1d\x00\x01" "\x00", PR_BOUND, 7),
    PF("ImageData of height 0", TWO "\x1d\x01\x00" "\x00", PR_BOUND, 7),
    PF("ImageData over a Uint8ClampedArray", THREE "\x1d\x01\x01" "\x17\x00\x00\x04" "\x16\x00\x04\x01\x02\x03\x04",
       PR_NONE, 0),
    PF("ImageData over a Float16Array",
       THREE "\x1d\x01\x01" "\x17\x09\x00\x04" "\x16\x00\x08\x00\x00\x00\x00\x00\x00\x00\x00", PR_CHILD, 9),
    PF("ImageData over too few elements", THREE "\x1d\x02\x01" "\x17\x00\x00\x04" "\x16\x00\x04\x01\x02\x03\x04",
       PR_CHILD, 9),
    PF("ImageData over too many elements",
       THREE "\x1d\x01\x01" "\x17\x00\x00\x08" "\x16\x00\x08\x01\x02\x03\x04\x05\x06\x07\x08", PR_CHILD, 9),
    PF("ImageData over a part pixel", THREE "\x1d\x01\x01" "\x17\x00\x00\x05" "\x16\x00\x05\x01\x02\x03\x04\x05",
       PR_CHILD, 9),
    /* (2^32-1)^2 is 1 in 32 bits. */
    PF("ImageData whose pixels overflow 32 bits",
       THREE "\x1d\xff\xff\xff\xff\x0f\xff\xff\xff\xff\x0f" "\x17\x00\x00\x04" "\x16\x00\x04\x01\x02\x03\x04", PR_CHILD,
       17),
    PF("ImageData over a resizable buffer",
       THREE "\x1d\x01\x01" "\x17\x00\x00\x04" "\x16\x01\x04\x04\x01\x02\x03\x04", PR_CHILD, 13),
    PF("ImageData over a view of a transfer slot",
       "OCP1\x01\x03" "\x00\x04\x01\x02\x03\x04" "\x1d\x01\x01" "\x17\x00\x00\x04" "\x10\x00", PR_NONE, 0),
    PF("ImageData over a view of a resizable transfer slot",
       "OCP1\x01\x03" "\x01\x04\x04\x01\x02\x03\x04" "\x1d\x01\x01" "\x17\x00\x00\x04" "\x10\x00", PR_CHILD, 20),
    PF("ImageData over a DataView", THREE "\x1d\x01\x01" "\x17\x0c\x00\x04" "\x16\x00\x04\x01\x02\x03\x04", PR_CHILD, 9),
    PF("ImageData over an Int8Array", THREE "\x1d\x01\x01" "\x17\x01\x00\x04" "\x16\x00\x04\x01\x02\x03\x04", PR_CHILD,
       9),
    PF("ImageData over a number", TWO "\x1d\x01\x01" "\x00", PR_CHILD, 9),
    PF("ImageData over a reference to its array",
       "OCP1\x00\x05" "\x12\x02\x02" "\x00\x00\x17\x00\x00\x04" "\x16\x00\x04\x01\x02\x03\x04" "\x00\x01\x1d\x01\x01"
       "\x10\x02", PR_NONE, 0),
    PF("ImageData over a reference to an array too long",
       "OCP1\x00\x05" "\x12\x02\x02" "\x00\x00\x17\x00\x00\x08" "\x16\x00\x08\x01\x02\x03\x04\x05\x06\x07\x08"
       "\x00\x01\x1d\x01\x01" "\x10\x02", PR_CHILD, 31),
    PF("ImageData over a reference to an array over a resizable buffer",
       "OCP1\x00\x05" "\x12\x02\x02" "\x00\x00\x17\x00\x00\x04" "\x16\x01\x04\x04\x01\x02\x03\x04" "\x00\x01\x1d\x01\x01"
       "\x10\x02", PR_CHILD, 28),
    PF("ImageData over a reference to a Float16Array",
       "OCP1\x00\x05" "\x12\x02\x02" "\x00\x00\x17\x09\x00\x04" "\x16\x00\x08\x00\x00\x00\x00\x00\x00\x00\x00"
       "\x00\x01\x1d\x01\x01" "\x10\x02", PR_CHILD, 31),
    PF("ImageData over a reference to a transfer slot", "OCP1\x01\x02" "\x00\x00" "\x1d\x01\x01" "\x10\x00", PR_CHILD,
       11),
    PF("an error of name 7", ONE "\x1a\x07\x00", PR_TAG, 7),
    PF("an error of unknown flags", ONE "\x1a\x00\x08", PR_TAG, 7),
    PF("an error with all it can hold", TWO "\x1a\x06\x07\x01" "m" "\x01" "s" "\x00", PR_NONE, 0),
    PF("an error whose cause is missing", ONE "\x1a\x00\x04", PR_BOUND, 6),
    PF("a blob of unknown flags", ONE "\x1b\x02", PR_TAG, 7),
    PF("a blob whose type holds a NUL", ONE "\x1b\x00\x02" "a\x00" "\x00", PR_TEXT, 8),
    PF("a blob's type: CR LF and a header line", ONE "\x1b\x00\x0b" "a/b\r\nX-Y: z" "\x00", PR_TEXT, 8),
    PF("a blob's type: LF", ONE "\x1b\x00\x04" "a/b\n" "\x00", PR_TEXT, 8),
    PF("a blob's type: CR", ONE "\x1b\x00\x04" "a/b\r" "\x00", PR_TEXT, 8),
    PF("a blob's type: a control byte", ONE "\x1b\x00\x04" "a/" "\x01" "b" "\x00", PR_TEXT, 8),
    PF("a blob's type: DEL", ONE "\x1b\x00\x03" "a/" "\x7f" "\x00", PR_TEXT, 8),
    PF("a file's type: CR LF", ONE "\x1b\x01\x02" "\r\n" "\x01" "n" "\x05\x00\x00\x00\x00\x00\x00\x00" "\x00", PR_TEXT,
       8),
    PF("a blob's type: printable", ONE "\x1b\x00\x0a" "text/plain" "\x00", PR_NONE, 0),
    /* XHR's response Blob is typed with a serialized MIME type, whose
     * parameter values keep their case and may hold a tab and bytes past
     * 0x7E. */
    PF("a blob's type: a parameter's case", ONE "\x1b\x00\x18" "text/plain;charset=UTF-8" "\x00", PR_NONE, 0),
    PF("a blob's type: a tab and bytes past 0x7E",
       ONE "\x1b\x00\x14" "text/plain;x=\"a\tb\xc3\xa9\"" "\x00", PR_NONE, 0),
    PF("an empty blob", ONE "\x1b\x00\x00\x00", PR_NONE, 0),
    PF("a file", ONE "\x1b\x01\x00\x01" "n" "\x05\x00\x00\x00\x00\x00\x00\x80" "\x01" "z", PR_NONE, 0),
    PF("a blob's bytes cut", ONE "\x1b\x00\x00\x03" "zz", PR_SHORT, 10),
    PF("a DOMException", ONE "\x1c\x01" "N" "\x01" "m", PR_NONE, 0),
    PF("a DOMException's name holding a NUL", ONE "\x1c\x02" "N\x00" "\x00", PR_TEXT, 7),
    /* CryptoKeys. The algorithm's byte is at 7, the flags' at 8, the
     * usages at 9. */
    PF("an AES-GCM key", ONE "\x1e\x02\x05\x03\x80\x01" KEY_16, PR_NONE, 0),
    PF("an AES-GCM key of every usage it may have", ONE "\x1e\x02\x01\xc3\x01\x80\x01" KEY_16, PR_NONE, 0),
    PF("an AES-CTR key of 192 bits", ONE "\x1e\x00\x01\x01\xc0\x01" KEY_16 KEY_8, PR_NONE, 0),
    PF("an AES-CBC key of 256 bits", ONE "\x1e\x01\x01\x02\x80\x02" KEY_16 KEY_16, PR_NONE, 0),
    PF("an AES-KW key", ONE "\x1e\x03\x05\xc0\x01\x80\x01" KEY_16, PR_NONE, 0),
    PF("a key of no algorithm", ONE "\x1e", PR_SHORT, 7),
    PF("a key of an unknown algorithm", ONE "\x1e\x09\x05\x03\x80\x01" KEY_16, PR_TAG, 7),
    PF("a key of algorithm 255", ONE "\x1e\xff\x05\x03\x80\x01" KEY_16, PR_TAG, 7),
    PF("a key of a spare flag", ONE "\x1e\x02\x0d\x03\x80\x01" KEY_16, PR_TAG, 8),
    PF("a key of the highest flag", ONE "\x1e\x02\x85\x03\x80\x01" KEY_16, PR_TAG, 8),
    PF("a key of no type", ONE "\x1e\x02\x04\x03\x80\x01" KEY_16, PR_CRYPTO_KEY, 7),
    PF("a public AES key", ONE "\x1e\x02\x06\x03\x80\x01" KEY_16, PR_CRYPTO_KEY, 7),
    PF("a private AES key", ONE "\x1e\x02\x07\x03\x80\x01" KEY_16, PR_CRYPTO_KEY, 7),
    PF("an AES key of no usage", ONE "\x1e\x02\x05\x00\x80\x01" KEY_16, PR_CRYPTO_KEY, 7),
    PF("an AES key that signs", ONE "\x1e\x02\x05\x07\x80\x01" KEY_16, PR_CRYPTO_KEY, 7),
    PF("an AES-KW key that encrypts", ONE "\x1e\x03\x05\xc1\x01\x80\x01" KEY_16, PR_CRYPTO_KEY, 7),
    PF("a key of a usage past the list's end", ONE "\x1e\x02\x05\x83\x20\x80\x01" KEY_16, PR_CRYPTO_KEY, 7),
    PF("a key's usages cut", ONE "\x1e\x02\x05", PR_SHORT, 9),
    PF("an AES key of 64 bits", ONE "\x1e\x02\x05\x03\x40" KEY_8, PR_CRYPTO_KEY, 7),
    PF("an AES key of 129 bits", ONE "\x1e\x02\x05\x03\x81\x01" KEY_16 "\x00", PR_CRYPTO_KEY, 7),
    PF("an AES key of 512 bits", ONE "\x1e\x02\x05\x03\x80\x04" KEY_16 KEY_16 KEY_16 KEY_16, PR_CRYPTO_KEY, 7),
    PF("an AES key's bytes cut", ONE "\x1e\x02\x05\x03\x80\x01" KEY_8 "\x01\x02\x03\x04\x05\x06\x07", PR_SHORT, 12),
    PF("an HMAC key", ONE "\x1e\x04\x05\x0c\x01\x40" KEY_8, PR_NONE, 0),
    PF("an HMAC key of the last hash", ONE "\x1e\x04\x01\x08\x03\x08" "\xff", PR_NONE, 0),
    PF("an HMAC key of an unknown hash", ONE "\x1e\x04\x05\x0c\x04\x40" KEY_8, PR_TAG, 10),
    PF("an HMAC key that encrypts", ONE "\x1e\x04\x05\x0d\x01\x40" KEY_8, PR_CRYPTO_KEY, 7),
    PF("an HMAC key of no bits", ONE "\x1e\x04\x05\x0c\x01\x00", PR_CRYPTO_KEY, 7),
    PF("an HMAC key of one bit", ONE "\x1e\x04\x05\x0c\x01\x01" "\x80", PR_NONE, 0),
    PF("an HMAC key of nine bits", ONE "\x1e\x04\x05\x0c\x01\x09" "\xab\x80", PR_NONE, 0),
    PF("an HMAC key of nine bits and a tenth", ONE "\x1e\x04\x05\x0c\x01\x09" "\xab\x40", PR_CRYPTO_KEY, 7),
    PF("an HMAC key of nine bits and a sixteenth", ONE "\x1e\x04\x05\x0c\x01\x09" "\xab\x81", PR_CRYPTO_KEY, 7),
    PF("an HMAC key past the bytes", ONE "\x1e\x04\x05\x0c\x01\xff\xff\xff\xff\x0f" KEY_8, PR_SHORT, 16),
    PF("an HKDF key of no bytes", ONE "\x1e\x05\x01\x30\x00", PR_NONE, 0),
    PF("a PBKDF2 key", ONE "\x1e\x06\x01\x20\x08" "p", PR_NONE, 0),
    PF("an HKDF key that can be exported", ONE "\x1e\x05\x05\x30\x08" "p", PR_CRYPTO_KEY, 7),
    PF("a PBKDF2 key of nine bits", ONE "\x1e\x06\x01\x30\x09" "p\x00", PR_CRYPTO_KEY, 7),
    PF("a public ECDSA key off its curve", ONE "\x1e\x07\x06\x08\x00" "\x04" KEY_32 KEY_32, PR_NONE, 0),
    PF("a public ECDSA key of no usage", ONE "\x1e\x07\x06\x00\x00" "\x04" KEY_32 KEY_32, PR_NONE, 0),
    PF("a public ECDSA key that signs", ONE "\x1e\x07\x06\x0c\x00" "\x04" KEY_32 KEY_32, PR_CRYPTO_KEY, 7),
    PF("a secret ECDSA key", ONE "\x1e\x07\x05\x08\x00" "\x04" KEY_32 KEY_32, PR_CRYPTO_KEY, 7),
    PF("an ECDSA key of no type", ONE "\x1e\x07\x04\x08\x00" "\x04" KEY_32 KEY_32, PR_CRYPTO_KEY, 7),
    PF("a public ECDSA key of an unknown curve", ONE "\x1e\x07\x06\x08\x03" "\x04" KEY_32 KEY_32, PR_TAG, 10),
    PF("a compressed point", ONE "\x1e\x07\x06\x08\x00" "\x02" KEY_32 KEY_32, PR_CRYPTO_KEY, 7),
    PF("a public ECDSA key cut", ONE "\x1e\x07\x06\x08\x00" "\x04" KEY_32 KEY_16 KEY_8, PR_SHORT, 11),
    PF("a public ECDH key", ONE "\x1e\x08\x02\x00\x01" "\x04" KEY_32 KEY_32 KEY_32, PR_NONE, 0),
    PF("a public ECDH key that derives", ONE "\x1e\x08\x02\x10\x01" "\x04" KEY_32 KEY_32 KEY_32, PR_CRYPTO_KEY, 7),
    PF("a private ECDH key, its scalar the order less one",
       ONE "\x1e\x08\x03\x30\x00" P256_ORDER_LESS_8 "\xf3\xb9\xca\xc2\xfc\x63\x25\x50" "\x04" KEY_32 KEY_32, PR_NONE, 0),
    PF("a private ECDH key, its scalar the order",
       ONE "\x1e\x08\x03\x30\x00" P256_ORDER_LESS_8 "\xf3\xb9\xca\xc2\xfc\x63\x25\x51" "\x04" KEY_32 KEY_32,
       PR_CRYPTO_KEY, 7),
    PF("a private ECDSA key, its scalar zero",
       ONE "\x1e\x07\x03\x04\x00" "\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00"
       "\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00" "\x04" KEY_32 KEY_32, PR_CRYPTO_KEY, 7),
    PF("a private ECDSA key of a compressed point", ONE "\x1e\x07\x03\x04\x00" KEY_32 "\x03" KEY_32 KEY_32,
       PR_CRYPTO_KEY, 7),
    PF("a private ECDSA key of no usage", ONE "\x1e\x07\x03\x00\x00" KEY_32 "\x04" KEY_32 KEY_32, PR_CRYPTO_KEY, 7),
    PF("a private ECDSA key that verifies", ONE "\x1e\x07\x03\x0c\x00" KEY_32 "\x04" KEY_32 KEY_32, PR_CRYPTO_KEY,
       7),
    PF("one key twice", THREE "\x12\x02\x02" "\x00\x00\x1e\x05\x01\x30\x00" "\x00\x01\x10\x01", PR_NONE, 0),
    PF("a view over a key", TWO "\x17\x02\x00\x00" "\x1e\x05\x01\x30\x00", PR_CHILD, 10),
    PF("a wrapper of a key", ONE "\x13\x1e\x05\x01\x30\x00", PR_TAG, 7),
};
#define PACK_FORGED (sizeof(kPackForged) / sizeof(kPackForged[0]))

/* One forged pack, unpacked in `f`: refused by its rule at its byte, or
 * taken, packed again to itself and read. */
static void pack_forged_one(DomFixture *f, const char *name, const uint8_t *literal, size_t length, int rule,
                            size_t at, bool read_throws)
{
    /* A copy of exactly its length, so a read past it is the sanitizer's. */
    uint8_t *bytes = malloc(length != 0 ? length : 1);
    if (bytes == NULL) abort();
    if (length != 0) memcpy(bytes, literal, length);
    bool threw;
    PackRefusal refusal = pack_probe_task(f, bytes, length, &threw);
    bool right = (int)refusal.rule == rule && (rule == PR_NONE ? threw == read_throws : refusal.at == at);
    if (!right)
        fprintf(stderr, "%s: %s at %zu%s, wanted %s at %zu\n", name,
                (unsigned)refusal.rule < PACK_RULES ? kPackRules[refusal.rule] : "?", refusal.at,
                threw ? " (its read threw)" : "", kPackRules[rule], at);
    check(right, name);
    free(bytes);
}

static size_t forged_v32(uint8_t *out, uint32_t value)
{
    size_t n = 0;
    for (; value >= 0x80; value >>= 7) out[n++] = (uint8_t)(value | 0x80);
    out[n++] = (uint8_t)value;
    return n;
}

/* An array of three Uint8Array views over one transfer slot, a resizable
 * buffer of 16 bytes: one within its bytes, then two ending at `first` and
 * `second`, which the reader grows the buffer to in turn. *second_at is
 * where the last view's child is. */
static size_t forged_grown_views(uint8_t *pack, uint32_t first, uint32_t second, size_t *second_at)
{
    memcpy(pack, "OCP1\x01\x07" "\x01\x10\xff\xff\xff\xff\x07", 13);
    size_t n = 13;
    memset(pack + n, 0, 16);
    n += 16;
    memcpy(pack + n, "\x12\x03\x03", 3);
    n += 3;
    const uint32_t ends[3] = {16, first, second};
    for (uint32_t i = 0; i < 3; i++) {
        pack[n++] = 0x00;                                /* an index key */
        pack[n++] = (uint8_t)i;
        pack[n++] = 0x17;
        pack[n++] = 0x02;
        pack[n++] = 0x00;                                /* at offset 0 */
        n += forged_v32(pack + n, ends[i]);
        *second_at = n;
        pack[n++] = 0x10;                                /* a reference to the slot */
        pack[n++] = 0x00;
    }
    return n;
}

/* The forged packs too long or too many to spell as literals. */
static void pack_forged_built(DomFixture *f)
{
    /* Views past their buffer's bytes: their ends together at the pack's
     * bound, the one within the bytes adding nothing; then a byte past it,
     * refused although each view alone is within it. */
    {
        uint8_t pack[96];
        size_t at, n = forged_grown_views(pack, 8000000, (uint32_t)PACK_MAX - 8000000, &at);
        pack_forged_one(f, "clone pack forged: views past their buffer's bytes, their ends at the bound", pack, n,
                        PR_NONE, 0, false);
        n = forged_grown_views(pack, 8000000, (uint32_t)PACK_MAX - 8000000 + 1, &at);
        pack_forged_one(f, "clone pack forged: views past their buffer's bytes, their ends a byte past the bound",
                        pack, n, PR_BOUND, at, false);
    }
    /* A pack one byte past the bound is refused before a byte is read. */
    uint8_t *big = calloc(PACK_MAX + 1, 1);
    if (big == NULL) abort();
    memcpy(big, ONE "\x00", 7);
    pack_forged_one(f, "clone pack forged: one byte past the length bound", big, PACK_MAX + 1, PR_TOO_LONG, 0, false);
    free(big);
    /* 65,536 empty transfer slots, the sequence bound, and a value. */
    size_t length = 4 + 3 + 1 + 65536 * 2 + 1;
    uint8_t *slots = calloc(length, 1);
    if (slots == NULL) abort();
    memcpy(slots, "OCP1\x80\x80\x04\x01", 8);
    pack_forged_one(f, "clone pack forged: transfer slots at the sequence bound", slots, length, PR_NONE, 0, false);
    free(slots);
    /* One slot more, with the bytes to hold it. */
    length += 2;
    slots = calloc(length, 1);
    if (slots == NULL) abort();
    memcpy(slots, "OCP1\x81\x80\x04\x01", 8);
    pack_forged_one(f, "clone pack forged: transfer slots past the sequence bound", slots, length, PR_BOUND, 4, false);
    free(slots);
    /* One BigInt of 310,689 digits, past the engine's parse. */
    length = 4 + 2 + 1 + 3 + 310689;
    uint8_t *digits = malloc(length);
    if (digits == NULL) abort();
    memcpy(digits, ONE "\x07\xa1\xfb\x12", 10);
    memset(digits + 10, '9', 310689);
    pack_forged_one(f, "clone pack forged: a BigInt's text past the engine's parse", digits, length, PR_TEXT, 7, false);
    free(digits);
    /* BigInts' digits at the pack's bound: in an array, 1,048 of 1,000
     * digits and one of 576; one past it with one of 577. */
    for (int past = 0; past < 2; past++) {
        size_t last = past ? 577 : 576;
        uint8_t *pack = malloc(16 + 1049 * (3 + 1 + 2 + 1000));
        if (pack == NULL) abort();
        memcpy(pack, "OCP1\x00\x9a\x08\x12\x99\x08\x99\x08", 12);   /* 1,050 items; an array of 1,049 */
        size_t n = 12, last_at = 0;
        for (size_t i = 0; i < 1049; i++) {
            size_t d = i < 1048 ? 1000 : last;
            pack[n++] = 0x00;                            /* an index key */
            pack[n++] = (uint8_t)(i < 0x80 ? i : (i & 0x7f) | 0x80);
            if (i >= 0x80) pack[n++] = (uint8_t)(i >> 7);
            pack[n++] = 0x07;
            if (i == 1048) last_at = n;
            pack[n++] = (uint8_t)((d & 0x7f) | 0x80);
            pack[n++] = (uint8_t)(d >> 7);
            pack[n++] = '1';
            memset(pack + n, '0', d - 1);
            n += d - 1;
        }
        pack_forged_one(f, past ? "clone pack forged: BigInts' digits one past the pack's bound"
                                : "clone pack forged: BigInts' digits at the pack's bound",
                        pack, n, past ? PR_BOUND : PR_NONE, past ? last_at : 0, false);
        free(pack);
    }
    /* Every kind byte the form does not name, as a value's. */
    for (unsigned kind = 0; kind < 256; kind++) {
        if (kind <= 0x08 || (kind >= 0x10 && kind <= 0x1f)) continue;
        uint8_t pack[8];
        memcpy(pack, ONE, 6);
        pack[6] = (uint8_t)kind;
        pack[7] = 0;
        pack_forged_one(f, "clone pack forged: a kind the form does not name", pack, 8, PR_TAG, 6, false);
    }
}

static void dom_clone_pack_forged_cases(void)
{
    DomFixture f = pack_fixture();
    if (!fixture_ready(&f)) return;
    for (size_t i = 0; i < PACK_FORGED; i++) {
        const PackForged *p = &kPackForged[i];
        char name[160];
        snprintf(name, sizeof(name), "clone pack forged: %s", p->name);
        pack_forged_one(&f, name, p->bytes, p->length, p->rule, p->at, p->read_throws);
    }
    pack_forged_built(&f);
    fixture_free(&f);
}

/* ── The broken-pack corpus ──────────────────────────────────────────── */

/* A fixed-seed generator: the corpus is the same every run. */
static uint64_t s_pack_seed = 0x0c9a11ce5eedull;
static uint32_t pack_random(void)
{
    s_pack_seed = s_pack_seed * 6364136223846793005ull + 1442695040888963407ull;
    return (uint32_t)(s_pack_seed >> 33);
}

/* A pack up to PACK_CORPUS_FULL bytes is cut and changed at every byte; a
 * larger one at PACK_CORPUS_SAMPLE positions, so the corpus's time stays
 * bounded whatever the cases send. */
#define PACK_CORPUS_FULL 4096
#define PACK_CORPUS_SAMPLE 256

typedef struct {
    size_t probes, refused, taken, threw;
} PackCorpusCount;

static void pack_lane_count(void *opaque, uint32_t lane)
{
    (void)lane;
    (*(size_t *)opaque)++;
}

static void pack_mutant(DomFixture *f, const uint8_t *bytes, size_t length, PackCorpusCount *count)
{
    bool threw;
    PackRefusal refusal = pack_probe_task(f, bytes, length, &threw);
    /* The host's slot scan agrees with every pack the unpack took: its
     * slots read whole, and none is a port's (none came by a link here). */
    if (refusal.rule == PR_NONE) {
        size_t lanes = 0;
        check(d_clone_pack_lanes(bytes, length, 0, pack_lane_count, &lanes) == OS64_DOM_PACK_LANES_OK && lanes == 0,
              "clone pack corpus: the slot scan reads a pack the unpack took");
    }
    count->probes++;
    if (refusal.rule != PR_NONE) count->refused++;
    else if (threw) count->threw++;
    else count->taken++;
}

/* Each prefix of a pack refused; each byte changed to each of eight values,
 * and a fixed run of changes of several bytes at once, each refused or
 * taken whole (pack_probe's checks). */
static void pack_corpus(DomFixture *f, const char *name, const uint8_t *bytes, size_t length)
{
    bool full = length <= PACK_CORPUS_FULL;
    size_t positions = full ? length : PACK_CORPUS_SAMPLE;
    uint8_t *copy = malloc(length);
    if (copy == NULL) abort();
    PackCorpusCount count = {0};
    for (size_t k = 0; k < positions; k++) {
        size_t cut = full ? k : pack_random() % length;
        uint8_t *prefix = malloc(cut != 0 ? cut : 1);
        if (prefix == NULL) abort();
        memcpy(prefix, bytes, cut);
        bool threw;
        PackRefusal refusal = pack_probe_task(f, prefix, cut, &threw);
        check(refusal.rule != PR_NONE, "clone pack corpus: a pack cut short is refused");
        free(prefix);
    }
    for (size_t k = 0; k < positions; k++) {
        size_t at = full ? k : pack_random() % length;
        uint8_t was = bytes[at];
        const uint8_t values[8] = {0x00, 0x01, 0x7f, 0x80, 0xff, (uint8_t)(was + 1), (uint8_t)(was - 1),
                                   (uint8_t)(was ^ 1)};
        for (int j = 0; j < 8; j++) {
            if (values[j] == was) continue;
            memcpy(copy, bytes, length);
            copy[at] = values[j];
            pack_mutant(f, copy, length, &count);
        }
    }
    for (int k = 0; k < 64; k++) {
        memcpy(copy, bytes, length);
        for (uint32_t n = 2 + pack_random() % 3; n > 0; n--) copy[pack_random() % length] = (uint8_t)pack_random();
        pack_mutant(f, copy, length, &count);
    }
    free(copy);
    printf("%s: %zu bytes, %zu changed: %zu refused, %zu taken, %zu taken whose read threw\n", name, length,
           count.probes, count.refused, count.taken, count.threw);
}

/* ── The round trips ─────────────────────────────────────────────────── */

static PackSent s_pack_sent[PACK_CASES];

static void dom_clone_pack_round_trips(void)
{
    DomFixture a = pack_fixture();
    if (!fixture_ready(&a)) return;
    for (size_t i = 0; i < PACK_CASES; i++) {
        const PackCase *c = &kPackCases[i];
        pack_run(&a, "globalThis.t=[];globalThis.v=(function(){", c->sender, PACK_KEPT, c->name);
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
        if (!(c->flags & PC_BIG)) pack_corpus(&b, c->name, s_pack_sent[i].bytes, s_pack_sent[i].length);
    }
    fixture_free(&b);
}

/* ── Ports' slots: a pack that crosses a link (WO.6) ────────────────── */

typedef struct {
    uint32_t lanes[4];
    size_t count;
} PackLanes;

static void pack_lane_keep(void *opaque, uint32_t lane)
{
    PackLanes *l = opaque;
    if (l->count < 4) l->lanes[l->count] = lane;
    l->count++;
}

/* One probe of `bytes` as a pack from link 1, the sender's bit 0: taken,
 * the lanes it opened match the scan's; refused, the scan says the slots
 * broke or the lane's rule did, or the refusal was the items'. Every lane
 * it opened is ended before the next, so none is live twice. */
static void pack_lane_probe(DomFixture *f, const uint8_t *bytes, size_t length, PackCorpusCount *count)
{
    JSContext *ctx = pack_task(f);
    if (ctx == NULL) return;
    DLaneSource source = {.link = 1, .introducer = 0};
    PackRefusal refusal;
    DClone *clone = d_clone_unpack(f->binding, ctx, bytes, length, &source, &refusal);
    PackLanes scanned = {0};
    os64_dom_pack_lanes_t scan = d_clone_pack_lanes(bytes, length, 0, pack_lane_keep, &scanned);
    size_t live = os64_dom_lanes_live(f->binding, 1);
    count->probes++;
    if (clone != NULL) {
        count->taken++;
        check(scan == OS64_DOM_PACK_LANES_OK && scanned.count == live && d_clone_port_slots(clone) >= live,
              "clone pack lanes: a pack taken opened the lanes the scan names");
        d_clone_free(JS_GetRuntime(ctx), clone);
    } else {
        count->refused++;
        check(live == 0, "clone pack lanes: a pack refused leaves no lane open");
        if (refusal.rule == PR_LANE) check(scan != OS64_DOM_PACK_LANES_OK || scanned.count != 0,
                                           "clone pack lanes: a lane's refusal is a pack with a lane");
    }
    JS_FreeValue(ctx, JS_GetException(ctx));
    pack_task_end(f);
    d_lanes_drain(d_lanes(f->binding), NULL);
}

static void dom_clone_pack_lane_cases(void)
{
    DomFixture f = pack_fixture();
    if (!fixture_ready(&f)) return;
    /* Two ports' slots, lanes 2 and 4, and a value of undefined. */
    static const uint8_t two[] = "OCP1\x02\x01" "\x02\x02\x00\x00\x00" "\x02\x04\x00\x00\x00" "\x00";
    PackLanes scanned = {0};
    check(d_clone_pack_lanes(two, sizeof(two) - 1, 0, pack_lane_keep, &scanned) == OS64_DOM_PACK_LANES_OK &&
          scanned.count == 2 && scanned.lanes[0] == 2 && scanned.lanes[1] == 4,
          "clone pack lanes: the scan names each lane in slot order");
    /* A resizable buffer's slot (its bytes and its bound) stepped over. */
    static const uint8_t after[] = "OCP1\x02\x01" "\x01\x02\x04\x07\x08" "\x02\x02\x00\x00\x00" "\x00";
    scanned = (PackLanes){0};
    check(d_clone_pack_lanes(after, sizeof(after) - 1, 0, pack_lane_keep, &scanned) == OS64_DOM_PACK_LANES_OK &&
          scanned.count == 1 && scanned.lanes[0] == 2, "clone pack lanes: a buffer's slot is stepped over");
    static const uint8_t picture[] = "OCP1\x02\x01" "\x04\x02\x01\x10\x20\x30\xff\x00\x00\x00\x00" "\x02\x02\x00\x00\x00"
                                     "\x00";
    scanned = (PackLanes){0};
    check(d_clone_pack_lanes(picture, sizeof(picture) - 1, 0, pack_lane_keep, &scanned) == OS64_DOM_PACK_LANES_OK &&
          scanned.count == 1 && scanned.lanes[0] == 2, "clone pack lanes: a picture's slot is stepped over");
    check(d_clone_pack_lanes(picture, 16, 0, pack_lane_keep, &(PackLanes){0}) == OS64_DOM_PACK_LANES_BROKEN,
          "clone pack lanes: a picture's slot cut short is broken");
    check(d_clone_pack_lanes(two, sizeof(two) - 1, 1, pack_lane_keep, &(PackLanes){0}) == OS64_DOM_PACK_LANES_RULE,
          "clone pack lanes: a lane without the sender's bit breaks the rule");
    static const uint8_t zero[] = "OCP1\x01\x01" "\x02\x00\x00\x00\x00" "\x00";
    check(d_clone_pack_lanes(zero, sizeof(zero) - 1, 0, pack_lane_keep, &(PackLanes){0}) == OS64_DOM_PACK_LANES_RULE,
          "clone pack lanes: lane 0 breaks the rule");
    check(d_clone_pack_lanes(two, 9, 0, pack_lane_keep, &(PackLanes){0}) == OS64_DOM_PACK_LANES_BROKEN &&
          d_clone_pack_lanes(NULL, 0, 0, pack_lane_keep, &(PackLanes){0}) == OS64_DOM_PACK_LANES_BROKEN,
          "clone pack lanes: slots cut short are broken");
    JSContext *ctx = pack_task(&f);
    if (ctx != NULL) {
        DLaneSource source = {.link = 1, .introducer = 0};
        PackRefusal refusal;
        DClone *clone = d_clone_unpack(f.binding, ctx, two, sizeof(two) - 1, &source, &refusal);
        check(clone != NULL && d_clone_port_slots(clone) == 2 && os64_dom_lanes_live(f.binding, 1) == 2,
              "clone pack lanes: an unpack from a link opens each lane");
        DClone *twice = d_clone_unpack(f.binding, ctx, two, sizeof(two) - 1, &source, &refusal);
        check(twice == NULL && refusal.rule == PR_LANE && refusal.at == 6 && os64_dom_lanes_live(f.binding, 1) == 2,
              "clone pack lanes: a lane live already is refused");
        static const uint8_t later[] = "OCP1\x02\x01" "\x02\x06\x00\x00\x00" "\x02\x02\x00\x00\x00" "\x00";
        twice = d_clone_unpack(f.binding, ctx, later, sizeof(later) - 1, &source, &refusal);
        check(twice == NULL && refusal.rule == PR_LANE && refusal.at == 11 && os64_dom_lanes_live(f.binding, 1) == 2 &&
              os64_dom_lanes_owed(f.binding) == 0,
              "clone pack lanes: one live already past a new one, the new one's lane ended unsaid");
        /* A port is no buffer, so no view is over its slot. */
        static const uint8_t over[] = "OCP1\x01\x02" "\x02\x06\x00\x00\x00" "\x17\x02\x00\x00" "\x10\x00";
        DClone *viewed = d_clone_unpack(f.binding, ctx, over, sizeof(over) - 1, &source, &refusal);
        check(viewed == NULL && refusal.rule == PR_CHILD && refusal.at == 15,
              "clone pack lanes: a view over a port's slot is refused");
        if (viewed != NULL) d_clone_free(JS_GetRuntime(ctx), viewed);
        /* The lanes written are the ones reserved, whichever side's bit
         * they have. */
        const uint32_t reserved[2] = {3, 0x01020305};
        size_t length = 0;
        uint8_t *bytes = clone != NULL ? d_clone_pack(ctx, clone, reserved, &length) : NULL;
        scanned = (PackLanes){0};
        check(bytes != NULL &&
              d_clone_pack_lanes(bytes, length, 1, pack_lane_keep, &scanned) == OS64_DOM_PACK_LANES_OK &&
              scanned.count == 2 && scanned.lanes[0] == reserved[0] && scanned.lanes[1] == reserved[1],
              "clone pack lanes: each port's slot holds the lane reserved for it");
        if (bytes != NULL) d_clone_pack_free(bytes);
        if (clone != NULL) d_clone_free(JS_GetRuntime(ctx), clone);
        check(os64_dom_lanes_live(f.binding, 1) == 0 && os64_dom_lanes_owed(f.binding) == 2,
              "clone pack lanes: a record freed unread gives its ports up, each lane's close owed");
        pack_task_end(&f);
        d_lanes_drain(d_lanes(f.binding), NULL);
    }
    /* Every cut and change of the two-port pack, the scan beside the unpack. */
    PackCorpusCount count = {0};
    uint8_t copy[sizeof(two) - 1];
    for (size_t cut = 0; cut < sizeof(copy); cut++) pack_lane_probe(&f, two, cut, &count);
    for (size_t at = 0; at < sizeof(copy); at++)
        for (unsigned v = 0; v < 256; v += 17) {
            memcpy(copy, two, sizeof(copy));
            copy[at] = (uint8_t)v;
            pack_lane_probe(&f, copy, sizeof(copy), &count);
        }
    printf("clone pack lanes: %zu probes, %zu refused, %zu taken\n", count.probes, count.refused, count.taken);
    fixture_free(&f);
}

/* A bitmap whose pixel holds a colour past its alpha packs as one no
 * receiver refuses; and a receiver with no room for the pixels takes the
 * pack, whose read then throws, so the message is a messageerror. */
static void dom_clone_pack_picture_cases(void)
{
    static const char kSender[] =
        "globalThis.v=globalThis.t=[];createImageBitmap(new ImageData(%s)).then(function(b){v=[b];t=%s})";
    DomFixture a = pack_fixture();
    if (!fixture_ready(&a)) return;
    char source[256];
    snprintf(source, sizeof(source), kSender, "2,1", "[]");
    pack_run(&a, "", source, "", "clone pack pictures: a small one");
    JSContext *ctx = pack_task(&a);
    if (ctx != NULL) {
        JSValue list = pack_global(ctx, "v"), bitmap = JS_GetPropertyUint32(ctx, list, 0);
        DPicture picture;
        bool origin_clean;
        bool found = d_image_bitmap_parts(bitmap, &picture, &origin_clean);
        check(found, "clone pack pictures: the bitmap's pixels are found");
        static const uint32_t rounded[2] = {0x10112010, 0xffffffff};
        if (found) memcpy((uint8_t *)d_kept_bytes(picture.pixels), rounded, sizeof(rounded));
        JS_FreeValue(ctx, bitmap);
        JS_FreeValue(ctx, list);
        pack_task_end(&a);
    }
    PackSent small = pack_send(&a), large[2];
    static const uint32_t held[2] = {0x10101010, 0xffffffff};
    check(small.bytes != NULL && memcmp(small.bytes + small.length - sizeof(held), held, sizeof(held)) == 0,
          "clone pack pictures: each colour is held to its alpha");
    bool threw = true;
    if (small.bytes != NULL)
        check(pack_probe_task(&a, small.bytes, small.length, &threw).rule == PR_NONE && !threw,
              "clone pack pictures: and the pack is taken");
    free(small.bytes);
    for (int sent = 0; sent < 2; sent++) {
        snprintf(source, sizeof(source), kSender, "1024,512", sent ? "[b]" : "[]");
        pack_run(&a, "", source, "", "clone pack pictures: one of two megabytes");
        large[sent] = pack_send(&a);
        check(large[sent].bytes != NULL, "clone pack pictures: packs");
    }
    fixture_free(&a);
    os64_dom_options_t options = os64_dom_default_options();
    options.max_body_bytes = 1u << 20;
    DomFixture b = fixture_new_capped(&options, PACK_ENGINE_CAP);
    if (!fixture_ready(&b)) return;
    for (int sent = 0; sent < 2; sent++) {
        ctx = large[sent].bytes != NULL ? pack_task(&b) : NULL;
        if (ctx != NULL) {
            char name[64];
            PackRefusal refusal;
            DClone *clone = d_clone_unpack(b.binding, ctx, large[sent].bytes, large[sent].length, NULL, &refusal);
            check(clone != NULL && !JS_HasException(ctx), "clone pack pictures: no room for its pixels breaks no rule");
            if (clone != NULL) {
                size_t length;
                check(d_clone_pack(ctx, clone, NULL, &length) == NULL, "clone pack pictures: it is not packed again");
                pack_exception_name(ctx, name, sizeof(name));
                check(!strcmp(name, "DataCloneError"), "clone pack pictures: which is a DataCloneError");
                JSValue read = d_clone_read(b.binding, ctx, clone);
                check(JS_IsException(read) && d_exception_catchable(ctx), "clone pack pictures: and its read throws");
                JS_FreeValue(ctx, read);
                pack_exception_name(ctx, name, sizeof(name));
                check(!strcmp(name, "DataCloneError"), "clone pack pictures: a DataCloneError");
                d_clone_free(JS_GetRuntime(ctx), clone);
            }
            check(b.binding->body_bytes == 0, "clone pack pictures: nothing is left charged");
            pack_task_end(&b);
        }
        free(large[sent].bytes);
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
    dom_clone_pack_forged_cases();
    dom_clone_pack_lane_cases();
    dom_clone_pack_picture_cases();
}

/* ── The allocation sweeps ───────────────────────────────────────────── */

/* Case `i` written in a sender of its own, its pack's `at`th allocation of
 * the heap `cut` names refused. */
static PackSent pack_sweep_send(size_t i, PackCut cut, size_t at)
{
    PackSent sent = {0};
    DomFixture a = pack_fixture();
    if (!fixture_ready(&a)) return sent;
    pack_run(&a, "globalThis.t=[];globalThis.v=(function(){", kPackCases[i].sender, PACK_KEPT, kPackCases[i].name);
    sent = pack_send_cut(&a, cut, at);
    fixture_free(&a);
    return sent;
}

/* Whether `clone` holds a picture of some size and no pixels. */
static bool pack_picture_unkept(const DClone *clone)
{
    for (size_t i = 0; i < clone->transfer_count; i++)
        if (clone->transfers[i].picture.width != 0 && clone->transfers[i].picture.pixels == NULL) return true;
    for (size_t i = 0; i < clone->count; i++)
        if (clone->items[i].kind == K_IMAGE_BITMAP && clone->items[i].data->picture.pixels == NULL) return true;
    return false;
}

/* `bytes` unpacked in a receiver of its own, its `at`th engine allocation
 * refused (0: none), which makes no record, names no rule and leaves the
 * engine's exception pending, or makes the whole record; the attempts the
 * unpack made. */
static size_t pack_sweep_unpack(const uint8_t *bytes, size_t length, size_t at, const char *name)
{
    DomFixture b = pack_fixture();
    if (!fixture_ready(&b)) return 0;
    size_t points = 0;
    JSContext *ctx = pack_task(&b);
    check(ctx != NULL, name);
    if (ctx != NULL) {
        PackRefusal refusal;
        size_t before = attempts;
        if (at != 0) cut_arm(&engine_cut, attempts + at);
        DClone *clone = d_clone_unpack(b.binding, ctx, bytes, length, NULL, &refusal);
        cut_disarm(&engine_cut);
        points = attempts - before;
        /* The engine may survive a refusal it can do without (a string's
         * buffer not shrunk); then the record is whole and packs to itself.
         * One whose picture was refused its pixels is made without them,
         * and is a DataCloneError to pack. */
        bool right = clone == NULL ? at != 0 && refusal.rule == PR_NONE && JS_HasException(ctx)
                                   : refusal.rule == PR_NONE && !JS_HasException(ctx);
        if (clone != NULL && at != 0) {
            size_t again_length;
            uint8_t *again = d_clone_pack(ctx, clone, NULL, &again_length);
            if (again != NULL) {
                right = right && again_length == length && memcmp(again, bytes, length) == 0;
                d_clone_pack_free(again);
            } else {
                char thrown[64];
                pack_exception_name(ctx, thrown, sizeof(thrown));
                right = right && pack_picture_unkept(clone) && strcmp(thrown, "DataCloneError") == 0;
            }
        }
        if (!right)
            fprintf(stderr, "%s: unpack with allocation %zu refused: %s, rule %s, %s\n", name, at,
                    clone != NULL ? "made" : "not made", kPackRules[refusal.rule],
                    JS_HasException(ctx) ? "an exception pending" : "nothing pending");
        check(right, name);
        if (clone != NULL) d_clone_free(JS_GetRuntime(ctx), clone);
        JS_FreeValue(ctx, JS_GetException(ctx));
        pack_task_end(&b);
    }
    fixture_free(&b);
    return points;
}

/* Each allocation a pack and an unpack make, refused in turn, for every
 * case small enough for the corpus: the pack refused whole with an
 * exception pending (a QuotaExceededError when its own buffer is refused,
 * the engine's error when an engine allocation is), the unpack as
 * pack_sweep_unpack says, and nothing leaked (fixture_free). */
static void dom_clone_pack_sweep_cases(void)
{
    dom_warm_process("clone pack sweeps");
    size_t refused = 0;
    for (size_t i = 0; i < PACK_CASES; i++) {
        const PackCase *c = &kPackCases[i];
        if (c->refused != NULL || (c->flags & PC_BIG)) continue;
        PackSent whole = pack_sweep_send(i, PACK_CUT_NONE, 0);
        check(whole.bytes != NULL, c->name);
        if (whole.bytes == NULL || whole.length > PACK_CORPUS_FULL) {
            free(whole.bytes);
            continue;
        }
        for (PackCut heap = PACK_CUT_BINDING; heap <= PACK_CUT_ENGINE; heap++) {
            size_t points = heap == PACK_CUT_BINDING ? whole.pack_allocations : whole.pack_engine_points;
            for (size_t at = 1; at <= points; at++) {
                PackSent cut = pack_sweep_send(i, heap, at);
                bool right = cut.bytes == NULL &&
                             (heap == PACK_CUT_ENGINE || strcmp(cut.refused, "QuotaExceededError") == 0);
                if (!right)
                    fprintf(stderr, "%s: pack with %s allocation %zu refused: %s\n", c->name,
                            heap == PACK_CUT_BINDING ? "binding" : "engine", at,
                            cut.bytes != NULL ? "made" : cut.refused);
                check(right, c->name);
                free(cut.bytes);
                refused++;
                dom_sweeps++;
            }
        }
        size_t points = pack_sweep_unpack(whole.bytes, whole.length, 0, c->name);
        for (size_t at = 1; at <= points; at++) {
            pack_sweep_unpack(whole.bytes, whole.length, at, c->name);
            refused++;
            dom_sweeps++;
        }
        free(whole.bytes);
    }
    printf("clone pack sweeps: %zu allocations refused\n", refused);
}

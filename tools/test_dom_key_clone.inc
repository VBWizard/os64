/* A CRYPTOKEY IN A MESSAGE (WEB_CRYPTO.md § A key in a message): each kind
 * of key this browser makes, carried by the clone's record, by its packed
 * form, to a worker, to another window's runtime and between frames; what
 * the copy does held against what its original did; who is refused one; and
 * what is left in memory behind it. Every expectation about a door is what
 * Chrome 159 answered.
 *
 * A key is probed by `probe`: its four attributes, each operation its
 * algorithm has and each export, an answer or its error's name. The probe
 * is its own oracle for one key (KEYS_JUDGED: a key does what its usages
 * name and nothing else, and is exported when it may be), and a string the
 * far side's is compared with. The elliptic curve keys are test keys that
 * guard nothing. */
#define KEYS_LIB \
    "globalThis.EC={'P-256':{pkcs8:'MIGHAgEAMBMGByqGSM49AgEGCCqGSM49AwEHBG0wawIBAQQgOxXeSd9fERGf9NILyQ+mNz2b12qEssW51Q2n" \
    "YdewQx6hRANCAAToYHE8NMS2IAWTRmHIDnvLzTW16p/1hrzUmfFuI5mPWeiIpYddu6B/llvSf3kEwV4x0NdH8kYbIw5yqR6cxOFq'," \
    "spki:'MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAE6GBxPDTEtiAFk0ZhyA57y801teqf9Ya81JnxbiOZj1noiKWHXbugf5Zb0n95BMFeMdDX" \
    "R/JGGyMOcqkenMThag=='}," \
    "'P-384':{pkcs8:'MIG2AgEAMBAGByqGSM49AgEGBSuBBAAiBIGeMIGbAgEBBDBkSKWShyRyu+S8XuWgoezA8CasU10hW9Fu2gHZwAQYcJda/ze1" \
    "OuWXa46LpA3dMu6hZANiAASIeMQEdFpQ9Ak894Owl7GvIIYMyH9ZYX8Iv8ve4HgZWyT9CW75gGiN3l8ZccEIvzbdyNIZMnAd3amlruEOR6NyTtEntCAn" \
    "d5ypXU322WT+q/3KtbTYNhQEg3zJ+jbJMSo='," \
    "spki:'MHYwEAYHKoZIzj0CAQYFK4EEACIDYgAEiHjEBHRaUPQJPPeDsJexryCGDMh/WWF/CL/L3uB4GVsk/Qlu+YBojd5fGXHBCL823cjSGTJwHd2p" \
    "pa7hDkejck7RJ7QgJ3ecqV1N9tlk/qv9yrW02DYUBIN8yfo2yTEq'}," \
    "'P-521':{pkcs8:'MIHuAgEAMBAGByqGSM49AgEGBSuBBAAjBIHWMIHTAgEBBEIBipZk5eLT3+o6rZabR1hKNRbOVH900cCWLRM0Tjajkl0iWGtLE7xN" \
    "42wo+IyU9D2Jnu1Jkq+h9RJcui7vde53NcyhgYkDgYYABAHIUirstCo5fsUVE0Ns+cGo/KtiYwhcHTgb3SipWqdbxC7KxuVFJjYzIUbc+eSxw2GrtH4e" \
    "9L5S+oFt40e1KCgb9AA0N5bccS+MWQE+p3hmsM2ojZ7nELaChSmWr5AxWY9eWXLVFh1yomm5MO7YmiU7QyTz0SbEGJpH/zkLqEIiAfBQtQ=='," \
    "spki:'MIGbMBAGByqGSM49AgEGBSuBBAAjA4GGAAQByFIq7LQqOX7FFRNDbPnBqPyrYmMIXB04G90oqVqnW8QuysblRSY2MyFG3PnkscNhq7R+HvS+" \
    "UvqBbeNHtSgoG/QANDeW3HEvjFkBPqd4ZrDNqI2e5xC2goUplq+QMVmPXlly1RYdcqJpuTDu2JolO0Mk89EmxBiaR/85C6hCIgHwULU='}};" \
    "globalThis.hex=b=>Array.from(new Uint8Array(b),x=>x.toString(16).padStart(2,'0')).join('');" \
    "globalThis.un64=s=>Uint8Array.from(atob(s),c=>c.charCodeAt(0));" \
    "globalThis.seq=n=>Uint8Array.from({length:n},(_,i)=>(i*7+3)&255);" \
    "globalThis.S=()=>crypto.subtle;" \
    "globalThis.say=async f=>{try{const r=await f();return r instanceof ArrayBuffer?hex(r):typeof r==='object'?" \
    "JSON.stringify(r):String(r)}catch(e){return '!'+e.name}};" \
    "globalThis.attrs=k=>k.type+' '+k.extractable+' '+JSON.stringify(k.algorithm)+' '+JSON.stringify(k.usages);" \
    "globalThis.subsets=a=>Array.from({length:(1<<a.length)-1},(_,m)=>a.filter((_,i)=>(m+1)>>i&1));" \
    "globalThis.FORMATS={secret:['raw','jwk'],public:['raw','spki','jwk'],private:['pkcs8','jwk']};" \
    "globalThis.ops=async(k,aux)=>{const n=k.algorithm.name,d=seq(32),o={};" \
    "const p=n==='AES-CTR'?{name:n,counter:seq(16),length:64}:n==='AES-CBC'||n==='AES-GCM'?{name:n,iv:seq(16)}:n;" \
    "const inner=()=>S().importKey('raw',seq(16),'AES-GCM',true,['encrypt']);" \
    "if(n.startsWith('AES')){const twin=u=>S().importKey('raw',seq(k.algorithm.length/8),n,false,[u]);" \
    "if(n!=='AES-KW'){o.encrypt=await say(()=>S().encrypt(p,k,d));" \
    "o.decrypt=await say(async()=>S().decrypt(p,k,await S().encrypt(p,await twin('encrypt'),d)))}" \
    "o.wrapKey=await say(async()=>S().wrapKey('raw',await inner(),k,p));" \
    "o.unwrapKey=await say(async()=>S().exportKey('raw',await S().unwrapKey('raw',await S().wrapKey('raw',await inner()," \
    "await twin('wrapKey'),p),k,p,'AES-GCM',true,['encrypt'])))}" \
    "else if(n==='HMAC'){o.sign=await say(()=>S().sign(n,k,d));o.verify=await say(()=>S().verify(n,k,seq(32),d))}" \
    "else if(n==='HKDF'||n==='PBKDF2'){const q=n==='HKDF'?{name:n,hash:'SHA-256',salt:seq(8),info:seq(4)}:" \
    "{name:n,hash:'SHA-256',salt:seq(8),iterations:3};o.deriveBits=await say(()=>S().deriveBits(q,k,256));" \
    "o.deriveKey=await say(async()=>S().exportKey('raw',await S().deriveKey(q,k,{name:'AES-GCM',length:128},true,['encrypt'])))}" \
    "else if(n==='ECDSA'){const q={name:n,hash:'SHA-256'};" \
    "if(k.type==='private')o.sign=await say(async()=>S().verify(q,aux,await S().sign(q,k,d),d));" \
    "else o.verify=await say(async()=>S().verify(q,k,seq(2*{'P-256':32,'P-384':48,'P-521':66}[k.algorithm.namedCurve]),d))}" \
    "else if(k.type==='private'){const q={name:n,public:aux};o.deriveBits=await say(()=>S().deriveBits(q,k,256));" \
    "o.deriveKey=await say(async()=>S().exportKey('raw',await S().deriveKey(q,k,{name:'AES-GCM',length:128},true,['encrypt'])))}" \
    "for(const f of FORMATS[k.type])o[f]=await say(()=>S().exportKey(f,k));return o};" \
    "globalThis.probe=async(k,aux)=>{try{return attrs(k)+' '+JSON.stringify(await ops(k,aux))}catch(e){return 'PROBE '+e}};"

/* `keys(curves)`: a key of each algorithm, type, usage set, hash and
 * extractability on the curves named, into globalThis.K as {name, k, aux}
 * (aux: an elliptic curve key's other half). */
#define KEYS_ALL \
    "globalThis.keys=async curves=>{const out=[],add=async(name,f,aux)=>{out.push({name,k:await f(),aux})};" \
    "for(const n of ['AES-CTR','AES-CBC','AES-GCM','AES-KW']){const all=n==='AES-KW'?['wrapKey','unwrapKey']:" \
    "['encrypt','decrypt','wrapKey','unwrapKey'];" \
    "for(const bits of [128,192,256])for(const ex of [true,false])for(const u of bits===128?subsets(all):[all])" \
    "await add([n,bits,ex,u].join(),()=>S().importKey('raw',seq(bits/8),n,ex,u))}" \
    "for(const h of ['SHA-1','SHA-256','SHA-384','SHA-512'])for(const ex of [true,false])for(const u of subsets(['sign','verify']))" \
    "await add(['HMAC',h,ex,u].join(),()=>S().importKey('raw',seq(40),{name:'HMAC',hash:h},ex,u));" \
    "for(const [bits,b] of [[1,[0x80]],[9,[0xab,0x80]],[255,Array(32).fill(254)]])" \
    "await add('HMAC,'+bits,()=>S().importKey('raw',new Uint8Array(b),{name:'HMAC',hash:'SHA-256',length:bits},true,['sign','verify']));" \
    "for(const n of ['HKDF','PBKDF2'])for(const u of subsets(['deriveKey','deriveBits']))for(const len of [16,0])" \
    "await add([n,len,u].join(),()=>S().importKey('raw',seq(len),n,false,u));" \
    "for(const c of curves)for(const n of ['ECDSA','ECDH']){const pu=n==='ECDSA'?['verify']:[],a={name:n,namedCurve:c};" \
    "const pub=await S().importKey('spki',un64(EC[c].spki),a,true,pu);" \
    "await add([n,c,'public of no usage'].join(),()=>S().importKey('spki',un64(EC[c].spki),a,true,[]));" \
    "for(const ex of [true,false]){await add([n,c,'public',ex].join(),()=>S().importKey('spki',un64(EC[c].spki),a,ex,pu));" \
    "for(const u of n==='ECDSA'?[['sign']]:subsets(['deriveKey','deriveBits']))" \
    "await add([n,c,'private',ex,u].join(),()=>S().importKey('pkcs8',un64(EC[c].pkcs8),a,ex,u),pub)}}" \
    "await add('made AES-GCM',()=>S().generateKey({name:'AES-CBC',length:256},true,['encrypt']));" \
    "for(const n of ['ECDSA','ECDH']){const pair=await S().generateKey({name:n,namedCurve:'P-256'},false," \
    "n==='ECDSA'?['sign','verify']:['deriveBits','deriveKey']);" \
    "await add('made '+n+' private',async()=>pair.privateKey,pair.publicKey);await add('made '+n+' public',async()=>pair.publicKey)}" \
    "globalThis.K=out};" \
    "globalThis.fault=null;globalThis.go=p=>p.catch(e=>{globalThis.fault=e.name+': '+e.message});"

/* K's probes into P, and each judged by what its key says it may do. */
#define KEYS_JUDGED \
    "go((async()=>{globalThis.P=[];for(const e of K){const s=await probe(e.k,e.aux);P.push(s);" \
    "const o=JSON.parse(s.slice(attrs(e.k).length)),u=[...e.k.usages],made=e.name.startsWith('made');" \
    "for(const n of ['encrypt','decrypt','sign','verify','deriveKey','deriveBits','wrapKey','unwrapKey']){" \
    "if(u.includes(n)&&!(o[n]&&(o[n][0]!=='!'||made&&/^(de|un)/.test(n))))throw Error(e.name+' '+n+': '+o[n]);" \
    "if(!u.includes(n)&&o[n]&&o[n]!=='!InvalidAccessError')throw Error(e.name+' may '+n+': '+o[n])}" \
    "for(const f of FORMATS[e.k.type]){const no=['HKDF','PBKDF2'].includes(e.k.algorithm.name)?'!NotSupportedError':" \
    "e.k.extractable?null:'!InvalidAccessError',odd=f==='jwk'&&e.k.algorithm.length%8;" \
    "if(!odd&&(no?o[f]!==no:o[f][0]==='!'))throw Error(e.name+' '+f+': '+o[f])}}})());"

/* The keys C, an array beside K, each probed and the same as its original. */
#define KEYS_SAME \
    "go((async()=>{globalThis.same=0;for(let i=0;i<P.length;i++){const s=await probe(C[i].k,C[i].aux);" \
    "if(s!==P[i])throw Error('key '+i+' was '+P[i]+' and is '+s);same++}})());"

#define KEYS_TRUE "{if(fault)throw Error(fault);function ok(x,m){if(!x)throw Error(m||'assertion')}" \
    "function throws(n,f){let c=false;try{f()}catch(e){c=true;ok(e.name===n,'wanted '+n+' got '+e.name+': '+e.message)}ok(c,'no '+n)}"

static os64_dom_options_t key_options(const char *url)
{
    os64_dom_options_t options = window_options(url);
    options.now_ms = p2b_now_ms;
    options.now_us = p2b_now_us;
    return options;
}

/* A page with the library in it and the keys of `curves` (a JavaScript
 * array) made, or none for NULL. */
static DomFixture key_fixture(const char *curves)
{
    os64_dom_options_t options = key_options("https://page.test/dir/page.html");
    DomFixture f = fixture_new_capped(&options, PACK_ENGINE_CAP);
    if (f.binding == NULL) return f;
    dom_script(&f, KEYS_LIB, "key clone: the library");
    dom_script(&f, KEYS_ALL, "key clone: the keys' maker");
    if (curves != NULL) {
        char source[128];
        snprintf(source, sizeof(source), "go(keys(%s))", curves);
        dom_script(&f, source, "key clone: the keys");
        subtle_settle(&f);
    }
    return f;
}

static void key_true(DomFixture *f, const char *body, const char *name)
{
    size_t size = sizeof(KEYS_TRUE) + strlen(body) + 2;
    char *source = malloc(size);
    if (source == NULL) abort();
    snprintf(source, size, "%s%s}", KEYS_TRUE, body);
    dom_script(f, source, name);
    free(source);
}

/* ── The record: every key, and what a page did to one ──────────────── */

static void key_record_cases(void)
{
    DomFixture f = key_fixture("['P-256','P-384','P-521']");
    if (!fixture_ready(&f)) return;
    dom_script(&f, KEYS_JUDGED, "key clone: each key probed");
    subtle_settle(&f);
    key_true(&f, "ok(K.length===198&&P.length===K.length,'keys '+K.length);globalThis.C=structuredClone(K);"
                 "ok(C.every((c,i)=>c.k!==K[i].k&&c.k instanceof CryptoKey&&Object.getPrototypeOf(c.k)===CryptoKey.prototype&&"
                 "c.k.algorithm!==K[i].k.algorithm&&c.k.usages!==K[i].k.usages),'new keys');",
             "key clone: every key in one structuredClone, each a new CryptoKey");
    dom_script(&f, KEYS_SAME, "key clone: the copies probed");
    subtle_settle(&f);
    key_true(&f, "ok(same===K.length,'same '+same);", "key clone: each copy answers as its original");

    key_true(&f,
        "const g=K[14].k,c=structuredClone({a:g,b:g,l:[g],m:new Map([[g,g]]),s:new Set([g]),alg:g.algorithm,u:g.usages});"
        "ok(c.a===c.b&&c.a===c.l[0]&&[...c.m][0][0]===c.a&&c.m.get(c.a)===c.a&&c.s.has(c.a)&&c.a!==g,'one key met often');"
        "ok(structuredClone(g)!==structuredClone(g)&&attrs(structuredClone(g))===attrs(g),'a key alone, new each time');"
        "ok(c.alg!==c.a.algorithm&&c.u!==c.a.usages&&c.a.algorithm===c.a.algorithm&&c.a.usages===c.a.usages,"
        "'the algorithm object beside it is a copy of its own');"
        "ok(Object.getPrototypeOf(c.a.algorithm)===Object.prototype&&Array.isArray(c.a.usages)&&"
        "Object.getOwnPropertyNames(c.a).length===0,'its shape');",
        "key clone: one key met often is one key in the copy");
    key_true(&f,
        "const h=()=>K.find(e=>e.name==='HMAC,SHA-256,true,sign,verify').k,was=attrs(h()),took=k=>attrs(structuredClone(k));"
        "let k=structuredClone(h());ok(took(k)===was);k.algorithm.name='x';k.algorithm.extra=1;k.algorithm.hash.name='x';"
        "delete k.algorithm.length;k.usages.push('extra');ok(attrs(k)!==was&&took(k)===was,'a changed algorithm');"
        "k=structuredClone(h());let ran=0;Object.defineProperty(k.algorithm,'name',{get(){ran++;return 'x'}});"
        "k.algorithm.f=()=>1;ok(took(k)===was&&ran===0,'an algorithm with a getter and a function');"
        "k=structuredClone(h());k.mine=5;k.f=()=>1;Object.defineProperty(k,'type',{enumerable:true,get(){ran++;return 'x'}});"
        "const c=structuredClone(k);ok(c.mine===undefined&&c.f===undefined&&c.type==='secret'&&ran===0,'its own properties');"
        "k=structuredClone(h());Object.setPrototypeOf(k,null);ok(took(k)===was,'no prototype');"
        "k=Object.freeze(structuredClone(h()));ok(took(k)===was&&!Object.isFrozen(structuredClone(k)),'frozen');"
        "const o=Object.create(h());o.a=1;const oc=structuredClone(o);ok(!(oc instanceof CryptoKey)&&oc.a===1,'an heir');"
        "const I=CryptoKey,d=Object.getOwnPropertyDescriptor(I.prototype,'type');"
        "Object.defineProperty(I.prototype,'type',{configurable:true,get:()=>'x'});globalThis.CryptoKey=1;"
        "const p=structuredClone(h());globalThis.CryptoKey=I;Object.defineProperty(I.prototype,'type',d);"
        "ok(p instanceof I&&attrs(p)===was,'the interface changed');",
        "key clone: what a page did to a key or its interface is not in the copy");
    key_true(&f,
        "const g=K[14].k,mc=new MessageChannel(),n='DataCloneError';"
        "throws(n,()=>structuredClone(g,{transfer:[g]}));throws(n,()=>mc.port1.postMessage(g,[g]));"
        "throws(n,()=>postMessage(g,'*',[g]));throws(n,()=>structuredClone(new Proxy(g,{})));"
        "throws(n,()=>structuredClone(crypto.subtle));throws(n,()=>structuredClone(crypto));"
        "throws(n,()=>structuredClone({k:g,f:()=>1}));"
        "throws('RangeError',()=>structuredClone({k:g,get x(){throw new RangeError('mine')}}));"
        "ok(attrs(structuredClone(g))===attrs(g),'unharmed');",
        "key clone: a key in a transfer list, or beside what cannot be cloned, is refused and unharmed");
    /* The doors within one runtime that carry the record. */
    dom_script(&f,
        "globalThis.C=[];globalThis.mc=new MessageChannel();mc.port2.onmessage=e=>{C[e.data.i]=e.data};"
        "onmessage=e=>{C[e.data.i]=e.data};onmessageerror=()=>{globalThis.fault='messageerror'};"
        "K.forEach((e,i)=>{const m={i,k:e.k,aux:e.aux};if(i%2)mc.port1.postMessage(m);else postMessage(m,'*')});"
        "globalThis.mark=performance.mark('m',{detail:{k:K[14].k}}).detail.k;",
        "key clone: posted to a window and through a channel");
    os64_js_outcome_t out;
    while (os64_dom_message_fire(f.binding, &out)) check(out.status == OS64_JS_OK, "key clone: a message's listener");
    key_true(&f, "ok(C.length===K.length&&C.every((c,i)=>c.k!==K[i].k),'arrived '+C.length);"
                 "ok(mark!==K[14].k&&attrs(mark)===attrs(K[14].k),'a mark\\'s detail');",
             "key clone: each arrived, a new key");
    dom_script(&f, KEYS_SAME, "key clone: the keys that arrived probed");
    subtle_settle(&f);
    key_true(&f, "ok(same===K.length,'same '+same);", "key clone: each that arrived answers as its original");
    fixture_free(&f);
}

/* ── The packed form ─────────────────────────────────────────────────── */

/* Each kind of key once, one of them met twice, small enough for the
 * corpus to change every byte. */
#define KEYS_FEW "globalThis.t=[];globalThis.v={a:K.find(e=>e.name==='AES-GCM,128,true,encrypt').k," \
    "h:K.find(e=>e.name==='HMAC,9').k,d:K.find(e=>e.name==='HKDF,0,deriveKey').k," \
    "u:K.find(e=>e.name==='ECDSA,P-256,public,true').k,r:K.find(e=>e.name==='ECDH,P-256,private,false,deriveBits').k};" \
    "v.again=v.a;"

static void key_pack_cases(void)
{
    DomFixture a = key_fixture("['P-256','P-384','P-521']");
    if (!fixture_ready(&a)) return;
    dom_script(&a, KEYS_JUDGED, "key pack: each key probed");
    subtle_settle(&a);
    key_true(&a, "globalThis.t=[];globalThis.v={K,P,twice:[K[14].k,K[14].k]};", "key pack: every key and what it does");
    PackSent all = pack_send(&a);
    check(all.bytes != NULL, "key pack: every key packed");
    key_true(&a, "globalThis.v=K.map(e=>e.k);", "key pack: the keys alone");
    PackSent alone = pack_send(&a);
    check(alone.bytes != NULL && alone.pack_allocations == 1,
          "key pack: the keys alone, their material counted in the pack's first size");
    free(alone.bytes);
    dom_script(&a, KEYS_FEW, "key pack: a few keys");
    PackSent few = pack_send(&a);
    check(few.bytes != NULL, "key pack: a few keys packed");
    fixture_free(&a);

    DomFixture b = key_fixture(NULL);
    if (fixture_ready(&b)) {
        if (all.bytes != NULL && pack_receive(&b, "key pack: every key", all.bytes, all.length)) {
            key_true(&b, "globalThis.C=got.K;globalThis.P=got.P;"
                         "ok(C.length===198&&C.every(c=>c.k instanceof CryptoKey&&Object.getPrototypeOf(c.k.algorithm)===Object.prototype));"
                         "ok(got.twice[0]===got.twice[1]&&got.twice[0]===C[14].k,'one key met often');",
                     "key pack: each a CryptoKey of the reader's realm, one met often one");
            dom_script(&b, KEYS_SAME, "key pack: the copies probed");
            subtle_settle(&b);
            key_true(&b, "ok(same===C.length,'same '+same);", "key pack: each answers as its original did");
        }
        if (few.bytes != NULL && pack_receive(&b, "key pack: a few keys", few.bytes, few.length)) {
            key_true(&b, "ok(got.a===got.again&&got.r.type==='private'&&got.h.algorithm.length===9);", "key pack: the few");
            pack_corpus(&b, "key pack: a few keys", few.bytes, few.length);
        }
        fixture_free(&b);
    }
    free(all.bytes);
    free(few.bytes);
}

/* A pack that holds points off their curves is taken, and nothing that uses
 * one of them is fooled: ECDH refuses the other party's, ECDSA's verify
 * answers false, and an export gives back the bytes the pack held. A
 * private key's own point is used by nothing but its export, so ECDH and
 * sign work with the scalar beside it. */
static void key_off_curve_cases(void)
{
    static const struct { const char *curve; size_t size; } kCurves[] = {{"P-256", 32}, {"P-384", 48}, {"P-521", 66}};
    for (uint8_t c = 0; c < 3; c++) {
        size_t size = kCurves[c].size, n = 0;
        uint8_t pack[1024];
        memcpy(pack, "OCP1\x00\x05\x12\x04\x04", 9);
        n = 9;
        /* ECDH public, ECDSA public, ECDH private, ECDSA private. */
        static const uint8_t kShapes[4][3] = {{8, 2 | 4, 0}, {7, 2 | 4, 8}, {8, 3 | 4, 32}, {7, 3 | 4, 4}};
        for (uint8_t k = 0; k < 4; k++) {
            pack[n++] = 0x00;
            pack[n++] = k;
            pack[n++] = 0x1e;
            memcpy(pack + n, kShapes[k], 3);
            n += 3;
            pack[n++] = c;
            if (k >= 2) {                                /* the scalar 2 */
                memset(pack + n, 0, size);
                pack[n + size - 1] = 2;
                n += size;
            }
            pack[n++] = 0x04;
            memset(pack + n, 0x01, 2 * size);            /* P-521's top byte within its field */
            if (size == 66) pack[n] = pack[n + size] = 0x00;
            n += 2 * size;
        }
        char name[96], body[2048];
        snprintf(name, sizeof(name), "key pack: points off %s are taken", kCurves[c].curve);
        DomFixture f = key_fixture(NULL);
        if (!fixture_ready(&f)) return;
        if (pack_receive(&f, name, pack, n)) {
            snprintf(body, sizeof(body),
                "globalThis.R={};const c='%s',[dh,ds,dhp,dsp]=got,q={name:'ECDSA',hash:'SHA-256'},size=%zu;"
                "go((async()=>{const pub=await S().importKey('spki',un64(EC[c].spki),{name:'ECDH',namedCurve:c},true,[]),"
                "mine=await S().importKey('pkcs8',un64(EC[c].pkcs8),{name:'ECDH',namedCurve:c},true,['deriveBits','deriveKey']);"
                "R.bits=await say(()=>S().deriveBits({name:'ECDH',public:dh},mine,128));"
                "R.key=await say(()=>S().deriveKey({name:'ECDH',public:dh},mine,{name:'AES-GCM',length:128},true,['encrypt']));"
                "R.verify=await say(()=>S().verify(q,ds,new Uint8Array(2*size).fill(1),seq(8)));"
                "R.raw=await say(()=>S().exportKey('raw',dh));"
                "R.wrapped=await say(async()=>{const w=await S().importKey('raw',seq(16),{name:'AES-CTR'},false,['wrapKey','decrypt']),"
                "p={name:'AES-CTR',counter:seq(16),length:64};return S().decrypt(p,w,await S().wrapKey('raw',ds,w,p))});"
                "R.good=(await say(()=>S().deriveBits({name:'ECDH',public:pub},dhp,128))).length;"
                "R.sign=(await say(()=>S().sign(q,dsp,seq(8)))).length;"
                "R.pkcs8=(await say(()=>S().exportKey('pkcs8',dhp))).endsWith(R.raw)})());",
                kCurves[c].curve, size);
            dom_script(&f, body, name);
            subtle_settle(&f);
            snprintf(body, sizeof(body),
                "ok(R.bits==='!OperationError'&&R.key==='!OperationError','ECDH: '+R.bits+' '+R.key);"
                "ok(R.verify==='false','verify: '+R.verify);"
                "ok(R.raw.length===%zu&&R.raw.startsWith('04')&&R.wrapped===R.raw,'raw: '+R.raw+' '+R.wrapped);"
                "ok(R.good===32&&R.sign===%zu&&R.pkcs8===true,'private: '+JSON.stringify(R));", 2 * (1 + 2 * size), 4 * size);
            snprintf(name, sizeof(name), "key pack: points off %s fool nothing", kCurves[c].curve);
            key_true(&f, body, name);
        }
        fixture_free(&f);
    }
}

/* ── A worker, and a context that is not secure ──────────────────────── */

static void key_worker_cases(void)
{
    for (int secure = 1; secure >= 0; secure--) {
        WorkerHost page = {.role = 0}, inner = {.role = 1};
        os64_js_outcome_t out;
        os64_dom_arrival_refusal_t refusal;
        DomFixture w = key_fixture("['P-256']");
        if (!fixture_ready(&w)) return;
        dom_script(&w, KEYS_JUDGED, "key worker: each key probed");
        subtle_settle(&w);
        const os64_dom_workers_t provider = {.opaque = &page, .start = worker_host_start, .link = worker_host_link,
                                             .terminate = worker_host_terminate, .owner_gone = worker_host_owner_gone,
                                             .report = worker_host_report};
        os64_dom_set_workers(w.binding, &provider);
        dom_script(&w, "globalThis.w=new Worker('w.js');w.onmessage=e=>{globalThis.back=e.data};"
                       "globalThis.mc=new MessageChannel();mc.port1.onmessage=e=>{globalThis.portBack=e.data};"
                       "w.postMessage({K,P,again:K[14].k});w.postMessage({p:1,k:K[14].k},[mc.port2]);"
                       "w.postMessage('plain');", "key worker: keys posted");
        check(page.posts == 3, "key worker: three posts reached the host");

        os64_js_config_t config = fixture_config();
        config.limits.memory_bytes = 64u << 20;
        DomFixture k = {.runtime = create_fixture(&config)};
        os64_dom_options_t options = worker_options_for_test();
        os64_dom_worker_settings_t settings = {&options, NULL, 0, page.given, secure != 0};
        k.binding = os64_dom_create_worker(k.runtime, &settings, &out);
        check(k.binding != NULL, "key worker: the worker's binding is made");
        if (k.binding != NULL) {
            const os64_dom_workers_t inside = {.opaque = &inner, .link = worker_host_link, .report = worker_host_report};
            os64_dom_set_workers(k.binding, &inside);
            dom_script(&k, KEYS_LIB, "key worker: the library");
            dom_script(&k, KEYS_ALL "globalThis.heard=[];onmessage=e=>{const d=e.data;heard.push('m'+e.ports.length);"
                           "if(d.K){globalThis.C=d.K;globalThis.P=d.P;globalThis.again=d.again;postMessage({K:C,again:C[14].k})}"
                           "if(d.p)e.ports[0].postMessage({k:d.k,l:[d.k]})};"
                           "onmessageerror=e=>{heard.push('e'+e.data+e.ports.length)};", "key worker: the worker listens");
            const os64_dom_arrival_t wanted = secure ? OS64_DOM_ARRIVAL_MESSAGE : OS64_DOM_ARRIVAL_ERROR;
            for (int i = 0; i < 3; i++)
                check(os64_dom_worker_message(k.binding, page.given, page.pack[i], page.length[i], &refusal, &out) ==
                      (i == 2 ? OS64_DOM_ARRIVAL_MESSAGE : wanted) && refusal.rule == 0,
                      secure ? "key worker: heard" : "key worker: a key where no CryptoKey is, a messageerror and no pack's rule");
            if (secure) {
                key_true(&k, "ok(heard.join()==='m0,m1,m0',heard.join());"
                             "ok(C.every(c=>c.k instanceof CryptoKey)&&again===C[14].k,'one key met twice');",
                         "key worker: the keys arrived, one met twice one");
                dom_script(&k, KEYS_SAME, "key worker: the keys probed there");
                subtle_settle(&k);
                key_true(&k, "ok(same===C.length&&same>100,'same '+same);", "key worker: each works there as here");
                check(inner.posts == 1 && inner.recs == 1, "key worker: the keys posted back, by the link and by the port");
                char said[8];
                check(os64_dom_worker_message(w.binding, page.given, inner.pack[0], inner.length[0], &refusal, &out) ==
                      OS64_DOM_ARRIVAL_MESSAGE, "key worker: the page hears them");
                worker_host_carry(&inner, w.binding, said, sizeof(said));
                while (os64_dom_message_fire(w.binding, &out)) {}
                key_true(&w, "globalThis.C=back.K;ok(back.again===C[14].k&&C[14].k!==K[14].k,'back');"
                             "ok(portBack.k===portBack.l[0]&&attrs(portBack.k)===attrs(K[14].k),'by the port');",
                         "key worker: the keys came back");
                dom_script(&w, KEYS_SAME, "key worker: the keys back probed");
                subtle_settle(&w);
                key_true(&w, "ok(same===K.length,'same '+same);", "key worker: each works as it did before it left");
            } else {
                key_true(&k, "ok(typeof CryptoKey==='undefined'&&heard.join()==='enull0,enull0,m0',heard.join());",
                         "key worker: a messageerror of no data and no ports, and the next message heard");
            }
        }
        worker_host_free(&page);
        worker_host_free(&inner);
        worker_window_free(&w);
        worker_fixture_free(&k);
    }
}

/* Two windows, each its own runtime, a key each way across their link. */
static void key_window_cases(void)
{
    check(wo_open_standalone(), "key window: the windows");
    os64_js_outcome_t out;
    os64_dom_arrival_refusal_t refusal;
    for (unsigned k = 0; k < 2; k++) {
        dom_script(&wo.windows[k].fixture, KEYS_LIB, "key window: the library");
        dom_script(&wo.windows[k].fixture, KEYS_ALL "onmessage=e=>{globalThis.m=e.data};"
                   "onmessageerror=()=>{globalThis.fault='messageerror'};", "key window: listening");
    }
    dom_script(&wo.windows[0].fixture, "globalThis.w=open('/x');go((async()=>{"
               "globalThis.k=await S().importKey('raw',seq(16),'AES-GCM',false,['encrypt']);globalThis.p=await probe(k)})());",
               "key window: the opener's key");
    subtle_settle(&wo.windows[0].fixture);
    check(os64_dom_window_opened(wo.windows[1].dom, wo_token(0), OS64_DOM_OPENED_BY_SCRIPT, &out) == OS64_JS_OK,
          "key window: the opened window is told its opener");
    key_true(&wo.windows[0].fixture, "w.postMessage({k,l:[k]},'*');", "key window: posted");
    check(wo_deliver(&refusal) == OS64_DOM_ARRIVAL_MESSAGE, "key window: it arrives");
    dom_script(&wo.windows[1].fixture, "go((async()=>{globalThis.p=await probe(m.k);opener.postMessage({k:m.k,l:m.l,p},'*')})());",
               "key window: used and sent back");
    subtle_settle(&wo.windows[1].fixture);
    key_true(&wo.windows[1].fixture, "ok(m.k===m.l[0]&&m.k instanceof CryptoKey&&p.includes('InvalidAccessError'));",
             "key window: one key met twice is one, and still cannot be exported");
    check(wo_deliver(&refusal) == OS64_DOM_ARRIVAL_MESSAGE, "key window: and comes back");
    dom_script(&wo.windows[0].fixture, "go((async()=>{globalThis.q=await probe(m.k)})());", "key window: used here again");
    subtle_settle(&wo.windows[0].fixture);
    key_true(&wo.windows[0].fixture, "ok(m.p===p&&q===p&&m.k!==k&&m.k===m.l[0],p+' '+m.p+' '+q);",
             "key window: it does in each window what it did in the first");
    wo_close_standalone();
    check(dom_settled(), "key window: teardown returns every allocation");
}

/* Frames of one window, in one runtime, where the record itself crosses: a
 * same-origin frame's copy is of the frame's realm, and a frame of a plain
 * http page hears a messageerror for a key at any depth. */
static void key_frame_cases(void)
{
    os64_js_config_t config = fixture_config();
    config.limits.memory_bytes = 64u << 20;
    os64_js_outcome_t out;
    os64_js_runtime_t *runtime = NULL;
    check(os64_js_create_with_teardown(&config, OS64_JS_TEARDOWN_FATAL, OS64_JS_ABI_ID, &runtime, &out) == OS64_JS_OK,
          "key frames: runtime");
    os64_dom_cluster_limits_t limits = {64u << 20, 16u << 20, 8u << 20, 256u << 20, 128u << 20};
    os64_dom_cluster_t *cluster = os64_dom_cluster_create_with_browser_jobs(runtime, &limits, &out);
    os64_js_realm_t *realm = os64_js_primary_realm(runtime, OS64_JS_ABI_ID, &out);
    way_origin_t a, plain;
    way_origin_of("https://a.test/", 0, &a);
    way_origin_of("http://plain.test/", 0, &plain);
    os64_page_state_t *state;
    os64_html_document_t *document = wo_parse("<!doctype html><html><body><iframe id=one></iframe><iframe id=two></iframe>"
                                              "</body></html>", &state);
    os64_dom_options_t options = wo_frame_options("https://a.test/parent");
    os64_dom_admission_t admission = os64_dom_create_in_realm_with_origin(cluster, realm, document, state, &options,
                                                                          &a, &out);
    if (!admission.consumed) {
        os64_page_state_free(state);
        os64_html_document_free(document);
    }
    os64_dom_t *top = admission.binding;
    os64_dom_context_t *root = top ? os64_dom_context_create(cluster, NULL, top, NULL, "", &out).context : NULL;
    os64_dom_child_t first = wo_child(cluster, &a, "https://a.test/first");
    os64_dom_child_t second = wo_child(cluster, &plain, "http://plain.test/second");
    bool made = top && root && first.binding && second.binding &&
                os64_dom_context_create(cluster, root, first.binding, native_id(document->document, "one"), "", &out).context &&
                os64_dom_context_create(cluster, root, second.binding, native_id(document->document, "two"), "", &out).context;
    check(made, "key frames: a window of two frames, one not secure");
    if (made) {
        static const char listens[] =
            "globalThis.heard=[];onmessage=e=>heard.push(e.data);onmessageerror=e=>heard.push('e'+e.data+e.ports.length);";
        realm_script(first.realm, listens, "key frames: the same-origin frame listens");
        realm_script(second.realm, listens, "key frames: the plain frame listens");
        realm_script(realm, "crypto.subtle.importKey('raw',new Uint8Array(16),'AES-GCM',false,['encrypt'])"
                            ".then(k=>{globalThis.k=k});", "key frames: a key");
        for (int i = 0; i < 1000 && os64_dom_timer_fire(top, UINT64_MAX - 1, &out); i++) {}
        realm_script(realm, "const mc=new MessageChannel();frames[0].postMessage({k,l:[k]},'*');frames[1].postMessage(k,'*');"
                            "frames[1].postMessage({l:[new Map([[1,k]])]},'*',[mc.port2]);frames[1].postMessage('next','*');",
                     "key frames: posted");
        for (int turn = 0; turn < 100; turn++)
            if (!os64_dom_message_fire(top, &out) && !os64_dom_message_fire(first.binding, &out) &&
                !os64_dom_message_fire(second.binding, &out)) break;
        realm_script(first.realm, "{const m=heard[0];if(!(heard.length===1&&m.k===m.l[0]&&m.k instanceof CryptoKey&&"
                                  "m.k!==parent.k&&!(m.k instanceof parent.CryptoKey)&&m.k.algorithm instanceof Object&&"
                                  "!(m.k.algorithm instanceof parent.Object)&&m.k.usages instanceof Array))throw Error('realm');"
                                  "const c=structuredClone(parent.k);if(!(c instanceof CryptoKey))throw Error('called here');"
                                  "if(!(parent.structuredClone(m.k) instanceof parent.CryptoKey))throw Error('called there')}",
                     "key frames: the copy is of the realm that reads it");
        realm_script(second.realm, "if(isSecureContext||typeof CryptoKey!=='undefined'||heard.join()!=='enull0,enull0,next')"
                                   "throw Error(heard.join())",
                     "key frames: a frame that is not secure hears messageerror, no data and no ports, and the next message");
    }
    os64_dom_cluster_drain(cluster);
    os64_js_destroy(runtime);
    os64_dom_cluster_free(cluster);
    check(dom_settled(), "key frames: teardown returns every allocation");
}

/* ── What is left in memory ──────────────────────────────────────────── */

/* Every block this long or longer that is given back while `s_key_watch`
 * is on is a key's material here (the case's key is KEY_BIG bytes of one
 * value, longer than anything else it frees): counted as wiped, or as
 * holding a run of the key. */
#define KEY_BIG 65536u
#define KEY_BYTE 0x5a
static unsigned s_key_wiped, s_key_left;
static void key_block_freed(const uint8_t *block, size_t size)
{
    if (size < KEY_BIG) return;
    size_t held = 0;
    for (size_t i = 0; i < size; i++) held += block[i] == KEY_BYTE;
    if (held >= 1024) s_key_left++;
    else s_key_wiped++;
}

/* What was given back since the last ask: `wiped` blocks of a key's size,
 * none still holding the key. */
static void key_wiped(unsigned wiped, const char *name)
{
    if (s_key_wiped != wiped || s_key_left != 0)
        fprintf(stderr, "%s: %u blocks wiped, %u left holding the key\n", name, s_key_wiped, s_key_left);
    check(s_key_wiped == wiped && s_key_left == 0, name);
    s_key_wiped = s_key_left = 0;
}

static void key_wipe_cases(void)
{
    DomFixture f = key_fixture(NULL);
    if (!fixture_ready(&f)) return;
    os64_dom_options_t options = key_options("http://plain.test/");
    dom_script(&f, "globalThis.t=[];go((async()=>{globalThis.v=await S().importKey('raw',new Uint8Array(65536).fill(0x5a),"
                   "{name:'HMAC',hash:'SHA-256'},true,['sign'])})());", "key wipe: a large key");
    subtle_settle(&f);
    PackSent sent = pack_send(&f);
    check(sent.bytes != NULL && sent.length > KEY_BIG, "key wipe: packed");
    JSContext *ctx = pack_task(&f);
    if (ctx == NULL || sent.bytes == NULL) {
        fixture_free(&f);
        free(sent.bytes);
        return;
    }
    JS_RunGC(JS_GetRuntime(ctx));
    s_key_wiped = s_key_left = 0;
    free_watch = key_block_freed;

    JSValue key = pack_global(ctx, "v");
    DClone *clone = d_clone_write(f.binding, ctx, key, NULL, 0);
    check(clone != NULL, "key wipe: a record");
    if (clone != NULL) d_clone_free(JS_GetRuntime(ctx), clone);
    key_wiped(1, "key wipe: a record nothing read");

    clone = d_clone_write(f.binding, ctx, key, NULL, 0);
    JSValue copy = clone != NULL ? d_clone_read(f.binding, ctx, clone) : JS_EXCEPTION;
    if (clone != NULL) d_clone_free(JS_GetRuntime(ctx), clone);
    check(!JS_IsException(copy), "key wipe: a record read");
    key_wiped(0, "key wipe: the material moved into the copy");
    JS_FreeValue(ctx, copy);
    key_wiped(1, "key wipe: the copy collected");

    /* A write refused after the key: a function beside it. */
    JSValue pair = JS_NewArray(ctx);
    JS_SetPropertyUint32(ctx, pair, 0, JS_DupValue(ctx, key));
    JS_SetPropertyUint32(ctx, pair, 1, JS_NewCFunction(ctx, wo_attempts, "f", 0));
    clone = d_clone_write(f.binding, ctx, pair, NULL, 0);
    check(clone == NULL, "key wipe: a write refused");
    JS_FreeValue(ctx, JS_GetException(ctx));
    JS_FreeValue(ctx, pair);
    key_wiped(1, "key wipe: what a refused write had copied");

    /* The unpack: refused after the key by a byte past the value, taken and
     * dropped unread, and read. */
    uint8_t *longer = malloc(sent.length + 1);
    if (longer == NULL) abort();
    memcpy(longer, sent.bytes, sent.length);
    longer[sent.length] = 0;
    PackRefusal refusal;
    clone = d_clone_unpack(f.binding, ctx, longer, sent.length + 1, NULL, &refusal);
    check(clone == NULL && refusal.rule == PR_SHAPE, "key wipe: an unpack refused");
    key_wiped(1, "key wipe: what a refused unpack had copied");
    free(longer);
    clone = d_clone_unpack(f.binding, ctx, sent.bytes, sent.length, NULL, &refusal);
    check(clone != NULL, "key wipe: an unpack");
    if (clone != NULL) d_clone_free(JS_GetRuntime(ctx), clone);
    key_wiped(1, "key wipe: an unpacked record nothing read");
    JS_FreeValue(ctx, key);
    free_watch = NULL;
    pack_task_end(&f);
    fixture_free(&f);

    /* A read refused: the reader's context is not secure. */
    DomFixture g = fixture_new_capped(&options, PACK_ENGINE_CAP);
    if (fixture_ready(&g)) {
        ctx = pack_task(&g);
        if (ctx != NULL) {
            s_key_wiped = s_key_left = 0;
            free_watch = key_block_freed;
            clone = d_clone_unpack(g.binding, ctx, sent.bytes, sent.length, NULL, &refusal);
            JSValue read = clone != NULL ? d_clone_read(g.binding, ctx, clone) : JS_UNDEFINED;
            char name[64] = "";
            if (JS_IsException(read)) pack_exception_name(ctx, name, sizeof(name));
            check(JS_IsException(read) && !strcmp(name, "DataCloneError"),
                  "key wipe: a reader that is not secure refuses a key");
            if (clone != NULL) d_clone_free(JS_GetRuntime(ctx), clone);
            key_wiped(1, "key wipe: the material a reader refused");
            free_watch = NULL;
            pack_task_end(&g);
        }
        fixture_free(&g);
    }
    free(sent.bytes);
}

/* What a key costs the engine that receives it, beside what an entry of a
 * Map does, is why a pack counts one as D_CLONE_PACK_KEY_ITEMS items: a
 * thousand of each packed, unpacked and read, and the engine's bytes over
 * the thousand. */
static void key_cost_cases(void)
{
    static const struct { const char *name, *make; unsigned items; } kKinds[] = {
        {"a Map of one entry", "new Map([[i,i]])", 3},
        {"an AES-128 key of one usage", "await S().importKey('raw',seq(16),'AES-GCM',true,['encrypt'])",
         D_CLONE_PACK_KEY_ITEMS},
        {"an AES-256 key of every usage",
         "await S().importKey('raw',seq(32),'AES-GCM',true,['encrypt','decrypt','wrapKey','unwrapKey'])",
         D_CLONE_PACK_KEY_ITEMS},
        {"an HMAC key", "await S().importKey('raw',seq(32),{name:'HMAC',hash:'SHA-256'},true,['sign','verify'])",
         D_CLONE_PACK_KEY_ITEMS},
        {"an empty HKDF key", "await S().importKey('raw',seq(0),'HKDF',false,['deriveBits'])", D_CLONE_PACK_KEY_ITEMS},
        {"a P-521 private key", "await S().importKey('pkcs8',un64(EC['P-521'].pkcs8),{name:'ECDH',namedCurve:'P-521'},"
                                "true,['deriveBits','deriveKey'])", D_CLONE_PACK_KEY_ITEMS},
    };
    DomFixture f = key_fixture(NULL);
    if (!fixture_ready(&f)) return;
    double entry = 0;
    for (size_t k = 0; k < sizeof(kKinds) / sizeof(kKinds[0]); k++) {
        char source[512];
        snprintf(source, sizeof(source), "go((async()=>{const l=[];for(let i=0;i<1000;i++)l.push(%s);globalThis.t=[];"
                                         "globalThis.v=l})());", kKinds[k].make);
        dom_script(&f, source, "key cost: a thousand of them");
        subtle_settle(&f);
        PackSent sent = pack_send(&f);
        check(sent.bytes != NULL, "key cost: packed");
        JSContext *ctx = pack_task(&f);
        if (ctx != NULL && sent.bytes != NULL) {
            PackRefusal refusal;
            JSMemoryUsage before, record, whole;
            JS_RunGC(JS_GetRuntime(ctx));
            JS_ComputeMemoryUsage(JS_GetRuntime(ctx), &before);
            DClone *clone = d_clone_unpack(f.binding, ctx, sent.bytes, sent.length, NULL, &refusal);
            JS_ComputeMemoryUsage(JS_GetRuntime(ctx), &record);
            JSValue copy = clone != NULL ? d_clone_read(f.binding, ctx, clone) : JS_EXCEPTION;
            JS_ComputeMemoryUsage(JS_GetRuntime(ctx), &whole);
            check(!JS_IsException(copy), "key cost: read");
            double cost = (double)(whole.malloc_size - before.malloc_size) / 1000;
            printf("key cost: %s: %.1f bytes on the wire, a record of %.1f, %.1f with the copy, %.1f for each item counted\n",
                   kKinds[k].name, (double)sent.length / 1000,
                   (double)(record.malloc_size - before.malloc_size) / 1000, cost, cost / kKinds[k].items);
            if (k == 0) entry = cost / kKinds[k].items;
            else check(cost / kKinds[k].items <= entry, "key cost: a key's items cost no more than a Map entry's");
            if (clone != NULL) d_clone_free(JS_GetRuntime(ctx), clone);
            JS_FreeValue(ctx, copy);
        }
        if (ctx != NULL) pack_task_end(&f);
        free(sent.bytes);
    }
    fixture_free(&f);
}

/* The pack's bound with keys in it, at its edge on each side: a sender's
 * array of numbers and one key, and a receiver's forged array of keys. */
static void key_bound_cases(void)
{
    enum { MOST = D_CLONE_PACK_ITEMS / D_CLONE_PACK_KEY_ITEMS };
    DomFixture f = key_fixture(NULL);
    if (!fixture_ready(&f)) return;
    char source[256];
    /* The array, the numbers and the key come to exactly the bound. */
    snprintf(source, sizeof(source), "globalThis.t=[];go((async()=>{globalThis.k=await S().importKey('raw',seq(0),'HKDF',false,"
                                     "['deriveBits']);globalThis.v=new Array(%u).fill(0);v.push(k)})());",
             D_CLONE_PACK_ITEMS - 1 - D_CLONE_PACK_KEY_ITEMS);
    dom_script(&f, source, "key bound: numbers and a key");
    subtle_settle(&f);
    PackSent sent = pack_send(&f);
    check(sent.bytes != NULL, "key bound: a message at the bound is sent");
    free(sent.bytes);
    key_true(&f, "v.push(0);", "key bound: one more number");
    sent = pack_send(&f);
    check(sent.bytes == NULL && !strcmp(sent.refused, "DataCloneError"), "key bound: and is refused at the sender");
    free(sent.bytes);
    key_true(&f, "globalThis.v=0;", "key bound: let go");

    size_t cap = 32 + (size_t)MOST * 10, last = 0;
    uint8_t *pack = malloc(cap);
    if (pack == NULL) abort();
    for (uint32_t keys = MOST - 1; keys <= MOST; keys++) {
        size_t n = 5;
        memcpy(pack, "OCP1\x00", n);
        n += forged_v32(pack + n, keys + 1);
        pack[n++] = 0x12;
        n += forged_v32(pack + n, keys);
        n += forged_v32(pack + n, keys);
        for (uint32_t i = 0; i < keys; i++) {
            pack[n++] = 0x00;
            n += forged_v32(pack + n, i);
            pack[n++] = 0x1e;
            last = n;
            memcpy(pack + n, "\x05\x01\x20\x00", 4);       /* HKDF, secret, deriveBits, no bits */
            n += 4;
        }
        check(n <= cap, "key bound: the forged pack fits");
        JSContext *ctx = pack_task(&f);
        if (ctx == NULL) break;
        PackRefusal refusal;
        DClone *clone = d_clone_unpack(f.binding, ctx, pack, n, NULL, &refusal);
        if (keys < MOST) {
            check(clone != NULL && refusal.rule == PR_NONE, "key bound: as many keys as the bound holds are taken");
            JSValue copy = clone != NULL ? d_clone_read(f.binding, ctx, clone) : JS_EXCEPTION;
            check(!JS_IsException(copy), "key bound: and read");
            JS_FreeValue(ctx, copy);
        } else {
            check(clone == NULL && refusal.rule == PR_BOUND && refusal.at == last, "key bound: one more is refused, at that key");
        }
        if (clone != NULL) d_clone_free(JS_GetRuntime(ctx), clone);
        pack_task_end(&f);
    }
    free(pack);
    fixture_free(&f);
}

static void dom_key_clone_cases(void)
{
    key_cost_cases();
    key_bound_cases();
    key_record_cases();
    key_pack_cases();
    key_off_curve_cases();
    key_worker_cases();
    key_window_cases();
    key_frame_cases();
    key_wipe_cases();
}

/* ── The allocation sweeps ───────────────────────────────────────────── */

/* A few keys written, and with `read` read back, in a page of its own, the
 * engine's `at`th allocation of the write (or of the read) refused; the
 * allocations it made. Whatever is refused, the page's end finds nothing
 * leaked. */
static size_t key_sweep_run(bool read, size_t at)
{
    DomFixture f = key_fixture("['P-256']");
    if (!fixture_ready(&f)) return 0;
    dom_script(&f, KEYS_FEW, "key sweep: a few keys");
    /* The first clone a page makes builds one object of each engine class to
     * learn its number (clone.c's learn_classes): not what is swept here. */
    dom_script(&f, "structuredClone(1);", "key sweep: the page's first clone");
    size_t points = 0;
    JSContext *ctx = pack_task(&f);
    check(ctx != NULL, "key sweep: a task");
    if (ctx != NULL) {
        JSValue value = pack_global(ctx, "v"), copy = JS_UNDEFINED;
        size_t before = attempts;
        if (!read && at != 0) cut_arm(&engine_cut, attempts + at);
        DClone *clone = d_clone_write(f.binding, ctx, value, NULL, 0);
        if (!read) points = attempts - before;
        else if (clone != NULL) {
            before = attempts;
            if (at != 0) cut_arm(&engine_cut, attempts + at);
            copy = d_clone_read(f.binding, ctx, clone);
            points = attempts - before;
        }
        cut_disarm(&engine_cut);
        bool failed = clone == NULL || JS_IsException(copy);
        bool right = failed ? at != 0 && JS_HasException(ctx) : !JS_HasException(ctx);
        if (!right)
            fprintf(stderr, "key sweep: %s with allocation %zu of %zu refused: %s, %s\n", read ? "read" : "write", at,
                    points, failed ? "not made" : "made", JS_HasException(ctx) ? "an exception pending" : "nothing pending");
        check(right, "key sweep: a refused allocation fails the clone with an exception, or it is whole");
        if (failed) JS_FreeValue(ctx, JS_GetException(ctx));
        if (clone != NULL) d_clone_free(JS_GetRuntime(ctx), clone);
        JS_FreeValue(ctx, copy);
        JS_FreeValue(ctx, value);
        pack_task_end(&f);
    }
    fixture_free(&f);
    return points;
}

static void dom_key_clone_sweep_cases(void)
{
    dom_warm_process("key clone sweeps");
    size_t refused = 0;
    for (int read = 0; read < 2; read++) {
        size_t points = key_sweep_run(read, 0);
        check(points != 0, "key sweep: there is something to refuse");
        for (size_t at = 1; at <= points; at++, refused++, dom_sweeps++) key_sweep_run(read, at);
    }
    DomFixture f = key_fixture("['P-256']");
    if (!fixture_ready(&f)) return;
    dom_script(&f, KEYS_FEW, "key sweep: a few keys");
    PackSent few = pack_send(&f);
    fixture_free(&f);
    check(few.bytes != NULL, "key sweep: packed");
    if (few.bytes != NULL) {
        size_t points = pack_sweep_unpack(few.bytes, few.length, 0, "key sweep: unpack");
        for (size_t at = 1; at <= points; at++, refused++, dom_sweeps++)
            pack_sweep_unpack(few.bytes, few.length, at, "key sweep: unpack");
    }
    free(few.bytes);
    printf("key clone sweeps: %zu allocations refused\n", refused);
}

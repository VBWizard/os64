/* The canvas and element shapes Chrome 159 has and yonder lacked (kit
 * missing_probe M2_DESIGN_STATE.md, M2a-2a; the answers are the capture's,
 * missing_probe/m2a2/chrome_disable_gpu.txt): a 2D context's
 * getContextAttributes, HTMLFrameElement and HTMLFrameSetElement, and
 * DataTransfer as a store a script makes. A worker has none of them
 * (test_dom_worker.inc). */
JSValue d_data_transfer_entry(JSContext *ctx, JSValueConst owner, uint32_t index, bool *file, const char **type,
                              size_t *type_length);
static void dom_shapes_store_refusals(void);
static void dom_shapes_store_bound(void);
static void dom_shapes_cases(void)
{
    os64_dom_options_t options = os64_dom_default_options();
    options.url = "https://page.test/dir/page.html";
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    dom_script(&f, STORAGE_ASSERT "{"
        "const P=CanvasRenderingContext2D.prototype,d=Object.getOwnPropertyDescriptor(P,'getContextAttributes');"
        "assert(d&&typeof d.value==='function'&&d.value.length===0&&d.writable&&d.configurable,'the method');"
        "const chrome='{\"alpha\":true,\"colorSpace\":\"srgb\",\"colorType\":\"unorm8\",\"desynchronized\":false,'+"
        "'\"toneMapping\":{\"mode\":\"standard\"},\"willReadFrequently\":false}';"
        "const x=document.createElement('canvas').getContext('2d'),a=x.getContextAttributes();"
        "assert(JSON.stringify(a)===chrome,'no options: '+JSON.stringify(a));"
        "assert(Object.getPrototypeOf(a)===Object.prototype&&x.getContextAttributes()!==a,'a new dictionary each call');"
        "assert(Object.getOwnPropertyDescriptor(a,'alpha').writable&&Object.getOwnPropertyDescriptor(a,'alpha').enumerable);"
        "a.alpha=false;assert(x.getContextAttributes().alpha===true,'the context keeps its own');"
        "const w=o=>document.createElement('canvas').getContext('2d',o);"
        "assert(w({willReadFrequently:true}).getContextAttributes().willReadFrequently===true,'true as asked');"
        "assert(w({willReadFrequently:'true'}).getContextAttributes().willReadFrequently===true,'the enum\\'s true');"
        "assert(w({willReadFrequently:'undefined'}).getContextAttributes().willReadFrequently===false);"
        "assert(w({willReadFrequently:false}).getContextAttributes().willReadFrequently===false);"
        "throws('TypeError',()=>w({alpha:0,willReadFrequently:'yes'}));"
        "throws('TypeError',()=>w({colorSpace:'rec2020'}));"
        "assert(w({desynchronized:true}).getContextAttributes().desynchronized===false,'the store presents nothing early');"
        "const c=document.createElement('canvas'),first=c.getContext('2d',{willReadFrequently:true});"
        "assert(c.getContext('2d',{willReadFrequently:false})===first&&first.getContextAttributes().willReadFrequently,"
        "'a second getContext keeps the first settings');"
        "assert(w({alpha:false})===null&&w({colorSpace:'display-p3'})===null&&w({colorType:'float16'})===null,"
        "'a profile libcanvas does not keep makes no context');"
        "throws('TypeError',()=>d.value.call({}));throws('TypeError',()=>d.value.call(document.createElement('canvas')));}",
        "shapes: getContextAttributes");
    dom_script(&f, STORAGE_ASSERT "{"
        "const t=o=>Object.prototype.toString.call(o).slice(8,-1);"
        "const fr=document.createElement('frame'),fs=document.createElement('frameset');"
        "assert(t(fr)==='HTMLFrameElement'&&t(fs)==='HTMLFrameSetElement'&&fr instanceof HTMLElement&&fs instanceof HTMLElement);"
        "for(const I of [HTMLFrameElement,HTMLFrameSetElement]){"
        "assert(Object.getPrototypeOf(I)===HTMLElement&&I.length===0&&Object.getPrototypeOf(I.prototype)===HTMLElement.prototype);"
        "throws('TypeError',()=>new I());throws('TypeError',()=>I());"
        "const g=Object.getOwnPropertyDescriptor(window,I.name);assert(g.writable&&!g.enumerable&&g.configurable)}"
        "const own=I=>Object.getOwnPropertyNames(I.prototype).filter(n=>n!=='constructor').join();"
        "assert(own(HTMLFrameElement)==='name,scrolling,src,frameBorder,longDesc,noResize,contentDocument,contentWindow,'+"
        "'marginHeight,marginWidth',own(HTMLFrameElement));"
        "const on=I=>Object.getOwnPropertyNames(I.prototype).filter(n=>n.startsWith('on')).join();"
        "const sorted=I=>Object.getOwnPropertyNames(I.prototype).filter(n=>n!=='constructor').sort().join();"
        "assert(sorted(HTMLFrameSetElement)===['cols','rows',...on(HTMLBodyElement).split(',')].sort().join(),"
        "'cols, rows and the body\\'s handlers');"
        "assert(on(HTMLFrameSetElement)===on(HTMLBodyElement)&&on(HTMLBodyElement).split(',').length===24,'the body\\'s handlers');"
        "for(const k of ['contentDocument','contentWindow'])assert(fr[k]===null,k+' fresh');"
        "for(const k of ['frameBorder','longDesc','marginHeight','marginWidth','name','scrolling','src'])"
        "assert(fr[k]==='',k+' fresh: '+fr[k]);"
        "assert(fr.noResize===false&&fs.cols===''&&fs.rows==='');"
        "fr.setAttribute('noresize','');fr.setAttribute('src','mp_blank.html');fr.setAttribute('longdesc','x y');"
        "assert(fr.noResize===true&&fr.src==='https://page.test/dir/mp_blank.html'&&fr.longDesc==='https://page.test/dir/x%20y',"
        "fr.src+' '+fr.longDesc);"
        "fr.frameBorder=0;fr.scrolling='no';fr.marginHeight=3;"
        "assert([fr.getAttribute('frameborder'),fr.getAttribute('scrolling'),fr.getAttribute('marginheight')].join()==='0,no,3');"
        "fr.marginWidth=null;fr.name=null;assert(fr.getAttribute('marginwidth')===''&&fr.name==='null','null as \"\" for the margins alone');"
        "fr.noResize=false;assert(!fr.hasAttribute('noresize'));"
        "fs.cols='50%,*';fs.rows='1';assert(fs.getAttribute('cols')==='50%,*'&&fs.rows==='1');"
        "const n=frames.length;document.body.append(fr);"
        "assert(fr.contentWindow===null&&fr.contentDocument===null&&frames.length===n,'a frame loads nothing here');fr.remove();"
        "const get=(I,k)=>Object.getOwnPropertyDescriptor(I.prototype,k).get;"
        "throws('TypeError',()=>get(HTMLFrameElement,'src').call(fs));"
        "throws('TypeError',()=>get(HTMLFrameElement,'contentWindow').call(document.createElement('iframe')));"
        "throws('TypeError',()=>get(HTMLFrameSetElement,'cols').call(fr));"
        "throws('TypeError',()=>get(HTMLFrameSetElement,'onload').call(document.body));"
        "throws('TypeError',()=>get(HTMLBodyElement,'onload').call(fs));"
        "const h=()=>{};fs.onload=h;assert(window.onload===h&&fs.onload===h,'a frameset\\'s onload is window\\'s');"
        "window.onload=null;assert(fs.onload===null);}",
        "shapes: HTMLFrameElement and HTMLFrameSetElement");
    /* The capture's own sequence, step by step (mp_m2a2.js). */
    dom_script(&f, STORAGE_ASSERT "{"
        "const seen=[],ev=(k,fn)=>{let v;try{v=fn()}catch(e){v='throws '+e.name}seen.push(k+'='+JSON.stringify(v))};"
        "const d=new DataTransfer();window.dt=d;"
        "ev('new',()=>({types:d.types,items:d.items.length,files:d.files.length,dropEffect:d.dropEffect,effectAllowed:d.effectAllowed}));"
        "ev('frozen',()=>Object.isFrozen(d.types));ev('same',()=>d.types===d.types);"
        "ev('set text',()=>d.setData('text','a'));ev('types',()=>d.types);"
        "ev('Text',()=>d.getData('Text'));ev('text/plain',()=>d.getData('text/plain'));"
        "ev('set URL',()=>d.setData('URL','https://a.test/x\\nhttps://a.test/y'));ev('url',()=>d.getData('url'));"
        "ev('set custom',()=>d.setData('X-Custom/Type','c'));ev('types',()=>d.types);"
        "ev('length',()=>d.items.length);ev('item0',()=>{const i=d.items[0];return {kind:i.kind,type:i.type}});"
        "ev('add',()=>{const i=d.items.add('s','text/html');return {kind:i.kind,type:i.type}});"
        "ev('dup',()=>d.items.add('s2','text/html'));"
        "ev('add file',()=>{const i=d.items.add(new File(['x'],'f.txt',{type:'text/plain'}));return {kind:i.kind,type:i.type}});"
        "ev('files',()=>d.files.length);ev('types',()=>d.types);ev('name',()=>d.files[0].name);"
        "ev('last',()=>d.items[d.items.length-1].getAsFile().name);ev('item0 file',()=>d.items[0].getAsFile());"
        "ev('string',()=>{let got='none';d.items[0].getAsString(s=>{got=s});return got});"
        "ev('clear one',()=>d.clearData('text/plain'));ev('types',()=>d.types);"
        "ev('clear',()=>d.clearData());ev('types',()=>d.types);ev('length',()=>d.items.length);"
        "ev('drop',()=>{d.dropEffect='copy';return d.dropEffect});ev('drop bogus',()=>{d.dropEffect='bogus';return d.dropEffect});"
        "ev('allowed',()=>{d.effectAllowed='copyLink';return d.effectAllowed});"
        "ev('image none',()=>d.setDragImage());ev('image',()=>d.setDragImage(document.body,1,2));"
        "ev('remove',()=>d.items.remove(0));ev('clear items',()=>d.items.clear());"
        "const want=['new={\"types\":[],\"items\":0,\"files\":0,\"dropEffect\":\"none\",\"effectAllowed\":\"none\"}',"
        "'frozen=true','same=true','set text=undefined','types=[\"text/plain\"]','Text=\"a\"','text/plain=\"a\"',"
        "'set URL=undefined','url=\"https://a.test/x\"','set custom=undefined',"
        "'types=[\"text/plain\",\"text/uri-list\",\"x-custom/type\"]','length=3','item0={\"kind\":\"string\",\"type\":\"text/plain\"}',"
        "'add={\"kind\":\"string\",\"type\":\"text/html\"}','dup=\"throws NotSupportedError\"',"
        "'add file={\"kind\":\"file\",\"type\":\"text/plain\"}','files=1',"
        "'types=[\"text/plain\",\"text/uri-list\",\"x-custom/type\",\"text/html\",\"Files\"]','name=\"f.txt\"',"
        "'last=\"f.txt\"','item0 file=null','string=\"none\"','clear one=undefined',"
        "'types=[\"text/uri-list\",\"x-custom/type\",\"text/html\",\"Files\"]','clear=undefined','types=[\"Files\"]','length=1',"
        "'drop=\"none\"','drop bogus=\"none\"','allowed=\"none\"','image none=\"throws TypeError\"','image=undefined',"
        "'remove=undefined','clear items=undefined'];"
        "for(let i=0;i<want.length;i++)assert(seen[i]===want[i],'step '+i+': '+seen[i]+' wanted '+want[i]);"
        "assert(seen.length===want.length&&d.items.length===0&&d.files.length===0&&d.types.length===0);}",
        "shapes: DataTransfer answers as the capture");
    dom_script(&f, STORAGE_ASSERT "{"
        "for(const n of ['DataTransfer','DataTransferItemList','DataTransferItem']){"
        "const g=Object.getOwnPropertyDescriptor(window,n);assert(g&&g.writable&&!g.enumerable&&g.configurable,n);"
        "assert(window[n].length===0&&window[n].name===n&&Object.getPrototypeOf(window[n])===Function.prototype);"
        "assert(Object.getPrototypeOf(window[n].prototype)===Object.prototype);"
        "assert(window[n].prototype[Symbol.toStringTag]===n)}"
        "throws('TypeError',()=>DataTransfer());throws('TypeError',()=>new DataTransferItemList());"
        "throws('TypeError',()=>new DataTransferItem());"
        "const own=I=>Object.getOwnPropertyNames(I.prototype).filter(n=>n!=='constructor').sort().join();"
        "assert(own(DataTransfer)==='clearData,dropEffect,effectAllowed,files,getData,items,setData,setDragImage,types');"
        "assert(own(DataTransferItemList)==='add,clear,length,remove');"
        "assert(own(DataTransferItem)===(isSecureContext?'getAsFile,getAsFileSystemHandle,getAsString,kind,type,webkitGetAsEntry'"
        ":'getAsFile,getAsString,kind,type,webkitGetAsEntry'),own(DataTransferItem));"
        "assert(DataTransferItemList.prototype[Symbol.iterator]===Array.prototype.values);"
        "const m=(I,k)=>I.prototype[k].length;assert(m(DataTransfer,'getData')===1&&m(DataTransfer,'setData')===2&&"
        "m(DataTransfer,'clearData')===0&&m(DataTransfer,'setDragImage')===3&&m(DataTransferItemList,'add')===1&&"
        "m(DataTransferItemList,'remove')===1&&m(DataTransferItem,'getAsString')===1);"
        "const g=k=>Object.getOwnPropertyDescriptor(DataTransfer.prototype,k);"
        "assert(g('dropEffect').set&&g('effectAllowed').set&&!g('items').set&&!g('types').set&&!g('files').set);"
        "throws('TypeError',()=>g('types').get.call({}));throws('TypeError',()=>DataTransfer.prototype.getData.call({},'x'));"
        "throws('TypeError',()=>Object.getOwnPropertyDescriptor(DataTransferItemList.prototype,'length').get.call(new DataTransfer()));"
        "throws('TypeError',()=>{new DataTransfer().getData()});throws('TypeError',()=>{new DataTransfer().setData('a')});"
        "throws('TypeError',()=>{new DataTransfer().setDragImage({},1,2)});"
        "throws('TypeError',()=>{new DataTransfer().items.add()});throws('TypeError',()=>{new DataTransfer().items.add('x')});"
        "throws('TypeError',()=>{new DataTransfer().items.add(new Blob(['x']))});"
        "class Sub extends DataTransfer{};const s=new Sub();assert(s instanceof Sub&&s.items.length===0,'new.target\\'s prototype');"
        /* The [SameObject]s, and an item's identity while it stays. */
        "const d=new DataTransfer();assert(d.items===d.items&&d.files===d.files&&d.files instanceof FileList);"
        "d.setData('a','1');const i0=d.items[0];assert(i0===d.items[0]&&d.items.length===1);"
        "const before=d.types;d.setData('a','2');assert(d.types!==before&&Object.isFrozen(d.types),'a change makes new types');"
        "assert(i0.kind==='string'&&i0.type==='a'&&i0.getAsFile()===null,'a replaced item keeps answering');"
        "assert(d.items[0]!==i0&&d.items[0].kind==='string'&&d.getData('A')==='2');"
        "d.setData('b','x');d.setData('a','3');assert(d.types.join()==='b,a','a replaced type goes last');"
        "assert(Object.keys(d.items).join()==='0,1'&&d.items[2]===undefined&&!(2 in d.items)&&(1 in d.items));"
        "throws('TypeError',()=>{'use strict';d.items[0]=1});throws('TypeError',()=>Object.defineProperty(d.items,'5',{value:1}));"
        "throws('TypeError',()=>{'use strict';delete d.items[0]});assert(delete d.items[7]);d.items.extra=1;assert(d.items.extra===1);"
        "assert([...d.items].map(i=>i.type).join()==='b,a','iterable');"
        "d.items.remove(9);d.items.remove(-1>>>0);assert(d.items.length===2,'an index past the end removes nothing');"
        "d.items.remove({valueOf(){return 0}});assert(d.types.join()==='a');"
        "assert(new DataTransfer().getData('none')==='','no item: \"\"');"
        "d.setData('URL','# a comment\\r\\n\\r\\nnot a url\\r\\n  HTTPS://B.test/x y  \\r\\nhttps://c.test/');"
        "assert(d.getData('url')==='https://b.test/x%20y'&&d.getData('text/uri-list').startsWith('# a'),"
        "'url reads the first line that is a URL, serialized: '+d.getData('url'));"
        "d.setData('url','#only\\n/relative');assert(d.getData('URL')==='','no absolute URL');"
        "d.clearData(' TEXT/URI-LIST ');assert(d.types.join()==='a','clearData trims and folds');"
        "d.setData(' Text/Plain;charset=utf-8 ','p');assert(d.getData('text')==='p'&&d.types.join()==='a,text/plain');"
        "d.clearData('text/plain;x');assert(d.types.join()==='a','text/plain; is text/plain');"
        "d.items.add('h','Text/HTML');assert(d.types.join()==='a,Text/HTML'&&d.getData('text/html')===''&&"
        "d.getData('Text/HTML')==='','add keeps its type as written, which no format names');"
        "d.items.add('h2','text/html');assert(d.types.join()==='a,Text/HTML,text/html');"
        "throws('NotSupportedError',()=>d.items.add('h3','Text/HTML'));"
        /* Files: a live FileList, the same File each read. */
        "const file=new File(['xy'],'b.txt',{type:'Text/Plain'}),fi=d.items.add(file);"
        "assert(fi.kind==='file'&&fi.type==='text/plain'&&fi.getAsFile()===file&&d.files[0]===file&&d.files.item(0)===file);"
        "assert(d.files.item(1)===null&&d.files[1]===undefined&&Object.keys(d.files).join()==='0'&&[...d.files][0]===file);"
        "throws('TypeError',()=>Object.defineProperty(d.files,'0',{value:1}));"
        "d.items.add(new File([],'c.txt'));assert(d.files.length===2&&d.files[1].name==='c.txt'&&d.types.at(-1)==='Files');"
        "assert(d.items[d.items.length-1].type==='','a File with no type');"
        "d.clearData();assert(d.files.length===2&&d.types.join()==='Files','clearData leaves the files');"
        "const input=document.createElement('input');input.type='file';input.files=d.files;"
        "assert(input.files===d.files&&input.files.length===2,'a file field takes a DataTransfer\\'s files');"
        "d.items.clear();assert(input.files.length===0&&d.types.length===0,'live');"
        "assert(fi.kind==='file'&&fi.type==='text/plain'&&fi.getAsFile()===file,'an item taken out keeps answering');"
        "const empty=document.createElement('input');empty.type='file';"
        "assert(empty.files.length===0&&empty.files[0]===undefined&&Object.keys(empty.files).length===0);"
        "assert(d.items[0]===undefined&&d.webkit===undefined);"
        /* An item's getters. */
        "d.setData('t','v');const it=d.items[0];assert(it.webkitGetAsEntry()===null&&it.getAsFile()===null);"
        "throws('TypeError',()=>it.getAsString());throws('TypeError',()=>it.getAsString(5));"
        "assert(it.getAsString(null)===undefined&&it.getAsString(undefined)===undefined);"
        "window.heard=[];it.getAsString(function(s){heard.push(s,this===window,arguments.length)});"
        "d.setData('t','changed');it.getAsString(s=>heard.push('late '+s));"
        "const fileItem=d.items.add(file);fileItem.getAsString(s=>heard.push('file'));"
        "assert(heard.length===0,'in a task');window.handle=isSecureContext?it.getAsFileSystemHandle():null;"
        /* Conversions run in the arguments' order, and may change the store. */
        "const order=[],dd=new DataTransfer();dd.setData('a','1');dd.setData('b','1');"
        "dd.setData({toString(){order.push('format');dd.clearData();return 'a'}},{toString(){order.push('data');return '2'}});"
        "assert(order.join()==='format,data'&&dd.types.join()==='a'&&dd.getData('a')==='2',order.join()+' '+dd.types.join());"
        "dd.items.add({toString(){order.push('item');dd.items.clear();return 'x'}},{toString(){order.push('type');return 'A'}});"
        "assert(order.slice(2).join()==='item,type'&&dd.types.join()==='A','add converts data, then type');"
        "dd.items.remove({valueOf(){dd.items.clear();return 0}});assert(dd.items.length===0);"
        /* InputEvent's dataTransfer. */
        "assert(new InputEvent('x').dataTransfer===null&&new InputEvent('x',{dataTransfer:null}).dataTransfer===null);"
        "assert(new InputEvent('x',{dataTransfer:d}).dataTransfer===d);"
        "throws('TypeError',()=>new InputEvent('x',{dataTransfer:{}}));"
        "throws('TypeError',()=>new InputEvent('x',{dataTransfer:d.items}));}",
        "shapes: DataTransfer as a store");
    os64_js_outcome_t outcome;
    unsigned fired = 0;
    bool fine = true;
    while (fired < 8 && os64_dom_timer_next(f.binding) != UINT64_MAX) {
        fine &= os64_dom_timer_fire(f.binding, os64_dom_timer_next(f.binding), &outcome) && outcome.status == OS64_JS_OK;
        fired++;
    }
    /* The capture's getAsString and the store's two, the second for an item
     * taken out of the store, which still calls back; a file item's queues
     * none. */
    check(fine && fired == 3, "shapes: getAsString queues a task for each text item asked");
    dom_script(&f, STORAGE_ASSERT "{"
        "assert(heard.join()==='v,true,1,late v','each item\\'s own string: '+heard.join());"
        "if(handle){assert(handle instanceof Promise);handle.then(v=>{window.handled=v===null?'null':String(v)})}}",
        "shapes: getAsString hears the string");
    os64_js_drain_jobs(f.runtime, UINT64_MAX, &outcome);
    dom_script(&f, STORAGE_ASSERT "{"
        "assert(!isSecureContext||window.handled==='null','a handle resolves null');}",
        "shapes: getAsFileSystemHandle resolves null");
    fixture_free(&f);
    dom_shapes_store_refusals();
    dom_shapes_store_bound();
}

/* EVERY VERB THAT CHANGES A DATATRANSFER'S STORE, AND THE READS THAT MAKE
 * SOMETHING, with each allocation from the call on refused in turn
 * (data_transfer.c § A CHANGE IS MADE, THEN COMMITTED). An engine refusal
 * is sticky (the runtime's: the page's script is over), so each refusal
 * has a fixture of its own, the verb is called from C with its arguments
 * made beforehand, and the store is read back from C: each item's kind,
 * type and string or File from the store's own record, and `types` and
 * `files` through their getters, which run no bytecode. A verb that throws
 * leaves the store, its `types` (the same array) and its `files` as
 * before; one that returns leaves them as before or as the same verb
 * leaves a twin store, never a part of either. The twin's store must read
 * as the row's `expect`, written out by hand, so a verb that commits the
 * wrong thing fails even where the twin commits the same wrong thing.
 * `uncached` drops `types` first, so the read makes it. */
enum { SV_SET_DATA, SV_ADD_STRING, SV_ADD_FILE, SV_REMOVE, SV_CLEAR, SV_CLEAR_DATA, SV_TYPES, SV_GET_DATA };
static const struct {
    const char *name;
    int verb, argc;
    const char *a, *b;
    bool uncached, binding;
    /* The twin's store after the verb (shapes_snap's reading), and the
     * verb's answer (shapes_put_answer's), NULL for none to compare. The
     * fixture's store is a text/plain item, a text/uri-list item and a
     * File item. */
    const char *expect, *answer;
} kStoreVerbs[] = {
    {"setData, a new format", SV_SET_DATA, 2, "t-new", "fresh", false, false,
     "s text/plain=old|s text/uri-list=#c\nhttps://a.test/x|f text/x=f.txt|s t-new=fresh|"
     "types 4|text/plain|text/uri-list|t-new|Files|files 1|f.txt|", "undefined|"},
    {"setData, a format held", SV_SET_DATA, 2, "Text", "replaced", false, false,
     "s text/uri-list=#c\nhttps://a.test/x|f text/x=f.txt|s text/plain=replaced|"
     "types 3|text/uri-list|text/plain|Files|files 1|f.txt|", "undefined|"},
    {"items.add, a string", SV_ADD_STRING, 2, "s", "T2", false, false,
     "s text/plain=old|s text/uri-list=#c\nhttps://a.test/x|f text/x=f.txt|s T2=s|"
     "types 4|text/plain|text/uri-list|T2|Files|files 1|f.txt|", "[object DataTransferItem]|"},
    {"items.add, a File", SV_ADD_FILE, 1, NULL, NULL, false, false,
     "s text/plain=old|s text/uri-list=#c\nhttps://a.test/x|f text/x=f.txt|f text/y=g.txt|"
     "types 3|text/plain|text/uri-list|Files|files 2|f.txt|g.txt|", "[object DataTransferItem]|"},
    {"items.remove", SV_REMOVE, 1, NULL, NULL, false, false,
     "s text/uri-list=#c\nhttps://a.test/x|f text/x=f.txt|types 2|text/uri-list|Files|files 1|f.txt|", "undefined|"},
    {"items.clear", SV_CLEAR, 0, NULL, NULL, false, false, "types 0|files 0|", "undefined|"},
    {"clearData()", SV_CLEAR_DATA, 0, NULL, NULL, false, false, "f text/x=f.txt|types 1|Files|files 1|f.txt|",
     "undefined|"},
    {"clearData(format)", SV_CLEAR_DATA, 1, "text/plain", NULL, false, false,
     "s text/uri-list=#c\nhttps://a.test/x|f text/x=f.txt|types 2|text/uri-list|Files|files 1|f.txt|", "undefined|"},
    {"types, made again after a change", SV_TYPES, 0, NULL, NULL, true, false,
     "s text/plain=old|s text/uri-list=#c\nhttps://a.test/x|f text/x=f.txt|"
     "types 3|text/plain|text/uri-list|Files|files 1|f.txt|", "text/plain|text/uri-list|Files|"},
    {"getData('url')", SV_GET_DATA, 1, "url", NULL, false, false,
     "s text/plain=old|s text/uri-list=#c\nhttps://a.test/x|f text/x=f.txt|"
     "types 3|text/plain|text/uri-list|Files|files 1|f.txt|", "https://a.test/x|"},
    {"getData('url'), the binding's allocations", SV_GET_DATA, 1, "url", NULL, false, true,
     "s text/plain=old|s text/uri-list=#c\nhttps://a.test/x|f text/x=f.txt|"
     "types 3|text/plain|text/uri-list|Files|files 1|f.txt|", "https://a.test/x|"},
};

/* `value` as a string appended to `out` (cap bytes), "?" when it is none. */
static void shapes_put(JSContext *ctx, char *out, size_t cap, JSValueConst value)
{
    const char *text = JS_ToCString(ctx, value);
    size_t used = strlen(out);
    snprintf(out + used, cap - used, "%s|", text != NULL ? text : "?");
    if (text != NULL) JS_FreeCString(ctx, text);
    else JS_FreeValue(ctx, JS_GetException(ctx));
}

/* shapes_put, an array element by element: an array's own toString is
 * script the engine may refuse to run after a refusal. */
static void shapes_put_answer(JSContext *ctx, char *out, size_t cap, JSValueConst value)
{
    if (!JS_IsArray(ctx, value)) {
        shapes_put(ctx, out, cap, value);
        return;
    }
    JSValue length = JS_GetPropertyStr(ctx, value, "length");
    uint32_t n = 0;
    JS_ToUint32(ctx, &n, length);
    JS_FreeValue(ctx, length);
    for (uint32_t i = 0; i < n; i++) {
        JSValue one = JS_GetPropertyUint32(ctx, value, i);
        shapes_put(ctx, out, cap, one);
        JS_FreeValue(ctx, one);
    }
}

/* A store read from C into `out`: each item from the store's own record as
 * "s <type>=<string>|" or "f <type>=<File's name>|" (a File item's type is
 * its File's), then `types` as "types <length>|" and its elements, then
 * `files` as "files <length>|" and each File's name. */
static void shapes_snap(JSContext *ctx, JSValueConst dt, char *out, size_t cap)
{
    out[0] = '\0';
    for (uint32_t i = 0;; i++) {
        bool file = false;
        const char *type = NULL;
        size_t type_length = 0;
        JSValue data = d_data_transfer_entry(ctx, dt, i, &file, &type, &type_length);
        if (JS_IsUndefined(data)) break;
        size_t used = strlen(out);
        snprintf(out + used, cap - used, "%s %.*s=", file ? "f" : "s", (int)type_length, type);
        if (file) {
            JSValue name = JS_GetPropertyStr(ctx, data, "name");
            shapes_put(ctx, out, cap, name);
            JS_FreeValue(ctx, name);
        } else {
            shapes_put(ctx, out, cap, data);
        }
        JS_FreeValue(ctx, data);
    }
    JSValue types = JS_GetPropertyStr(ctx, dt, "types");
    JSValue count_types = JS_GetPropertyStr(ctx, types, "length");
    uint32_t t = 0;
    JS_ToUint32(ctx, &t, count_types);
    size_t used = strlen(out);
    snprintf(out + used, cap - used, "types ");
    shapes_put(ctx, out, cap, count_types);
    JS_FreeValue(ctx, count_types);
    for (uint32_t i = 0; i < t; i++) {
        JSValue one = JS_GetPropertyUint32(ctx, types, i);
        shapes_put(ctx, out, cap, one);
        JS_FreeValue(ctx, one);
    }
    JSValue files = JS_GetPropertyStr(ctx, dt, "files");
    uint32_t m = 0;
    JSValue count = JS_GetPropertyStr(ctx, files, "length");
    JS_ToUint32(ctx, &m, count);
    used = strlen(out);
    snprintf(out + used, cap - used, "files ");
    shapes_put(ctx, out, cap, count);
    JS_FreeValue(ctx, count);
    for (uint32_t i = 0; i < m; i++) {
        JSValue file = JS_GetPropertyUint32(ctx, files, i);
        JSValue name = JS_GetPropertyStr(ctx, file, "name");
        shapes_put(ctx, out, cap, name);
        JS_FreeValue(ctx, name);
        JS_FreeValue(ctx, file);
    }
    JS_FreeValue(ctx, files);
    JS_FreeValue(ctx, types);
}

/* The store's `types` dropped, its items as they were: an item added and
 * taken out again. */
static void shapes_unmake(JSContext *ctx, JSValueConst dt)
{
    JSValue items = JS_GetPropertyStr(ctx, dt, "items");
    JSValue add = JS_GetPropertyStr(ctx, items, "add"), remove = JS_GetPropertyStr(ctx, items, "remove");
    JSValue args[2] = {JS_NewString(ctx, "q"), JS_NewString(ctx, "q")};
    JS_FreeValue(ctx, JS_Call(ctx, add, items, 2, (JSValueConst *)args));
    JSValue length = JS_GetPropertyStr(ctx, items, "length");
    uint32_t n = 0;
    JS_ToUint32(ctx, &n, length);
    JS_FreeValue(ctx, length);
    JSValue last = JS_NewUint32(ctx, n - 1);
    JS_FreeValue(ctx, JS_Call(ctx, remove, items, 1, (JSValueConst *)&last));
    JS_FreeValue(ctx, args[0]);
    JS_FreeValue(ctx, args[1]);
    JS_FreeValue(ctx, remove);
    JS_FreeValue(ctx, add);
    JS_FreeValue(ctx, items);
}

/* A verb's call, made before anything is refused: the function, its
 * receiver and its arguments (all held), or for `types` the atom. */
typedef struct {
    JSValue fn, self, args[2];
    JSAtom atom;
} ShapesCall;

static ShapesCall shapes_call(JSContext *ctx, JSValueConst global, JSValueConst dt, size_t row)
{
    static const char *const methods[] = {"setData", "add", "add", "remove", "clear", "clearData", NULL, "getData"};
    int verb = kStoreVerbs[row].verb;
    ShapesCall c = {JS_UNDEFINED, JS_UNDEFINED, {JS_UNDEFINED, JS_UNDEFINED}, JS_ATOM_NULL};
    bool on_items = verb == SV_ADD_STRING || verb == SV_ADD_FILE || verb == SV_REMOVE || verb == SV_CLEAR;
    c.self = on_items ? JS_GetPropertyStr(ctx, dt, "items") : JS_DupValue(ctx, dt);
    if (verb == SV_TYPES) c.atom = JS_NewAtom(ctx, "types");
    else c.fn = JS_GetPropertyStr(ctx, c.self, methods[verb]);
    if (verb == SV_ADD_FILE) c.args[0] = JS_GetPropertyStr(ctx, global, "file");
    else if (verb == SV_REMOVE) c.args[0] = JS_NewInt32(ctx, 0);
    else {
        if (kStoreVerbs[row].a != NULL) c.args[0] = JS_NewString(ctx, kStoreVerbs[row].a);
        if (kStoreVerbs[row].b != NULL) c.args[1] = JS_NewString(ctx, kStoreVerbs[row].b);
    }
    return c;
}

static JSValue shapes_run(JSContext *ctx, const ShapesCall *c, size_t row)
{
    if (kStoreVerbs[row].verb == SV_TYPES) return JS_GetProperty(ctx, c->self, c->atom);
    return JS_Call(ctx, c->fn, c->self, kStoreVerbs[row].argc, (JSValueConst *)c->args);
}

static void shapes_call_free(JSContext *ctx, ShapesCall *c)
{
    JS_FreeValue(ctx, c->fn);
    JS_FreeValue(ctx, c->self);
    JS_FreeValue(ctx, c->args[0]);
    JS_FreeValue(ctx, c->args[1]);
    if (c->atom != JS_ATOM_NULL) JS_FreeAtom(ctx, c->atom);
}

/* One refusal of `row`'s verb: its `at`th allocation from the call on, 0
 * for none. Whether the refusal was met; `whole` says whether the store
 * read as it must. */
static bool shapes_refuse(size_t row, size_t at, bool *whole)
{
    *whole = false;
    os64_dom_options_t options = os64_dom_default_options();
    options.url = "https://page.test/dir/page.html";
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return false;
    static const char prep[] = "{const make=()=>{const d=new DataTransfer();d.setData('text/plain','old');"
             "d.setData('text/uri-list','#c\\nhttps://a.test/x');d.items.add(new File(['x'],'f.txt',{type:'text/x'}));"
             "d.types;return d};"
             "window.file=new File(['y'],'g.txt',{type:'Text/Y'});window.dt=make();window.tw=make();"
             "window.t0=dt.types;}";
    bool met = false;
    if (dom_script(&f, prep, "shapes refusal: a store and its twin")) {
        os64_js_outcome_t out;
        JSContext *ctx = os64_js_realm_context(os64_js_primary_realm(f.runtime, OS64_JS_ABI_ID, &out), OS64_JS_ABI_ID,
                                               &out);
        JSValue global = JS_GetGlobalObject(ctx);
        JSValue dt = JS_GetPropertyStr(ctx, global, "dt"), tw = JS_GetPropertyStr(ctx, global, "tw");
        JSValue t0 = JS_GetPropertyStr(ctx, global, "t0"), f0 = JS_GetPropertyStr(ctx, dt, "files");
        static char before[2048], after[2048], now[2048];
        shapes_snap(ctx, dt, before, sizeof(before));
        if (kStoreVerbs[row].uncached) {
            shapes_unmake(ctx, dt);
            shapes_unmake(ctx, tw);
        }
        ShapesCall twin = shapes_call(ctx, global, tw, row);
        JSValue want = shapes_run(ctx, &twin, row);
        shapes_snap(ctx, tw, after, sizeof(after));
        ShapesCall call = shapes_call(ctx, global, dt, row);
        Cut *cut = kStoreVerbs[row].binding ? &binding_cut : &engine_cut;
        if (at != 0) cut_arm(cut, (kStoreVerbs[row].binding ? dom_attempts : attempts) + at);
        JSValue got = shapes_run(ctx, &call, row);
        met = at != 0 && cut_end(cut);
        bool threw = JS_IsException(got);
        if (threw) JS_FreeValue(ctx, JS_GetException(ctx));
        shapes_snap(ctx, dt, now, sizeof(now));
        JSValue types = JS_GetPropertyStr(ctx, dt, "types"), files = JS_GetPropertyStr(ctx, dt, "files");
        bool same_types = JS_VALUE_GET_PTR(types) == JS_VALUE_GET_PTR(t0);
        bool same_files = JS_VALUE_GET_PTR(files) == JS_VALUE_GET_PTR(f0);
        char a[256] = "", b[256] = "";
        if (!threw) shapes_put_answer(ctx, a, sizeof(a), got);
        shapes_put_answer(ctx, b, sizeof(b), want);
        /* The twin, which nothing refused, did what the row says. */
        bool as_written = strcmp(after, kStoreVerbs[row].expect) == 0 &&
            (kStoreVerbs[row].answer == NULL || strcmp(b, kStoreVerbs[row].answer) == 0);
        if (met) {
            /* A refusal the verb met throws and leaves everything as it was;
             * one that fell on an allocation the call survives (the
             * runtime's own, or a URL parse, which reads as no URL) lets
             * the verb finish as the twin's. Never a part of either. */
            bool kept = strcmp(now, before) == 0 && (same_types || kStoreVerbs[row].uncached);
            bool finished = strcmp(now, after) == 0 &&
                (strcmp(a, b) == 0 || (kStoreVerbs[row].verb == SV_GET_DATA && strcmp(a, "|") == 0));
            *whole = as_written && same_files && (threw ? kept : (kept || finished));
        } else {
            *whole = as_written && !threw && strcmp(now, after) == 0 && strcmp(a, b) == 0 && same_files;
        }
        if (!*whole) fprintf(stderr, "shapes refusal %s at %zu: before %s\n  after %s\n  now %s\n  answer %s\n",
                             kStoreVerbs[row].name, at, before, after, now, b);
        JS_FreeValue(ctx, types);
        JS_FreeValue(ctx, files);
        JS_FreeValue(ctx, got);
        JS_FreeValue(ctx, want);
        shapes_call_free(ctx, &call);
        shapes_call_free(ctx, &twin);
        JS_FreeValue(ctx, f0);
        JS_FreeValue(ctx, t0);
        JS_FreeValue(ctx, tw);
        JS_FreeValue(ctx, dt);
        JS_FreeValue(ctx, global);
    }
    fixture_free(&f);
    return met;
}

static void dom_shapes_store_refusals(void)
{
    for (size_t row = 0; row < sizeof(kStoreVerbs) / sizeof(kStoreVerbs[0]); row++) {
        char name[160];
        size_t refused = 0;
        bool ended = false, whole = true;
        for (size_t at = 1; at < 512 && whole; at++) {
            bool fine;
            bool met = shapes_refuse(row, at, &fine);
            dom_sweeps++;
            whole &= fine;
            if (!met) {
                ended = true;
                break;
            }
            refused++;
        }
        snprintf(name, sizeof(name), "shapes refusal %s: each refusal leaves the store, types and files as they were",
                 kStoreVerbs[row].name);
        check(whole, name);
        snprintf(name, sizeof(name), "shapes refusal %s: the sweep refused %s and reached an unrefused end",
                 kStoreVerbs[row].name, refused > 0 ? "allocations" : "NOTHING");
        /* Under the target engine an engine allocation reaches the count
         * only when its heap grows (dom_host_engine_counts_every_allocation);
         * the sanitized profile refuses each. A verb with nothing of its
         * own to allocate meets none. */
        bool allocates = !(kStoreVerbs[row].verb == SV_REMOVE || kStoreVerbs[row].verb == SV_CLEAR ||
                           (kStoreVerbs[row].verb == SV_CLEAR_DATA && kStoreVerbs[row].argc == 0));
        bool counted = kStoreVerbs[row].binding || dom_host_engine_counts_every_allocation;
        check(ended && (refused > 0 || !allocates || !counted), name);
        printf("shapes refusal %s: %zu allocations refused in turn\n", kStoreVerbs[row].name, refused);
    }
}

/* THE BOUND: a store's items, their strings and its Files are the script
 * heap's and nothing else's, so a page that fills one meets the heap's
 * limit, which ends the page's script (a sticky LIMIT: nothing runs after
 * it), and the teardown returns every byte the store held (the fixture's
 * own check, under ASan in the sanitized profile). */
static void dom_shapes_store_bound(void)
{
    static const struct { const char *name, *fill; } fills[] = {
        {"items", "const d=new DataTransfer();window.held=d;for(let i=0;;i++)d.items.add('v'+i,'t'+i)"},
        {"string bytes", "const d=new DataTransfer();window.held=d;let s='x';"
                         "for(;;){s=s+s;d.setData('text/plain',s);d.setData('t'+s.length,s)}"},
        {"files", "const d=new DataTransfer();window.held=d;const b='y'.repeat(4096);"
                  "for(let i=0;;i++)d.items.add(new File([b],'f'+i))"},
    };
    for (size_t i = 0; i < sizeof(fills) / sizeof(fills[0]); i++) {
        DomFixture f = fixture_base(0, 0, (size_t)8 * 1024 * 1024);
        os64_js_outcome_t outcome;
        f.binding = os64_dom_create(f.runtime, f.document, f.state, NULL, &outcome);
        if (!fixture_ready(&f)) return;
        char source[512], name[160];
        snprintf(source, sizeof(source), "try{%s}catch(e){}", fills[i].fill);
        snprintf(name, sizeof(name), "shapes bound, %s: filling a DataTransfer meets the script heap's limit",
                 fills[i].name);
        check(os64_js_run(f.runtime, source, strlen(source), "shapes-bound.js", &outcome) == OS64_JS_LIMIT &&
              outcome.limit == OS64_JS_LIMIT_MEMORY, name);
        snprintf(name, sizeof(name), "shapes bound, %s: and the page's script is over", fills[i].name);
        check(os64_js_run(f.runtime, "1", 1, "shapes-after.js", &outcome) == OS64_JS_FAILED_RUNTIME, name);
        fixture_free(&f);
    }
}

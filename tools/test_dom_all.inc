/* DOCUMENT.ALL (libdom/all.c): HTML § 2.6.2.1's HTMLAllCollection and
 * ECMAScript Annex B's [[IsHTMLDDA]], in both profiles. The behaviours are
 * Chrome 159's where the standard leaves a choice, as a capture of it read
 * them, but for a name two elements share, which answers a new collection
 * each time as the standard and WPT say (DEBTS has Chrome's answer). Then what it costs: nothing until the first read, the same object
 * and no allocation at every read after it, no walk while the tree is
 * unchanged, one array after a change, and nothing to ask whether it has a
 * name. Deleting from it and from the other collections, and a Proxy as
 * their prototype, are here too. A frame's document.all read from its parent is the yonder scripts
 * host's (document_all_frame_cases). Run with the all part. */

#include <time.h>

#define ALL_ASSERT "function assert(x,m){if(!x)throw Error(m||'assertion');}"

static const char kAllMarkup[] =
    "var host=document.createElement('div');host.id='allhost';"
    "host.innerHTML='<a name=\"twice\"></a><img name=\"twice\"><meta name=\"metaname\"><form name=\"formname\"></form>"
    "<input name=\"inputname\"><button name=\"buttonname\"></button><select name=\"selectname\"></select>"
    "<textarea name=\"textareaname\"></textarea><object name=\"objectname\"></object><embed name=\"embedname\">"
    "<map name=\"mapname\"></map><div name=\"divname\"></div><span name=\"spanname\"></span><p id=\"pid\"></p>"
    "<svg id=\"svgid\"><circle id=\"circleid\"></circle></svg><span id=\"42\"></span><div id=\"length\"></div>';"
    "document.body.appendChild(host);";

static const char kAllBehaviour[] =
    /* Annex B. (tag(): tagName, which the classic profile has where it
     * has no localName.) */
    "var all=document.all,tag=function(e){return e.tagName.toLowerCase()};"
    "assert(typeof document.all==='undefined','typeof');"
    "assert(!document.all&&!Boolean(all)&&(all?1:2)===2,'falsy');"
    "assert(all==undefined&&all==null&&undefined==all&&!(all!=null),'loosely undefined and null');"
    "assert(all!==undefined&&all!==null&&void 0!==all,'strictly neither');"
    "assert((all??1)===all&&typeof all?.length==='number'&&(all||1)===1&&(all&&1)===all,'?? and ?. see an object');"
    "assert(!(all==0)&&!(all=='')&&!(all==false),'equal to no other falsy value');"
    "switch(all){case undefined:throw Error('switch matched undefined');default:}"
    "assert(typeof Object(all)==='undefined'&&Object(all)===all,'Object() hands it back');"
    /* The object and its prototype. */
    "assert(document.all===all,'the same object every read');"
    "assert(Object.prototype.toString.call(all)==='[object HTMLAllCollection]'&&String(all)==='[object HTMLAllCollection]','its tag');"
    "var P=Object.getPrototypeOf(all);"
    "assert(Object.getPrototypeOf(P)===Object.prototype,'its prototype is over Object.prototype');"
    "assert(Reflect.ownKeys(P).map(String).join()==='length,item,namedItem'+(M?',constructor':'')+',Symbol(Symbol.toStringTag),Symbol(Symbol.iterator)','the prototype\\'s keys: '+Reflect.ownKeys(P).map(String).join());"
    "assert(P[Symbol.iterator]===Array.prototype.values,'@@iterator is Array.prototype.values');"
    "var d=Object.getOwnPropertyDescriptor(P,'length');"
    "assert(typeof d.get==='function'&&d.set===undefined&&d.enumerable&&d.configurable&&d.get.name==='get length','length');"
    "d=Object.getOwnPropertyDescriptor(P,Symbol.toStringTag);"
    "assert(d.value==='HTMLAllCollection'&&!d.writable&&!d.enumerable&&d.configurable,'the tag\\'s flags');"
    "assert(P.item.length===0&&P.namedItem.length===1&&P.item.name==='item'&&P.namedItem.name==='namedItem','the methods');"
    "['item','namedItem'].forEach(function(n){d=Object.getOwnPropertyDescriptor(P,n);"
    "assert(d.writable&&d.enumerable&&d.configurable,n+'\\'s flags')});"
    "if(M){"
    "assert(typeof HTMLAllCollection==='function'&&HTMLAllCollection.prototype===P&&P.constructor===HTMLAllCollection,'the interface');"
    "assert(all instanceof HTMLAllCollection&&!(all instanceof HTMLCollection)&&!(all instanceof Function),'instanceof');"
    "assert(HTMLAllCollection.length===0&&HTMLAllCollection.name==='HTMLAllCollection','its length and name');"
    "var made='constructs';try{new HTMLAllCollection()}catch(e){made=e.name}assert(made==='TypeError','new HTMLAllCollection');"
    "d=Object.getOwnPropertyDescriptor(window,'HTMLAllCollection');"
    "assert(d.writable&&!d.enumerable&&d.configurable,'on window');"
    "}else assert(!('HTMLAllCollection' in window),'no interface object without the Modern Web');"
    /* Document.prototype's, which the classic profile reaches by the chain. */
    "var DP=document;while(DP&&!Object.getOwnPropertyDescriptor(DP,'all'))DP=Object.getPrototypeOf(DP);"
    "assert(!M||DP===Document.prototype,'on Document.prototype');"
    "d=Object.getOwnPropertyDescriptor(DP,'all');"
    "assert(typeof d.get==='function'&&d.set===undefined&&d.enumerable&&d.configurable&&d.get.name==='get all','Document.prototype.all');"
    "assert(!document.hasOwnProperty('all'),'not the document\\'s own');"
    "var threw='';try{d.get.call(document.body)}catch(e){threw=e.name}assert(threw==='TypeError','the getter on an element');"
    "document.all=5;assert(document.all===all,'assignment is ignored');"
    /* Indices. */
    "assert(all.length===document.getElementsByTagName('*').length,'every element');"
    "assert(all[0]===document.documentElement&&all[1]===document.head&&all['0']===all[0],'tree order');"
    "assert(all[-1]===undefined&&all[all.length]===undefined&&all['00']===undefined,'no other index');"
    "assert(0 in all&&!(all.length in all),'in');"
    "d=Object.getOwnPropertyDescriptor(all,0);"
    "assert(d.value===all[0]&&!d.writable&&d.enumerable&&d.configurable,'an index\\'s flags');"
    "(function(){'use strict';var t='';try{all[0]=1}catch(e){t=e.name}assert(t==='TypeError','a strict index write throws')})();"
    "all[0]=1;assert(all[0]===document.documentElement,'a sloppy index write is ignored');"
    "assert(delete all[all.length]&&!delete all[0],'delete');"
    "threw='';try{Object.defineProperty(all,0,{value:1})}catch(e){threw=e.name}assert(threw==='TypeError','defineProperty on an index');"
    "all.expando=7;assert(all.expando===7&&Object.getOwnPropertyDescriptor(all,'expando').enumerable,'an expando');delete all.expando;"
    /* Names. */
    "var byId=function(i){return document.getElementById(i)};"
    "assert(all.pid===byId('pid')&&tag(all.svgid)==='svg'&&tag(all.circleid)==='circle','an id names any element');"
    "['meta','form','input','button','select','textarea','object','embed','map'].forEach(function(t){"
    "assert(all[t+'name']&&tag(all[t+'name'])===t,'a '+t+'\\'s name')});"
    "assert(all.divname===undefined&&all.spanname===undefined,'a div\\'s or a span\\'s name names nothing');"
    "assert(typeof all.length==='number'&&typeof all.item==='function','the prototype wins over a name');"
    "assert(all['42']===undefined&&all.nothing===undefined&&!('nothing' in all)&&'pid' in all,'an index-shaped name is an index');"
    "d=Object.getOwnPropertyDescriptor(all,'pid');"
    "assert(d.value===byId('pid')&&!d.writable&&!d.enumerable&&d.configurable,'a name\\'s flags');"
    "var keys=Reflect.ownKeys(all),named=keys.slice(all.length);"
    "assert(keys.slice(0,all.length).every(function(k,i){return k===String(i)}),'indices first');"
    "['pid','svgid','circleid','twice','metaname','g'].forEach(function(n){assert(named.filter(function(k){return k===n}).length===1,'the name '+n+' once')});"
    "['divname','spanname','42','length'].forEach(function(n){assert(named.indexOf(n)<0,'not the name '+n)});"
    "assert(named.indexOf('twice')<named.indexOf('metaname')&&named.indexOf('metaname')<named.indexOf('pid'),'names in tree order');"
    "assert(Object.keys(all).length===all.length,'names are not enumerable');"
    "var listed=[];for(var k in all)if(!/^\\d+$/.test(k))listed.push(k);"
    "assert(listed.join()==='length,item,namedItem','for-in: '+listed.join());"
    /* A name two elements share. */
    "var t=all.twice;"
    "assert(t.length===2&&tag(t[1])==='img'&&Object.getPrototypeOf(t)===Object.getPrototypeOf(document.images),'two answer a collection');"
    /* The classic profile's collections carry no tag: tags come with
     * the interfaces. */
    "assert(!M||(t instanceof HTMLCollection&&Object.prototype.toString.call(t)==='[object HTMLCollection]'),'an HTMLCollection');"
    "assert(t!==all.twice&&all.namedItem('twice')!==all('twice')&&all.item('twice')!==t,'a new one each lookup');"
    "var a=document.createElement('a');a.setAttribute('name','twice');host.appendChild(a);assert(t.length===3,'live');a.remove();"
    "var img=host.querySelector('img');img.setAttribute('name','x');"
    "assert(t.length===1&&tag(all.twice)==='a','one left answers the element');img.setAttribute('name','twice');"
    /* item, namedItem and the call. */
    "var root=document.documentElement;"
    "assert(all.item(0)===root&&all.item('0')===root&&all.item('pid')===byId('pid'),'item');"
    "assert(all.item()===null&&all.item(undefined)===null&&all.item(null)===null&&all.item(1.5)===null&&all.item(-1)===null&&all.item(all.length)===null,'item\\'s nulls');"
    "assert(all.namedItem('pid')===byId('pid')&&all.namedItem('0')===null&&all.namedItem('')===null&&all.namedItem(undefined)===null,'namedItem');"
    "threw='';try{all.namedItem()}catch(e){threw=e.name}assert(threw==='TypeError','namedItem needs its name');"
    "assert(all(0)===root&&all('pid')===byId('pid')&&all()===null&&all(undefined)===null&&all('twice',0).length===2&&all(-0)===root&&all('1')===document.head,'called');"
    "assert(Function.prototype.call.call(all,{},'pid')===byId('pid'),'called with any this');"
    "threw='';try{new all()}catch(e){threw=e.name}assert(threw==='TypeError','not a constructor');"
    "threw='';try{P.item.call({})}catch(e){threw=e.name}assert(threw==='TypeError','item on another object');"
    "threw='';try{d=Object.getOwnPropertyDescriptor(P,'length');d.get.call({})}catch(e){threw=e.name}assert(threw==='TypeError','length on another object');"
    /* Live. */
    "var n=all.length,i=document.createElement('i');i.id='later';document.body.appendChild(i);"
    "assert(all.length===n+1&&all.later===i&&all[all.length-1]===i,'it follows the tree');i.remove();assert(all.length===n&&all.later===undefined,'and back');"
    /* Other documents. */
    "var h=document.implementation.createHTMLDocument('x');"
    "assert(h.all!==all&&h.all===h.all&&h.all.length===4&&typeof h.all==='undefined'&&h.all[0]===h.documentElement,'a made document has its own');"
    "var x=document.implementation.createDocument(null,'r',null);"
    "assert(typeof x.all==='undefined'&&x.all.length===1&&x.all[0]===x.documentElement,'an XML document has one too');"
    /* What the language does with it. */
    "assert(JSON.stringify(all)===undefined&&Array.from(all).length===all.length&&[...all].length===all.length,'JSON and iteration');";

/* Which names are visible and which are keys, and what a page may put on
 * the object, each in a made document of its own (Chrome 159's answers
 * where they agree with WebIDL; DEBTS has where they do not). */
static const char kAllNames[] =
    "var tag=function(e){return e.tagName.toLowerCase()},made=function(h){var d=document.implementation.createHTMLDocument('');"
    "d.body.innerHTML=h||'';return d},count=function(o,k){return Reflect.ownKeys(o).filter(function(x){return x===k}).length},"
    "names=function(o){return Reflect.ownKeys(o).slice(o.length).join()},threw;"
    /* An expando, then an element of its name: the expando is the key,
     * once, and the read; the name returns when the expando goes. */
    "var d=made();d.all.foo=1;var e=d.createElement('a');e.id='foo';d.body.appendChild(e);"
    "assert(count(d.all,'foo')===1,'an expando and an element of its name list once: '+count(d.all,'foo'));"
    "assert(d.all.foo===1&&Object.getOwnPropertyDescriptor(d.all,'foo').value===1,'the expando is read');"
    "assert(d.all.namedItem('foo')===e&&d.all('foo')===e,'namedItem and the call answer the element');"
    "assert(delete d.all.foo&&d.all.foo===e&&count(d.all,'foo')===1,'with the expando gone the name is read');"
    /* An element, then a definition or an assignment of its name. */
    "d=made('<p id=\"pid\"></p>');threw='';try{Object.defineProperty(d.all,'pid',{value:1})}catch(x){threw=x.name}"
    "assert(threw==='TypeError'&&tag(d.all.pid)==='p'&&count(d.all,'pid')===1,'defining a supplied name throws');"
    "assert(Reflect.defineProperty(d.all,'pid',{value:1})===false&&tag(d.all.pid)==='p','Reflect.defineProperty refuses it');"
    "d.all.pid=1;assert(tag(d.all.pid)==='p'&&count(d.all,'pid')===1,'a sloppy assignment of it is ignored');"
    "(function(){'use strict';var t='';try{d.all.pid=1}catch(x){t=x.name}assert(t==='TypeError','a strict assignment of it throws')})();"
    "Object.defineProperty(d.all,'other',{value:2,configurable:true});assert(d.all.other===2,'a name no element supplies is defined');"
    "d.getElementById('pid').remove();assert(d.all.pid===undefined,'the refused definition left nothing');"
    /* Whose names count, and in what order. */
    "d=made('<svg><a name=\"s\"></a><a id=\"t\"></a></svg><a id=\"x\" name=\"y\"></a><a id=\"z\" name=\"z\"></a>"
    "<p id=\"toString\"></p><p id=\"hasOwnProperty\"></p>');"
    "assert(d.all.s===undefined&&!('s' in d.all)&&tag(d.all.t)==='a','a non-HTML element\\'s name names nothing, its id does');"
    "assert(names(d.all)==='t,x,y,z','an id before a name, a name once: '+names(d.all));"
    "assert(typeof d.all.toString==='function'&&typeof d.all.hasOwnProperty==='function','Object.prototype\\'s names read as its');"
    "assert(Object.getOwnPropertyDescriptor(d.all,'toString')===undefined&&!Object.prototype.hasOwnProperty.call(d.all,'hasOwnProperty'),"
    "'and are not own');"
    "assert(tag(d.all.namedItem('toString'))==='p','namedItem still answers one');"
    "d=made('<iframe name=\"fi\"></iframe><img name=\"im\">');"
    "var fr=d.createElement('frame');fr.setAttribute('name','fr');d.body.appendChild(fr);"
    "var fs=d.createElement('frameset');fs.setAttribute('name','fs');d.body.appendChild(fs);"
    "assert(tag(d.all.fi)==='iframe'&&tag(d.all.im)==='img'&&tag(d.all.fr)==='frame'&&tag(d.all.fs)==='frameset',"
    "'an iframe\\'s, an img\\'s, a frame\\'s and a frameset\\'s name');"
    /* Strings that look like numbers: only an array index is an index. */
    "d=made('<p id=\"-1\"></p><p id=\"1.5\"></p><p id=\"4294967295\"></p><p id=\"4294967294\"></p>');"
    "assert(['-1','1.5','4294967295'].every(function(n){return tag(d.all[n])==='p'&&tag(d.all(n))==='p'}),'-1, 1.5 and 4294967295 are names');"
    "assert(tag(d.all(-1))==='p'&&tag(d.all(1.5))==='p'&&tag(d.all(4294967295))==='p','as numbers too');"
    "assert(d.all['4294967294']===undefined&&names(d.all)==='-1,1.5,4294967295','4294967294 is an index');"
    "d=made('<p id=\"007\"></p>');"
    "assert(tag(d.all['007'])==='p'&&tag(d.all('007'))==='p'&&tag(d.all.item('007'))==='p'&&names(d.all)==='007','a leading zero makes a name');"
    /* undefined is no argument to item (an optional DOMString) and the
     * string "undefined" to namedItem (a required one). */
    "d=made('<p id=\"undefined\"></p>');"
    "assert(d.all.item(undefined)===null&&d.all(undefined)===null&&tag(d.all.namedItem(undefined))==='p'&&tag(d.all.undefined)==='p',"
    "'undefined to item and the call, and to namedItem');"
    /* A div's name is no name in any question. */
    "d=made('<div name=\"dn\"></div>');"
    "assert(!('dn' in d.all)&&!d.all.hasOwnProperty('dn')&&d.all.dn===undefined&&names(d.all)==='','a div\\'s name is not present');"
    /* A tree changed after a read, then a question with no read between:
     * each question sees the tree as it is. */
    "var late=function(o,d){void o.length;var e=d.createElement('p');e.id='late';d.body.appendChild(e);return e};"
    "d=made('<p></p>');e=late(d.all,d);"
    "assert('late' in d.all&&d.all.hasOwnProperty('late')&&d.all.late===e,'a name added after a read is present');"
    "d=made('<p></p>');e=late(d.all,d);threw='';try{Object.defineProperty(d.all,'late',{value:1})}catch(x){threw=x.name}"
    "assert(threw==='TypeError'&&d.all.late===e,'defining a name added after a read throws');"
    "d=made('<p></p>');e=late(d.all,d);assert(Reflect.deleteProperty(d.all,'late')===false&&d.all.late===e,'a name added after a read is not deleted');"
    "d=made('<p></p>');var n=d.all.length;d.body.appendChild(d.createElement('i'));"
    "assert(Reflect.deleteProperty(d.all,String(n))===false,'an index added after a read is not deleted');"
    "d=made('<p></p>');var o=d.getElementsByTagName('*');e=late(o,d);"
    "assert('late' in o&&o.hasOwnProperty('late')&&o.late===e&&Reflect.deleteProperty(o,'late')===false,'and so for another collection');"
    /* A shared name is present, unenumerable. */
    "d=made('<a name=\"twice\"></a><img name=\"twice\">');"
    "assert('twice' in d.all&&d.all.hasOwnProperty('twice')&&!Object.prototype.propertyIsEnumerable.call(d.all,'twice'),"
    "'a shared name is present and unenumerable');";

/* Deleting from a collection, as Chrome 159 answers for document.all and
 * the others (WebIDL's [[Delete]] with no deleter): a supplied name and
 * an index in range are not deleted, a strict delete of one throws, and
 * an expando, an absent name, a name the prototype has and an index out of
 * range delete. */
static const char kAllDelete[] =
    "var fresh=function(h){var d=document.implementation.createHTMLDocument('');d.body.innerHTML=h||'';return d},"
    "tag=function(v){return v==null?String(v):v.tagName!==undefined?'element '+v.tagName.toLowerCase():typeof v},"
    "markup='<form><input id=\"foo\" name=\"nm\"><input id=\"other\"></form>',"
    "kinds={all:function(d){return d.all},tags:function(d){return d.getElementsByTagName('*')},"
    "elements:function(d){return d.forms[0].elements},children:function(d){return d.body.children}},"
    /* strict(o,k): a strict `delete o[k]`'s answer or what it threw. */
    "strict=function(o,k){'use strict';try{return String(delete o[k])}catch(e){return 'threw '+e.name}};"
    "Object.keys(kinds).forEach(function(k){var get=kinds[k],d,o,want=function(n,got,w){assert(got===w,k+' '+n+': '+got+', not '+w)};"
    "if(get(fresh(markup))===undefined)return;"
    "var named=k!=='children';"
    "d=fresh(markup);o=get(d);want('a supplied id',Reflect.deleteProperty(o,'foo')+' '+tag(o.foo),named?'false element input':'true undefined');"
    "d=fresh(markup);o=get(d);want('a supplied name',Reflect.deleteProperty(o,'nm')+' '+tag(o.nm),named?'false element input':'true undefined');"
    "d=fresh(markup);o=get(d);want('a sloppy delete',(delete o.foo)+' '+tag(o.foo),named?'false element input':'true undefined');"
    "d=fresh(markup);o=get(d);want('a strict delete',strict(o,'foo'),named?'threw TypeError':'true');"
    "d=fresh(markup);o=get(d);o.zz=1;want('an expando',Reflect.deleteProperty(o,'zz')+' '+o.zz,'true undefined');"
    "d=fresh(markup);o=get(d);o.ex=1;var e=d.createElement('p');e.id='ex';d.body.appendChild(e);"
    "want('an expando over a name',Reflect.deleteProperty(o,'ex')+' '+tag(o.ex),k==='elements'?'true undefined':'true element p');"
    "d=fresh(markup);o=get(d);want('an absent name',Reflect.deleteProperty(o,'nothing')+' '+strict(o,'nothing'),'true true');"
    "d=fresh(markup);o=get(d);want('a prototype\\'s name',Reflect.deleteProperty(o,'item')+' '+typeof o.item,'true function');"
    "d=fresh('<form><input id=\"item\"></form>');o=get(d);want('an element named as the prototype',Reflect.deleteProperty(o,'item')+' '+typeof o.item,'true function');"
    "d=fresh(markup);o=get(d);want('an index in range',Reflect.deleteProperty(o,'0')+' '+(o[0]!==undefined)+' '+strict(o,'0'),'false true threw TypeError');"
    "d=fresh(markup);o=get(d);want('an index out of range',Reflect.deleteProperty(o,'99')+' '+Reflect.deleteProperty(o,Symbol.iterator),'true true');"
    "});";

/* A Proxy as a collection's prototype runs the page's code inside the
 * visibility questions: here its `has` trap renames or removes the
 * elements, and reads `length` (which refreshes the collection) while a
 * listing, a presence question, a read or a delete is under way, in a
 * made document, where a changed attribute is freed at once. What it
 * answers depends on when the trap runs (Chrome 159 never asks the
 * prototype for a named property: its named properties fall behind the
 * chain); what is pinned is that nothing freed is read, which the
 * sanitized profile proves, and that keys are strings. */
static const char kAllTraps[] =
    "var fresh=function(h){var d=document.implementation.createHTMLDocument('');d.body.innerHTML=h;return d},"
    /* The trap does its work once a question, not again from inside its
     * own work (its `length` read asks the chain too). */
    "proxied=function(o,trap){var p=Object.getPrototypeOf(o),busy=false;"
    "Object.setPrototypeOf(o,new Proxy(p,{has:function(t,k){if(!busy){busy=true;try{trap(k)}finally{busy=false}}"
    "return Reflect.has(t,k)}}));return o},"
    "kinds={all:function(d){return d.all},tags:function(d){return d.getElementsByTagName('a')}},"
    "traps={rename:function(d,o){var n=0;return function(){for(var a=d.body.firstChild;a;a=a.nextSibling){"
    "a.setAttribute('name','renamed'+n++);a.id='other'+n++}}},"
    "remove:function(d,o){return function(){d.body.textContent='';void o.length;void d.all.length}},"
    "drop:function(d,o){return function(){d.body.textContent=''}}},"
    "asks={keys:function(o){var k=Reflect.ownKeys(o);assert(k.every(function(x){return typeof x==='string'}),'keys are strings');return k.length},"
    "has:function(o){return ('n1' in o)+' '+o.hasOwnProperty('n2')},get:function(o){return String(o.n1)+String(o.n2)},"
    "del:function(o){return Reflect.deleteProperty(o,'n1')}};"
    "Object.keys(kinds).forEach(function(k){Object.keys(traps).forEach(function(t){Object.keys(asks).forEach(function(a){"
    "var d=fresh('<a name=\"n1\"></a><a id=\"n2\" name=\"n3\"></a><img name=\"n1\"><a id=\"n4\"></a><a name=\"n5\"></a>'),"
    "o=kinds[k](d);proxied(o,traps[t](d,o));"
    "try{asks[a](o)}catch(e){throw Error(k+' '+t+' '+a+': '+e)}})})});"
    /* document.all's keys are those of the document as the listing began,
     * the indices too, whatever the trap does: the count Chrome 159 lists,
     * which never runs the trap here. */
    "var d=fresh('<a name=\"n1\"></a><a id=\"n2\" name=\"n3\"></a><img name=\"n1\"><a id=\"n4\"></a><a name=\"n5\"></a>'),o=d.all;"
    "proxied(o,traps.remove(d,o));var k=Reflect.ownKeys(o);"
    "assert(k.join()==='0,1,2,3,4,5,6,7,8,n1,n2,n3,n4,n5','keys as the listing began: '+k.join());";

static void dom_all_cases(bool modern)
{
    os64_dom_options_t options = os64_dom_default_options();
    options.modern = modern;
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    dom_script(&f, kAllMarkup, "document.all: the markup");
    char source[sizeof(ALL_ASSERT) + sizeof(kAllBehaviour) + 32];
    snprintf(source, sizeof(source), ALL_ASSERT "var M=%s;%s", modern ? "true" : "false", kAllBehaviour);
    dom_script(&f, source, modern ? "document.all: behaviours, modern" : "document.all: behaviours, classic");
    char names[sizeof(ALL_ASSERT) + sizeof(kAllNames)];
    snprintf(names, sizeof(names), ALL_ASSERT "%s", kAllNames);
    dom_script(&f, names, modern ? "document.all: names and keys, modern" : "document.all: names and keys, classic");
    char deletes[sizeof(ALL_ASSERT) + sizeof(kAllDelete)];
    snprintf(deletes, sizeof(deletes), ALL_ASSERT "%s", kAllDelete);
    dom_script(&f, deletes, modern ? "collections: delete, modern" : "collections: delete, classic");
    char traps[sizeof(ALL_ASSERT) + sizeof(kAllTraps)];
    snprintf(traps, sizeof(traps), ALL_ASSERT "%s", kAllTraps);
    dom_script(&f, traps, modern ? "collections: a Proxy prototype's traps, modern" : "collections: a Proxy prototype's traps, classic");
    fixture_free(&f);
}

/* What it costs, counted around reads made from C, so a script's own
 * compilation is in no count. The binding's allocations are dom_attempts;
 * every allocation, the binding's among them (dom_host_malloc asks
 * os64_malloc), is attempts, so the engine's are the difference. */
#define ALL_ENGINE(engine0, binding0) ((attempts - (engine0)) - (dom_attempts - (binding0)))
static void dom_all_cost(bool modern)
{
    dom_warm_process("all-cost");
    os64_dom_options_t options = os64_dom_default_options();
    options.modern = modern;
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    const char *profile = modern ? "modern" : "classic";
    char name[160];
    os64_js_outcome_t out;
    JSContext *ctx = os64_js_context(f.runtime, OS64_JS_ABI_ID, &out);
    if (ctx == NULL) { check(false, "document.all cost: a context"); fixture_free(&f); return; }
    /* A page that reads the document but never its `all` makes nothing for it. */
    os64_dom_mem_t before = os64_dom_memory(f.binding, OS64_DOM_MEM_COLLECTION);
    size_t registry = os64_dom_registry_count(f.binding);
    dom_script(&f, "var b=document.body;document.title;document.getElementById('box');"
                   "var w=document.createElement('div');w.innerHTML='<a name=\"twice\"></a><img name=\"twice\">';b.appendChild(w);"
                   "window.__append=function(){b.appendChild(document.createElement('i'))};", "document.all cost: a page");
    os64_dom_mem_t untouched = os64_dom_memory(f.binding, OS64_DOM_MEM_COLLECTION);
    snprintf(name, sizeof(name), "document.all cost, %s: nothing is made before the first read", profile);
    check(untouched.made == before.made, name);
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue document = JS_GetPropertyStr(ctx, global, "document");
    JSValue append = JS_GetPropertyStr(ctx, global, "__append");
    JSAtom all_key = JS_NewAtom(ctx, "all"), length_key = JS_NewAtom(ctx, "length"), item_key = JS_NewAtom(ctx, "item");
    registry = os64_dom_registry_count(f.binding);
    JSValue all = JS_GetProperty(ctx, document, all_key);
    os64_dom_mem_t first = os64_dom_memory(f.binding, OS64_DOM_MEM_COLLECTION);
    snprintf(name, sizeof(name), "document.all cost, %s: the first read makes one query and one registry entry", profile);
    check(JS_IsObject(all) && first.made == untouched.made + 1 && os64_dom_registry_count(f.binding) == registry + 1, name);
    /* Every read after it: the same object, no allocation. */
    enum { READS = 1000 };
    size_t binding0 = dom_attempts, engine0 = attempts;
    bool same = true;
    for (int i = 0; i < READS; i++) {
        JSValue again = JS_GetProperty(ctx, document, all_key);
        same = same && JS_VALUE_GET_PTR(again) == JS_VALUE_GET_PTR(all);
        JS_FreeValue(ctx, again);
    }
    size_t binding_reads = dom_attempts - binding0, engine_reads = ALL_ENGINE(engine0, binding0);
    fprintf(stderr, "document.all cost, %s: %d reads of document.all: %zu binding and %zu engine allocations\n",
            profile, READS, binding_reads, engine_reads);
    snprintf(name, sizeof(name), "document.all cost, %s: every later read is the same object with no allocation", profile);
    check(same && binding_reads == 0 && engine_reads == 0, name);
    /* length: the first read walks; later ones on an unchanged tree do not. */
    JSValue length = JS_GetProperty(ctx, all, length_key);
    JS_FreeValue(ctx, length);
    binding0 = dom_attempts; engine0 = attempts;
    for (int i = 0; i < READS; i++) {
        length = JS_GetProperty(ctx, all, length_key);
        JS_FreeValue(ctx, length);
    }
    binding_reads = dom_attempts - binding0; engine_reads = ALL_ENGINE(engine0, binding0);
    fprintf(stderr, "document.all cost, %s: %d reads of length, tree unchanged: %zu binding and %zu engine allocations\n",
            profile, READS, binding_reads, engine_reads);
    snprintf(name, sizeof(name), "document.all cost, %s: length on an unchanged tree allocates nothing", profile);
    check(binding_reads == 0 && engine_reads == 0, name);
    /* item(0) by number: the node's wrapper, already made, and no string. */
    JSValue item = JS_GetProperty(ctx, all, item_key);
    JSValue zero = JS_NewInt32(ctx, 0);
    JSValue element = JS_Call(ctx, item, all, 1, &zero);
    JS_FreeValue(ctx, element);
    binding0 = dom_attempts; engine0 = attempts;
    for (int i = 0; i < READS; i++) {
        element = JS_Call(ctx, item, all, 1, &zero);
        JS_FreeValue(ctx, element);
    }
    binding_reads = dom_attempts - binding0; engine_reads = ALL_ENGINE(engine0, binding0);
    fprintf(stderr, "document.all cost, %s: %d calls of item(0): %zu binding and %zu engine allocations\n",
            profile, READS, binding_reads, engine_reads);
    snprintf(name, sizeof(name), "document.all cost, %s: item(0) on an unchanged tree allocates nothing", profile);
    check(binding_reads == 0 && engine_reads == 0, name);
    /* `'twice' in all` and hasOwnProperty for a name two elements share:
     * a scan to the first, no collection. */
    JSAtom twice_key = JS_NewAtom(ctx, "twice");
    os64_dom_mem_t asked = os64_dom_memory(f.binding, OS64_DOM_MEM_COLLECTION);
    binding0 = dom_attempts; engine0 = attempts;
    bool present = true;
    for (int i = 0; i < READS; i++)
        present = present && JS_HasProperty(ctx, all, twice_key) == 1 && JS_GetOwnProperty(ctx, NULL, all, twice_key) == 1;
    binding_reads = dom_attempts - binding0; engine_reads = ALL_ENGINE(engine0, binding0);
    fprintf(stderr, "document.all cost, %s: %d presence checks of a shared name: %zu binding and %zu engine allocations\n",
            profile, 2 * READS, binding_reads, engine_reads);
    snprintf(name, sizeof(name), "document.all cost, %s: asking for a shared name makes nothing", profile);
    check(present && binding_reads == 0 && engine_reads == 0 &&
          os64_dom_memory(f.binding, OS64_DOM_MEM_COLLECTION).made == asked.made, name);
    JS_FreeAtom(ctx, twice_key);
    /* all[0], for the record: every live list's index read asks
     * d_index_key, which makes an engine string (DEBTS: A live list's
     * index read makes an engine string). */
    binding0 = dom_attempts; engine0 = attempts;
    for (int i = 0; i < READS; i++) {
        element = JS_GetPropertyUint32(ctx, all, 0);
        JS_FreeValue(ctx, element);
    }
    fprintf(stderr, "document.all cost, %s: %d reads of all[0]: %zu binding and %zu engine allocations\n",
            profile, READS, dom_attempts - binding0, ALL_ENGINE(engine0, binding0));
    /* One change, then one read: one walk, which makes one array. */
    JSValue appended = JS_Call(ctx, append, global, 0, NULL);
    JS_FreeValue(ctx, appended);
    binding0 = dom_attempts; engine0 = attempts;
    length = JS_GetProperty(ctx, all, length_key);
    JS_FreeValue(ctx, length);
    binding_reads = dom_attempts - binding0; engine_reads = ALL_ENGINE(engine0, binding0);
    fprintf(stderr, "document.all cost, %s: length after one change: %zu binding and %zu engine allocations\n",
            profile, binding_reads, engine_reads);
    snprintf(name, sizeof(name), "document.all cost, %s: length after one change makes one array and nothing else", profile);
    check(binding_reads == 1 && engine_reads == 0, name);
    /* The time of a read, for the record (host time, not the P5's). */
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (int i = 0; i < 100000; i++) {
        JSValue again = JS_GetProperty(ctx, document, all_key);
        JS_FreeValue(ctx, again);
    }
    clock_gettime(CLOCK_MONOTONIC, &t1);
    double getter_ns = ((double)(t1.tv_sec - t0.tv_sec) * 1e9 + (double)(t1.tv_nsec - t0.tv_nsec)) / 100000.0;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (int i = 0; i < 100000; i++) {
        length = JS_GetProperty(ctx, all, length_key);
        JS_FreeValue(ctx, length);
    }
    clock_gettime(CLOCK_MONOTONIC, &t1);
    double length_ns = ((double)(t1.tv_sec - t0.tv_sec) * 1e9 + (double)(t1.tv_nsec - t0.tv_nsec)) / 100000.0;
    fprintf(stderr, "document.all cost, %s: a read of document.all %.0f ns, of its length %.0f ns (host, sanitizers on)\n",
            profile, getter_ns, length_ns);
    JS_FreeValue(ctx, item);
    JS_FreeValue(ctx, all);
    JS_FreeAtom(ctx, all_key);
    JS_FreeAtom(ctx, length_key);
    JS_FreeAtom(ctx, item_key);
    JS_FreeValue(ctx, append);
    JS_FreeValue(ctx, document);
    JS_FreeValue(ctx, global);
    fixture_free(&f);
}

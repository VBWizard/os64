// The HTML family's capture pages (MEMBERS.md's HTML family slice), as run in Chrome 159 for
// tools/members/chrome159_html_dsd.txt: six pages, each from a '//==== page' line, run in
// turn by tools/test_dom_members_html.inc, each into its own <pre id=out>.
var out=[];function log(s){out.push(s);}
function tryit(name,f){try{log(name+': '+f());}catch(e){log(name+': THROWS '+e.name+(e.message?' ('+e.message+')':''));}}
// A compact description of a node's light tree and open roots.
function d(n){
  var s='';
  if(n.nodeType===3)return JSON.stringify(n.data);
  if(n.nodeType===8)return '<!'+n.data+'>';
  if(n.nodeType===1){
    s=n.localName;
    for(var a of n.attributes)s+=' '+a.name+(a.value?'='+a.value:'');
    if(n.shadowRoot)s+=' #root('+n.shadowRoot.mode+(n.shadowRoot.clonable?',clonable':'')+(n.shadowRoot.serializable?',serializable':'')+(n.shadowRoot.delegatesFocus?',delegatesFocus':'')+')['+[...n.shadowRoot.childNodes].map(d).join(',')+']';
    if(n.localName==='template'&&n.content)s+=' content['+[...n.content.childNodes].map(d).join(',')+']';
    return s+'['+[...n.childNodes].map(d).join(',')+']';
  }
  return n.nodeName+'['+[...n.childNodes].map(d).join(',')+']';
}
function set(markup,ctxTag){var h=document.createElement(ctxTag||'div');document.body.appendChild(h);h.setHTMLUnsafe(markup);var r=[...h.childNodes].map(d).join(',');h.remove();return r;}
log('lengths: setHTMLUnsafe '+Element.prototype.setHTMLUnsafe.length+' getHTML '+Element.prototype.getHTML.length+' SR.setHTMLUnsafe '+ShadowRoot.prototype.setHTMLUnsafe.length+' parseHTMLUnsafe '+(typeof Document.parseHTMLUnsafe)+' '+(Document.parseHTMLUnsafe||{}).length);
for(var proto of ['Element','CharacterData','ShadowRoot','DocumentFragment','Document','DocumentType'])for(var m of ['setHTMLUnsafe','getHTML','appendHTMLUnsafe','prependHTMLUnsafe','beforeHTMLUnsafe','afterHTMLUnsafe','replaceWithHTMLUnsafe']){var dd=Object.getOwnPropertyDescriptor(window[proto].prototype,m);if(dd)log('own '+proto+'.'+m+' length '+dd.value.length);}
// A: insertion modes
tryit('A1 body, nested host',()=>set('<div><template shadowrootmode=open><p>in</p></template><span>light</span></div>'));
tryit('A2 top level (context div)',()=>set('<template shadowrootmode=open><p>in</p></template>x'));
tryit('A3 top level (context template?)',()=>{var t=document.createElement('template');t.setHTMLUnsafe('<div><template shadowrootmode=open>a</template></div>');return 'children '+t.childNodes.length+' content '+[...t.content.childNodes].map(d).join(',');});
tryit('A4 in a table cell span',()=>set('<table><tr><td><span><template shadowrootmode=open>c</template></span></td></tr></table>'));
tryit('A5 directly in table (host table)',()=>set('<table><template shadowrootmode=open>t</template></table>'));
tryit('A6 in tbody (host tbody)',()=>set('<table><tbody><template shadowrootmode=open>t</template></tbody></table>'));
tryit('A7 in tr (host tr)',()=>set('<table><tr><template shadowrootmode=open>t</template></tr></table>'));
tryit('A8 in select',()=>set('<select><template shadowrootmode=open><option>o</option></template></select>'));
tryit('A9 in colgroup',()=>set('<table><colgroup><template shadowrootmode=open>t</template></colgroup></table>'));
tryit('A10 in svg (foreign)',()=>set('<svg><template shadowrootmode=open>s</template></svg>'));
tryit('A11 in head context (in head)',()=>{var h=document.createElement('head');h.setHTMLUnsafe('<template shadowrootmode=open>x</template>');return [...h.childNodes].map(d).join(',');});
tryit('A12 in a p inside body',()=>set('<p><template shadowrootmode=open>pp</template>after</p>'));
tryit('A13 table context element',()=>set('<tr><td><span><template shadowrootmode=open>z</template></span></td></tr>','table'));
tryit('A14 frameset? (div host after frameset tokens)',()=>set('<frameset><div><template shadowrootmode=open>f</template></div></frameset>'));
tryit('A15 in caption host',()=>set('<table><caption><span><template shadowrootmode=open>cap</template></span></caption></table>'));
tryit('A16 in a custom element host',()=>set('<x-host><template shadowrootmode=open>ce</template></x-host>'));
tryit('A17 template children after root (light text after)',()=>set('<div><template shadowrootmode=open>r</template>light<template shadowrootmode=open>second</template></div>'));
// B: host with a root already; attachShadow after
tryit('B1 two declarative',()=>set('<div><template shadowrootmode=open>a</template><template shadowrootmode=closed>b</template></div>'));
tryit('B2 attachShadow same mode empties',()=>{var h=document.createElement('div');h.setHTMLUnsafe('<div id=h><template shadowrootmode=open><b>x</b></template>y</div>');var host=h.firstChild;var before=host.shadowRoot;var r=host.attachShadow({mode:'open'});return 'same '+(r===before)+' children '+r.childNodes.length+' host '+d(host);});
tryit('B3 attachShadow other mode',()=>{var h=document.createElement('div');h.setHTMLUnsafe('<div><template shadowrootmode=open><b>x</b></template></div>');var host=h.firstChild;return host.attachShadow({mode:'closed'});});
tryit('B4 attachShadow twice after declarative',()=>{var h=document.createElement('div');h.setHTMLUnsafe('<div><template shadowrootmode=open><b>x</b></template></div>');var host=h.firstChild;host.attachShadow({mode:'open'});return host.attachShadow({mode:'open'});});
tryit('B5 attachShadow keeps new flags?',()=>{var h=document.createElement('div');h.setHTMLUnsafe('<div><template shadowrootmode=open shadowrootclonable><b>x</b></template></div>');var host=h.firstChild;var r=host.attachShadow({mode:'open',serializable:true,delegatesFocus:true});return 'clonable '+r.clonable+' serializable '+r.serializable+' delegatesFocus '+r.delegatesFocus;});
// C nesting
tryit('C1 nested',()=>set('<div><template shadowrootmode=open><span><template shadowrootmode=open>deep</template>mid</span></template></div>'));
// D closed
tryit('D1 closed',()=>{var h=document.createElement('div');h.setHTMLUnsafe('<div><template shadowrootmode=closed><b>c</b></template></div>');var host=h.firstChild;var g=host.getHTML({serializableShadowRoots:true});var r=host.attachShadow({mode:'closed'});return 'shadowRoot '+host.shadowRoot+' getHTML '+JSON.stringify(g)+' attach got root mode '+r.mode+' children '+r.childNodes.length;});
// E attributes
tryit('E1 flags',()=>set('<div><template shadowrootmode=open shadowrootclonable shadowrootserializable shadowrootdelegatesfocus>f</template></div>'));
tryit('E2 OPEN uppercase',()=>set('<div><template shadowrootmode=OPEN>u</template></div>'));
tryit('E3 bogus mode',()=>set('<div><template shadowrootmode=bogus>u</template></div>'));
tryit('E4 empty mode',()=>set('<div><template shadowrootmode>u</template></div>'));
tryit('E5 clonable=false text',()=>set('<div><template shadowrootmode=open shadowrootclonable=false>u</template></div>'));
tryit('E6 slotassignment manual',()=>set('<div><template shadowrootmode=open shadowrootslotassignment=manual><slot></slot></template><b>l</b></div>'));
tryit('E7 customelementregistry attr',()=>set('<div><template shadowrootmode=open shadowrootcustomelementregistry>r</template></div>'));
tryit('E8 delegatesfocus reflects',()=>{var h=document.createElement('div');h.setHTMLUnsafe('<div><template shadowrootmode=open shadowrootdelegatesfocus>r</template></div>');return h.firstChild.shadowRoot.delegatesFocus;});
// F flag off
tryit('F1 innerHTML',()=>{var h=document.createElement('div');h.innerHTML='<div><template shadowrootmode=open>i</template></div>';return [...h.childNodes].map(d).join(',');});
tryit('F2 insertAdjacentHTML',()=>{var h=document.createElement('div');h.insertAdjacentHTML('beforeend','<div><template shadowrootmode=open>i</template></div>');return [...h.childNodes].map(d).join(',');});
tryit('F3 createContextualFragment',()=>{var r=document.createRange();r.selectNodeContents(document.body);var f=r.createContextualFragment('<div><template shadowrootmode=open>i</template></div>');return [...f.childNodes].map(d).join(',');});
tryit('F4 DOMParser',()=>{var doc=new DOMParser().parseFromString('<div><template shadowrootmode=open>i</template></div>','text/html');return [...doc.body.childNodes].map(d).join(',');});
tryit('F5 parseHTMLUnsafe',()=>{var doc=Document.parseHTMLUnsafe('<div><template shadowrootmode=open>i</template></div>');return [...doc.body.childNodes].map(d).join(',');});
tryit('F6 outerHTML set',()=>{var h=document.createElement('div');var c=document.createElement('p');h.appendChild(c);c.outerHTML='<div><template shadowrootmode=open>i</template></div>';return [...h.childNodes].map(d).join(',');});
tryit('F7 document.write into iframe? (skip)',()=>'skipped');
// G template in template contents
tryit('G1 template inside template',()=>set('<template><div><template shadowrootmode=open>x</template></div></template>'));
tryit('G2 ordinary template child of host before',()=>set('<div><template>plain</template><template shadowrootmode=open>root</template></div>'));
// H invalid host
tryit('H1 button',()=>set('<button><template shadowrootmode=open>x</template></button>'));
tryit('H2 a',()=>set('<a><template shadowrootmode=open>x</template></a>'));
tryit('H3 input? (void, template child impossible) img',()=>set('<label><template shadowrootmode=open>x</template></label>'));
tryit('H4 custom el disables shadow (defined)',()=>{customElements.define('no-shadow',class extends HTMLElement{static disabledFeatures=['shadow'];});return set('<no-shadow><template shadowrootmode=open>x</template></no-shadow>');});
tryit('H5 body context',()=>set('<body><template shadowrootmode=open>x</template></body>','div'));
// I mutation records
tryit('I1 records',()=>{var h=document.createElement('div');document.body.appendChild(h);h.innerHTML='<i>old</i>';var mo=new MutationObserver(()=>{});mo.observe(h,{childList:true,subtree:true});h.setHTMLUnsafe('<div><template shadowrootmode=open><b>x</b></template>y</div>z');var rs=mo.takeRecords();h.remove();return rs.length+' records: '+rs.map(r=>r.type+' +'+r.addedNodes.length+' -'+r.removedNodes.length+' on '+r.target.nodeName).join('; ');});
// J getHTML
tryit('J1 no shadow',()=>{var h=document.createElement('div');h.innerHTML='<p a=1>x</p><br>';return JSON.stringify(h.getHTML());});
tryit('J2 serializable root, no options',()=>{var h=document.createElement('div');h.setHTMLUnsafe('<div><template shadowrootmode=open shadowrootserializable><b>s</b></template>l</div>');return JSON.stringify(h.getHTML());});
tryit('J3 serializableShadowRoots',()=>{var h=document.createElement('div');h.setHTMLUnsafe('<div><template shadowrootmode=open shadowrootserializable shadowrootclonable shadowrootdelegatesfocus><b>s</b></template>l</div>');return JSON.stringify(h.getHTML({serializableShadowRoots:true}));});
tryit('J4 not serializable, serializableShadowRoots',()=>{var h=document.createElement('div');h.setHTMLUnsafe('<div><template shadowrootmode=open><b>s</b></template>l</div>');return JSON.stringify(h.getHTML({serializableShadowRoots:true}));});
tryit('J5 not serializable, shadowRoots list',()=>{var h=document.createElement('div');h.setHTMLUnsafe('<div><template shadowrootmode=open><b>s</b></template>l</div>');return JSON.stringify(h.getHTML({shadowRoots:[h.firstChild.shadowRoot]}));});
tryit('J6 closed in list',()=>{var h=document.createElement('div');var host=document.createElement('div');h.appendChild(host);var r=host.attachShadow({mode:'closed'});r.innerHTML='<i>c</i>';return JSON.stringify(h.getHTML({shadowRoots:[r]}));});
tryit('J7 attachShadow serializable',()=>{var h=document.createElement('div');var host=document.createElement('span');h.appendChild(host);var r=host.attachShadow({mode:'open',serializable:true,clonable:true,delegatesFocus:true});r.innerHTML='<i>c</i>';return JSON.stringify(h.getHTML({serializableShadowRoots:true}));});
tryit('J8 host itself not included',()=>{var host=document.createElement('div');var r=host.attachShadow({mode:'open',serializable:true});r.innerHTML='<i>c</i>';host.innerHTML='<u>l</u>';return JSON.stringify(host.getHTML({serializableShadowRoots:true}));});
tryit('J9 ShadowRoot.getHTML',()=>{var host=document.createElement('div');var r=host.attachShadow({mode:'open'});r.innerHTML='<span></span>';r.firstChild.attachShadow({mode:'open',serializable:true}).innerHTML='<b>n</b>';return JSON.stringify(r.getHTML())+' / '+JSON.stringify(r.getHTML({serializableShadowRoots:true}));});
tryit('J10 nested serialization',()=>{var h=document.createElement('div');h.setHTMLUnsafe('<div><template shadowrootmode=open shadowrootserializable><span><template shadowrootmode=closed shadowrootserializable>deep</template>m</span></template></div>');return JSON.stringify(h.getHTML({serializableShadowRoots:true}));});
tryit('J11 shadowRoots non-array',()=>document.body.getHTML({shadowRoots:5}));
tryit('J12 shadowRoots with non-root',()=>document.createElement('div').getHTML({shadowRoots:[document.createElement('div')]}));
tryit('J13 template element getHTML',()=>{var t=document.createElement('template');t.innerHTML='<b>c</b>';return JSON.stringify(t.getHTML());});
tryit('J14 void element getHTML',()=>JSON.stringify(document.createElement('br').getHTML()));
tryit('J15 options null / non-object',()=>JSON.stringify(document.createElement('div').getHTML(null))+' '+JSON.stringify(document.createElement('div').getHTML(1)));
tryit('J16 order of option reads',()=>{var o=[];document.createElement('div').getHTML(new Proxy({},{get(t,k){if(typeof k==='string')o.push(k)}}));return o.join();});
tryit('J17 serializableShadowRoots on template-contents host',()=>{var t=document.createElement('template');t.innerHTML='<div></div>';var host=t.content.firstChild;host.attachShadow({mode:'open',serializable:true}).innerHTML='<b>x</b>';return JSON.stringify(t.getHTML({serializableShadowRoots:true}));});
tryit('J18 declarative with slotassignment',()=>{var host=document.createElement('div');host.attachShadow({mode:'open',serializable:true,slotAssignment:'manual'});return JSON.stringify(document.createElement('x').getHTML.call(host.parentNode||(function(){var w=document.createElement('div');w.appendChild(host);return w;})(),{serializableShadowRoots:true}));});
// K scripts
tryit('K1 script in setHTMLUnsafe',()=>{window.ran=0;var h=document.createElement('div');document.body.appendChild(h);h.setHTMLUnsafe('<script>window.ran=1<\/script>');var r=window.ran;h.remove();return 'ran '+r;});
tryit('K2 script in declarative root',()=>{window.ran=0;var h=document.createElement('div');document.body.appendChild(h);h.setHTMLUnsafe('<div><template shadowrootmode=open><script>window.ran=2<\/script></template></div>');var r=window.ran;h.remove();return 'ran '+r;});
tryit('K3 script moved after setHTMLUnsafe into doc',()=>{window.ran=0;var h=document.createElement('div');h.setHTMLUnsafe('<script>window.ran=3<\/script>');document.body.appendChild(h.firstChild);return 'ran '+window.ran;});
// L custom elements
tryit('L1 upgrade timing',()=>{var o=[];customElements.define('x-up',class extends HTMLElement{constructor(){super();o.push('ctor '+this.isConnected+' root '+!!this.shadowRoot);}connectedCallback(){o.push('connected');}});var h=document.createElement('div');document.body.appendChild(h);o.push('before');h.setHTMLUnsafe('<x-up></x-up><div><template shadowrootmode=open><x-up></x-up></template></div>');o.push('after');h.remove();return o.join(', ');});
tryit('L2 host custom element with attachShadow in ctor',()=>{var o=[];customElements.define('x-att',class extends HTMLElement{constructor(){super();var had=this.shadowRoot;try{var r=this.attachShadow({mode:'open'});o.push('ctor had '+(had?had.childNodes.length:'none')+' got children '+r.childNodes.length+' same '+(r===had));}catch(e){o.push('ctor threw '+e.name);}}});var h=document.createElement('div');document.body.appendChild(h);h.setHTMLUnsafe('<x-att><template shadowrootmode=open><b>decl</b></template></x-att>');o.push('final '+d(h.firstChild));h.remove();return o.join(', ');});
tryit('L3 detached context: upgrade?',()=>{var o=[];customElements.define('x-det',class extends HTMLElement{constructor(){super();o.push('ctor');}});var h=document.createElement('div');h.setHTMLUnsafe('<x-det></x-det>');o.push('after; defined instance '+(h.firstChild instanceof customElements.get('x-det')));return o.join(', ');});
// M partials
tryit('M1 append',()=>{var h=document.createElement('div');h.innerHTML='<i>a</i>';h.appendHTMLUnsafe('<b>x</b><div><template shadowrootmode=open>r</template></div>');return [...h.childNodes].map(d).join(',');});
tryit('M2 prepend',()=>{var h=document.createElement('div');h.innerHTML='<i>a</i>';h.prependHTMLUnsafe('<b>x</b>');return [...h.childNodes].map(d).join(',');});
tryit('M3 text before/after/replaceWith',()=>{var h=document.createElement('div');h.innerHTML='a<i>b</i>';var t=h.firstChild;t.beforeHTMLUnsafe('<u>1</u>');t.afterHTMLUnsafe('<u>2</u>');h.lastChild.replaceWithHTMLUnsafe('<s>3</s>');return [...h.childNodes].map(d).join(',');});
tryit('M4 detached text before',()=>{var t=document.createTextNode('t');t.beforeHTMLUnsafe('<b>x</b>');return 'no throw';});
tryit('M5 comment replaceWith',()=>{var h=document.createElement('div');h.innerHTML='<!--c-->';h.firstChild.replaceWithHTMLUnsafe('<b>r</b>');return [...h.childNodes].map(d).join(',');});
tryit('M6 shadow root append',()=>{var host=document.createElement('div');var r=host.attachShadow({mode:'open'});r.appendHTMLUnsafe('<b>x</b>');r.prependHTMLUnsafe('<i>y</i>');return [...r.childNodes].map(d).join(',');});
tryit('M7 before in table context (td text)',()=>{var t=document.createElement('table');t.innerHTML='<tr><td>x</td></tr>';var td=t.querySelector('td');td.firstChild.afterHTMLUnsafe('<td>new</td>');return t.outerHTML;});
tryit('M8 element before on table row',()=>{var t=document.createElement('table');t.innerHTML='<tr><td>x</td></tr>';var tr=t.querySelector('tr');tr.beforeHTMLUnsafe('<tr><td>n</td></tr>');return t.outerHTML;});
tryit('M9 replaceWith on html root child of document',()=>{var doc=document.implementation.createHTMLDocument('');doc.documentElement.replaceWithHTMLUnsafe('<p>x</p>');return doc.childNodes.length+' '+(doc.documentElement&&doc.documentElement.outerHTML);});
tryit('M10 records for append',()=>{var h=document.createElement('div');var mo=new MutationObserver(()=>{});mo.observe(h,{childList:true});h.appendHTMLUnsafe('<b>1</b><b>2</b>');var rs=mo.takeRecords();return rs.length+' records '+rs.map(r=>'+'+r.addedNodes.length).join(',');});
// N setHTMLUnsafe on template
tryit('N1 template setHTMLUnsafe',()=>{var t=document.createElement('template');t.innerHTML='<i>old</i>';t.setHTMLUnsafe('<b>new</b>');return 'children '+t.childNodes.length+' content '+t.content.childNodes.length+' '+t.innerHTML;});
// O options
tryit('O1 options sanitizer',()=>{var h=document.createElement('div');h.setHTMLUnsafe('<b onclick=x>y</b><script>1<\/script>',{sanitizer:{}});return h.innerHTML;});
tryit('O2 options sanitizer default string',()=>{var h=document.createElement('div');h.setHTMLUnsafe('<b onclick=x>y</b>',{sanitizer:'default'});return h.innerHTML;});
tryit('O3 options bogus',()=>{var h=document.createElement('div');h.setHTMLUnsafe('<b>y</b>',{sanitizer:5});return h.innerHTML;});
tryit('O4 no argument',()=>{var h=document.createElement('div');h.setHTMLUnsafe();return JSON.stringify(h.innerHTML);});
tryit('O5 null',()=>{var h=document.createElement('div');h.setHTMLUnsafe(null);return JSON.stringify(h.innerHTML);});
tryit('O6 ShadowRoot setHTMLUnsafe declarative inside',()=>{var host=document.createElement('div');var r=host.attachShadow({mode:'open'});r.setHTMLUnsafe('<div><template shadowrootmode=open>in</template></div>');return [...r.childNodes].map(d).join(',');});
tryit('O7 sanitizer removes declarative?',()=>{var h=document.createElement('div');h.setHTMLUnsafe('<div><template shadowrootmode=open>in</template></div>',{sanitizer:{}});return [...h.childNodes].map(d).join(',');});
// P cloning, adoption
tryit('P1 clone clonable decl',()=>{var h=document.createElement('div');h.setHTMLUnsafe('<div><template shadowrootmode=open shadowrootclonable><b>c</b></template></div>');var c=h.firstChild.cloneNode(false);return d(c);});
tryit('P2 importNode clonable decl',()=>{var h=document.createElement('div');h.setHTMLUnsafe('<div><template shadowrootmode=open shadowrootclonable><b>c</b></template></div>');var c=document.implementation.createHTMLDocument('').importNode(h.firstChild,true);return d(c);});
// Q the template's own reflection
tryit('Q1 reflections',()=>{var t=document.createElement('template');t.setAttribute('shadowrootmode','OPEN');return t.shadowRootMode+' '+(t.shadowRootClonable)+' '+t.shadowRootSerializable+' '+t.shadowRootDelegatesFocus;});
// R in a document with no window
tryit('R1 windowless doc',()=>{var doc=document.implementation.createHTMLDocument('');var h=doc.createElement('div');h.setHTMLUnsafe('<div><template shadowrootmode=open>w</template></div>');return [...h.childNodes].map(d).join(',');});
tryit('R2 XML doc element',()=>{var doc=document.implementation.createDocument('http://www.w3.org/1999/xhtml','html');var h=doc.createElementNS('http://www.w3.org/1999/xhtml','div');doc.documentElement.appendChild(h);h.setHTMLUnsafe('<div><template shadowrootmode=open>w</template></div>');return [...h.childNodes].map(d).join(',');});
// S declarative root and slots/styles
tryit('S1 slot assignment',()=>{var h=document.createElement('div');document.body.appendChild(h);h.setHTMLUnsafe('<div><template shadowrootmode=open><slot name=a></slot></template><b slot=a>s</b></div>');var r=h.firstChild.shadowRoot.querySelector('slot').assignedNodes().length;h.remove();return 'assigned '+r;});
// T document parser (what this page's own parser did)
document.getElementById('out').textContent=out.join('\n');
//==== page
var out=[];function log(s){out.push(s);}
function tryit(name,f){try{log(name+': '+f());}catch(e){log(name+': THROWS '+e.name+' ('+e.message+')');}}
tryit('L4 ctor sees root',()=>{var o=[];customElements.define('x-obs',class extends HTMLElement{constructor(){super();var r=this.shadowRoot;o.push('ctor connected '+this.isConnected+' parent '+(this.parentNode&&this.parentNode.nodeName)+' root '+(r?r.childNodes.length+' children':'none'));}connectedCallback(){o.push('connected root '+(this.shadowRoot?this.shadowRoot.childNodes.length:'none'));}});var h=document.createElement('div');document.body.appendChild(h);h.setHTMLUnsafe('<x-obs><template shadowrootmode=open><b>decl</b><i>2</i></template>light</x-obs>');o.push('after root '+h.firstChild.shadowRoot.childNodes.length);h.remove();return o.join(', ');});
tryit('L5 innerHTML detached upgrade',()=>{var o=[];customElements.define('x-inn',class extends HTMLElement{constructor(){super();o.push('ctor');}});var h=document.createElement('div');h.innerHTML='<x-inn></x-inn>';o.push('after innerHTML defined '+(h.firstChild instanceof customElements.get('x-inn')));var h2=document.createElement('div');h2.setHTMLUnsafe('<x-inn></x-inn>');o.push('after setHTMLUnsafe defined '+(h2.firstChild instanceof customElements.get('x-inn')));return o.join(', ');});
tryit('L6 ctor order with siblings',()=>{var o=[];customElements.define('x-ord',class extends HTMLElement{constructor(){super();o.push('ctor '+this.id+' next '+(this.nextSibling?this.nextSibling.nodeName:'none'));}});var h=document.createElement('div');document.body.appendChild(h);h.setHTMLUnsafe('<x-ord id=a></x-ord><p>p</p><x-ord id=b></x-ord>');h.remove();return o.join(', ');});
tryit('E6b slotassignment manual',()=>{var h=document.createElement('div');h.setHTMLUnsafe('<div><template shadowrootmode=open shadowrootslotassignment=manual><slot></slot></template><b>l</b></div>');var r=h.firstChild.shadowRoot;return 'slotAssignment '+r.slotAssignment+' assigned '+r.querySelector('slot').assignedNodes().length;});
tryit('E7b registry',()=>{var h=document.createElement('div');h.setHTMLUnsafe('<div><template shadowrootmode=open shadowrootcustomelementregistry>r</template></div><div><template shadowrootmode=open>r</template></div>');return 'with attr '+h.firstChild.shadowRoot.customElementRegistry+' without '+(h.lastChild.shadowRoot.customElementRegistry===customElements);});
tryit('J19 all attributes order',()=>{var h=document.createElement('div');h.setHTMLUnsafe('<div><template shadowrootmode=closed shadowrootslotassignment=manual shadowrootclonable shadowrootserializable shadowrootdelegatesfocus shadowrootcustomelementregistry>r</template></div>');return JSON.stringify(h.getHTML({serializableShadowRoots:true}));});
tryit('J20 shadowRoots duplicates and empty',()=>{var h=document.createElement('div');h.setHTMLUnsafe('<div><template shadowrootmode=open>r</template></div>');var r=h.firstChild.shadowRoot;return JSON.stringify(h.getHTML({shadowRoots:[r,r]}))+' '+JSON.stringify(h.getHTML({shadowRoots:[]}))+' '+JSON.stringify(h.getHTML({}));});
tryit('J21 outerHTML/innerHTML of a host never serialize roots',()=>{var h=document.createElement('div');h.setHTMLUnsafe('<div><template shadowrootmode=open shadowrootserializable>r</template></div>');return JSON.stringify(h.innerHTML)+' '+JSON.stringify(h.firstChild.outerHTML);});
tryit('J22 XMLSerializer of host',()=>{var h=document.createElement('div');h.setHTMLUnsafe('<div><template shadowrootmode=open shadowrootserializable>r</template></div>');return new XMLSerializer().serializeToString(h.firstChild);});
tryit('J23 getHTML attribute escaping & text in root',()=>{var h=document.createElement('div');h.setHTMLUnsafe('<div><template shadowrootmode=open shadowrootserializable><style>a>b{}</style>&amp;</template></div>');return JSON.stringify(h.getHTML({serializableShadowRoots:true}));});
tryit('U1 setHTMLUnsafe on a void element (br)',()=>{var b=document.createElement('br');b.setHTMLUnsafe('<i>x</i>');return b.childNodes.length+' '+b.outerHTML;});
tryit('U2 setHTMLUnsafe on script context',()=>{var s=document.createElement('script');s.setHTMLUnsafe('<b>x</b>');return JSON.stringify(s.textContent)+' '+s.childNodes.length;});
tryit('U3 setHTMLUnsafe on style context',()=>{var s=document.createElement('style');s.setHTMLUnsafe('a<b>');return JSON.stringify(s.textContent);});
tryit('U4 setHTMLUnsafe svg element context',()=>{var s=document.createElementNS('http://www.w3.org/2000/svg','svg');s.setHTMLUnsafe('<circle/><div>x</div>');return [...s.childNodes].map(n=>n.namespaceURI+' '+n.localName).join(',');});
tryit('U5 noscript with scripting',()=>{var s=document.createElement('noscript');s.setHTMLUnsafe('<b>x</b>');return s.childNodes.length+' '+s.firstChild.nodeName;});
tryit('U6 setHTMLUnsafe trusted types / object arg',()=>{var h=document.createElement('div');h.setHTMLUnsafe({toString(){return '<b>o</b>'}});return h.innerHTML;});
tryit('U7 records for template setHTMLUnsafe',()=>{var t=document.createElement('template');t.innerHTML='<i>o</i>';var mo=new MutationObserver(()=>{});mo.observe(t.content,{childList:true});t.setHTMLUnsafe('<b>n</b>');var rs=mo.takeRecords();return rs.length+' '+rs.map(r=>r.target.nodeName+' +'+r.addedNodes.length+' -'+r.removedNodes.length).join(';');});
tryit('U8 declarative inside a declarative root nested 3',()=>{var h=document.createElement('div');h.setHTMLUnsafe('<p><template shadowrootmode=open><p><template shadowrootmode=open><p><template shadowrootmode=open>3</template></p></template></p></template></p>');var n=h.firstChild,depth=0;while(n&&n.shadowRoot){depth++;n=n.shadowRoot.firstChild;}return 'depth '+depth;});
tryit('U9 declarative root then slotchange/events? (skip)',()=>'skip');
tryit('U10 a form in a root, input form owner',()=>{var h=document.createElement('div');h.setHTMLUnsafe('<form id=f><div><template shadowrootmode=open><input></template></div></form>');var inp=h.querySelector('div').shadowRoot.querySelector('input');return 'form '+(inp.form&&inp.form.id);});
tryit('U11 ids in root: getElementById',()=>{var h=document.createElement('div');document.body.appendChild(h);h.setHTMLUnsafe('<div><template shadowrootmode=open><b id=inside>x</b></template></div>');var r=document.getElementById('inside');var s=h.firstChild.shadowRoot.getElementById('inside');h.remove();return 'document '+r+' root '+(s&&s.id);});
tryit('V1 Element.prototype.getHTML on a fragment',()=>Element.prototype.getHTML.call(document.createDocumentFragment()));
tryit('V2 ShadowRoot.prototype.getHTML on an element',()=>ShadowRoot.prototype.getHTML.call(document.createElement('div')));
tryit('V3 setHTMLUnsafe brand',()=>Element.prototype.setHTMLUnsafe.call(document.createTextNode('t'),'x'));
tryit('V4 CharacterData partial on doctype? (not on DocumentType)',()=>typeof document.doctype.beforeHTMLUnsafe);
tryit('V5 replaceWithHTMLUnsafe in a fragment parent',()=>{var f=document.createDocumentFragment();f.append(document.createElement('i'));f.firstChild.replaceWithHTMLUnsafe('<b>x</b><td>y</td>');return [...f.childNodes].map(n=>n.nodeName).join(',');});
tryit('V6 before on a shadow root child',()=>{var host=document.createElement('div');var r=host.attachShadow({mode:'open'});r.innerHTML='<i>i</i>';r.firstChild.beforeHTMLUnsafe('<b>x</b><template shadowrootmode=open>s</template>');return [...r.childNodes].map(n=>n.nodeName+(n.shadowRoot?'#root':'')).join(',');});
tryit('V7 appendHTMLUnsafe on template element',()=>{var t=document.createElement('template');t.appendHTMLUnsafe('<b>x</b>');return 'children '+t.childNodes.length+' content '+t.content.childNodes.length;});
document.getElementById('out').textContent=out.join('\n');
//==== page
var out=[];function log(s){out.push(s);}
function tryit(name,f){try{log(name+': '+f());}catch(e){log(name+': THROWS '+e.name+' ('+e.message+')');}}
tryit('W1 records when attachShadow empties a declarative root',()=>{var h=document.createElement('div');h.setHTMLUnsafe('<div><template shadowrootmode=open><b>1</b><i>2</i>t</template></div>');var host=h.firstChild;var r=host.shadowRoot;var mo=new MutationObserver(()=>{});mo.observe(r,{childList:true});host.attachShadow({mode:'open'});var rs=mo.takeRecords();return rs.length+' records: '+rs.map(x=>'-'+x.removedNodes.length).join(',');});
tryit('W2 manual slotAssignment init on declarative root',()=>{var h=document.createElement('div');h.setHTMLUnsafe('<div><template shadowrootmode=open>x</template></div>');var r=h.firstChild.attachShadow({mode:'open',slotAssignment:'manual'});return 'slotAssignment '+r.slotAssignment;});
tryit('W3 init read order on a declarative host',()=>{var o=[];var h=document.createElement('div');h.setHTMLUnsafe('<div><template shadowrootmode=open>x</template></div>');h.firstChild.attachShadow(new Proxy({mode:'closed'},{get(t,k){if(typeof k==='string')o.push(k);return t[k];}}));return o.join();});
tryit('W3b',()=>'');
tryit('W4 mismatch mode message order: invalid host first?',()=>{var b=document.createElement('button');return b.attachShadow({mode:'open'});});
tryit('W5 setHTMLUnsafe on a host replaces light children only',()=>{var host=document.createElement('div');var r=host.attachShadow({mode:'open'});r.innerHTML='<i>keep</i>';host.setHTMLUnsafe('<b>new</b><template shadowrootmode=open>z</template>');return 'root '+r.innerHTML+' light '+host.innerHTML;});
tryit('W6 setHTMLUnsafe on shadow root with template at top level',()=>{var host=document.createElement('div');var r=host.attachShadow({mode:'open'});r.setHTMLUnsafe('<template shadowrootmode=open>z</template>');return r.innerHTML+' host has root '+!!host.shadowRoot;});
tryit('W7 declarative root focus delegate',()=>{var h=document.createElement('div');document.body.appendChild(h);h.setHTMLUnsafe('<div tabindex=-1 id=dh><template shadowrootmode=open shadowrootdelegatesfocus><input id=inn></template></div>');var host=h.firstChild;host.focus();var a=document.activeElement===host;var b=host.shadowRoot.activeElement&&host.shadowRoot.activeElement.id;h.remove();return 'active host '+a+' inner '+b;});
tryit('W8 slotchange fires on declarative root?',()=>'async-skip');
tryit('W9 innerHTML of a declarative root',()=>{var h=document.createElement('div');h.setHTMLUnsafe('<div><template shadowrootmode=open><p>a</p></template></div>');return h.firstChild.shadowRoot.innerHTML;});
tryit('W10 cloneNode deep non-clonable decl',()=>{var h=document.createElement('div');h.setHTMLUnsafe('<div><template shadowrootmode=open><p>a</p></template>l</div>');var c=h.firstChild.cloneNode(true);return 'root '+c.shadowRoot+' children '+c.childNodes.length;});
tryit('W11 clone keeps declarative? attachShadow on clone of clonable decl',()=>{var h=document.createElement('div');h.setHTMLUnsafe('<div><template shadowrootmode=open shadowrootclonable><p>a</p></template></div>');var c=h.firstChild.cloneNode(true);var r=c.shadowRoot;try{var r2=c.attachShadow({mode:'open'});return 'clone reattach ok same '+(r===r2)+' children '+r2.childNodes.length;}catch(e){return 'clone reattach throws '+e.name;}});
tryit('W12 serializable is reported for decl',()=>{var h=document.createElement('div');h.setHTMLUnsafe('<div><template shadowrootmode=open shadowrootserializable>a</template></div>');return h.firstChild.shadowRoot.serializable;});
tryit('W13 adopt into other document keeps declarative?',()=>{var h=document.createElement('div');h.setHTMLUnsafe('<div><template shadowrootmode=open>a</template></div>');var host=h.firstChild;var doc=document.implementation.createHTMLDocument('');doc.body.appendChild(host);try{var r=host.attachShadow({mode:'open'});return 'reattach after adopt ok children '+r.childNodes.length;}catch(e){return 'throws '+e.name;}});
document.getElementById('out').textContent=out.join('\n');
//==== page
var out=[];function log(s){out.push(s);}
function tryit(name,f){try{log(name+': '+f());}catch(e){log(name+': THROWS '+e.name+' ('+e.message+')');}}
tryit('X1 getHTML(null)',()=>JSON.stringify(document.createElement('div').getHTML(null)));
tryit('X2 getHTML(undefined)',()=>JSON.stringify(document.createElement('div').getHTML(undefined)));
tryit('X3 getHTML(1)',()=>document.createElement('div').getHTML(1));
tryit('X4 shadowRoots as a Set',()=>{var w=document.createElement('div');var h=document.createElement('div');w.appendChild(h);var r=h.attachShadow({mode:'open'});r.innerHTML='s';return JSON.stringify(w.getHTML({shadowRoots:new Set([r])}));});
tryit('X5 shadowRoots null',()=>document.createElement('div').getHTML({shadowRoots:null}));
tryit('X6 serializableShadowRoots truthy string',()=>{var w=document.createElement('div');var h=document.createElement('div');w.appendChild(h);h.attachShadow({mode:'open',serializable:true}).innerHTML='s';return JSON.stringify(w.getHTML({serializableShadowRoots:'yes'}));});
tryit('X7 setHTMLUnsafe options null',()=>{var h=document.createElement('div');h.setHTMLUnsafe('<b>x</b>',null);return h.innerHTML;});
tryit('X8 setHTMLUnsafe options 1',()=>{var h=document.createElement('div');h.setHTMLUnsafe('<b>x</b>',1);return h.innerHTML;});
tryit('X9 setHTMLUnsafe sanitizer read before parse? getter order',()=>{var o=[];var h=document.createElement('div');h.setHTMLUnsafe({toString(){o.push('toString');return '<b>x</b>';}},{get sanitizer(){o.push('sanitizer');return undefined;}});return o.join();});
tryit('X10 text node afterHTMLUnsafe context is parent',()=>{var t=document.createElement('table');t.innerHTML='<tr><td>x</td></tr>';var tr=t.querySelector('tr');var td=tr.firstChild;td.afterHTMLUnsafe('<td>y</td>');return t.innerHTML;});
tryit('X11 element afterHTMLUnsafe with no parent',()=>{var e=document.createElement('i');e.afterHTMLUnsafe('<b>x</b>');return 'no throw';});
tryit('X12 replaceWithHTMLUnsafe with no parent',()=>{var e=document.createElement('i');e.replaceWithHTMLUnsafe('<b>x</b>');return 'no throw';});
tryit('X13 before on child of document (doctype sibling)',()=>{var doc=document.implementation.createHTMLDocument('');doc.documentElement.beforeHTMLUnsafe('<!--c-->');return doc.childNodes.length;});
tryit('X14 appendHTMLUnsafe on a template content via template?',()=>{var t=document.createElement('template');t.prependHTMLUnsafe('<td>c</td>');return t.innerHTML;});
tryit('X15 shadow root prepend context is host',()=>{var host=document.createElement('table');try{host.attachShadow({mode:'open'})}catch(e){} var h=document.createElement('div');var r=h.attachShadow({mode:'open'});r.prependHTMLUnsafe('<td>c</td>');return r.innerHTML;});
tryit('X16 records for replaceWithHTMLUnsafe',()=>{var h=document.createElement('div');h.innerHTML='<i>a</i>';var mo=new MutationObserver(()=>{});mo.observe(h,{childList:true});h.firstChild.replaceWithHTMLUnsafe('<b>1</b><b>2</b>');var rs=mo.takeRecords();return rs.length+' records '+rs.map(r=>'+'+r.addedNodes.length+' -'+r.removedNodes.length).join(';');});
tryit('X17 setHTMLUnsafe records count on empty',()=>{var h=document.createElement('div');var mo=new MutationObserver(()=>{});mo.observe(h,{childList:true});h.setHTMLUnsafe('');return mo.takeRecords().length;});
tryit('X18 context element for text.beforeHTMLUnsafe inside select',()=>{var s=document.createElement('select');s.innerHTML='<option>a</option>';s.firstChild.firstChild.beforeHTMLUnsafe('<b>x</b>');return s.innerHTML;});
document.getElementById('out').textContent=out.join('\n');
//==== page
var out=[];function log(s){out.push(s);}
function tryit(name,f){try{log(name+': '+f());}catch(e){log(name+': THROWS '+e.name+' ('+e.message+')');}}
tryit('Y1 appendHTMLUnsafe on a detached html element',()=>{var h=document.createElement('html');h.appendHTMLUnsafe('<p>n</p>');return h.childNodes.length;});
tryit('Y2 prependHTMLUnsafe on an inert document html',()=>{var d=document.implementation.createHTMLDocument('');d.documentElement.prependHTMLUnsafe('<p>n</p>');return d.documentElement.childNodes.length;});
tryit('Y3 afterHTMLUnsafe on a child of a detached html',()=>{var h=document.createElement('html');var c=h.appendChild(document.createComment('c'));c.afterHTMLUnsafe('<p>n</p>');return h.childNodes.length;});
tryit('Y4 beforeHTMLUnsafe on an inert document body',()=>{var d=document.implementation.createHTMLDocument('');d.body.beforeHTMLUnsafe('<p>n</p>');return d.documentElement.childNodes.length;});
tryit('Y5 setHTMLUnsafe on an inert html element',()=>{var d=document.implementation.createHTMLDocument('t');d.documentElement.setHTMLUnsafe("<head><meta name='x'></head><body><p>new</p></body>");return d.documentElement.childNodes.length+' title '+JSON.stringify(d.title)+' body '+d.body.innerHTML;});
tryit('Y6 the string converted before the hierarchy check?',()=>{var o=[];var h=document.createElement('html');try{h.appendHTMLUnsafe({toString(){o.push('str');return 'x';}});}catch(e){o.push(e.name);}return o.join();});
tryit('Y7 no-parent partial converts the string?',()=>{var o=[];var e=document.createElement('i');e.afterHTMLUnsafe({toString(){o.push('str');return 'x';}});return o.join()||'not converted';});
tryit('Y8 ShadowRoot.appendHTMLUnsafe of a declarative template',()=>{var host=document.createElement('div');var r=host.attachShadow({mode:'open'});r.appendHTMLUnsafe('<span><template shadowrootmode=open>in</template></span>');return 'span root '+!!r.firstChild.shadowRoot;});
tryit('Y9 CharacterData partial argument length 0 throws?',()=>{document.createTextNode('t').afterHTMLUnsafe();return 'no throw';});
tryit('Y10 append on a host element keeps root',()=>{var h=document.createElement('div');var r=h.attachShadow({mode:'open'});r.innerHTML='k';h.appendHTMLUnsafe('<template shadowrootmode=open>z</template>');return 'root '+r.innerHTML+' light '+h.innerHTML;});
document.getElementById('out').textContent=out.join('\n');
//==== page
// The receiver changed while the arguments convert: through the markup's
// toString (R) and through the options' sanitizer getter (Z). The case that
// adopts the receiver into a frame's document while converting needs a
// frame, which these pages' fixture has not: it is members_html_own_cases'.
var out=[];function log(s){out.push(s);}
function tryit(name,f){try{log(name+': '+f());}catch(e){log(name+': THROWS '+e.name+' ('+e.message+')');}}
function d(n){if(n.nodeType===3)return JSON.stringify(n.data);if(n.nodeType!==1)return n.nodeName;return n.localName+'['+[...n.childNodes].map(d).join(',')+']';}
function steps(viaOptions){
  var tag=viaOptions?'Z':'R';
  function call(p,verb,markup,act){
    if(viaOptions)return p[verb](markup,{get sanitizer(){act();return undefined;}});
    return p[verb]({toString(){act();return markup;}});
  }
  tryit(tag+'1 after, the receiver removed while converting',()=>{var w=document.createElement('div');var p=document.createElement('p');w.appendChild(p);document.body.appendChild(w);call(p,'afterHTMLUnsafe','<b>x</b>',()=>p.remove());var r=d(w)+' p.parent '+(p.parentNode?p.parentNode.localName:'none');w.remove();return r;});
  tryit(tag+'2 after, the receiver moved into a tbody while converting',()=>{var w=document.createElement('div');var p=document.createElement('p');w.appendChild(p);var t=document.createElement('table');var tb=t.appendChild(document.createElement('tbody'));document.body.append(w,t);call(p,'afterHTMLUnsafe','<tr><td>z</td></tr>',()=>tb.appendChild(p));var r='old '+d(w)+' table '+d(t);w.remove();t.remove();return r;});
}
steps(false);steps(true);
document.getElementById('out').textContent=out.join('\n');

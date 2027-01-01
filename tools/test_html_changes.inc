/* Retained invalidations share mutation records with the listener, but loss
 * is recoverable for these readers and cannot discard listener delivery. */
static unsigned log_notifications;
static void log_notified(void *opaque, const os64_html_change_t *change)
{
    (void)opaque; (void)change; ++log_notifications;
}
static void t_change_log(void)
{
    size_t start_live = live;
    os64_html_document_t *d = parse("<body><div id=a><span id=b>old</span></div><p id=c></p>");
    HNode *a=id_in(d,"a"), *b=id_in(d,"b"), *c=id_in(d,"c");
    uint64_t version=os64_html_version(d);
    log_notifications=0;os64_html_observe(d,log_notified,NULL);
    check(os64_html_changes_bytes(d)==0,"log: no storage without readers");
    os64_html_reader_t *one=os64_html_reader_new(d,version), *two=os64_html_reader_new(d,version);
    check(one && two && !os64_html_reader_new(d,version+1),"log: independent readers, future refused");
    const os64_html_change_entry_t *entries=NULL;
    check(os64_html_changes(one,&entries)==0 && !entries,"log: empty current read");
    char name[]="data-x";
    check(os64_html_set_attr(d,a,name,"v",1)==0,"log: attribute change");
    name[5]='y';
    check(os64_html_set_attr(d,a,"data-x","v",1)==0 &&
          os64_html_set_text(d,b->first_child,"old",3)==0 &&
          os64_html_insert(d,a,b,NULL)==0 && os64_html_replace(d,a,b,b)==0,
          "log: same-value and same-place mutations succeed");
    check(log_notifications==7,"log: listener still receives no-op mutation records");
    check(os64_html_changes(one,&entries)==1 && entries && entries->target==a &&
          entries->kind==OS64_HTML_CHANGE_ATTR && !strcmp(entries->attr_name,"data-x") &&
          !strcmp(entries->attr_local,"data-x"),"log: copied attribute name, no no-op entries");
    check(os64_html_changes(two,&entries)==1,"log: second reader sees the same change");
    check(os64_html_changes(one,&entries)==0 && os64_html_changes_bytes(d)==0,
          "log: storage pruned after readers pass it");
    check(os64_html_set_ce(d,a,OS64_HTML_CE_CUSTOM)==0,"log: custom state change");
    check(os64_html_changes(one,&entries)==1 && entries->kind==OS64_HTML_CHANGE_STATE,
          "log: selector-visible custom state invalidates");
    (void)os64_html_changes(two,&entries);
    /* touch: the version moves every time and a STATE change of the node is
     * logged, a document node included; a foreign node is refused. */
    uint64_t touched=os64_html_version(d);
    check(os64_html_touch(d,(HNode *)d->document)==0 && os64_html_touch(d,(HNode *)d->document)==0 &&
          os64_html_version(d)==touched+2,"log: touch moves the version each time");
    check(os64_html_changes(one,&entries)==1 && entries->kind==OS64_HTML_CHANGE_STATE &&
          entries->target==d->document,"log: touch logs a STATE change of its node");
    (void)os64_html_changes(two,&entries);
    check(os64_html_touch(d,NULL)==OS64_HTML_BAD_ARGUMENT,"log: touch refuses no node");
    int64_t why=0;
    HNode *fragment=os64_html_create_fragment(d,&why);
    HNode *x=os64_html_create_element(d,OS64_HTML_NS_HTML,"i",&why), *y=os64_html_create_element(d,OS64_HTML_NS_HTML,"u",&why);
    check(fragment && x && y,"log: fragment fixture");
    check(!os64_html_insert(d,fragment,x,NULL) && !os64_html_insert(d,fragment,y,NULL),"log: fill fragment");
    (void)os64_html_changes(one,&entries); (void)os64_html_changes(two,&entries);
    check(!os64_html_insert(d,a,fragment,NULL) && !os64_html_insert(d,c,y,NULL),"log: drain then move a member");
    check(os64_html_changes(one,&entries)==4 && entries->target==fragment && entries->nremoved==2 &&
          entries->removed[0]==x && entries->removed[1]==y && entries->next->nadded==2 &&
          entries->next->added[0]==x && entries->next->added[1]==y,
          "log: fragment arrays preserve membership after sibling links change");
    (void)os64_html_changes(two,&entries);
    check(!os64_html_remove(d,b),"log: remove unheld subtree");
    check(os64_html_changes(one,&entries)==1 && entries->nremoved==1 &&
          entries->removed[0]==b && !strcmp(b->name,"span") && !strcmp(b->first_child->text,"old"),
          "log: removed subtree survives until readers pass");
    (void)os64_html_changes(two,&entries); (void)os64_html_changes(one,&entries);
    os64_html_reader_free(one); os64_html_reader_free(two);
    check(os64_html_changes_bytes(d)==0,"log: last reader releases storage");
    os64_html_document_free(d);
    check(live==start_live,"log: identities and payloads released");
}

/* STATE BITS AND THE SPARES (html.h, ELEMENT STATE; dom.c THE SPARES): a
 * state change names the bits that moved, other STATE changes name none,
 * and once the log has let go of plain entries a run of state changes
 * allocates nothing, as a focus move must not (FOCUS.md § 6). */
static void t_change_log_state(void)
{
    size_t start_live = live;
    os64_html_document_t *d = parse("<body><input id=a><input id=b>");
    HNode *a = id_in(d, "a"), *b = id_in(d, "b");
    os64_html_reader_t *r = os64_html_reader_new(d, os64_html_version(d));
    const os64_html_change_entry_t *entries = NULL;
    check(r && os64_html_set_state(d, a, OS64_HTML_STATE_FOCUS | OS64_HTML_STATE_FOCUS_WITHIN) == 0 &&
              os64_html_set_state(d, a, OS64_HTML_STATE_FOCUS_WITHIN) == 0,
          "state: focus bits are bits set_state takes");
    check(os64_html_set_state(d, a, 1u << 7) == OS64_HTML_BAD_ARGUMENT, "state: an unnamed bit is refused");
    check(os64_html_changes(r, &entries) == 2 && entries->kind == OS64_HTML_CHANGE_STATE &&
              entries->state_moved == (OS64_HTML_STATE_FOCUS | OS64_HTML_STATE_FOCUS_WITHIN) &&
              entries->next->state_moved == OS64_HTML_STATE_FOCUS,
          "state: each entry names the bits that moved");
    check(os64_html_touch(d, a) == 0 && os64_html_changes(r, &entries) == 1 && entries->state_moved == 0,
          "state: touch names no bits");
    // Warm the spares: two moves, read, so the log lets their entries go.
    for (int i = 0; i < 2; i++) {
        (void)os64_html_set_state(d, a, i % 2 ? OS64_HTML_STATE_FOCUS : 0);
        (void)os64_html_set_state(d, b, i % 2 ? 0 : OS64_HTML_STATE_FOCUS);
        (void)os64_html_changes(r, &entries);
    }
    size_t allocs = allocations, arena = d->arena_bytes;
    for (int i = 0; i < 20; i++) {
        (void)os64_html_set_state(d, a, i % 2 ? OS64_HTML_STATE_FOCUS : 0);
        (void)os64_html_set_state(d, b, i % 2 ? 0 : OS64_HTML_STATE_FOCUS);
        check(os64_html_changes(r, &entries) == 2, "state: each move is read");
    }
    check(allocations == allocs && d->arena_bytes == arena, "state: a steady run of moves allocates nothing");
    os64_html_reader_free(r);
    check(os64_html_changes_bytes(d) == 0 && d->arena_bytes < arena, "state: the last reader frees the spares");
    os64_html_document_free(d);
    check(live == start_live, "state: everything released");
}

/* THE VERSION BEYOND THE STATE (core.c os64_html_version_beyond_state):
 * a STATE change whose moved bits are USER_ACTION's alone leaves it; one
 * that moves any other bit, mixed with those or not, moves it, as a touch
 * does. */
static void t_version_beyond_state(void)
{
    size_t start_live = live;
    os64_html_document_t *d = parse("<body><input id=a>");
    HNode *a = id_in(d, "a");
    check(os64_html_version_beyond_state(NULL) == 0, "beyond state: no document answers zero");
    uint64_t v = os64_html_version(d), b = os64_html_version_beyond_state(d);
    check(b == v, "beyond state: a parsed document's equals its version");
    os64_html_set_state(d, a, OS64_HTML_STATE_USER_ACTION);
    check(os64_html_version(d) == v + 1 && os64_html_version_beyond_state(d) == b,
          "beyond state: the user action bits alone leave it");
    os64_html_set_state(d, a, OS64_HTML_STATE_FOCUS | OS64_HTML_STATE_FULLSCREEN);
    check(os64_html_version(d) == v + 2 && os64_html_version_beyond_state(d) == b + 1,
          "beyond state: those bits and the fullscreen bit moved together move it");
    os64_html_set_state(d, a, OS64_HTML_STATE_FOCUS);
    check(os64_html_version_beyond_state(d) == b + 2, "beyond state: the fullscreen bit alone moves it");
    os64_html_set_state(d, a, OS64_HTML_STATE_FOCUS);
    check(os64_html_version(d) == v + 3, "beyond state: bits set as they stand move nothing");
    check(os64_html_touch(d, a) == 0 && os64_html_version_beyond_state(d) == b + 3, "beyond state: a touch moves it");
    os64_html_document_free(d);
    check(live == start_live, "beyond state: everything released");
}

/* THE SPARES (dom.c log_let_go, log_spare_take): a plain entry the log
 * lets go of, pruned or merged away, is kept for the next plain change
 * (one with no names and no nodes, as a STATE's and a TEXT's are), up to
 * LOG_SPARES (32); past that it is freed. */
static void t_change_log_spares(void)
{
    size_t start_live = live;
    char html[600] = "<body><input id=a><input id=b><p id=t>x</p><p id=u>y</p><p id=many>";
    for (int i = 0; i < 40; i++)
        strcat(html, "<i></i>");
    os64_html_document_t *d = parse(html);
    HNode *many[40], *m = id_in(d, "many")->first_child;
    for (int i = 0; i < 40; i++, m = m->next)
        many[i] = m;
    HNode *a = id_in(d, "a"), *b = id_in(d, "b"), *t = id_in(d, "t")->first_child, *u = id_in(d, "u")->first_child;
    os64_html_reader_t *r = os64_html_reader_new(d, os64_html_version(d));
    const os64_html_change_entry_t *entries = NULL;
    // The log's index grown to forty first, by entries that are not plain,
    // so that its bytes are not counted below.
    for (int i = 0; i < 40; i++)
        (void)os64_html_set_attr(d, many[i], "x", "1", 1);
    (void)os64_html_changes(r, &entries); (void)os64_html_changes(r, &entries);
    // Forty plain entries, an element each (one element's would merge),
    // read, then let go at the next read: 32 stay as spares, and the arena
    // holds them.
    size_t arena0 = d->arena_bytes;
    for (int i = 0; i < 40; i++)
        (void)os64_html_set_state(d, many[i], OS64_HTML_STATE_FOCUS);
    size_t arena40 = d->arena_bytes;
    check(os64_html_changes(r, &entries) == 40, "spares: forty entries are read");
    (void)os64_html_changes(r, &entries);
    size_t one = (arena40 - arena0) / 40;
    check(one > 0 && d->arena_bytes == arena0 + 32 * one, "spares: thirty-two are kept, the rest freed");
    // Thirty-two plain changes take them, a TEXT first (which may cost
    // bytes of its own besides its entry, so the STATEs after it are
    // counted): the thirty-third takes an entry's bytes, so the TEXT took
    // a spare.
    check(os64_html_set_text(d, t, "z", 1) == 0, "spares: a text replaced");
    size_t before = d->arena_bytes;
    for (int i = 0; i < 31; i++)
        (void)os64_html_set_state(d, many[i], 0);
    check(d->arena_bytes == before, "spares: thirty-one STATEs after a TEXT take the rest");
    (void)os64_html_set_state(d, a, OS64_HTML_STATE_FOCUS_WITHIN);
    check(d->arena_bytes == before + one, "spares: the thirty-third takes an entry's bytes");
    // A merge lets the entry it replaces go into the spares: with no
    // spares (a new reader, the last one gone), a text replaced twice with
    // another entry between holds one entry, and the one let go serves the
    // new one, so the second replacement, of one character by one, costs
    // nothing where the first cost its entry.
    os64_html_reader_free(r);
    r = os64_html_reader_new(d, os64_html_version(d));
    before = d->arena_bytes;
    (void)os64_html_set_text(d, u, "2", 1);
    size_t text_fresh = d->arena_bytes - before;
    (void)os64_html_set_state(d, b, OS64_HTML_STATE_FOCUS);
    before = d->arena_bytes;
    (void)os64_html_set_text(d, u, "3", 1);
    size_t text_merged = d->arena_bytes - before;
    check(text_fresh > 0 && text_merged == 0 && os64_html_changes(r, &entries) == 2,
          "spares: a merged text's old entry serves the new one");
    os64_html_reader_free(r);
    check(os64_html_changes_bytes(d) == 0, "spares: the last reader frees them");
    os64_html_document_free(d);
    check(live == start_live, "spares: everything released");
}

/* MERGING (dom.c, log_merge): an attribute set again, a text replaced again
 * or the same state bits moved again takes the place of its entry, moved to
 * the tail, unless a CHILDREN entry lies after it. */
static void t_change_log_merge(void)
{
    size_t start_live = live;
    os64_html_document_t *d = parse("<body><div id=a>text</div><p id=c></p>");
    HNode *a=id_in(d,"a"), *c=id_in(d,"c");
    uint64_t version=os64_html_version(d);
    os64_html_reader_t *r=os64_html_reader_new(d,version), *early=os64_html_reader_new(d,version);
    check(r && early,"merge: readers");
    char value[16];
    for(int i=0;i<60;i++){
        int n=snprintf(value,sizeof(value),"v%d",i);
        os64_html_set_attr(d,a,"style",value,(size_t)n);
    }
    const os64_html_change_entry_t *entries=NULL;
    check(os64_html_changes(r,&entries)==1 && entries->target==a && entries->version==os64_html_version(d),
          "merge: sixty writes of one attribute hold one entry, at the newest version");
    for(int i=0;i<12;i++){
        int n=snprintf(value,sizeof(value),"w%d",i);
        os64_html_set_attr(d,i%2?c:a,"style",value,(size_t)n);
        os64_html_set_attr(d,a,"class",value,(size_t)n);
    }
    check(os64_html_changes(r,&entries)==3,"merge: interleaved writes merge per element and attribute");
    /* A hundred names on one element, each written twice: the index's
     * probe chains certainly share slots at this load, so only the match's
     * own comparison of the name (log_same) keeps two attributes apart. */
    for(int round=0;round<2;round++)
        for(int i=0;i<100;i++){
            char name[24];
            snprintf(name,sizeof(name),"data-n%d",i);
            os64_html_set_attr(d,a,name,round?"y":"x",1);
        }
    {
        int64_t n=os64_html_changes(r,&entries);
        bool names[100]={false}, distinct=true;
        for(const os64_html_change_entry_t *e=entries;e;e=e->next){
            int k=-1;
            if(e->attr_name && sscanf(e->attr_name,"data-n%d",&k)==1 && k>=0 && k<100 && !names[k]) names[k]=true;
            else distinct=false;
        }
        check(n==100 && distinct,"merge: a hundred attributes of one element, written twice, hold one entry each");
    }
    os64_html_set_text(d,a->first_child,"one",3);
    check(os64_html_changes(r,&entries)==1 && entries->kind==OS64_HTML_CHANGE_TEXT,
          "merge: first text update visible while the early reader retains it");
    os64_html_set_text(d,a->first_child,"two",3);
    check(os64_html_changes(r,&entries)==1 && entries->kind==OS64_HTML_CHANGE_TEXT &&
          entries->version==os64_html_version(d),"merge: a reader caught up before the next text update sees it again");
    os64_html_set_attr(d,a,"title","x",1);
    int64_t why=0;
    HNode *span=os64_html_create_element(d,OS64_HTML_NS_HTML,"span",&why);
    check(span && !os64_html_insert(d,a,span,NULL),"merge: a child added");
    os64_html_set_attr(d,a,"title","y",1);
    check(os64_html_changes(r,&entries)==3 && entries->kind==OS64_HTML_CHANGE_ATTR &&
          entries->next->kind==OS64_HTML_CHANGE_CHILDREN && entries->next->next->kind==OS64_HTML_CHANGE_ATTR,
          "merge: an entry before a CHILDREN entry keeps its place");
    // The early reader has read none of it: one entry for each target and
    // attribute (style on a and c, class on a, the hundred names on a, the
    // text, title before and after the child, the child).
    check(os64_html_changes(early,&entries)==107,"merge: a reader behind reads one entry where there were several");
    os64_html_set_attr(d,a,"title","z",1);
    check(os64_html_changes(early,&entries)==1 && entries->target==a && !strcmp(entries->attr_name,"title"),
          "merge: a change read once is read again once merged");
    // The state bits of two elements moved back and forth, as the pointer
    // crossing them does: one entry for each element and each set of bits.
    (void)os64_html_changes(early,&entries); (void)os64_html_changes(r,&entries);
    for(int i=0;i<60;i++){
        os64_html_set_state(d,a,i%2?0:OS64_HTML_STATE_HOVER);
        os64_html_set_state(d,c,i%2?OS64_HTML_STATE_HOVER:0);
    }
    check(os64_html_changes(r,&entries)==2,"merge: a state moved again holds one entry an element");
    os64_html_set_state(d,a,OS64_HTML_STATE_ACTIVE);
    os64_html_set_state(d,a,0);
    os64_html_set_state(d,a,OS64_HTML_STATE_HOVER);
    check(os64_html_changes(early,&entries)==3,"merge: other bits of the same element are an entry of their own");
    bool named=true;
    for(const os64_html_change_entry_t *e=entries;e;e=e->next)
        named=named && e->kind==OS64_HTML_CHANGE_STATE &&
              (e->state_moved==OS64_HTML_STATE_HOVER || (e->target==a && e->state_moved==OS64_HTML_STATE_ACTIVE));
    check(named && entries->target==c,"merge: each entry names its own bits, in the order last moved");
    (void)os64_html_changes(r,&entries);
    os64_html_reader_free(r); os64_html_reader_free(early);
    check(os64_html_changes_bytes(d)==0,"merge: storage released");
    os64_html_document_free(d);
    check(live==start_live,"merge: identities and payloads released");
    /* At scale, through the index (log_index): three hundred elements each
     * written twice, interleaved, and a CHILDREN entry between two rounds. */
    static char many[300*16+64];
    size_t at=(size_t)snprintf(many,sizeof(many),"<body>");
    for(int i=0;i<300;i++) at+=(size_t)snprintf(many+at,sizeof(many)-at,"<p id=m%d></p>",i);
    d=parse(many);
    r=os64_html_reader_new(d,os64_html_version(d));
    HNode *els[300];
    for(int i=0;i<300;i++){ char id[16]; snprintf(id,sizeof(id),"m%d",i); els[i]=id_in(d,id); }
    for(int round=0;round<2;round++)
        for(int i=0;i<300;i++){ int n=snprintf(value,sizeof(value),"r%d",round); os64_html_set_attr(d,els[i],"style",value,(size_t)n); }
    check(os64_html_changes(r,&entries)==300,"merge: three hundred elements written twice hold three hundred entries");
    for(int i=0;i<300;i++) os64_html_set_attr(d,els[i],"class","a",1);
    int64_t why2=0;
    HNode *child=os64_html_create_element(d,OS64_HTML_NS_HTML,"i",&why2);
    check(child && !os64_html_insert(d,els[0],child,NULL),"merge: a child added between rounds");
    for(int i=0;i<300;i++) os64_html_set_attr(d,els[i],"class","b",1);
    check(os64_html_changes(r,&entries)==601,"merge: entries before the CHILDREN entry keep their place, those after merge");
    os64_html_reader_free(r);
    os64_html_document_free(d);
    check(live==start_live,"merge: at scale, nothing retained");
}

/* A lost reader holds nothing back (dom.c, log_reader_lost): with no
 * other reader, the changes after its loss keep no entry, and it still
 * reads -1 once, then follows from where it is. */
static void t_change_log_lost_reader(void)
{
    size_t start_live=live;
    os64_html_document_t *d=parse("<body><div id=a></div>");
    HNode *a=id_in(d,"a");
    os64_html_reader_t *r=os64_html_reader_new(d,os64_html_version(d));
    const os64_html_change_entry_t *entries=NULL;
    os64_html_changes_limit(d,0);
    check(r && !os64_html_set_attr(d,a,"x","a",1),"lost reader: lost");
    os64_html_changes_limit(d,65536);
    check(!os64_html_set_attr(d,a,"x","b",1) && !os64_html_set_attr(d,a,"y","c",1) &&
          os64_html_changes_bytes(d)==0,"lost reader: holds nothing back");
    check(os64_html_changes(r,&entries)==-1 && !entries,"lost reader: still reads its loss");
    check(!os64_html_set_attr(d,a,"x","d",1) && os64_html_changes(r,&entries)==1 &&
          entries && !strcmp(entries->attr_name,"x"),"lost reader: then follows from where it is");
    /* A reader made while only a lost one is registered starts after what
     * was not kept, and reads only what follows. */
    os64_html_changes_limit(d,0);
    check(!os64_html_set_attr(d,a,"x","e",1),"lost reader: lost again");
    os64_html_changes_limit(d,65536);
    check(!os64_html_set_attr(d,a,"y","f",1),"lost reader: a change kept for nobody");
    os64_html_reader_t *late=os64_html_reader_new(d,os64_html_version(d));
    check(late && !os64_html_set_attr(d,a,"z","g",1) && os64_html_changes(late,&entries)==1 &&
          entries && !strcmp(entries->attr_name,"z"),"lost reader: a reader made after reads what follows");
    /* Beside a reader that is not lost, a lost one holds back nothing the
     * other has read. */
    os64_html_changes_limit(d,0);
    check(!os64_html_set_attr(d,a,"x","h",1),"lost reader: lost once more");
    os64_html_changes_limit(d,65536);
    (void)os64_html_changes(late,&entries);
    // The log is pruned when it is next read: by then the reader that is
    // not lost has passed every entry, and the lost one holds none back.
    check(!os64_html_set_attr(d,a,"y","i",1) && os64_html_changes(late,&entries)==1 &&
          os64_html_changes(late,&entries)==0 && os64_html_changes_bytes(d)==0,
          "lost reader: beside a reader that read, nothing is held");
    os64_html_reader_free(late);
    os64_html_reader_free(r);
    os64_html_document_free(d);
    check(live==start_live,"lost reader: nothing retained");
}

static void t_change_log_loss(void)
{
    size_t start_live=live;
    os64_html_document_t *d=parse("<body><div id=a><span id=b></span></div>");
    HNode *a=id_in(d,"a"), *b=id_in(d,"b");
    os64_html_reader_t *fast=os64_html_reader_new(d,os64_html_version(d));
    os64_html_reader_t *slow=os64_html_reader_new(d,os64_html_version(d));
    const os64_html_change_entry_t *entries=NULL;
    check(!os64_html_set_attr(d,a,"x","a",1),"log loss: first change");
    size_t single=os64_html_changes_bytes(d);
    os64_html_changes_limit(d,single);
    check(os64_html_changes(fast,&entries)==1,"log loss: fast reader current");
    // Another attribute, so that the first entry is evicted and not merged
    // (log_merge): a merged entry loses no reader anything.
    check(!os64_html_set_attr(d,a,"w","b",1) && os64_html_changes_bytes(d)<=single,
          "log loss: cap includes allocation overhead");
    check(os64_html_changes(fast,&entries)==1 && os64_html_changes(slow,&entries)==-1 && !entries,
          "log loss: only reader behind eviction reports gap");
    check(os64_html_changes(slow,&entries)==0,"log loss: gap acknowledges current version");
    os64_html_changes_limit(d,0);
    check(!os64_html_set_attr(d,a,"x","c",1) && os64_html_changes_bytes(d)==0 &&
          os64_html_changes(fast,&entries)==-1,"log loss: disabled retention is explicit loss");
    (void)os64_html_changes(slow,&entries);
    os64_html_changes_limit(d,65536);
    /* Remove allocates nothing for the tree: fail the log's allocation. */
    log_notifications=0;os64_html_observe(d,log_notified,NULL);
    fail_at=allocations+1;
    int64_t removed=os64_html_remove(d,b);
    fail_at=0;
    check(removed==OS64_HTML_OK && !d->refusal && log_notifications==1 &&
          os64_html_changes(fast,&entries)==-1,
          "log loss: OOM cannot undo or refuse the mutation");
    (void)os64_html_changes(slow,&entries);
    check(!os64_html_set_attr(d,a,"x","d",1) && os64_html_changes(fast,&entries)==1,
          "log loss: recover after OOM");
    (void)os64_html_changes(slow,&entries);
    os64_html_changes_limit(d,single);
    os64_html_attr_change_t pair[]={{.name="x",.value="e",.value_len=1},
                                    {.name="y",.value="f",.value_len=1}};
    uint64_t before=os64_html_version(d);
    check(!os64_html_set_attrs(d,a,pair,2) && os64_html_version(d)==before+1,
          "log loss: one atomic verb produces multiple records at one version");
    check(os64_html_changes(fast,&entries)==-1 && !entries &&
          os64_html_changes(slow,&entries)==-1 && !entries,
          "log loss: partial eviction of one version cannot look like a complete diff");
    os64_html_reader_free(fast); os64_html_reader_free(slow);
    os64_html_reader_t *late=os64_html_reader_new(d,1);
    check(late && os64_html_changes(late,&entries)==-1,"log loss: unrecorded history is not an empty diff");
    os64_html_reader_free(late); os64_html_document_free(d);
    check(live==start_live,"log loss: no retained allocation");
}

static void t_change_log_parser(void)
{
    size_t start_live=live;
    os64_html_options_t opt=os64_html_options_default();opt.charset="utf-8";
    os64_html_parser_t *p=os64_html_parser_new(&opt);
    feed_past_window(p);
    const char *start="<!doctype html><body><p>";
    check(!os64_html_parser_feed(p,start,strlen(start)),"log parser: initial chunk");
    os64_html_document_t *d=(os64_html_document_t *)os64_html_parser_document(p);
    os64_html_reader_t *r=os64_html_reader_new(d,os64_html_version(d));
    const char *next="hello</p><div class=x>world</div>";
    check(!os64_html_parser_feed(p,next,strlen(next)),"log parser: next chunk");
    const os64_html_change_entry_t *e=NULL;
    int64_t count=os64_html_changes(r,&e);bool text=false,children=false;
    for (const os64_html_change_entry_t *at=e;at;at=at->next) {
        text |= at->kind==OS64_HTML_CHANGE_TEXT;
        children |= at->kind==OS64_HTML_CHANGE_CHILDREN;
    }
    check(count>2 && text && children,"log parser: multiple entries within one feed version");
    char run[4096];
    memset(run,'x',sizeof(run));
    size_t before=allocations;
    check(!os64_html_parser_feed(p,run,sizeof(run)),"log parser: long text run");
    check(allocations-before<64,"log parser: text buffer growth and log entries are bounded for a 4 KiB run");
    check(os64_html_changes(r,&e)==2 && e->kind==OS64_HTML_CHANGE_CHILDREN &&
          e->next->kind==OS64_HTML_CHANGE_TEXT && e->next->target->text_len==sizeof(run),
          "log parser: insertion and coalesced text for the entire run");
    os64_html_reader_free(r);
    d=os64_html_parser_finish(p);os64_html_document_free(d);
    check(live==start_live,"log parser: no retained allocation");
}

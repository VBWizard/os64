/* THE SAMPLED SET (docs/design/pending/MEMBERS.md § The sampled set): every
 * own name of every prototype on an img element's chain and on a
 * MouseEvent's (createEvent's), Object.prototype left out, against what
 * Chrome 159 has on the same walk (tools/members/chrome159_sampled.tsv),
 * and a style object's own names against Chrome's
 * (tools/members/chrome159_style_names.txt).
 * Each name one has and the other lacks must be in
 * tools/members/differences.txt for the agent the walk ran under, with its
 * reason; a listed name that no longer differs fails too, so the list
 * cannot go stale. MEMBERS_PRINT=1 prints both lists with their counts. */

static const char *members_agent;
static const char *members_agent_of(void *opaque)
{
    (void)opaque;
    return members_agent;
}

/* A file under tools/members/ read whole, or NULL with a check failed. */
static char *members_file(const char *name)
{
    char path[256];
    snprintf(path, sizeof(path), "tools/members/%s", name);
    FILE *file = fopen(path, "rb");
    check(file != NULL, path);
    if (file == NULL) return NULL;
    fseek(file, 0, SEEK_END);
    long length = ftell(file);
    fseek(file, 0, SEEK_SET);
    char *text = malloc((size_t)length + 1);
    if (text == NULL || fread(text, 1, (size_t)length, file) != (size_t)length) abort();
    text[length] = 0;
    fclose(file);
    return text;
}

/* The next line of `*at` without its newline, NULL at the end; '#' lines
 * and blank lines are skipped. */
static char *members_line(char **at)
{
    while (**at) {
        char *line = *at, *end = strchr(line, '\n');
        if (end != NULL) { *end = 0; *at = end + 1; } else *at = line + strlen(line);
        if (line[0] != '#' && line[0] != 0) return line;
    }
    return NULL;
}

/* Field `n` (from 0) of a tab-separated line, copied into `out`. */
static bool members_field(const char *line, int n, char *out, size_t cap)
{
    for (; n > 0; n--) {
        line = strchr(line, '\t');
        if (line == NULL) return false;
        line++;
    }
    size_t length = strcspn(line, "\t");
    if (length >= cap) return false;
    memcpy(out, line, length);
    out[length] = 0;
    return true;
}

/* The walk, run under `agent` (NULL for yonder's own), its differences
 * from Chrome's returned as "<chain>\t<absent|extra>\t<name>" lines. */
static char *members_walk(const char *agent)
{
    char *capture = members_file("chrome159_sampled.tsv");
    if (capture == NULL) return NULL;
    size_t cap = strlen(capture) * 4 + 4096, used = 0;
    char *source = malloc(cap);
    if (source == NULL) abort();
    used += (size_t)snprintf(source + used, cap - used, "var chrome={img:[],MouseEvent:[]};");
    char *at = capture, *line, chain[32], name[128];
    while ((line = members_line(&at)) != NULL)
        if (members_field(line, 0, chain, sizeof(chain)) && members_field(line, 2, name, sizeof(name)))
            used += (size_t)snprintf(source + used, cap - used, "chrome['%s'].push('%s');", chain, name);
    free(capture);
    char *style = members_file("chrome159_style_names.txt");
    if (style == NULL) { free(source); return NULL; }
    if (used + strlen(style) * 4 + 4096 > cap) {
        cap = used + strlen(style) * 4 + 8192;
        if ((source = realloc(source, cap)) == NULL) abort();
    }
    used += (size_t)snprintf(source + used, cap - used, "chrome.style=[];");
    at = style;
    while ((line = members_line(&at)) != NULL)
        used += (size_t)snprintf(source + used, cap - used, "chrome.style.push('%s');", line);
    free(style);
    if (used + 4096 > cap && (source = realloc(source, cap = used + 4096)) == NULL) abort();
    snprintf(source + used, cap - used,
        "function names(o){var s=new Set(),p=Object.getPrototypeOf(o);"
        "while(p&&p!==Object.prototype){Object.getOwnPropertyNames(p).forEach(function(k){if(k!=='constructor')s.add(k);});"
        "p=Object.getPrototypeOf(p);}return s;}"
        "var out=[],have={img:names(document.createElement('img')),MouseEvent:names(document.createEvent('MouseEvent')),"
        "style:new Set(Object.getOwnPropertyNames(document.createElement('div').style))};"
        "Object.keys(chrome).forEach(function(c){var theirs=new Set(chrome[c]);"
        "theirs.forEach(function(k){if(!have[c].has(k))out.push(c+'\\tabsent\\t'+k);});"
        "have[c].forEach(function(k){if(!theirs.has(k))out.push(c+'\\textra\\t'+k);});"
        "out.push(c+'\\tcount\\t'+theirs.size+' '+have[c].size);});"
        "var d=document.createElement('div');d.id='members-out';d.setAttribute('data-out',out.join('\\n'));"
        "document.body.appendChild(d);");
    os64_dom_options_t options = os64_dom_default_options();
    options.shadow_trees = true;
    DomFixture f = fixture_new(&options);
    char *result = NULL;
    if (fixture_ready(&f)) {
        members_agent = agent;
        if (agent != NULL) os64_dom_set_user_agent(f.binding, members_agent_of, NULL);
        if (dom_script(&f, source, agent != NULL ? "members-walk-chrome" : "members-walk-yonder")) {
            os64_html_node_t *node = native_id(f.document->document, "members-out");
            const os64_html_attr_t *attr = node != NULL ? os64_html_attr(node, "data-out") : NULL;
            if (attr != NULL) result = strdup(attr->value);
        }
        fixture_free(&f);
    }
    free(source);
    check(result != NULL, "the sampled set's walk reports");
    return result;
}

/* Whether differences.txt lists `chain side name` for `agent`. */
static bool members_listed(const char *differences, const char *agent, const char *chain, const char *side,
                           const char *name)
{
    char *copy = strdup(differences), *at = copy, *line, f[4][128];
    bool listed = false;
    while (!listed && (line = members_line(&at)) != NULL)
        listed = members_field(line, 0, f[0], sizeof(f[0])) && members_field(line, 1, f[1], sizeof(f[1])) &&
                 members_field(line, 2, f[2], sizeof(f[2])) && members_field(line, 3, f[3], sizeof(f[3])) &&
                 !strcmp(f[0], agent) && !strcmp(f[1], chain) && !strcmp(f[2], side) && !strcmp(f[3], name);
    free(copy);
    return listed;
}

static void dom_members_sampled_cases(void)
{
    char *differences = members_file("differences.txt");
    if (differences == NULL) return;
    bool print = getenv("MEMBERS_PRINT") != NULL;
    static const struct { const char *label, *agent; } kAgents[] = {{"yonder", NULL}, {"chrome", MEMBERS_UA_CHROME}};
    for (size_t a = 0; a < sizeof(kAgents) / sizeof(kAgents[0]); a++) {
        char *walk = members_walk(kAgents[a].agent);
        if (walk == NULL) continue;
        /* Every difference the walk found is listed. */
        char *at = walk, *line, chain[32], side[16], name[128];
        unsigned unlisted = 0;
        while ((line = members_line(&at)) != NULL) {
            if (!members_field(line, 0, chain, sizeof(chain)) || !members_field(line, 1, side, sizeof(side)) ||
                !members_field(line, 2, name, sizeof(name)))
                continue;
            if (print) printf("MEMBERS %s\t%s\t%s\t%s\n", kAgents[a].label, chain, side, name);
            if (!strcmp(side, "count")) continue;
            if (!members_listed(differences, kAgents[a].label, chain, side, name)) {
                fprintf(stderr, "members: %s %s %s %s differs from Chrome 159 and is not in differences.txt\n",
                        kAgents[a].label, chain, side, name);
                unlisted++;
            }
        }
        check(unlisted == 0, "every name of the sampled set that differs from Chrome 159 is listed");
        /* Every listed difference still differs. The walk's text is
         * whole again: members_line cut it. */
        free(walk);
        walk = members_walk(kAgents[a].agent);
        if (walk == NULL) continue;
        char *listing = strdup(differences);
        unsigned stale = 0;
        at = listing;
        while ((line = members_line(&at)) != NULL) {
            char agent[16], wanted[256];
            if (!members_field(line, 0, agent, sizeof(agent)) || strcmp(agent, kAgents[a].label) ||
                !members_field(line, 1, chain, sizeof(chain)) || !members_field(line, 2, side, sizeof(side)) ||
                !members_field(line, 3, name, sizeof(name)))
                continue;
            snprintf(wanted, sizeof(wanted), "%s\t%s\t%s", chain, side, name);
            bool found = false;
            for (const char *w = walk; !found && (w = strstr(w, wanted)) != NULL; w++)
                found = (w == walk || w[-1] == '\n') && (w[strlen(wanted)] == '\n' || w[strlen(wanted)] == 0);
            if (!found) {
                fprintf(stderr, "members: differences.txt lists %s %s %s %s, which no longer differs\n",
                        kAgents[a].label, chain, side, name);
                stale++;
            }
        }
        free(listing);
        free(walk);
        check(stale == 0, "every listed difference of the sampled set still differs");
    }
    free(differences);
}

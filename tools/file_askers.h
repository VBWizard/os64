/* file_askers.h — who may read a file of this machine, for the hosts of the
 * jobs that read one (yonder's local_read.h). Each row is a document's
 * origin as libway makes it; `may` is what Chrome 159 and Firefox answer
 * for a classic script, a font, a sheet and a picture alike (DEBTS.md has
 * the cells yonder differs in). */
#ifndef OS64_TOOLS_FILE_ASKERS_H
#define OS64_TOOLS_FILE_ASKERS_H

#include "way/origin.h"

typedef struct { const char *who, *url; bool may; } file_asker_t;

/* A srcdoc: or about:blank frame holds the origin of the document that made
 * it, so its row is that document's own; a sandboxed document's origin and a
 * data: one's are opaque and made from no file, whatever the address. */
static const file_asker_t kFileAskers[] = {
    {"a page over https, and its srcdoc: and about:blank frames", "https://a.test/p", false},
    {"a page over http", "http://a.test/p", false},
    {"a blob: document of a page over https", "blob:https://a.test/1", false},
    {"a data: document, or a sandboxed one", "data:text/html,x", false},
    {"a blob: document of an opaque origin", "blob:null/1", false},
    {"about:blank opened by nobody", "about:blank", false},
    {"an address that is none", "", false},
    {"a file: page, and its srcdoc: and about:blank frames", "file:///home/p.html", true},
};
#define FILE_ASKERS (sizeof(kFileAskers) / sizeof(kFileAskers[0]))

#endif

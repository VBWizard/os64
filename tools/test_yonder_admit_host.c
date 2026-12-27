// yonder's door and question words (userland/apps/yonder/admit.c), on the
// host: every row of WINDOW_OPEN.md's table of doors that admit decides,
// and the words, the cut and the bytes they may hold.

#include <stdio.h>
#include <string.h>

#include "../userland/apps/yonder/admit.h"

static int s_checks, s_failed;

static void check(int ok, const char *what)
{
    s_checks++;
    if (!ok) {
        s_failed++;
        printf("FAIL: %s\n", what);
    }
}

static void door(const char *ft, const char *t, const char *base, const char *rel, admit_door_t want,
                 int noreferrer, const char *what)
{
    admit_t a = admit_door(ft, t, base, rel);
    check(a.door == want && a.noreferrer == (noreferrer != 0), what);
}

static void doors(void)
{
    // No target anywhere, and the keywords for the windows there are.
    door(NULL, NULL, NULL, NULL, ADMIT_IN_PLACE, 0, "door: no target");
    door(NULL, "", NULL, NULL, ADMIT_IN_PLACE, 0, "door: empty target");
    door(NULL, "_self", NULL, NULL, ADMIT_IN_PLACE, 0, "door: _self");
    door(NULL, "_parent", NULL, NULL, ADMIT_PARENT, 0, "door: _parent");
    door(NULL, "_Parent", NULL, "noreferrer", ADMIT_PARENT, 1, "door: _Parent, case ignored");
    door(NULL, "_top", NULL, NULL, ADMIT_TOP, 0, "door: _top");
    door(NULL, "_TOP", NULL, NULL, ADMIT_TOP, 0, "door: _TOP, case ignored");
    // _blank, case ignored, unlinked by default.
    door(NULL, "_blank", NULL, NULL, ADMIT_BLANK_UNLINKED, 0, "door: _blank");
    door(NULL, "_BlAnK", NULL, NULL, ADMIT_BLANK_UNLINKED, 0, "door: _BlAnK");
    door(NULL, "_blanks", NULL, NULL, ADMIT_NAMED, 0, "door: _blanks is a name");
    door(NULL, "_blan", NULL, NULL, ADMIT_NAMED, 0, "door: _blan is a name");
    door(NULL, "_selfish", NULL, NULL, ADMIT_NAMED, 0, "door: _selfish is a name");
    door(NULL, "main", NULL, NULL, ADMIT_NAMED, 0, "door: a name");
    // rel.
    door(NULL, "_blank", NULL, "opener", ADMIT_BLANK_LINKED, 0, "door: rel=opener links");
    door(NULL, "_blank", NULL, "  help OPENER\tnext ", ADMIT_BLANK_LINKED, 0, "door: opener among tokens");
    door(NULL, "_blank", NULL, "openers", ADMIT_BLANK_UNLINKED, 0, "door: openers is not opener");
    door(NULL, "_blank", NULL, "noopener", ADMIT_BLANK_UNLINKED, 0, "door: noopener");
    door(NULL, "_blank", NULL, "opener noopener", ADMIT_BLANK_UNLINKED, 0, "door: noopener wins over opener");
    door(NULL, "_blank", NULL, "noreferrer opener", ADMIT_BLANK_UNLINKED, 1, "door: noreferrer wins over opener");
    door(NULL, "_blank", NULL, "noreferrer", ADMIT_BLANK_UNLINKED, 1, "door: noreferrer sends none");
    door(NULL, "_blank", NULL, "NoReferrer", ADMIT_BLANK_UNLINKED, 1, "door: NoReferrer, case ignored");
    door(NULL, NULL, NULL, "noreferrer", ADMIT_IN_PLACE, 1, "door: noreferrer in place");
    door(NULL, "main", NULL, "opener", ADMIT_NAMED, 0, "door: opener does not make a name blank");
    // Which target wins.
    door(NULL, NULL, "_blank", NULL, ADMIT_BLANK_UNLINKED, 0, "door: base target _blank");
    door(NULL, "_self", "_blank", NULL, ADMIT_IN_PLACE, 0, "door: the element's target wins over base");
    door(NULL, "", "_blank", NULL, ADMIT_IN_PLACE, 0, "door: an empty target still wins over base");
    door("_blank", "_self", NULL, NULL, ADMIT_BLANK_UNLINKED, 0, "door: formtarget wins over target");
    door("_self", "_blank", "_blank", NULL, ADMIT_IN_PLACE, 0, "door: formtarget wins over both");
    door("", NULL, "_blank", NULL, ADMIT_IN_PLACE, 0, "door: an empty formtarget wins over base");
    door(NULL, NULL, "main", NULL, ADMIT_NAMED, 0, "door: base names a target");
}

static void words_are(const char *origin, const char *address, const char *want, const char *what)
{
    char out[256];
    memset(out, 'Z', sizeof(out));
    admit_words(out, sizeof(out), origin, address);
    int ok = strcmp(out, want) == 0;
    if (!ok)
        printf("  got \"%s\"\n  want \"%s\"\n", out, want);
    check(ok, what);
}

static void words(void)
{
    words_are("https://a.test", "https://b.test/x?y#z", "https://a.test wants to open a window at b.test. Open it?",
              "words: a host");
    words_are("https://a.test:8443", "http://u:p@b.test:81/", "https://a.test:8443 wants to open a window at b.test. Open it?",
              "words: the origin's port kept, the address's user and port not");
    words_are("https://a.test", "", "https://a.test wants to open a window. Open it?", "words: no address");
    words_are("https://a.test", NULL, "https://a.test wants to open a window. Open it?", "words: a NULL address");
    words_are("https://a.test", "about:blank", "https://a.test wants to open a window. Open it?", "words: about:blank");
    words_are("https://a.test", "file:///tests/pages/x.html", "https://a.test wants to open a window. Open it?",
              "words: file: has no host");
    words_are("https://a.test", "data:text/html,<p>//x</p>", "https://a.test wants to open a window. Open it?",
              "words: data: has no host");
    words_are("https://a.test", "https:///x", "https://a.test wants to open a window. Open it?",
              "words: an empty authority");
    words_are("null", "https://b.test/", "A page wants to open a window at b.test. Open it?", "words: an opaque origin");
    words_are("", "https://b.test/", "A page wants to open a window at b.test. Open it?", "words: no origin");
    words_are(NULL, "https://b.test/", "A page wants to open a window at b.test. Open it?", "words: a NULL origin");
    words_are("https://a.test", "http://[::1]:8080/", "https://a.test wants to open a window at [::1]. Open it?",
              "words: an IPv6 host keeps its brackets");
    words_are("https://a.test", "https://b.test", "https://a.test wants to open a window at b.test. Open it?",
              "words: no path");
    words_are("https://a.test", "https://b.test?q", "https://a.test wants to open a window at b.test. Open it?",
              "words: a query after the host");
    // Bytes outside printable ASCII.
    words_are("https://a.test", "https://b\x01\xe9.test/", "https://a.test wants to open a window at b??.test. Open it?",
              "words: Latin-1 only");
}

static void cut(void)
{
    // 48 shown whole.
    char host[200], address[260], want[300];
    memset(host, 'a', 46);
    memcpy(host + 46, ".t", 3);
    snprintf(address, sizeof(address), "https://%s/", host);
    snprintf(want, sizeof(want), "https://a.test wants to open a window at %s. Open it?", host);
    words_are("https://a.test", address, want, "cut: 48 shown whole");
    // Labels lost from the left; two whole labels kept.
    words_are("https://a.test",
              "https://one.two.three.four.five.six.seven.eight.nine.example.test/",
              "https://a.test wants to open a window at ...four.five.six.seven.eight.nine.example.test. Open it?",
              "cut: whole labels from the left");
    // The tail starts at a label's start: that label is kept.
    // 45 = "abcdefghij.klmnopqrst.uvwxyzabcd.efghijk.test" (10+1+10+1+10+1+7+1+4).
    words_are("https://a.test", "https://xxxx.abcdefghij.klmnopqrst.uvwxyzabcd.efghijk.test/",
              "https://a.test wants to open a window at ...abcdefghij.klmnopqrst.uvwxyzabcd.efghijk.test. Open it?",
              "cut: a tail at a label's start keeps it");
    // A second label too long to show whole: cut inside it.
    memset(host, 'q', 60);
    memcpy(host + 60, ".test", 6);
    snprintf(address, sizeof(address), "https://%s/", host);
    snprintf(want, sizeof(want), "https://a.test wants to open a window at ...%.40s.test. Open it?", host);
    words_are("https://a.test", address, want, "cut: a long second label cut from its left");
    // One label alone.
    memset(host, 'w', 70);
    host[70] = '\0';
    snprintf(address, sizeof(address), "https://%s/", host);
    snprintf(want, sizeof(want), "https://a.test wants to open a window at ...%.45s. Open it?", host);
    words_are("https://a.test", address, want, "cut: one label cut");
    // The origin's host too.
    snprintf(address, sizeof(address), "https://%s:99", host);
    snprintf(want, sizeof(want), "https://...%.45s:99 wants to open a window at b.test. Open it?", host);
    words_are(address, "https://b.test/", want, "cut: the origin's host, its port kept");
    // A buffer too small cuts and terminates.
    char small[12];
    admit_words(small, sizeof(small), "https://a.test", "https://b.test/");
    check(strcmp(small, "https://a.t") == 0, "cut: a small buffer is cut and terminated");
    char one[1] = {'Z'};
    admit_words(one, 1, "https://a.test", "https://b.test/");
    check(one[0] == '\0', "cut: a buffer of one holds the terminator");
}

int main(void)
{
    doors();
    words();
    cut();
    printf("admit: %d checks, %d failed\n", s_checks, s_failed);
    return s_failed != 0;
}

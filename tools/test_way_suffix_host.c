// test_way_suffix_host.c — libway's public suffixes (way/suffix.h) on the
// host, under the sanitizers, against the table the build generates from
// the pinned list (tools/test_way_suffix_host.sh writes it, and the cases
// in suffix_cases.inc, before this is compiled).
//
// Proved here:
//   - every vector upstream pins beside the list (test_psl.txt), each
//     input taken through os64's URL parser first, as a host reaches
//     libway, its suffix agreeing with its site, and its site its own;
//   - each rule kind (plain, wildcard, exception), the longest match, the
//     default `*` rule, a name under a PRIVATE-section suffix (and two
//     such names cross-site to way/origin.h, each its own partition), IP
//     literals, the trailing dot and every other empty label, NULL and
//     the empty host, and the longest host the URL type holds;
//   - every answer points into the caller's host, which is copied to a
//     buffer of exactly its length first, so a read past its NUL is a
//     sanitizer's report;
//   - the table: rows in strictly ascending order (so no name twice),
//     each name a host's spelling, the names laid end to end, as many
//     rules of each kind as the list writes, and every row found by the
//     lookup with the answer its kinds give.

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "os64/url.h"
#include "suffix_table.h"
#include "way/origin.h"
#include "way/suffix.h"

// origin.c is linked whole for way_host_is_ip, and with it libos64's url,
// str and fmt. The allocator and the write they name are reached by none of
// the calls made here, and are stubbed for the link alone.
void *os64_malloc(size_t size)
{
    return malloc(size != 0 ? size : 1);
}

void *os64_calloc(size_t count, size_t size)
{
    return calloc(count != 0 ? count : 1, size != 0 ? size : 1);
}

void os64_free(void *ptr)
{
    free(ptr);
}

void os64_yield(void)
{
}

int64_t os64_write(int32_t handle, const void *buf, size_t len)
{
    (void)handle;
    (void)buf;
    return (int64_t)len;
}

typedef struct {
    const char *host, *site;
} Vector;

#include "suffix_cases.inc"

static int checks, failures;

static void expect(const char *name, bool ok, const char *detail)
{
    checks++;
    if (!ok) {
        failures++;
        fprintf(stderr, "FAIL %s%s%s\n", name, detail != NULL ? ": " : "", detail != NULL ? detail : "");
    }
}

// An answer (a pointer into `host`, or NULL) against the text it should
// spell (NULL for none).
static void expect_answer(const char *name, const char *host, const char *got, const char *want)
{
    char detail[700];
    bool inside = got == NULL || (host != NULL && got >= host && got <= host + strlen(host));
    snprintf(detail, sizeof(detail), "host \"%s\": got %s%s%s, want %s%s%s%s",
             host != NULL ? host : "(null)",
             got != NULL ? "\"" : "", got != NULL ? got : "NULL", got != NULL ? "\"" : "",
             want != NULL ? "\"" : "", want != NULL ? want : "NULL", want != NULL ? "\"" : "",
             inside ? "" : " (not a pointer into the host)");
    expect(name, inside && (got == NULL ? want == NULL : want != NULL && strcmp(got, want) == 0), detail);
}

// The host in a buffer of exactly its own length, so the sanitizer sees a
// read past its NUL. NULL stays NULL.
static char *exact(const char *host)
{
    if (host == NULL)
        return NULL;
    size_t n = strlen(host) + 1;
    char *copy = malloc(n);
    memcpy(copy, host, n);
    return copy;
}

// One host's two answers. Where it has a site, its suffix is the site less
// its leftmost label; where it has none, its suffix is either nothing or
// the whole host, which is then itself a public suffix.
static void check_host(const char *name, const char *text, const char *want_suffix, const char *want_site)
{
    char *host = exact(text);
    const char *suffix = way_suffix_of(host);
    const char *site = way_suffix_site(host);
    char label[300];
    snprintf(label, sizeof(label), "%s: suffix", name);
    expect_answer(label, host, suffix, want_suffix);
    snprintf(label, sizeof(label), "%s: site", name);
    expect_answer(label, host, site, want_site);
    free(host);
}

// ── Upstream's vectors ──────────────────────────────────────────────────

static void vectors(void)
{
    size_t n = sizeof(kVectors) / sizeof(kVectors[0]);
    for (size_t i = 0; i < n; i++) {
        char name[300];
        snprintf(name, sizeof(name), "vector %zu (%s)", i + 1, kVectors[i].host != NULL ? kVectors[i].host : "null");
        char *host = NULL;
        if (kVectors[i].host != NULL) {
            // The host as the URL parser writes it: folded to lower case.
            char ref[OS64_URL_HOST_MAX + 16];
            os64_url_t url;
            snprintf(ref, sizeof(ref), "https://%s/", kVectors[i].host);
            os64_url_result_t rc = os64_url_parse(ref, &url);
            expect(name, rc == OS64_URL_OK, "the URL parser refused it");
            if (rc != OS64_URL_OK)
                continue;
            host = exact(url.host);
        }
        const char *site = way_suffix_site(host);
        expect_answer(name, host, site, kVectors[i].site);
        const char *suffix = way_suffix_of(host);
        if (site != NULL) {
            const char *dot = strchr(site, '.');
            expect_answer(name, host, suffix, dot != NULL ? dot + 1 : "");
            // A site is its own site: origin.c's host_site leans on it, so
            // that a host with none can never equal another's.
            expect(name, way_suffix_site(site) == site, "the site's own site is not itself");
        } else if (suffix != NULL) {
            expect_answer(name, host, suffix, host);
        }
        free(host);
    }
    printf("  %zu upstream vectors\n", n);
}

// ── Our own ─────────────────────────────────────────────────────────────

static void rule_kinds(void)
{
    // Plain rules, and the longest of several that match.
    check_host("one plain rule", "example.com", "com", "example.com");
    check_host("a subdomain", "www.example.com", "com", "example.com");
    check_host("two-label rule", "www.example.co.uk", "co.uk", "example.co.uk");
    check_host("the longer of two rules", "a.b.example.co.uk", "co.uk", "example.co.uk");
    check_host("a suffix itself", "co.uk", "co.uk", NULL);
    check_host("a one-label suffix", "com", "com", NULL);
    // Wildcard: `*.ck` makes any one label under ck a suffix, and not ck.
    check_host("wildcard's label", "b.ck", "b.ck", NULL);
    check_host("under a wildcard", "a.b.ck", "b.ck", "a.b.ck");
    check_host("deep under a wildcard", "x.a.b.ck", "b.ck", "a.b.ck");
    check_host("a wildcard's own name", "ck", "ck", NULL);
    // Exception: `!www.ck` takes www.ck out of the wildcard.
    check_host("an exception", "www.ck", "ck", "www.ck");
    check_host("under an exception", "a.www.ck", "ck", "www.ck");
    check_host("an exception's wildcard sibling", "a.wwx.ck", "wwx.ck", "a.wwx.ck");
    // The default rule `*`: an ending the list does not name.
    check_host("an unlisted ending", "a.b.test", "test", "b.test");
    check_host("a fixture host", "fixture.test", "test", "fixture.test");
    check_host("an unlisted one-label host", "localhost", "localhost", NULL);
    // The URL parser's host alphabet takes an underscore.
    check_host("an underscore label", "_srv.example.com", "com", "example.com");
}

static void private_section(void)
{
    // Two names under one hosting suffix are two sites; the suffix is the
    // list's PRIVATE section's, so this fails if that half were left out.
    check_host("private: the suffix", PRIVATE_SUFFIX, PRIVATE_SUFFIX, NULL);
    check_host("private: one name", "a." PRIVATE_SUFFIX, PRIVATE_SUFFIX, "a." PRIVATE_SUFFIX);
    check_host("private: its subdomain", "www.a." PRIVATE_SUFFIX, PRIVATE_SUFFIX, "a." PRIVATE_SUFFIX);
    check_host("private: another name", "b." PRIVATE_SUFFIX, PRIVATE_SUFFIX, "b." PRIVATE_SUFFIX);
    char *a = exact("a." PRIVATE_SUFFIX), *b = exact("b." PRIVATE_SUFFIX);
    const char *sa = way_suffix_site(a), *sb = way_suffix_site(b);
    expect("private: two sites", sa != NULL && sb != NULL && strcmp(sa, sb) != 0, PRIVATE_SUFFIX);
    free(a);
    free(b);
    // And so to the origins that ask the list (way/origin.h): two names
    // under it are cross-site, a name and its own subdomain one site, and
    // each page its own partition.
    way_origin_t oa, ob, owww;
    way_origin_of("https://a." PRIVATE_SUFFIX "/", 0, &oa);
    way_origin_of("https://b." PRIVATE_SUFFIX "/", 0, &ob);
    way_origin_of("https://www.a." PRIVATE_SUFFIX "/", 0, &owww);
    expect("private: two names are cross-site",
           !way_origin_same_site(&oa, &ob) && way_origin_site(&oa, &ob) == WAY_SITE_CROSS_SITE, PRIVATE_SUFFIX);
    expect("private: a name and its subdomain are same-site",
           way_origin_same_site(&oa, &owww) && way_origin_site(&owww, &oa) == WAY_SITE_SAME_SITE, PRIVATE_SUFFIX);
    char pa[WAY_PARTITION_MAX], pb[WAY_PARTITION_MAX], pwww[WAY_PARTITION_MAX];
    way_partition_of(&oa, pa, sizeof(pa));
    way_partition_of(&ob, pb, sizeof(pb));
    way_partition_of(&owww, pwww, sizeof(pwww));
    expect("private: two names, two partitions", strcmp(pa, pb) != 0 && strcmp(pa, pwww) == 0, pa);
}

static void no_answer(void)
{
    check_host("NULL", NULL, NULL, NULL);
    check_host("empty", "", NULL, NULL);
    check_host("IPv4", "192.0.2.1", NULL, NULL);
    check_host("IPv4, trailing dot", "192.0.2.1.", NULL, NULL);
    check_host("IPv6, brackets off", "2001:db8::1", NULL, NULL);
    check_host("IPv6 loopback", "::1", NULL, NULL);
    check_host("a leading dot", ".example.com", NULL, NULL);
    check_host("two dots together", "a..example.com", NULL, NULL);
    check_host("two trailing dots", "example.com..", NULL, NULL);
    check_host("one dot", ".", NULL, NULL);
    check_host("two dots", "..", NULL, NULL);
}

static void trailing_dot(void)
{
    // The root's dot: matched without it, kept in both answers.
    check_host("trailing dot", "www.example.co.uk.", "co.uk.", "example.co.uk.");
    check_host("trailing dot on a suffix", "com.", "com.", NULL);
    check_host("trailing dot, unlisted", "b.test.", "test.", "b.test.");
    check_host("trailing dot, exception", "www.ck.", "ck.", "www.ck.");
}

// The longest host os64_url_t holds, built and taken through the parser
// so it is a host as libway receives one; then the most labels it holds.
static void longest(void)
{
    size_t room = OS64_URL_HOST_MAX - 1;
    char host[OS64_URL_HOST_MAX + 1], ref[OS64_URL_HOST_MAX + 16];
    const char *tail = "example.co.uk";
    size_t at = 0;
    while (at + 2 + strlen(tail) <= room) {
        host[at++] = 'a';
        host[at++] = '.';
    }
    strcpy(host + at, tail);
    expect("longest: its length", strlen(host) == room, NULL);

    os64_url_t url;
    snprintf(ref, sizeof(ref), "https://%s/", host);
    expect("longest: the parser holds it", os64_url_parse(ref, &url) == OS64_URL_OK, NULL);
    check_host("longest", url.host, "co.uk", "example.co.uk");

    memset(host, 0, sizeof(host));
    for (at = 0; at + 1 < room; at += 2) {
        host[at] = 'a';
        host[at + 1] = '.';
    }
    host[at] = 'a';
    expect("most labels: its length", strlen(host) == room, NULL);
    check_host("most labels", host, "a", "a.a");
}

// ── The table ───────────────────────────────────────────────────────────

static bool name_ok(const char *name)
{
    if (name[0] == '\0' || name[0] == '.')
        return false;
    for (const char *p = name; *p != '\0'; p++) {
        bool letter = (*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '-';
        if (!letter && !(*p == '.' && p[1] != '\0' && p[1] != '.'))
            return false;
    }
    return true;
}

static void table(void)
{
    uint32_t plain = 0, wild = 0, exception = 0;
    for (uint32_t i = 0; i < way_suffix_row_count; i++) {
        uint32_t row = way_suffix_rows[i];
        const char *name = way_suffix_row_name(row);
        uint32_t kinds = way_suffix_row_kinds(row);
        char label[200];
        snprintf(label, sizeof(label), "table row %u (%s)", i, name);
        expect(label, kinds != 0, "no kind");
        expect(label, name_ok(name), "not a host's spelling");
        if (i + 1 < way_suffix_row_count) {
            const char *next = way_suffix_row_name(way_suffix_rows[i + 1]);
            expect(label, strcmp(name, next) < 0, "not below the next row");
            expect(label, next == name + strlen(name) + 1, "the next name does not follow");
        }
        plain += (kinds & WAY_SUFFIX_PLAIN) != 0;
        wild += (kinds & WAY_SUFFIX_WILDCARD) != 0;
        exception += (kinds & WAY_SUFFIX_EXCEPTION) != 0;
    }
    expect("table: the first name is first", way_suffix_row_name(way_suffix_rows[0]) == way_suffix_names, NULL);
    char detail[200];
    snprintf(detail, sizeof(detail), "%u plain, %u wildcard, %u exception; the list writes %u, %u, %u",
             plain, wild, exception, LIST_RULES - LIST_WILDCARDS - LIST_EXCEPTIONS, LIST_WILDCARDS,
             LIST_EXCEPTIONS);
    expect("table: every rule", plain == LIST_RULES - LIST_WILDCARDS - LIST_EXCEPTIONS &&
           wild == LIST_WILDCARDS && exception == LIST_EXCEPTIONS, detail);
    printf("  table: %u rows for %u rules (%u wildcard, %u exception)\n", way_suffix_row_count,
           (uint32_t)LIST_RULES, (uint32_t)LIST_WILDCARDS, (uint32_t)LIST_EXCEPTIONS);
}

// Every row found through the lookup itself, so no row is out of the
// search's reach (the first, the last, and each between): a plain rule's
// name is its own suffix, a wildcard's name and one label more is a
// suffix, and an exception's name has the suffix its name less one label;
// and under every rule, the site of a host two labels down is its own.
static void every_row(void)
{
    char host[OS64_URL_HOST_MAX + 16];
    uint32_t missed = 0;
    for (uint32_t i = 0; i < way_suffix_row_count; i++) {
        uint32_t row = way_suffix_rows[i];
        const char *name = way_suffix_row_name(row);
        uint32_t kinds = way_suffix_row_kinds(row);
        const char *suffix;
        bool ok = true;
        if (kinds & WAY_SUFFIX_EXCEPTION) {
            suffix = way_suffix_of(name);
            ok = suffix != NULL && suffix == strchr(name, '.') + 1;
        } else if (kinds & WAY_SUFFIX_PLAIN) {
            suffix = way_suffix_of(name);
            ok = suffix == name;
        }
        if (kinds & WAY_SUFFIX_WILDCARD) {
            snprintf(host, sizeof(host), "zz-probe.%s", name);
            suffix = way_suffix_of(host);
            ok = ok && suffix == host;
        }
        // Two labels under every rule: the site found there is its own.
        snprintf(host, sizeof(host), "zz-a.zz-b.%s", name);
        const char *site = way_suffix_site(host);
        ok = ok && (site == NULL || way_suffix_site(site) == site);
        if (!ok && missed++ < 10)
            expect("every row: found by the lookup", false, name);
    }
    expect("every row: found by the lookup", missed == 0, NULL);
}

int main(void)
{
    table();
    every_row();
    vectors();
    rule_kinds();
    private_section();
    no_answer();
    trailing_dot();
    longest();
    printf("way suffix: %d checks, %d failed\n", checks, failures);
    return failures != 0 ? 1 : 0;
}

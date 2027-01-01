// test_fmt_host.c — HOST-side unit test for libos64's pure library pieces.
//
// These files are pure computation (no syscalls, no allocation), so they
// compile with plain host gcc and can be checked the strongest possible way:
// os64_vsnprintf diffed against the host C library's snprintf on a battery
// of cases, the arg parser walked through its whole grammar, and the calendar
// and strftime paths are checked against known instants. Runs in
// seconds at build time on the machine you're sitting at — no QEMU needed to
// catch a %-8s regression.
//
// Build & run:
//   gcc -I userland/libos64/include -I abi/include userland/libos64/fmt.c
//       userland/libos64/args.c userland/libos64/env.c userland/libos64/str.c
//       userland/libos64/date.c
//       tools/test_fmt_host.c
//       -o /tmp/os64_fmt_test     (one line)
//   /tmp/os64_fmt_test

#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "os64/fmt.h"
#include "os64/args.h"
#include "os64/env.h"     // the ABI env block — os64_getenv walks it
#include "os64/proc.h"    // os64_getenv declaration
#include "os64/date.h"
#include "os64/runtime.h" // publish the hand-built environment blocks
#include "os64/str.h"

// Capture the printf veneers so parser errors and requested help can be
// checked independently, including which stream receives them.
static char captured[3][8192];
static size_t captured_length[3];

static void reset_output(void)
{
    memset(captured, 0, sizeof(captured));
    memset(captured_length, 0, sizeof(captured_length));
}
long os64_write(int handle, const void *buf, size_t len)
{
    if (handle >= 1 && handle <= 2) {
        size_t available = sizeof(captured[handle]) - captured_length[handle] - 1;
        size_t copied = len < available ? len : available;
        memcpy(captured[handle] + captured_length[handle], buf, copied);
        captured_length[handle] += copied;
        captured[handle][captured_length[handle]] = '\0';
    }
    return (long)len;
}

static int failures = 0;

#define CHECK_FMT(...) check_fmt(__LINE__, __VA_ARGS__)
static void check_fmt(int line, const char *fmt, ...)
{
    char ours[256], host[256];
    va_list a1, a2;

    va_start(a1, fmt);
    va_copy(a2, a1);
    int n_ours = os64_vsnprintf(ours, sizeof(ours), fmt, a1);
    int n_host = vsnprintf(host, sizeof(host), fmt, a2);
    va_end(a1);
    va_end(a2);

    if (n_ours != n_host || strcmp(ours, host) != 0) {
        printf("FAIL line %d: fmt=\"%s\"\n  ours: [%s] (%d)\n  host: [%s] (%d)\n",
               line, fmt, ours, n_ours, host, n_host);
        failures++;
    }
}

static void expect(int line, int cond, const char *what)
{
    if (!cond) {
        printf("FAIL line %d: %s\n", line, what);
        failures++;
    }
}
#define EXPECT(cond) expect(__LINE__, (cond), #cond)

int main(void)
{
    // ── fmt: the battery ────────────────────────────────────────────────────
    CHECK_FMT("plain text, no conversions");
    CHECK_FMT("%s and %s", "one", "two");
    CHECK_FMT("[%c]", 'x');
    CHECK_FMT("%d %d %d", 0, 42, -42);
    CHECK_FMT("%i", -2147483647);
    CHECK_FMT("%u", 4294967295u);
    CHECK_FMT("%x %X", 0xdeadbeef, 0xdeadbeef);
    CHECK_FMT("%ld %lu", (long)-1234567890123L, (unsigned long)987654321098UL);
    CHECK_FMT("%lx", (unsigned long)0xffffffff80000000UL);
    CHECK_FMT("100%% done");
    CHECK_FMT("%8d|", 42);
    CHECK_FMT("%-8d|", 42);
    CHECK_FMT("%08d|", 42);
    CHECK_FMT("%08d|", -42);        // zero pad after the sign: -0000042
    CHECK_FMT("%8s|", "ab");
    CHECK_FMT("%-8s|", "ab");
    CHECK_FMT("%12lu|", (unsigned long)1572864);   // the ls size column
    CHECK_FMT("%s", "");
    CHECK_FMT("%4c|", 'y');
    // Precision and star-width — the ls column vocabulary.
    CHECK_FMT("%.5s|", "abcdefghij");
    CHECK_FMT("%.0s|", "abcdefghij");
    CHECK_FMT("%.20s|", "short");
    CHECK_FMT("%-12.5s|", "abcdefghij");
    CHECK_FMT("%12.5s|", "abcdefghij");
    CHECK_FMT("%*d|", 8, 42);
    CHECK_FMT("%*d|", -8, 42);        // negative * width = left align (std)
    CHECK_FMT("%-*s|%6lu", 20, "hello.txt", (unsigned long)70);
    CHECK_FMT("%.*s|", 3, "abcdefghij");
    CHECK_FMT("%.*s|", -3, "abcdefghij");   // negative .* = as if omitted (std)
    {
        // Precision bounds the read: bytes with no NUL after them (std).
        static const char unterminated[3] = {'a', 'b', 'c'};
        CHECK_FMT("%.*s|", 3, unterminated);
        CHECK_FMT("%.2s|", unterminated);
    }
    CHECK_FMT("%.5d|", 42);           // int precision = min digits, zero-filled
    CHECK_FMT("%8.5d|", 42);
    CHECK_FMT("%-8.5d|", -42);
    CHECK_FMT("%.5x|", 0xab);
    // Truncation: full length reported, buffer NUL'd at capacity.
    {
        char small[8];
        int n = os64_snprintf(small, sizeof(small), "abcdefghij");
        EXPECT(n == 10);
        EXPECT(strcmp(small, "abcdefg") == 0);
    }
    // Shared binary-size rendering (ls -h, du -h, and df -h). The maximum
    // case proves the fractional digit does not overflow while scaling an
    // exbibyte remainder by ten.
    {
        char amount[32];
        EXPECT(os64_format_binary_size(0, amount, sizeof(amount)) == 2);
        EXPECT(strcmp(amount, "0B") == 0);
        os64_format_binary_size(1023, amount, sizeof(amount));
        EXPECT(strcmp(amount, "1023B") == 0);
        os64_format_binary_size(1536, amount, sizeof(amount));
        EXPECT(strcmp(amount, "1.5K") == 0);
        os64_format_binary_size(1024 * 1024, amount, sizeof(amount));
        EXPECT(strcmp(amount, "1.0M") == 0);
        os64_format_binary_size(UINT64_MAX, amount, sizeof(amount));
        EXPECT(strcmp(amount, "15.9E") == 0);
    }
    // Strict decimal fields: the process tools must reject a typo or a value
    // that wrapped, while the classic atou remains deliberately permissive.
    {
        uint64_t value = 99;
        EXPECT(os64_parse_u64("0", &value) && value == 0);
        EXPECT(os64_parse_u64("18446744073709551615", &value) &&
               value == UINT64_MAX);
        value = 99;
        EXPECT(!os64_parse_u64("", &value) && value == 99);
        EXPECT(!os64_parse_u64("12x", &value) && value == 99);
        EXPECT(!os64_parse_u64("-1", &value) && value == 99);
        EXPECT(!os64_parse_u64("18446744073709551616", &value) && value == 99);
    }
    // %p differs from host formatting (we pin "0x..."), so check shape only.
    {
        char p[64];
        os64_snprintf(p, sizeof(p), "%p", (void *)0x1234abcd);
        EXPECT(strcmp(p, "0x1234abcd") == 0);
    }

    // ── args: the grammar ───────────────────────────────────────────────────
    static const os64_optspec_t specs[] = {
        { 'l', "long", 0, "long listing" },
        { 'a', "all",  0, "include dotfiles" },
        { 'o', "out",  1, "output file" },
    };

    {   // ls -la /bin extra — bundle, then positionals
        char *argv[] = { "ls", "-la", "/bin", "extra", NULL };
        os64_args_t a;
        os64_args_init(&a, 4, argv, specs, 3);
        EXPECT(os64_args_next(&a) == 'l');
        EXPECT(os64_args_next(&a) == 'a');
        EXPECT(os64_args_next(&a) == OS64_ARG_POSITIONAL && strcmp(a.value, "/bin") == 0);
        EXPECT(os64_args_next(&a) == OS64_ARG_POSITIONAL && strcmp(a.value, "extra") == 0);
        EXPECT(os64_args_next(&a) == OS64_ARG_END);
        EXPECT(os64_args_next(&a) == OS64_ARG_END);   // END is sticky
    }
    {   // long forms and values, both spellings
        char *argv[] = { "prog", "--long", "-o", "file1", "--out=file2", NULL };
        os64_args_t a;
        os64_args_init(&a, 5, argv, specs, 3);
        EXPECT(os64_args_next(&a) == 'l');
        EXPECT(os64_args_next(&a) == 'o' && strcmp(a.value, "file1") == 0);
        EXPECT(os64_args_next(&a) == 'o' && strcmp(a.value, "file2") == 0);
        EXPECT(os64_args_next(&a) == OS64_ARG_END);
    }
    {   // "--" ends options; "-" is positional; argv untouched throughout
        char *argv[] = { "prog", "--", "-l", "-", NULL };
        os64_args_t a;
        os64_args_init(&a, 4, argv, specs, 3);
        EXPECT(os64_args_next(&a) == OS64_ARG_POSITIONAL && strcmp(a.value, "-l") == 0);
        EXPECT(os64_args_next(&a) == OS64_ARG_POSITIONAL && strcmp(a.value, "-") == 0);
        EXPECT(os64_args_next(&a) == OS64_ARG_END);
        EXPECT(strcmp(argv[1], "--") == 0 && strcmp(argv[2], "-l") == 0);
    }
    {   // errors: unknown option, missing value, value on a flag
        char *argv1[] = { "prog", "-z", NULL };
        char *argv2[] = { "prog", "-o", NULL };
        char *argv3[] = { "prog", "--all=nope", NULL };
        os64_args_t a;
        os64_args_init(&a, 2, argv1, specs, 3);
        EXPECT(os64_args_next(&a) == OS64_ARG_ERROR && strcmp(a.value, "-z") == 0);
        os64_args_init(&a, 2, argv2, specs, 3);
        EXPECT(os64_args_next(&a) == OS64_ARG_ERROR);
        os64_args_init(&a, 2, argv3, specs, 3);
        EXPECT(os64_args_next(&a) == OS64_ARG_ERROR);
    }
    {   // -h and --help plead for help when unclaimed
        char *argv[] = { "prog", "-h", NULL };
        char *argv2[] = { "prog", "--help", NULL };
        os64_args_t a;
        os64_args_init(&a, 2, argv, specs, 3);
        EXPECT(os64_args_next(&a) == OS64_ARG_HELP);
        os64_args_init(&a, 2, argv2, specs, 3);
        EXPECT(os64_args_next(&a) == OS64_ARG_HELP);
    }
    {   // zero options the RIGHT way (NULL, 0): -h still pleads, help
        // doesn't crash, positionals still flow; and the WRONG way ({{}} =
        // one blank spec) must at least not walk garbage.
        char *argv[] = { "pwd", "-h", NULL };
        os64_args_t a;
        os64_args_init(&a, 2, argv, NULL, 0);
        EXPECT(os64_args_next(&a) == OS64_ARG_HELP);
        a.about = "print the current working directory";
        os64_args_help(&a, "pwd");           // must not crash on NULL specs
        EXPECT(a.details == NULL);           // init must null it (stack garbage otherwise)
        a.details = "the one true path, canonicalized";
        os64_args_help(&a, "pwd");           // about + details + usage, no crash
        static const os64_optspec_t blank[] = { {0, NULL, 0, NULL} };
        os64_args_init(&a, 2, argv, blank, 1);
        os64_args_help(&a, "pwd");           // blank row: prints nothing
    }
    {   // ── env: os64_getenv over a hand-built ABI block ────────────────────
        // (raw buffer + cast, because a struct ending in a flexible array
        // member can't legally nest inside another struct)
        static unsigned char raw[sizeof(os64_env_block_t) + 64];
        os64_env_block_t *blk = (os64_env_block_t *)raw;
        const char pairs[] = "PATH\0/bin\0HOSTNAME\0yogi\0";
        memcpy(blk->data, pairs, sizeof(pairs));
        blk->page_count = 1;
        blk->count = 2;
        blk->data_end = sizeof(pairs) - 1;   // through the last pair's NUL

        os64_env_publish(blk);
        EXPECT(os64_getenv("PATH") != NULL && strcmp(os64_getenv("PATH"), "/bin") == 0);
        EXPECT(os64_getenv("HOSTNAME") != NULL && strcmp(os64_getenv("HOSTNAME"), "yogi") == 0);
        EXPECT(os64_getenv("NOPE") == NULL);
        EXPECT(os64_getenv("PAT") == NULL);     // prefix of a key is not the key
        os64_env_publish(NULL);
        EXPECT(os64_getenv("PATH") == NULL);    // no block = honest NULL
    }
    {   // value option may end a bundle, never sit inside one
        char *argv[] = { "prog", "-lo", "f", NULL };
        char *argv2[] = { "prog", "-ol", NULL };
        os64_args_t a;
        os64_args_init(&a, 3, argv, specs, 3);
        EXPECT(os64_args_next(&a) == 'l');
        EXPECT(os64_args_next(&a) == 'o' && strcmp(a.value, "f") == 0);
        EXPECT(os64_args_next(&a) == OS64_ARG_END);
        os64_args_init(&a, 2, argv2, specs, 3);
        EXPECT(os64_args_next(&a) == OS64_ARG_ERROR);
    }

    {   // ── os64_args_parse: the whole-loop convenience ─────────────────────
        bool longMode = false, allMode = false;
        const char *outName = NULL;
        // Not static: the destinations are stack addresses. The three shapes:
        // flag, flag, value option.
        const os64_optspec_t pspecs[] = {
            { 'l', "long", 0, "long listing",      .flag = &longMode },
            { 'a', "all",  0, "include dotfiles",  .flag = &allMode },
            { 'o', "out",  1, "output file",       .value_out = &outName },
        };
        const char *pos[2] = { NULL, NULL };
        os64_args_t a;

        // The happy path: bundle + long-form value + positional, one call.
        char *argv[] = { "ls", "-la", "--out=f.txt", "/bin", NULL };
        os64_args_init(&a, 4, argv, pspecs, 3);
        EXPECT(os64_args_parse(&a, "ls [-la] [-o file] [path]", pos, 2) == 1);
        EXPECT(longMode == true && allMode == true);
        EXPECT(outName != NULL && strcmp(outName, "f.txt") == 0);
        EXPECT(pos[0] != NULL && strcmp(pos[0], "/bin") == 0);

        reset_output();
        // More positionals than the app declared → ERROR.
        char *argv2[] = { "ls", "p1", "p2", NULL };
        os64_args_init(&a, 3, argv2, pspecs, 3);
        EXPECT(os64_args_parse(&a, "ls", pos, 1) == OS64_ARG_ERROR);
        EXPECT(captured[1][0] == '\0');
        EXPECT(strstr(captured[2], "usage:") == NULL);

        EXPECT(strstr(captured[2], "too many operands (maximum 1)") != NULL);
        EXPECT(strstr(captured[2], "p2") != NULL);
        reset_output();
        // Help and unknown option come back as their sentinels.
        char *argv3[] = { "ls", "-h", NULL };
        os64_args_init(&a, 2, argv3, pspecs, 3);
        EXPECT(os64_args_parse(&a, "ls", pos, 1) == OS64_ARG_HELP);
        EXPECT(strstr(captured[1], "usage: ls") != NULL);
        EXPECT(captured[2][0] == '\0');
        reset_output();
        char *argv4[] = { "ls", "-z", NULL };
        os64_args_init(&a, 2, argv4, pspecs, 3);
        EXPECT(os64_args_parse(&a, "ls", pos, 1) == OS64_ARG_ERROR);

        EXPECT(captured[1][0] == '\0');
        EXPECT(strstr(captured[2], "invalid or incomplete option: '-z'") != NULL);
        EXPECT(strstr(captured[2], "usage:") == NULL);

        char *bad_values[][3] = {
            {"ls", "-o", NULL}, {"ls", "--out", NULL},
            {"ls", "-ol", NULL}, {"ls", "--long=yes", NULL}
        };
        for (size_t i = 0; i < sizeof(bad_values) / sizeof(bad_values[0]); i++) {
            reset_output();
            os64_args_init(&a, 2, bad_values[i], pspecs, 3);
            EXPECT(os64_args_parse(&a, "ls", pos, 1) == OS64_ARG_ERROR);
            EXPECT(captured[1][0] == '\0');
            EXPECT(strstr(captured[2], bad_values[i][1]) != NULL);
            EXPECT(strstr(captured[2], "invalid or incomplete option") != NULL);
        }
        reset_output();
        // A destination-less spec reached by parse is a programmer error.
        const os64_optspec_t bare[] = { { 'x', NULL, 0, "no home" } };
        char *argv5[] = { "prog", "-x", NULL };
        os64_args_init(&a, 2, argv5, bare, 1);
        EXPECT(os64_args_parse(&a, "prog", pos, 1) == OS64_ARG_ERROR);
        EXPECT(captured[1][0] == '\0');
        EXPECT(strstr(captured[2], "internal error") != NULL);

        // pwd-shaped: zero positionals allowed (NULL, 0); flags still land.
        char *argv6[] = { "prog", "-l", NULL };
        longMode = false;
        os64_args_init(&a, 2, argv6, pspecs, 3);
        EXPECT(os64_args_parse(&a, "prog", NULL, 0) == 0 && longMode == true);
        char *argv7[] = { "prog", "oops", NULL };
        os64_args_init(&a, 2, argv7, pspecs, 3);
        EXPECT(os64_args_parse(&a, "prog", NULL, 0) == OS64_ARG_ERROR);

        // A long-only option has no invented short spelling. cp's
        // --progress is the first customer.
        bool progress = false;
        const os64_optspec_t longOnly[] = {
            { '\0', "progress", 0, "show progress", .flag = &progress }
        };
        char *argv8[] = { "prog", "--progress", NULL };
        os64_args_init(&a, 2, argv8, longOnly, 1);
        EXPECT(os64_args_parse(&a, "prog [--progress]", NULL, 0) == 0 &&
               progress == true);
    }

    {   // ── calendar + strftime: known answers, inverse, and bounds ─────────
        os64_date_t leap;
        os64_date_from_epoch(951782400, &leap);   // 2000-02-29 00:00:00Z
        EXPECT(leap.year == 2000 && leap.month == 2 && leap.day == 29);
        EXPECT(leap.weekday == 2 && leap.utc_offset_minutes == 0);
        EXPECT(strcmp(leap.zone, "UTC") == 0);

        char rendered[256];
        size_t n = os64_strftime(rendered, sizeof(rendered),
            "%a %A %b %B %F %T %I %p %j %u %w %y %z %Z %%", &leap);
        EXPECT(n != 0);
        EXPECT(strcmp(rendered,
            "Tue Tuesday Feb February 2000-02-29 00:00:00 12 AM 060 2 2 00 +0000 UTC %") == 0);

        int64_t epoch = 0;
        EXPECT(os64_date_to_epoch(&leap, &epoch) == 0 && epoch == 951782400);
        leap.year = 2001;                         // 2001 had no February 29
        EXPECT(os64_date_to_epoch(&leap, &epoch) < 0);

        char tiny[4];
        EXPECT(os64_strftime(tiny, sizeof(tiny), "abcdef", &leap) == 0);
        EXPECT(strcmp(tiny, "abc") == 0);
    }

    {   // Local inverse conversion rejects the DST spring gap.
        static unsigned char raw[sizeof(os64_env_block_t) + 32];
        os64_env_block_t *blk = (os64_env_block_t *)raw;
        const char pairs[] = "TZ\0EST5EDT\0";
        memcpy(blk->data, pairs, sizeof(pairs));
        blk->page_count = 1;
        blk->count = 1;
        blk->data_end = sizeof(pairs) - 1;
        os64_env_publish(blk);

        os64_date_t local = {
            .year = 2026, .month = 3, .day = 8,
            .hour = 3, .minute = 0, .second = 0
        };
        int64_t epoch;
        EXPECT(os64_mktime(&local, &epoch) == 0 && epoch == 1772953200);
        local.hour = 2;                           // 02:00..02:59 never occurs
        EXPECT(os64_mktime(&local, &epoch) < 0);

        os64_date_from_epoch_tz(1772953200,
            &(os64_tz_t){
                .std_name = "EST", .dst_name = "EDT",
                .std_offset_min = -300, .dst_offset_min = -240, .has_dst = 1,
                .dst_start = {3, 2, 0, 120}, .dst_end = {11, 1, 0, 120}
            }, &local);
        char zone[32];
        EXPECT(os64_strftime(zone, sizeof(zone), "%T %z %Z", &local) != 0);
        EXPECT(strcmp(zone, "03:00:00 -0400 EDT") == 0);
        os64_env_publish(NULL);
    }

    // Every rule tzdata's zones carry (libjs's zone table, INTL.md § 5)
    // parses, and the unusual forms answer the offset Python's zoneinfo
    // gives at instants around their transitions: quoted names, h:mm
    // offsets, a transition at -1 h (Greenland) and at 26 h (Israel),
    // half-hour daylight saving (Lord Howe) and :45 zones (Chatham).
    {
        typedef struct { const char *name; uint16_t canonical, rule, listed; } IntlZoneName;
#include "../userland/libjs/intl/zones.inc"
        (void)kZoneNames; (void)kRulePreferred;
        os64_tz_t tz;
        for (size_t i = 0; i < sizeof(kZoneRules) / sizeof(kZoneRules[0]); i++) {
            int64_t parsed = os64_tz_parse(kZoneRules[i], &tz);
            if (parsed != 0) printf("  rule does not parse: %s\n", kZoneRules[i]);
            EXPECT(parsed == 0);
        }
        static const struct { const char *rule; int64_t epoch; int32_t east; } kAt[] = {
            {"<-02>2<-01>,M3.5.0/-1,M10.5.0/0", 1774740600, -120},   // America/Nuuk 2026-03-28T23:30Z
            {"<-02>2<-01>,M3.5.0/-1,M10.5.0/0", 1774744200, -120},   // America/Nuuk 2026-03-29T00:30Z
            {"<-02>2<-01>,M3.5.0/-1,M10.5.0/0", 1774747800, -60},    // America/Nuuk 2026-03-29T01:30Z, past -1 h
            {"<-02>2<-01>,M3.5.0/-1,M10.5.0/0", 1792888200, -60},    // America/Nuuk 2026-10-25T00:30Z
            {"<-02>2<-01>,M3.5.0/-1,M10.5.0/0", 1792891800, -120},   // America/Nuuk 2026-10-25T01:30Z
            {"IST-2IDT,M3.4.4/26,M10.5.0", 1774567800, 120},         // Asia/Jerusalem 2026-03-26T23:30Z
            {"IST-2IDT,M3.4.4/26,M10.5.0", 1774571400, 180},         // Asia/Jerusalem 2026-03-27T00:30Z
            {"IST-2IDT,M3.4.4/26,M10.5.0", 1792881000, 180},         // Asia/Jerusalem 2026-10-24T22:30Z
            {"IST-2IDT,M3.4.4/26,M10.5.0", 1792884600, 120},         // Asia/Jerusalem 2026-10-24T23:30Z
            {"IST-5:30", 1780272000, 330},                           // Asia/Kolkata 2026-06-01T00:00Z
            {"<+1030>-10:30<+11>-11,M10.1.0,M4.1.0", 1768435200, 660},          // Australia/Lord_Howe 2026-01-15
            {"<+1030>-10:30<+11>-11,M10.1.0,M4.1.0", 1784073600, 630},          // Australia/Lord_Howe 2026-07-15
            {"<-03>3", 1768435200, -180},                                        // America/Sao_Paulo 2026-01-15
            {"GMT0IST,M3.5.0/1,M10.5.0", 1768435200, 0},                         // Europe/Dublin 2026-01-15
            {"GMT0IST,M3.5.0/1,M10.5.0", 1784073600, 60},                        // Europe/Dublin 2026-07-15
            {"<+1245>-12:45<+1345>,M9.5.0/2:45,M4.1.0/3:45", 1768435200, 825},   // Pacific/Chatham 2026-01-15
            {"<+1245>-12:45<+1345>,M9.5.0/2:45,M4.1.0/3:45", 1784073600, 765},   // Pacific/Chatham 2026-07-15
        };
        for (size_t i = 0; i < sizeof(kAt) / sizeof(kAt[0]); i++) {
            int32_t east = os64_tz_parse(kAt[i].rule, &tz) == 0 ? os64_tz_offset_at(&tz, kAt[i].epoch) : 99999;
            if (east != kAt[i].east) printf("  %s at %lld: %d, not %d\n", kAt[i].rule, (long long)kAt[i].epoch, east, kAt[i].east);
            EXPECT(east == kAt[i].east);
        }
        EXPECT(os64_tz_parse("<+0530-5:30", &tz) < 0 && os64_tz_parse("<+5>-5", &tz) < 0 &&
               os64_tz_parse("EST5EDT,M3.2.0/168,M11.1.0", &tz) < 0);
        EXPECT(os64_tz_parse("<+0530>-5:30", &tz) == 0 && !strcmp(tz.std_name, "+0530") && tz.std_offset_min == 330);
    }

    if (failures == 0) {
        printf("libos64 host tests: ALL PASS\n");
        return 0;
    }
    printf("libos64 host tests: %d FAILURES\n", failures);
    return 1;
}

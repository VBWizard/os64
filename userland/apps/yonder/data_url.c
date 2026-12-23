// data_url.c — Fetch § 6's data: URL processor (fetch_job.h declares it):
// pure, so the script job and the host's tests take it without the rest
// of the fetch job.

#include <stddef.h>

#include "fetch_job.h"
#include "os64/fmt.h"
#include "os64/mem.h"
#include "os64/str.h"
#include "way/origin.h"

// ── data: URLs (Fetch § 6) ──────────────────────────────────────────────

static int hex_value(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10
         : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

static bool ascii_space(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\f' || c == '\r';
}

static int base64_value(char c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

// Infra's forgiving-base64 decode of `in` into itself (it only shrinks).
static bool forgiving_base64(uint8_t *in, size_t *len)
{
    size_t n = 0;
    for (size_t i = 0; i < *len; i++)
        if (!ascii_space((char)in[i]))
            in[n++] = in[i];
    if (n % 4 == 0 && n >= 1 && in[n - 1] == '=') {
        n--;
        if (n >= 1 && in[n - 1] == '=')
            n--;
    }
    if (n % 4 == 1)
        return false;
    uint32_t buffer = 0;
    int bits = 0;
    size_t out = 0;
    for (size_t i = 0; i < n; i++) {
        int v = base64_value((char)in[i]);
        if (v < 0)
            return false;
        buffer = (buffer << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            in[out++] = (uint8_t)(buffer >> bits);
            buffer &= (1u << bits) - 1;
        }
    }
    *len = out;
    return true;
}

bool yonder_fetch_data_url(const char *url, uint64_t max_body, uint8_t **body, size_t *len,
                           char *type, size_t type_cap)
{
    *body = NULL;
    *len = 0;
    size_t total = os64_strlen(url);
    if (total < 5 || total > YONDER_FETCH_DATA_URL_MAX)
        return false;
    for (size_t i = 0; i < 4; i++)
        if ((url[i] | 0x20) != "data"[i])
            return false;
    if (url[4] != ':')
        return false;
    const char *p = url + 5, *end = url + total;
    const char *hash = os64_memchr(p, '#', (size_t)(end - p));
    if (hash != NULL)
        end = hash;                                 // the URL without its fragment
    const char *comma = os64_memchr(p, ',', (size_t)(end - p));
    if (comma == NULL)
        return false;
    const char *mt = p, *mt_end = comma;
    while (mt < mt_end && ascii_space(*mt))
        mt++;
    while (mt_end > mt && ascii_space(mt_end[-1]))
        mt_end--;
    // The percent-decoded body is never longer than its text; past the cap
    // in text it may still decode under it, so the cap is judged after.
    size_t text = (size_t)(end - comma - 1);
    uint8_t *bytes = os64_malloc(text + 1);
    if (bytes == NULL)
        return false;
    size_t n = 0;
    for (const char *q = comma + 1; q < end; q++) {
        if (*q == '%' && end - q > 2 && hex_value(q[1]) >= 0 && hex_value(q[2]) >= 0) {
            bytes[n++] = (uint8_t)(hex_value(q[1]) * 16 + hex_value(q[2]));
            q += 2;
        } else {
            bytes[n++] = (uint8_t)*q;
        }
    }
    // "…;base64", its case not regarded, with zero or more U+0020 SPACE
    // between: SPACE only, not ASCII whitespace, as Fetch's data: URL
    // processor says (a tab there leaves the body as written).
    const char *b = mt_end;
    bool base64 = false;
    if (b - mt >= 6) {
        bool word = true;
        for (size_t i = 0; i < 6; i++)
            if ((b[-6 + (ptrdiff_t)i] | 0x20) != "base64"[i])
                word = false;
        if (word) {
            const char *s = b - 6;
            while (s > mt && s[-1] == ' ')
                s--;
            if (s > mt && s[-1] == ';') {
                base64 = true;
                mt_end = s - 1;
            }
        }
    }
    if (base64 && !forgiving_base64(bytes, &n)) {
        os64_free(bytes);
        return false;
    }
    if ((uint64_t)n > max_body) {
        os64_free(bytes);
        return false;
    }
    // Its type: what was written (`text/plain` before a bare parameter
    // list), parsed and serialized whole, every parameter that parses kept;
    // US-ASCII text when what was written is not a MIME type, or is longer
    // than WAY_MIME_SERIALIZE_IN_MAX.
    char written[WAY_MIME_SERIALIZE_IN_MAX + 1];
    size_t wlen = (size_t)(mt_end - mt);
    bool fit;
    if (wlen > 0 && mt[0] == ';')
        fit = os64_snprintf(written, sizeof(written), "text/plain%.*s", (int)wlen, mt) < (int32_t)sizeof(written);
    else
        fit = os64_snprintf(written, sizeof(written), "%.*s", (int)wlen, mt) < (int32_t)sizeof(written);
    if (!fit || !way_mime_serialize(written, os64_strlen(written), type, type_cap))
        os64_strcopy(type, type_cap, "text/plain;charset=US-ASCII");
    *body = bytes;
    *len = n;
    return true;
}

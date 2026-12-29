/* The structured clone's record (clone.c), private to the files that make
 * and take one apart. Everything else holds a DClone by pointer and reaches
 * it through internal.h's d_clone_ calls. */
#ifndef OS64_LIBDOM_CLONE_H
#define OS64_LIBDOM_CLONE_H

#include "internal.h"

/* The intrinsics the clone calls, taken before any page ran
 * (d_clone_setup). */
enum {
    H_OBJECT, H_BOOLEAN_VALUE, H_NUMBER_VALUE, H_STRING_VALUE, H_BIGINT_VALUE, H_DATE_TIME,
    H_REGEXP, H_REGEXP_SOURCE, H_FLAG_FIRST, H_FLAG_LAST = H_FLAG_FIRST + 7,
    H_BUFFER, H_BUFFER_RESIZABLE, H_BUFFER_MAX, H_BUFFER_RESIZE,
    H_MAP, H_MAP_SET, H_MAP_FOR_EACH, H_SET, H_SET_ADD, H_SET_FOR_EACH,
    H_ERROR_FIRST, H_ERROR_LAST = H_ERROR_FIRST + 6, H_SHARED,
    /* BigInt itself, which makes a BigInt beyond 64 bits from its decimal
     * text. */
    H_BIGINT,
    H_COUNT
};
_Static_assert(H_COUNT == D_CLONE_HELD, "internal.h's clone_held holds every intrinsic the clone calls");

/* The names an Error keeps (HTML's list), by an error item's `sub`; any
 * other is "Error". */
#define D_CLONE_ERROR_NAMES 7

/* A typed array kind's element size, by JSTypedArrayEnum. */
static const uint8_t kElementBytes[12] = {1, 1, 1, 2, 2, 4, 4, 8, 8, 2, 4, 8};

enum {
    K_PRIMITIVE, K_REFERENCE, K_OBJECT, K_ARRAY, K_WRAPPER, K_DATE, K_REGEXP, K_BUFFER, K_VIEW, K_MAP, K_SET,
    K_ERROR, K_BLOB, K_EXCEPTION, K_IMAGE_DATA, K_CRYPTO_KEY, K_IMAGE_BITMAP
};

/* What a buffer, a blob, an exception, an error, a CryptoKey or an
 * ImageBitmap carries besides its item, and what a transfer slot holds.
 * Engine memory, the record's. */
typedef struct {
    uint8_t *bytes;            /* a CryptoKey's are its material, set after `crypto` so that whatever
                                * frees them wipes them */
    size_t length;
    int64_t max;               /* a resizable buffer's maximum, else -1 */
    char *type, *name;         /* a blob's type and a File's name; an exception's name */
    char *message;             /* an exception's message */
    int64_t modified;          /* a File's lastModified */
    bool file;
    DKeyShape crypto;          /* a CryptoKey's; D_KEY_NONE's zeros for anything else */
    JSValue stack;             /* an error's own stack, a string, or undefined */
    /* An ImageBitmap's, a reference to its pixels; `width` 0 for anything
     * else, a transfer slot's too. A picture that crossed a link and that
     * the page had no room for has its size and no pixels, which the read
     * refuses. */
    DPicture picture;
    /* A transfer slot's MessagePort: the port sent, held from the write
     * until the record is freed, and the port the read made for it, held
     * from the read until then; JS_UNDEFINED in any other slot. `sent`
     * from this record's d_clone_detach until its d_clone_land: while it
     * is set the port's partner and waiting messages are this record's to
     * hand over or give up; before it is set (the post refused before it
     * shipped) and once it is cleared (landed) they are not. */
    JSValue port, arrived;
    bool sent;
} DData;

/* One value of the record, in the order the walk wrote them: a container's
 * children follow it. `key` is the property it is the value of, when its
 * parent is an object or an array. */
typedef struct {
    JSValue value;             /* a primitive; a wrapper's primitive; a Date's time; a RegExp's source; an
                                * error's message (undefined for none) */
    JSAtom key;
    uint8_t kind;
    uint8_t sub;               /* a view's kind (d_view_kind); an error's name; a RegExp's flags */
    uint32_t id;               /* the object's number; a reference's target */
    uint64_t count;            /* an object's or array's properties; a map's or set's entries; an error's
                                * cause (1) or none (0); a view's byte offset; ImageData's width */
    uint64_t size;             /* an array's length; a view's length; ImageData's height */
    DData *data;
} DItem;

struct DClone {
    DItem *items;
    size_t count, cap;
    /* Objects numbered: the transfer list first, then each object as the
     * walk first meets it, except that a view and an ImageData take theirs
     * once their child is written (HTML serializes a view's buffer before
     * it remembers the view). */
    uint32_t objects;
    DData *transfers;
    size_t transfer_count;
    size_t ports;              /* how many transfer slots hold a port */
};

#endif

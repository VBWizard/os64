#include "favorites_file.h"
#include "os64/fmt.h"
#include "os64/io.h"
#include "os64/mem.h"
#include "os64/proc.h"
#include "os64/slurp.h"
#include "os64/str.h"
#include "storage.h"

static const char *read_tree(const char *path, bool allow_missing, bool *missing, yonder_favorites_t **out)
{
    uint8_t *bytes;
    size_t length;
    *missing = false;
    os64_slurp_status_t rc = os64_slurp(path, YONDER_FAVORITES_MAX, &bytes, &length);
    if (rc == OS64_SLURP_NO_FILE && allow_missing) {
        os64_dirent_t entry;
        if (os64_stat(path, &entry) < 0) {
            *missing = true;
            *out = os64_calloc(1, sizeof(**out));
            return *out ? NULL : "Out of memory reading Favorites.";
        }
    }
    if (rc == OS64_SLURP_TOO_BIG)
        return "The bookmarks file exceeds 8 MiB.";
    if (rc != OS64_SLURP_OK)
        return "The bookmarks file could not be read.";
    *out = yonder_favorites_read(bytes, length);
    os64_free(bytes);
    return *out ? NULL : "Could not read this file as Netscape bookmark HTML.";
}

static bool path_make(char *out, const char *profile, const char *leaf)
{
    int n = os64_snprintf(out, OS64_PATH_MAX, "%s/%s", profile, leaf);
    return profile[0] == '/' && n > 0 && n < OS64_PATH_MAX;
}

const char *yonder_favorites_load(const char *profile, yonder_favorites_t **view)
{
    char path[OS64_PATH_MAX];
    if (!path_make(path, profile, "favorites.html"))
        return "Favorites needs a valid profile folder.";
    yonder_favorites_t *tree = NULL;
    bool missing;
    const char *error = read_tree(path, true, &missing, &tree);
    if (!error) {
        yonder_favorites_free(*view);
        *view = tree;
    }
    return error;
}

/* Publish a directory containing an open child directory with NOREPLACE.
 * Os64 refuses removal of an open directory. A competing writer can clean
 * a closed child's directory after a crash, including after reboot. While
 * the owner lives the child pins the claim and keeps its parent nonempty. */
static void remove_dir(const char *path)
{
    os64_dirent_t entry;
    if (os64_stat(path, &entry) == 0 && (entry.flags & OS64_DE_DIR))
        (void)os64_unlink(path);
}

typedef struct {
    char claim[OS64_PATH_MAX], held[OS64_PATH_MAX];
    int32_t handle;
} Claim;

static bool claim_take(const char *profile, Claim *c)
{
    char leaf[64], stage[OS64_PATH_MAX], child[OS64_PATH_MAX];
    os64_snprintf(leaf, sizeof(leaf), ".favorites-%lu", (unsigned long)os64_taskid());
    if (!path_make(stage, profile, leaf) || !path_make(child, stage, "held") ||
        !path_make(c->claim, profile, ".favorites-writing") || !path_make(c->held, c->claim, "held"))
        return false;
    if (!yonder_profile_make_dirs(child))
        return false;
    int64_t handle = os64_opendir(child);
    if (handle < 0)
        return false;
    if (os64_rename_with_flags(stage, c->claim, OS64_RENAME_NOREPLACE) != 0) {
        remove_dir(c->held);
        remove_dir(c->claim);
        if (os64_rename_with_flags(stage, c->claim, OS64_RENAME_NOREPLACE) != 0) {
            os64_close(handle);
            remove_dir(child);
            remove_dir(stage);
            return false;
        }
    }
    c->handle = (int32_t)handle;
    return true;
}

static const char *update(const char *profile, const char *path, yonder_favorites_t *incoming,
                          const yonder_favorite_edit_t *edit, yonder_favorites_t **view)
{
    char temp[OS64_PATH_MAX];
    static uint32_t temps;
    bool missing;
    yonder_favorites_t *merged = NULL;
    Claim claim;
    if (!claim_take(profile, &claim))
        return "Could not claim the Favorites file for writing. Try again.";
    const char *error = read_tree(path, true, &missing, &merged);
    if (!error && edit)
        error = yonder_favorites_apply(merged, edit);
    if (!error && incoming)
        yonder_favorites_merge(merged, incoming);
    if (!error) {
        size_t length = 0;
        char *bytes = yonder_favorites_write(merged, &length);
        /* The combined collection may exceed the parser's arena or work
         * budget even if each input separately fit. Check before publish. */
        yonder_favorites_t *verified = bytes ? yonder_favorites_read(bytes, length) : NULL;
        if (!verified) {
            error = "The combined favorites exceed the available space.";
        } else if (!yonder_profile_temp_write(&temps, path, bytes, length, temp, sizeof(temp))) {
            error = "Could not write the Favorites file.";
        } else if (os64_rename_with_flags(temp, path, missing ? OS64_RENAME_NOREPLACE :
                                         OS64_RENAME_REQUIRE_ATOMIC_REPLACE) != 0) {
            (void)os64_unlink(temp);
            error = "Could not publish the Favorites file.";
        }
        yonder_favorites_free(verified);
        os64_free(bytes);
    }
    os64_close(claim.handle);
    remove_dir(claim.held);
    remove_dir(claim.claim);
    if (error) {
        yonder_favorites_free(merged);
    } else {
        yonder_favorites_free(*view);
        *view = merged;
    }
    return error;
}

const char *yonder_favorites_import(const char *profile, const char *source, yonder_favorites_t **view)
{
    char path[OS64_PATH_MAX];
    if (!path_make(path, profile, "favorites.html"))
        return "Favorites needs a valid profile folder.";
    if (os64_streq(source, path))
        return "This file is already the Favorites collection.";
    yonder_favorites_t *incoming = NULL;
    bool missing;
    const char *error = read_tree(source, false, &missing, &incoming);
    if (!error)
        error = update(profile, path, incoming, NULL, view);
    yonder_favorites_free(incoming);
    return error;
}

const char *yonder_favorites_save(const char *profile, const yonder_favorite_edit_t *edit,
                                  yonder_favorites_t **view)
{
    char path[OS64_PATH_MAX];
    if (!path_make(path, profile, "favorites.html"))
        return "Favorites needs a valid profile folder.";
    return update(profile, path, NULL, edit, view);
}

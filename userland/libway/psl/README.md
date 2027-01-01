# The Public Suffix List, pinned

`public_suffix_list.dat` is the Public Suffix List (publicsuffix.org): the
endings under which people register names, which is how a browser tells
where one site ends and the next begins. `test_psl.txt` is the test
vectors upstream keeps beside it. Both are upstream's bytes, **unmodified**,
from the commit `manifest.json` names and pins by SHA-256.

It is DATA, not code. libway builds a table from it at build time
(`userland/tools/psl_table.py`, PUBLIC_SUFFIX.md § The table), so a wrong or
missing entry is a wrong answer about who is the same site: a cookie set
for a name shared by two sites, or the wrong `Sec-Fetch-Site`. It changes
with a build, never at run time.

| File | What it is | Licence |
|---|---|---|
| `public_suffix_list.dat` | the list, both sections (ICANN and PRIVATE) | MPL-2.0 (its own header says so) |
| `test_psl.txt` | upstream's vectors, read by `tools/test_way_suffix_host.sh` | CC0 (public domain dedication, its own header) |
| `manifest.json` | the repository, the commit, its date, the licences, where the notice is, each file's SHA-256 | ours |

The notice for the table in `libway.so` is `license/public-suffix-list-LICENSE`,
installed as `/etc/licenses/public-suffix-list.txt` on both images: MPL-2.0
asks that whoever receives the built form be told where its source is.

## Taking a newer list

    tools/import_psl.py --take <commit>   fetch both files at a 40-digit commit
                                          of github.com/publicsuffix/list and
                                          rewrite manifest.json for it
    tools/import_psl.py --fetch           fetch both files at the manifest's
                                          commit; refuse any other bytes
    tools/import_psl.py --check           the tree's files are the pinned
                                          bytes (no network; the suite runs it)

After `--take`: read the diff of the `.dat` (each added or removed line is
a site boundary moved), run `tools/test_way_suffix_host.sh` (the generator
refuses a rule the lookup could not match as written), record the new pin
in THIRD_PARTY.md's row and log, and check again what the section below
says of the list.

## What was checked

- The list's own header asks that it be pulled from
  publicsuffix.org/list. That address serves only the newest copy, and a
  pin needs a commit, so the import reads the repository on GitHub at the
  pinned commit: the same file, by the same project, fetched once per
  update by a person, never by a running machine.
- At the pinned commit the list has 10,601 rules: 327 wildcards, 8
  exceptions, none written twice, every wildcard on the leftmost label,
  459 with a label in another script. Python's `punycode` codec and its
  `idna` codec give the same A-label for every one of those 459.
- No two rules share a name (a plain rule and a wildcard or an exception
  on it), so the table has as many rows as the list has rules
  (`suffix_table.h` allows several kinds on one row).

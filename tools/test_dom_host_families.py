#!/usr/bin/env python3
"""The DOM host's whole run calls every case family a filter can call.

tools/test_dom_host.c's main() runs one family when given its filter
(--window-proxy, --events, ...) and, given none, the whole suite. A family
reachable only by its filter is run by nobody who does not ask for it by
name, and a check in it can fail for weeks unseen. This reads main() and
fails when a function a filter calls is absent from the whole run, unless
EXEMPT names it with the reason.

A FILTER BRANCH is an `if` whose condition reads argv, with its block; the
whole run is main()'s body with every such branch taken out. The parse is
by balanced brackets over the source with its strings and comments
blanked, so a branch's spacing and line breaks do not matter. It fails
closed: an `if` that reads argv and has no braced block, or argv read in
an `if` it did not take out, is an error.
"""
import re
import sys

# A family the whole run leaves out, and why.
EXEMPT = {
    "dom_window_read_timing": "a timing readout with no checks",
}

SOURCE = "tools/test_dom_host.c"
NOT_FAMILIES = {"if", "for", "while", "switch", "return", "sizeof", "strcmp", "printf", "fprintf",
                "puts", "atoi", "strtoul", "fflush"}
CALL = re.compile(r"\b([A-Za-z_][A-Za-z_0-9]*)\s*\(")


def blank(text):
    """The source with string, character and comment bodies as spaces."""
    out, i, n = [], 0, len(text)
    while i < n:
        c = text[i]
        if text.startswith("/*", i):
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
        elif text.startswith("//", i):
            j = text.find("\n", i)
            j = n if j < 0 else j
        elif c in "\"'":
            j = i + 1
            while j < n and text[j] != c:
                j += 2 if text[j] == "\\" else 1
            j = min(j + 1, n)
        else:
            out.append(c)
            i += 1
            continue
        out.append("".join("\n" if ch == "\n" else " " for ch in text[i:j]))
        i = j
    return "".join(out)


def closing(text, start, opener, closer):
    """Index just past the bracket that closes text[start]."""
    depth = 0
    for i in range(start, len(text)):
        if text[i] == opener:
            depth += 1
        elif text[i] == closer:
            depth -= 1
            if depth == 0:
                return i + 1
    raise ValueError(f"unbalanced {opener}")


def split(source):
    """(filters, whole): each filter branch's (names, block), and the rest of main()."""
    clean = blank(source)
    match = None
    for match in re.finditer(r"^int main\(", clean, re.M):
        pass
    if match is None:
        raise ValueError("no main()")
    body_start = clean.index("{", match.end())
    body_end = closing(clean, body_start, "{", "}")
    filters, whole, at = [], [], body_start + 1
    for found in re.finditer(r"\bif\s*\(", clean[:body_end]):
        if found.start() < at:
            continue
        condition_end = closing(clean, found.end() - 1, "(", ")")
        if "argv" not in clean[found.end():condition_end]:
            continue
        rest = clean[condition_end:body_end]
        if not rest.lstrip().startswith("{"):
            raise ValueError(f"an `if` reading argv has no braced block (offset {found.start()})")
        block_start = condition_end + len(rest) - len(rest.lstrip())
        block_end = closing(clean, block_start, "{", "}")
        # The names are in the strings, which `clean` blanked.
        names = re.findall(r'"(--[a-z0-9-]+)"', source[found.end():condition_end])
        filters.append((names, clean[block_start:block_end]))
        whole.append(clean[at:found.start()])
        at = block_end
    whole.append(clean[at:body_end])
    return filters, "".join(whole)


def judge(source):
    """The complaints about `source`, none when it is sound."""
    try:
        filters, whole = split(source)
    except ValueError as error:
        return [f"{SOURCE}: {error}; has main() changed shape?"]
    if not filters:
        return [f"{SOURCE}: no filter branches found; has main() changed shape?"]
    if re.search(r"\bif\s*\([^;{]*\bargv\b", whole):
        return [f"{SOURCE}: an `if` reading argv was not taken as a filter branch"]
    run = set(CALL.findall(whole))
    complaints = []
    for names, block in filters:
        label = "/".join(names) or "an unnamed filter"
        for family in sorted(set(CALL.findall(block)) - NOT_FAMILIES):
            if family not in run and family not in EXEMPT:
                complaints.append(f"{SOURCE}: {family}() runs only under {label}; call it in the whole "
                                  f"run or name it in EXEMPT with the reason")
    filtered = set().union(*(set(CALL.findall(block)) for _, block in filters))
    for family in sorted(EXEMPT):
        if family in run:
            complaints.append(f"tools/test_dom_host_families.py: EXEMPT names {family}(), which the "
                              f"whole run calls")
        elif family not in filtered:
            complaints.append(f"tools/test_dom_host_families.py: EXEMPT names {family}(), which no "
                              f"filter calls")
    return complaints


def selftest():
    """The parse against the branch shapes main() has, and the ones it must refuse."""
    def main_of(body):
        return "int main(int argc, char **argv)\n{\n" + body + "\n    return 0;\n}\n"
    sound = main_of('    if(argc==2&&!strcmp(argv[1],"--a")){a_cases();printf("a) {");return 0;}\n'
                    '    if (argc == 2 && !strcmp(argv[1], "--b")) {\n        b_cases();\n        return 0;\n    }\n'
                    '    if(argc==2&&(!strcmp(argv[1],"--c")||!strcmp(argv[1],"--d"))){c_cases();return 0;}'
                    '    if(argc==2&&!strcmp(argv[1],"--e")){a_cases();return 0;}\n'
                    '    bool m=argc==2&&!strcmp(argv[1],"--mutants");\n'
                    '    a_cases();b_cases();c_cases();\n    if(!m){b_cases();}')
    cases = [
        ("every family in the whole run", sound, 0),
        ("a one-line branch's family missing", sound.replace("    a_cases();b_cases();", "    b_cases();"), 1),
        ("a spaced, many-line branch's family missing",
         sound.replace("b_cases();c_cases();\n    if(!m){b_cases();}", "c_cases();"), 1),
        ("a two-name branch's family missing", sound.replace("b_cases();c_cases();\n", "b_cases();\n"), 1),
        ("a family named only in a comment or a string",
         sound.replace("    a_cases();b_cases();", '    /* a_cases(); */ puts("a_cases();"); b_cases();'), 1),
        ("a branch with no braces", sound + main_of('    if(argc==2&&!strcmp(argv[1],"--f")) f_cases();'), 1),
    ]
    saved = dict(EXEMPT)
    EXEMPT.clear()
    failed = 0
    for name, source, want in cases:
        got = len(judge(source))
        if (got != 0) != (want != 0):
            print(f"selftest: {name}: {got} complaints, wanted {'some' if want else 'none'}", file=sys.stderr)
            failed += 1
    EXEMPT.update(saved)
    return failed


def main():
    if selftest():
        return 1
    complaints = judge(open(SOURCE, encoding="utf-8").read())
    for line in complaints:
        print(line, file=sys.stderr)
    return 1 if complaints else 0


if __name__ == "__main__":
    sys.exit(main())

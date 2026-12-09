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
closed: an `if` that reads argv and has no braced block is an error, and
so is any other read of argv, since a flag set from argv could dispatch a
family where this parse cannot see it. WHOLE_RUN_FLAGS names the flags
allowed, each usable only as `if(!flag)`.

THE WHOLE RUN IN PARTS. tools/test_dom_host_parallel.py runs the whole run
a part at a time (`--part NAME`, the parts `--parts` lists), so a family
outside every part would be run by the serial suite and by nobody in the
parallel one, and a family in two parts would be run twice there. A PART is
`if(dom_part("name")){...}` in the whole run, its condition that call and
nothing else, holding no part inside it. This fails when a call in the
whole run is in no part, when one call (its name with its arguments) is in
two, and when two parts share a name. A family split inside itself (one
teardown policy, one stripe of cuts) is a call for each argument list, and
each of those must be in exactly one part.
"""
import re
import sys

# A family the whole run leaves out, and why.
EXEMPT = {
    "dom_window_read_timing": "a timing readout with no checks",
}

# A flag main() sets from argv that is no filter, and why its `if(!flag)`
# blocks are whole-run code.
WHOLE_RUN_FLAGS = {
    "mutation_mode": "--mutants is the whole run without its allocation sweeps",
}

SOURCE = "tools/test_dom_host.c"
NOT_FAMILIES = {"if", "for", "while", "switch", "return", "sizeof", "strcmp", "printf", "fprintf",
                "puts", "atoi", "strtoul", "fflush", "strchr", "dom_part", "cut_watch"}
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
    """(filters, whole, text): each filter branch's (names, block), the rest of
    main() blanked, and the same rest as written (its strings kept)."""
    clean = blank(source)
    match = None
    for match in re.finditer(r"^int main\(", clean, re.M):
        pass
    if match is None:
        raise ValueError("no main()")
    body_start = clean.index("{", match.end())
    body_end = closing(clean, body_start, "{", "}")
    filters, spans, at = [], [], body_start + 1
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
        spans.append((at, found.start()))
        at = block_end
    spans.append((at, body_end))
    # Blanking keeps every offset, so the two texts line up.
    return (filters, "".join(clean[a:b] for a, b in spans),
            "".join(source[a:b] for a, b in spans))


PART = re.compile(r"\bif\s*\(\s*dom_part\s*\(")


def calls(text):
    """Each call in blanked `text` as its name and arguments, spaces taken out."""
    found = []
    for call in CALL.finditer(text):
        if call.group(1) not in NOT_FAMILIES:
            arguments = text[call.end() - 1:closing(text, call.end() - 1, "(", ")")]
            found.append(call.group(1) + re.sub(r"\s+", "", arguments))
    return found


def partition(whole, text):
    """The complaints about the whole run's parts: a call in none or in two,
    a name used twice, a part that is not `if(dom_part("name")){...}`."""
    complaints, owner, names, outside, at = [], {}, [], [], 0
    for found in PART.finditer(whole):
        if found.start() < at:
            continue
        opened = whole.index("(", found.start())
        condition_end = closing(whole, opened, "(", ")")
        name = re.fullmatch(r'\s*dom_part\s*\(\s*"([a-z0-9-]+)"\s*\)\s*', text[opened + 1:condition_end - 1])
        rest = whole[condition_end:]
        if name is None or not rest.lstrip().startswith("{"):
            complaints.append(f"{SOURCE}: a part at offset {found.start()} is not "
                              f"`if(dom_part(\"name\")){{...}}`")
            continue
        block_start = condition_end + len(rest) - len(rest.lstrip())
        block_end = closing(whole, block_start, "{", "}")
        block = whole[block_start + 1:block_end - 1]
        if PART.search(block):
            complaints.append(f"{SOURCE}: part {name.group(1)} holds another part")
        names.append(name.group(1))
        for call in calls(block):
            if call in owner:
                complaints.append(f"{SOURCE}: {call} is in part {owner[call]} and part {name.group(1)}; "
                                  f"the parallel run would run it twice")
            else:
                owner[call] = name.group(1)
        outside.append(whole[at:found.start()])
        at = block_end
    outside.append(whole[at:])
    if not names:
        return [f"{SOURCE}: the whole run has no parts; has main() changed shape?"]
    for name in sorted({n for n in names if names.count(n) > 1}):
        complaints.append(f"{SOURCE}: two parts are named {name}")
    for call in calls("".join(outside)):
        complaints.append(f"{SOURCE}: {call} is in the whole run but in no part; the parallel run "
                          f"would leave it out (put it in an `if(dom_part(\"name\")){{...}}` block)")
    return complaints


def judge(source):
    """The complaints about `source`, none when it is sound."""
    try:
        filters, whole, text = split(source)
    except ValueError as error:
        return [f"{SOURCE}: {error}; has main() changed shape?"]
    if not filters:
        return [f"{SOURCE}: no filter branches found; has main() changed shape?"]
    # What is left may read argv in one way: to set a flag WHOLE_RUN_FLAGS
    # names, and such a flag may be used in one way, `if(!flag)`, whose block
    # is whole-run code. Anything else could dispatch a family by its filter
    # where this parse would count it as the whole run's.
    rest = whole
    for flag in WHOLE_RUN_FLAGS:
        rest, declared = re.subn(rf"\bbool\s+{flag}\s*=[^;]*;", " ", rest)
        if declared > 1:
            return [f"{SOURCE}: {flag} is set from argv more than once"]
        if re.search(rf"\b{flag}\b", re.sub(rf"\bif\s*\(\s*!\s*{flag}\s*\)", " ", rest)):
            return [f"{SOURCE}: {flag} is used other than as `if(!{flag})`; a family could run only "
                    f"under its filter"]
    if re.search(r"\bargv\b", rest):
        return [f"{SOURCE}: main() reads argv outside a filter branch's condition and the flags "
                f"this checker knows ({', '.join(sorted(WHOLE_RUN_FLAGS))})"]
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
    return complaints + partition(whole, text)


def selftest():
    """The parse against the branch shapes main() has, and the ones it must refuse."""
    def main_of(body):
        return "int main(int argc, char **argv)\n{\n" + body + "\n    return 0;\n}\n"
    filters = ('    if(argc==2&&!strcmp(argv[1],"--a")){a_cases();printf("a) {");return 0;}\n'
               '    if (argc == 2 && !strcmp(argv[1], "--b")) {\n        b_cases();\n        return 0;\n    }\n'
               '    if(argc==2&&(!strcmp(argv[1],"--c")||!strcmp(argv[1],"--d"))){c_cases();return 0;}'
               '    if(argc==2&&!strcmp(argv[1],"--e")){a_cases();return 0;}\n'
               '    if(argc==3&&!strcmp(argv[1],"--part")){dom_part_only=argv[2];}\n'
               '    bool mutation_mode=argc==2&&!strcmp(argv[1],"--mutants");\n')
    part_a = '    if(dom_part("a")){a_cases();}\n'
    sound = main_of(filters + part_a +
                    '    if (dom_part( "bc" )) {\n        b_cases();\n        c_cases();\n    }\n'
                    '    if(dom_part("s-off")){s(false);}if(dom_part("s-on")){s(true);}\n'
                    '    if(!mutation_mode){if(dom_part("sweeps")){b_sweeps();}\n'
                    '        if(dom_part("stripe-0")){t(0, 2);}if(dom_part("stripe-1")){t(1,2);}}\n'
                    '    if(dom_part_only&&!dom_part_hits){fprintf(stderr,"none");return 2;}')
    # Each case and the complaint it must draw (None: no complaint at all).
    cases = [
        ("every family in the whole run, each in one part", sound, None),
        ("a one-line branch's family missing", sound.replace(part_a, ""), "a_cases() runs only under --a"),
        ("a spaced, many-line branch's family missing",
         sound.replace("        b_cases();\n        c_cases();", "        c_cases();"), "b_cases() runs only under --b"),
        ("a family dispatched through a flag set from argv",
         sound.replace(part_a, '    bool only=argc==2&&!strcmp(argv[1],"--a");\n'
                       "    if(only){a_cases();return 0;}\n"), "reads argv outside"),
        ("a family under the known flag used un-negated",
         sound.replace(part_a, "    if(mutation_mode){" + part_a + "}\n"), "used other than"),
        ("a two-name branch's family missing", sound.replace("        c_cases();\n", ""),
         "c_cases() runs only under --c/--d"),
        ("a family named only in a comment or a string",
         sound.replace(part_a, '    if(dom_part("a")){/* a_cases(); */ puts("a_cases();");}\n'),
         "a_cases() runs only under --a"),
        ("a branch with no braces", sound + main_of('    if(argc==2&&!strcmp(argv[1],"--f")) f_cases();'),
         "no braced block"),
        ("a family in no part", sound.replace(part_a, part_a + "    d_cases();\n"), "d_cases() is in the whole "
         "run but in no part"),
        ("a family in two parts", sound.replace(part_a, part_a + '    if(dom_part("d")){c_cases();}\n'),
         "c_cases() is in part d and part bc"),
        ("one sub-part (a family and its arguments) in two parts",
         sound.replace(part_a, part_a + '    if(dom_part("s-again")){s(true);}\n'),
         "s(true) is in part s-again and part s-on"),
        ("a sub-part in no part", sound.replace(part_a, part_a + "    s(2);\n"),
         "s(2) is in the whole run but in no part"),
        ("a stripe in two parts", sound.replace(part_a, part_a + '    if(dom_part("stripe-again")){t(1,2);}\n'),
         "t(1,2) is in part stripe-again and part stripe-1"),
        ("a stripe in no part", sound.replace('if(dom_part("stripe-1")){t(1,2);}', "t(1,2);"),
         "t(1,2) is in the whole run but in no part"),
        ("two parts of one name",sound.replace(part_a, part_a + '    if(dom_part("a")){d_cases();}\n'),
         "two parts are named a"),
        ("a part inside a part",
         sound.replace(part_a, part_a + '    if(dom_part("d")){if(dom_part("e")){d_cases();}}\n'),
         "part d holds another part"),
        ("a part with more to its condition",
         sound.replace(part_a, part_a + '    if(dom_part("d")&&argc>1){d_cases();}\n'), "is not `if(dom_part"),
        ("a whole run with no parts", main_of(filters + "    a_cases();b_cases();c_cases();"), "has no parts"),
    ]
    saved = dict(EXEMPT)
    EXEMPT.clear()
    failed = 0
    for name, source, want in cases:
        got = judge(source)
        if bool(got) if want is None else not any(want in line for line in got):
            print(f"selftest: {name}: wanted {repr(want) if want else 'no complaint'}, got {got}",
                  file=sys.stderr)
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

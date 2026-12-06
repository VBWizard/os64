#!/usr/bin/env python3
"""The DOM host's whole run calls every case family a filter can call.

tools/test_dom_host.c's main() runs one family when given its filter
(--window-proxy, --events, ...) and, given none, the whole suite. A family
reachable only by its filter is run by nobody who does not ask for it by
name, and a check in it can fail for weeks unseen. This reads main() and
fails when a function a filter calls is absent from the whole run, unless
EXEMPT names it with the reason.
"""
import re
import sys

# A family the whole run leaves out, and why.
EXEMPT = {
    "dom_window_read_timing": "a timing readout with no checks",
}

SOURCE = "tools/test_dom_host.c"
NOT_FAMILIES = {"strcmp", "printf", "fprintf", "puts", "atoi", "strtoul", "fflush"}


def main():
    lines = open(SOURCE, encoding="utf-8").read().split("\n")
    start = max(i for i, line in enumerate(lines) if re.match(r"int main\(", line))
    filters, whole = {}, []
    for line in lines[start:]:
        match = re.search(r'strcmp\(argv\[1\],"(--[a-z0-9-]+)"\)\)\{(.*)', line)
        if match:
            called = set(re.findall(r"\b([a-z_][a-z_0-9]*)\(", match.group(2))) - NOT_FAMILIES
            filters[match.group(1)] = called
        else:
            whole.append(line)
    run = set(re.findall(r"\b([a-z_][a-z_0-9]*)\(", "\n".join(whole)))
    missing = [(name, family) for name, called in sorted(filters.items())
               for family in sorted(called) if family not in run and family not in EXEMPT]
    stale = sorted(family for family in EXEMPT if family in run)
    for name, family in missing:
        print(f"{SOURCE}: {family}() runs only under {name}; call it in the whole run "
              f"or name it in EXEMPT with the reason", file=sys.stderr)
    for family in stale:
        print(f"tools/test_dom_host_families.py: EXEMPT names {family}(), which the whole run calls",
              file=sys.stderr)
    if not filters:
        print(f"{SOURCE}: no filters found; has main() changed shape?", file=sys.stderr)
        return 1
    return 1 if missing or stale else 0


if __name__ == "__main__":
    sys.exit(main())

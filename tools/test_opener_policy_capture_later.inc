// The second capture's 16 cases (test_opener_policy_host.c § The second
// capture), Chrome 159.0.8154.59 and Firefox 161.0, the same two origins:
// what it says, whether the navigation left the initial blank document
// of an opener with the first policy (`first`) or a page with that policy
// on the opener's origin, the response's policy, whether it was on
// another origin, whether any of the body arrived after the head, and
// whether each browser cut the link. A: a load that dies after its head;
// B: window.name, which each browser's window read empty in exactly the
// rows it cut; C and D: a later navigation between two documents of one
// policy, on one origin and on two. Firefox's head-only rows were read
// twice, the same both times.
    {"A1 a body cut short, from the blank", true, C_UN, C_SO, false, true, true, true},
    {"A2 the head alone, from the blank", true, C_UN, C_SO, false, false, true, false},
    {"A3 a body cut short, later", false, C_UN, C_SO, false, true, true, true},
    {"A4 the head alone, later", false, C_UN, C_SO, false, false, true, false},
    {"B1 window.name, a switch from the blank", true, C_UN, C_SO, false, true, true, true},
    {"B2 window.name, no switch from the blank", true, C_UN, C_UN, false, true, false, false},
    {"B3 window.name, a switch later", false, C_UN, C_SO, false, true, true, true},
    {"B4 window.name, another origin, no switch", false, C_UN, C_UN, true, true, false, false},
    {"B5 window.name the page set, a switch", false, C_UN, C_SO, false, true, true, true},
    {"B6 window.name, no switch later", false, C_UN, C_UN, false, true, false, false},
    {"C1 same-origin to same-origin, the popup navigates", false, C_SO, C_SO, false, true, false, false},
    {"C2 same-origin to same-origin, the opener navigates", false, C_SO, C_SO, false, true, false, false},
    {"C3 noopener-allow-popups to itself, the opener navigates", false, C_NAP, C_NAP, false, true, false, false},
    {"D1 same-origin to same-origin, the popup navigates", false, C_SO, C_SO, true, true, true, true},
    {"D2 same-origin to same-origin, the opener navigates", false, C_SO, C_SO, true, true, true, true},
    {"D3 noopener-allow-popups to itself, the opener navigates", false, C_NAP, C_NAP, true, true, true, false},

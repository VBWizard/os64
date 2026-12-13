#ifndef WAY_SUFFIX_H
#define WAY_SUFFIX_H

// THE PUBLIC SUFFIX LIST (publicsuffix.org; PUBLIC_SUFFIX.md): the endings
// under which people register names, `com`, `co.uk` and a hosting
// service's own domain alike, and so where one site ends and the next
// begins. A site's name is its REGISTRABLE DOMAIN: the public suffix and
// one label more (the URL Standard's host public suffix and registrable
// domain).
//
// The list is the one libway/psl/ pins, BOTH of its sections (ICANN and
// PRIVATE), built into libway.so at build time as read-only data. It
// changes with a build and never at run time.
//
// PURE: no allocation, no lock, no system call, no clock. Each answer is a
// pointer INTO the caller's `host`, which these read and never write, and
// never past its NUL.
//
// THE HOST IS AS os64's URL PARSER WRITES IT: lower-case ASCII, a label in
// another script already its A-label (`xn--...`). The rules are compared
// byte for byte, so a host in any other form is matched as written, which
// is not what the list means by it. What the answers are for shapes that
// parser lets through:
//
//   - one trailing dot is the root's, so `example.co.uk.` has the suffix
//     `co.uk.` and the site `example.co.uk.` (the dot kept, as it is part
//     of the host's spelling);
//   - any other empty label (a leading dot, two dots together, two
//     trailing dots, a host that is only dots) gives no answer at all;
//   - an IP literal (way_host_is_ip) has no suffix and no site.
//
// The algorithm is the list's own ("Formal algorithm"): of the rules that
// match, an exception prevails, else the one with the most labels, else
// `*`, so an ending the list does not name is a public suffix of one label.

#pragma GCC visibility push(default)

// The public suffix of `host`, or NULL for a NULL or empty host, an IP
// literal, or a host with an empty label (the root's one trailing dot is
// not one).
const char *way_suffix_of(const char *host);

// The registrable domain of `host` (the name of its site), or NULL where
// way_suffix_of has none and where the host IS a public suffix.
const char *way_suffix_site(const char *host);

#pragma GCC visibility pop

#endif

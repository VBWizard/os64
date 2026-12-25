# Public roots for os64 HTTPS

This pinned public trust snapshot supplies the ext2 image's default
`/etc/certs/roots.pem`. The image build installs it alongside the other system
configuration under `/etc`. A selected `tls.conf`, including `/home/tls.conf`,
can replace that store through the configuration ladder; selection never unions
stores or silently falls back. The FAT lifeboat is not provisioned with this bundle.

## Source and compatibility

The source is curl's Mozilla CA extract dated **2026-12-03** ("Certificate
data from Mozilla as of: Thu Dec  3 04:12:02 2026 GMT"), downloaded from
<https://curl.se/ca/cacert.pem> over host-verified HTTPS on 2026-12-24. The
published checksum at <https://curl.se/ca/cacert.pem.sha256> matched:

```text
e356a5219f234da64b8589947e3a6f1ed9fc0906358c8d354d804bf3c0ff2f12
```

The source has 113 certificates. os64's current anchor loader accepts 110 and
refuses 3. The bundle contains exactly the accepted certificates, with
unchanged DER bytes and original ordering. Certificate labels in the source
include non-ASCII text, which the bounded ASCII PEM loader rejects; the
bundle replaces explanatory text with an ASCII provenance header.

The exclusions are recorded individually by subject, certificate SHA-256,
and policy reason in [manifest.json](trust/mozilla/2026-12-03/manifest.json):
2 anchor-policy refusals (NetLock Arany, Firmaprofesional CIF A62634068) and
1 SAN-policy refusal (Izenpe.com). These are compatibility exclusions, not declarations that those CAs are malicious or invalid under
other clients' policies.

Anchor import distinguishes the installed name/key from a peer certificate:
zero/negative serials, a self-signature outside the peer SHA-2 allowlist, and
GeneralizedTime before 2050 do not prevent import. This admits the Go Daddy G2,
Starfield G2 and Services G2, SECOM RootCA2, both HARICA 2015 roots, Certum
Trusted Network CA 2, Certum Trusted Network CA, TWCA Root and ACCVRAIZ1.
Key strength, CA/Key Usage and restrictive extension checks remain enforced.
See [TLS_CERTIFICATE_POLICY.md](TLS_CERTIFICATE_POLICY.md) for the import
contract and the boundary between the authenticated path and redundant tails.

Default [roots.pem](trust/mozilla/2026-12-03/install/roots.pem): **110 roots**, 162916
bytes, SHA-256:

```text
e2283a19eac7755662799aa0a096001e83cd42314fd8dcbf240cba94eb66fc46
```

### What changed from the 2026-08-13 snapshot

Mozilla removed eight roots between the two extracts and added none: Buypass
Class 2 Root CA, Buypass Class 3 Root CA, QuoVadis Root CA 1 G3, QuoVadis
Root CA 3 G3, Certigna Root CA, emSign ECC Root CA - G3, emSign Root CA - C1
and emSign ECC Root CA - C3. All eight were installed by the 2026-08-13
bundle; none is now. The manifest's `removed_upstream` list records each by
subject, certificate SHA-256, SubjectPublicKeyInfo SHA-256, its verdict then
and the snapshot it was last in, which is what outlives the deleted directory.

Four roots excluded in August are installed now: Microsoft RSA Root
Certificate Authority 2017, Microsoft ECC Root Certificate Authority 2017,
OISTE WISeKey Global Root GB CA and OISTE WISeKey Global Root GC CA. Each
carries Microsoft's CA Version extension (1.3.6.1.4.1.311.21.1), which the
loader refused as EXTENSION in August. b476f99af (2026-10-09, "Support
Microsoft certificate purpose and issuance extensions") taught the loader
that noncritical extension and did not regenerate the snapshot, so from that
commit the committed snapshot disagreed with the loader and
`tools/check_tls_public_roots.py` failed on the tree, with nothing running
it. Regenerating against the current loader, as the update policy below
says, admits them; Mozilla's extract carries all four. Widening trust was not
decided in b476f99af, which was verified with the roots unchanged: the four
were admitted on 2026-12-24 by Chris's ruling. All four carry the extension
noncritical with the value 0, and the policy suite's
`trusted-ca-version-anchor-ecdsa` and `-rsa` cases authenticate a chain to a
generated root of that shape; no pinned public chain reaches any of the four.

This is an **os64 compatibility subset**, not the complete Mozilla browser
trust policy. curl's extraction drops browser-side domain and other root
constraints that are not encoded in the certificates. os64 enforces its
certificate extension policy but does not implement those external browser
restrictions, revocation checks, CT verification or alternate path building.
See [curl's extraction notes](https://curl.se/docs/caextract.html) and
[TLS.md](TLS.md). Websites depending on excluded roots or unsupported chains
may fail. Do not add arbitrary peer-supplied certificates to make them pass.

The original bundle, checksum, derived bundle, exclusion manifest, and
[MPL-2.0 license](trust/mozilla/2026-12-03/LICENSE-MPL-2.0.txt) are retained
under `trust/mozilla/2026-12-03/`. The certificate data is Mozilla-derived and
MPL-2.0; the bundle's changed packaging is described above.

## Validation

`python3 tools/check_tls_public_roots.py` judges the snapshot, which is the
one dated directory under `trust/mozilla/` (the build takes its
`install/roots.pem` and the policy suite asks this tool for it, so no file
names its date). It checks the source
against the recorded and published checksums and against its own "as of"
date and directory name; that every source root has exactly one verdict, in
source order; that the bundle is exactly the provenance header and the
accepted roots' unchanged source bytes; it reproduces each accept/refuse
decision with the production policy, loads the whole bundle with the real
PEM loader, and refuses a bundle that still trusts a root recorded as
removed upstream, by its certificate or by another certificate carrying its
key (the loader makes an anchor of exactly a certificate's subject and key,
and every certificate in the bundle is shown to load). A bundle's
certificates are the ones the loader itself decoded: the probe reports each
certificate `trust_pem.c` hands to `os64_tls_trust_add_der`, so CRLF and an
unterminated last line read as os64 reads them, and a bundle the loader takes
nothing from fails. `tools/host_suites.py` runs it beside the TLS host
suites, with `test_tls_public_roots_host.py`, which proves those rules on
copies of the snapshot. The policy/PEM probe uses ASan/UBSan.

`--generate DIR --previous OLD_DIR` writes `manifest.json` and
`install/roots.pem` from `DIR/cacert.pem` with the same probe, and records
what changed upstream since `OLD_DIR`. The manifest's verdicts are derived
and written afresh; its history is not: `history_since`, `removed_upstream`
(with each root's verdict then) and `added_upstream` record snapshots whose
directories are gone. Regenerating a directory carries its manifest's
history forward, `--previous` adds to it and never replaces it, and the
judge refuses a manifest without all three (an empty list is written out).
Regenerating the current snapshot after a policy change is therefore
`--generate` on its own directory. Run over the 2026-08-13 source it
reproduces that snapshot's files byte for byte once the four roots above are
given back the verdict the loader gave in August, which is the evidence that
it is the procedure the first snapshot was made by. `--removed-against
BUNDLE` asks the removal question of any bundle; against the 2026-08-13
bundle it names all eight removed roots.

The policy suite's `root-removed-from-store` case is the rule an update
depends on: the chain `valid` authenticates is refused, for want of an
anchor, by a store holding another root in place of its own.

The host policy corpus exercises successful chains using zero/negative-serial,
SHA-1-self-signed and early-GeneralizedTime anchors, plus matching refusals in
certificates on the authenticated path. Redundant tails after authentication
do not veto that path. Weak keys and restrictive anchor extensions remain covered.

For the 2026-12-03 snapshot, a fresh ext2 image's `/etc/certs/roots.pem`
matched the pinned file byte for byte, and in QEMU yonder loaded
`https://example.com/` (200) under that default store, with no `tls.conf`. The
2026-08-13 snapshot's acceptance also ran `testrun tlstrusttest` and two
os64get downloads in the guest. Neither snapshot has been rechecked on P5 by
this record.

## P5 installation for checkout

New ext2 images include the bundle automatically. To update an existing P5,
install a `libtls.so` from b476f99af or later with the bundle: an older loader
refuses the four roots carrying Microsoft's CA Version extension, and one
refused root fails the whole bundle's load. Use the same trusted administrative
transfer used for executables to provision this trust file. The valet's CRC
checks transfer integrity; its connection does not authenticate the source.

Add this directory to the running Windows os64serve command's served roots
(the server searches directories without recursion):

```text
\\wsl$\Ubuntu-big2\home\yogi\src\os64\trust\mozilla\2026-12-03\install
```

Use an explicit destination for the one file, replacing BUILDHOST with the
normal build-host name or Windows LAN address:

```sh
mkdir /etc/certs
os64get BUILDHOST roots.pem /etc/certs/roots.pem
os64get https://example.com/ /home/example.html
os64get https://www.rfc-editor.org/rfc/rfc9112.txt /home/rfc9112.txt
```

The default path needs no tls.conf. If a selected tls.conf already names a
fixture or another bundle, change that setting deliberately to
`trust_store = /etc/certs/roots.pem`; there is no fallback from a bad selected
file. Leave `https_proxy` unset for native HTTPS checkout. No fixture host
mapping is needed for these public DNS names. Use `cat /home/example.html`
and `head /home/rfc9112.txt` to inspect the results.

The served `install` directory contains just the deployment bundle; source
and audit files stay in its parent directory. Use the explicit destination
above rather than filename routing.

## Update and removal policy

The shipped default requires manual root maintenance. Rebuilding the ext2
image restores the pinned bundle under `/etc`; personal store selection belongs
in `/home/tls.conf`, and custom bundles should live on a persistent filesystem.
Check the upstream extract at
least monthly and promptly when a relevant CA distrust or compromise is
announced. There is no automatic online root fetching during a handshake,
and no claim of OCSP/CRL coverage.

For an update, fetch the new dated source and checksum over trusted host
HTTPS, retain both, regenerate the compatible subset against the current
production loader (`tools/check_tls_public_roots.py --generate`), and review
every addition, removal and exclusion. Repeat bundle-load and public-site
acceptance. Update the pinned snapshot, manifest, validation tool and this
record together in a separate reviewable change. The previous snapshot's
directory is deleted in the change that installs the next; git history is the
archive, and the new manifest's `removed_upstream` list is the record of what
the update withdrew.
Deploy the complete replacement through the existing staged administrative
install; do not union old and new roots. A new os64get invocation reloads the
file, while an existing invocation retains its immutable snapshot. Review any
rollback for trust that the newer snapshot deliberately removed
(`--removed-against` the bundle being restored). A change to the anchor
policy that changes a verdict regenerates the snapshot in the same change, or
the check tool fails on the tree from that commit on.

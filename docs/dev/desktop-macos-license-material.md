# Mac app licenses and library sources

## Published beta

The [Beta 2 release](https://github.com/connectedloops/safeparts/releases/tag/desktop-macos-v0.1.0-beta.2) includes `Third-Party-Licenses.txt` alongside `Safeparts.app` in the ZIP. The optional `LGPL-Sources.tar.xz` archive contains sources, patches and build instructions for GLib, GThread and GNU gettext's libintl. `SHA256SUMS.txt` covers both downloads.

For Qt 6.9.1 (LGPL v3), follow the release notes for the [Qt source archive](https://download.qt.io/archive/qt/6.9/6.9.1/single/qt-everywhere-src-6.9.1.tar.xz), its checksum, the matching Homebrew recipe and patches. The notes describe replacing shared libraries and signing a copy of the app ad hoc. A modified library build has not been tested. Neither the release links nor the local inventory certify legal compliance.

## Local bundle inventory

The local workflow inventories the exact bundle built with Qt 6.9.1. It does not assemble or verify the published downloads.

First build the package. Populate `target/desktop-license-cache/qtbase-6.9.1/LICENSES/` from the `LICENSES` directory at the exact Qt tag [`v6.9.1`](https://github.com/qt/qtbase/tree/v6.9.1/LICENSES), then create `SHA256SUMS` from sorted relative paths. The packaging script pins the cache-manifest hash and works without network access:

```bash
mise run desktop:package:local
mise run desktop:package:licenses
```

Inspect `target/desktop-license-material/inventory.json` and verify `SHA256SUMS`. Before replacing any output, the command requires the package source to match clean `HEAD`, verifies the exact bundle tree, freshly inspects its Mach-O closure, and checks each binary's package-recorded source path, unmodified snapshot hash, verified raw deployed hash, final deployed hash, formula-prefix containment, and receipt identity. Packaging resolves the original load graph, freezes package-owned snapshots, uses `macdeployqt` only for layout/resources, then overwrites every Mach-O from those snapshots. It requires raw deployed bytes to equal source and snapshot bytes before rewriting the recorded absolute, `@rpath`, or loader-relative edges, removing runpaths, and signing. The output includes the repository MIT text, CXX 1.0.195 MIT and Apache texts, the exact Qtbase 6.9.1 license set, package-bound Homebrew receipts, Qt/Homebrew SPDX records, and the deployed Mach-O-to-component map. Rust entries are target-filtered conservative Cargo candidates split into runtime and host build/proc-macro groups. A package reachable in both roles remains in both groups; without a link map neither group proves that every candidate is linked.

The cache manifest is pinned and must exactly describe a canonical regular-file tree; extra, missing, linked, duplicate, malformed, absolute, or traversing entries fail. The inventory deliberately reports `distribution_ready: false`. The local output lacks exact notices or license texts for several separately bundled Homebrew dylibs, a durably retained Qt 6.9.1 corresponding-source archive, complete build configuration or modification records, and a reviewed distribution replacement procedure.

## Local replacement rehearsal

The ad-hoc local bundle keeps Qt frameworks and plugins dynamically replaceable. A technical rehearsal would copy the bundle, replace only its Qt 6.9.1 ABI-compatible frameworks and Cocoa/macOS-style plugins, run the same load-path normalization and ad-hoc signing steps, then run `desktop:package:smoke` against an identity-bound manifest for that copy. Do not reuse the current manifest after replacement.

No independently built compatible Qt 6.9.1 replacement is available in the approved local material, so that rehearsal is not yet demonstrated. Acquiring or building one is separate from this milestone. Ad hoc signing alone does not test replacement or establish notarization.

## Packaged workflow checks

The `desktop-actions` tests use the development Qt installation. For the relocated app, see the [external Accessibility harness and its limits](desktop-text-round-trip.md#local-apple-silicon-bundle-material). It requires owner-granted permission. Keep test controls out of the production app.

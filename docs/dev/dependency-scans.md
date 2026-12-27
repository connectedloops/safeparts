# Dependency scans

From the repository root, install the pinned tools with `mise install`, then run:

```bash
mise run security:scan
```

You need Python 3.11 or newer, Trivy 0.74.0, Bun 1.3.11 and the repository's Rust toolchain. The command checks the current locked dependency graphs against Trivy's vulnerability database. It does not install JavaScript dependencies or build applications. Cargo's `metadata --locked --all-features` check can fetch registry metadata and crate sources; it neither upgrades the lockfile nor executes build scripts.

## Supported scope

`python3 scripts/dev/dependency_scan.py` scans the same three lockfiles with or without `--scope supported`. Any other scope exits 2 before the script runs tools or writes reports.

| Graph | Products covered |
| --- | --- |
| `Cargo.lock` | Core, CLI, WASM, and the desktop CXX adapter, including platform and development dependencies |
| `web/bun.lock` | Web app, build tools, deployment tools and test dependencies |
| `web/help/bun.lock` | English and Arabic help, including build and development dependencies |

The script checks that the Cargo workspace lists exactly the five supported crates with no exclusions and that locked Cargo metadata agrees. It checks each Bun lockfile's root dependency declarations against its `package.json`, including development dependencies. Manifest drift, missing files, symlinked inputs, unexpected workspaces and incomplete scanner inventories fail the command. Changes to workspace or override policy require an explicit scan-contract review.

Trivy's filesystem scan receives only the named Cargo lockfile. The scanner must return each locked crate name and version exactly once, including local workspace crates. A missing, unexpected or duplicate pair fails the scan, as does a finding for a crate version outside that inventory. The check covers crates.io and local packages. Other sources require review because a name and version alone cannot distinguish package origins.

For each Bun lockfile, the script parses every package record with pinned Bun and an independent strict JSONC check, then writes a CycloneDX 1.5 inventory of canonical npm name/version identities. It scans that inventory through pinned Trivy's SBOM command using the same current database. Nested and scoped packages, npm aliases, optional platform packages and development dependencies all enter the inventory. Repeated identities are scanned once per lockfile; every original resolution key remains attached to the identity and its findings. Missing or unexpected scanned identities, duplicate JSON keys, malformed versions and unsupported non-registry identities exit 2. The report compares expected and scanned identities before declaring completion.

Trivy 0.74.0's native Bun parser treats hierarchical resolution keys as package names, so it can report patched root versions while failing to query advisories for vulnerable nested versions. A nonempty native inventory is not proof of coverage. Keep the normalized path and reconciliation until a replacement passes the live nested-version regression.

The scan excludes `node_modules` examples, dependencies bundled inside package tarballs but absent from the lock, generated WASM packages, build outputs and other applications' lockfiles. `Cargo.lock` covers the desktop app's Rust bridge, not Qt, bundled dylibs or the published Mac ZIP. See the [local bundle inventory](desktop-macos-license-material.md) for those library inputs. The scan does not inspect agent tooling, container images, secrets or source code.

All severities, including unknown severity and findings without fixes, count. Development dependencies are included rather than suppressed: build and deployment tools can affect what we ship. The summary labels findings as `dev` only when Trivy marks the corresponding package that way. The Bun inventory does not infer reachability or dev/prod classification, so its findings appear as `other/unknown` even when all root dependencies are development tools. This is not a runtime-exposure assessment. Bun counts are unique name/version/advisory occurrences within each graph, with all duplicate lock keys listed alongside each finding; counts are not globally deduplicated advisory totals.

The script clears `TRIVY_*` environment settings and supplies an empty configuration and ignore file from its temporary working directory. Repository or personal Trivy filters, VEX settings and advisory ignore files do not change this gate. It has no advisory suppression list or severity threshold.

The [web dependency review](surfaces/web-dependencies.md#result-and-reproduction) records an earlier scan and the high-severity findings open at the time. Check your current report for today’s findings. Canonical identity reconciliation fixes the native parser's coverage gap; it does not clear those findings or establish whole-repository security.

## Database and artifacts

Each invocation checks for Trivy database updates using the local cache. Trivy can reuse a database until its published `NextUpdate`; this is not a forced download on every invocation. The script requires database schema 2, `UpdatedAt` at or before the current UTC time, and `NextUpdate` after it. Missing, expired or future-dated metadata and update failures exit 2. Keep your system clock correct. After that check, the scan uses the same database with updates disabled.

Reports live under `target/security/supported/`:

- `report.json`: schema 2 report with exact input and manifest SHA-256 hashes, tool version, database timestamps and SHA-256, start/end times, command outcomes, package inventories, findings and totals. `cargo_inventory_comparison` and `bun_inventory_comparison` list expected identities, scanned counts, missing entries and unexpected entries. The Bun comparison also records the original lock keys and SBOM hashes. `BunLockKeys` maps normalized packages and findings back to the source lockfile named by `Target`.
- `scanner.json`: Trivy's unmodified Cargo filesystem response.
- `*-bun.lock.cdx.json` and `scanner-*-bun.lock.json`: normalized Bun input inventories and unmodified Trivy SBOM responses. Consult `report.json` for validated completion; a raw response alone does not prove coverage.
- `summary.txt`: the same human summary printed to the terminal.
- `cache/db/`: the database and its metadata used for the scan.

Run one scan at a time. Each run replaces the reports and invalidates previous success before calling tools. Archive the directory before rerunning if you need comparison evidence. The pinned scanner and input hashes make the scan procedure reproducible; fresh advisory data can change findings for unchanged lockfiles. Preserve the database with the report when you need the exact advisory snapshot. Generated reports and databases stay untracked under `target/`.

| Exit | Meaning |
| --- | --- |
| `0` | All three graphs scanned successfully with no vulnerability findings. |
| `1` | The scan completed and found one or more vulnerabilities at any severity. |
| `2` | The scan did not complete reliably: tool/version, input, resolution, database, timeout, scanner output or report-writing failure. |

Check `coverage_complete` for scan completion. Schema 2 retains `coverage_gaps` as an empty array even on failure. An error report has `status: "error"`, `coverage_complete: false` and a null finding count, not zero. An interrupted process can leave the initial incomplete report; require the command's successful completion as well as the JSON status. If the report directory is unwritable, the command prints an error and exits 2. Treat an older report as stale.

A finding exit is not a fixture-test failure. Review the affected package/version and advisory in the JSON. Do not add ignores to make the scan pass.

## RustSec and verification

Keep running `mise run audit`. Its existing RustSec vulnerability, unsound/unmaintained warning and reviewed-exception policy remains independent and unchanged. A Trivy report does not replace it or import its exceptions.

Run the controlled CLI fixtures with:

```bash
python3 scripts/dev/test_dependency_scan.py
```

These tests run the script against temporary source trees with stand-ins for external tools. They check that development findings count and unrelated lockfiles stay out of the scan. They also cover scoped and nested duplicate identities, invalid inputs, manifest and workspace drift, scanner failures, database freshness, report completeness and attempts to suppress findings through local settings. `mise run workflow:policy`, `mise run verify:safety` and the Rust CI and merge gate policy jobs run these offline fixtures.

After a live supported scan has populated the cache, run the real Bun/Trivy public-CLI regression explicitly:

```bash
DEPENDENCY_SCAN_LIVE=1 mise exec -- python3 scripts/dev/test_dependency_scan.py -k live
```

It uses a patched root picomatch and a vulnerable nested development copy, requires a current database, and asserts both advisory detection and complete identity coverage. Cargo metadata alone uses a fixture. Set `DEPENDENCY_SCAN_LIVE_OUTPUT` to an untracked directory to retain the JSON and console evidence. Live vulnerability scans remain explicit local commands, not a new CI gate.

# AGENTS.md — Developer Automation Scripts

## Purpose

Owns local developer-experience diagnostics and verification helpers.

## Ownership

- `doctor.py`: read-only local environment diagnostics and Chromium preflight.
- `test_doctor.py`: regression fixtures for the Chromium preflight.
- `verify_dx.py`: repository DX consistency checks.
- `check_desktop_parity.py`: dormant historical reference; not invoked by active tasks, doctor, DX checks, or CI. Divergence of retired clients is expected.
- `rust_coverage.py`: Rust coverage runner, production-code filter, report writer, and floor gate.
- `test_rust_coverage.py`: unit tests for coverage filtering and floor diagnostics.
- `rustsec_audit.py`: Cargo audit runner and exact policy-exception gate.
- `test_rustsec_audit.py`: RustSec policy classification and command tests with controlled cargo-audit responses.
- `dependency_scan.py`, `test_dependency_scan.py`: explicit supported/retired locked-graph reports and controlled public-CLI fixtures.
- `test_web_deploy.py`: local build graph, destructive-writer rehearsal, final-route checks, deployment artifact behavior, and immutable Web workflow policy tests.
- `test_backup_rehearsal.py`: executes English/Arabic synthetic saved-backup examples through the CLI; checks success, failed verification, working-copy retention, re-verification, and cleanup.
- `workflow_policy.py`: release workflow input, tag-only publication, and permission policy gate.
- `install_actionlint.sh`: installs the reviewed Linux x86_64 actionlint release for CI policy jobs from the official release asset and checksum.
- `test_workflow_policy.py`: public-behavior tests for release pins, permissions, tag-only publication, and retired-workload rejection.
- `merge_gate.py`: stable PR gate evaluator for applicable check-run results and path-filtered workloads.
- `test_merge_gate.py`: fixture tests for relevant, irrelevant, failed, cancelled, missing, pending, and expected-skip gate outcomes, including desktop app and bridge changes.
- `test_ci_triggers.py`: Rust/Web/RustSec PR and main push filters, Linux bridge checks, Windows/native macOS CLI/TUI jobs, macOS-only Qt checks, `verify:safety`, manual dispatch, and a Web-only schedule.
- `test_retirement.py`: active Cargo/task/CI boundaries, CLI/TUI release hosts and checksum safety, supported version manifests, and staged Docker Cargo inputs.
- `changelog.py`: main-history/release collector and renderer for the three committed changelog snapshots.
- `test_changelog.py`, `test_changelog_workflow.py`: isolated Git/release fixtures and main-only writer/artifact handoff guards; require supported WASM/web/help gates without retired desktop builds.
- `README.md`: local script usage notes, including changelog regeneration and CI permissions.

## Local Contracts

- Scripts must be deterministic and explicit about failures; generated reports belong under `target/`.
- The changelog generator links current installation and desktop recovery guidance in each locale. Escape release names and original commit subjects.
- Changelogs are intentional tracked outputs: root `CHANGELOG.md` and both help `changelog.md` pages. Generate them together; normal site builds consume the snapshots without Git or network access.
- Assign commits by published-release ancestry on explicit main refs, never feature HEAD. List published combined and Mac-only desktop betas separately without assigning commits. Only these prereleases may qualify off main, by exact Git tree match. See [Changelog snapshots](README.md#changelog-snapshots) for tag and eligibility rules.
- Ignore only commits matching the generated-only contract; generation must remain byte-identical after those commits.
- The changelog writer is restricted to this repository's main branch and the three explicit outputs. Use non-force pushes and the existing main-only Web dispatch; preserve its complete artifact verification/deployment gates.
- Do not print secrets, share text, passphrases, or reconstructed secrets.
- Prefer actionable messages that name the command or file to fix.
- Launch pinned headless Chromium with Playwright installed in `web/`. Ignore `PWDEBUG` and remote Selenium and Playwright endpoints in the preflight and `verify:safety`. On failure, warn in `doctor` and stop `verify:safety` before builds or tests. Point to `(cd web && bun run test:a11y:install)` after package setup; never auto-install or invoke `npx`.
- DX checks require supported surface guides and the Feature/Core/CLI/TUI/WASM/Web/Help docs/Tests/Update when changed matrix. Retired guides remain notices, not supported implementation requirements.
- Keep `apps/desktop/**` and `crates/safeparts_desktop_bridge/**` in both Rust CI and merge-gate filters. Linux runs the CXX policy guard, workspace tests and the ignored 160 MiB protected reinspection test in isolation. Require one pass for that test. Only the required `macos-native` job installs pinned Qt and tests `desktop-file-io` and offscreen `desktop-paste-admission`. Require a separate exact CTest match for each. Keep `desktop-actions` local.
- Coverage counts core, CLI, TUI, and WASM production source only; preserve overall/core/CLI/TUI floors.
- Require a valid cargo-audit JSON report and a matching exit status before evaluating policy. Operational failures and malformed reports must never produce a pass. Active RustSec policy exceptions must match dependencies still in Cargo.lock. Warnings without an advisory ID, including yanked packages, always fail the audit. Report the package and version.
- Dependency scans validate named lockfiles and manifests before scanning, including the desktop CXX bridge in the Cargo workspace graph. Stage Cargo alone and reconcile all locked name/version pairs, including local crates, with Trivy’s Cargo inventory. Normalize every Bun record's canonical npm name/version into per-lock CycloneDX inventories and reconcile those identities with Trivy's SBOM results. Preserve all source resolution keys, including duplicate/scoped/optional/dev records. Missing or unexpected identities and unsupported/malformed records fail closed; a nonempty native Bun inventory is insufficient. Keep Trivy/Bun pins aligned with `mise.toml`, all severities included and the current-database check intact. Preserve independent RustSec policy.
- Retired scan mode is explicit reporting only: inventory unresolved Tauri/native/UniFFI surfaces as incomplete coverage without restore/build steps. Coverage gaps alone do not fail this mode; vulnerabilities exit 1 and operational failures exit 2. Scope, artifacts and freshness policy are documented in `../../docs/dev/dependency-scans.md`.

## Work Guidance

- Keep scripts dependency-free unless a task explicitly approves a new runtime dependency.
- Avoid network calls in diagnostics. Explicit dependency scans may update the advisory database and validate supported Cargo resolution over the network.
- Make checks pass from the repository root.

## Verification

- Run changed scripts directly with `python3`. Keep the offline RustSec and dependency scan fixtures in both CI policy jobs and `verify:safety`; run live checks separately.
- Chromium preflight: `python3 scripts/dev/test_doctor.py`.
- Coverage automation: `python3 scripts/dev/test_rust_coverage.py` and `mise run coverage`.
- RustSec automation: `python3 scripts/dev/test_rustsec_audit.py` and `mise run audit`.
- Dependency scan orchestration: `python3 scripts/dev/test_dependency_scan.py` (also in `mise run workflow:policy`). After changing inventory normalization or scanner versions, also run the explicit live nested-version regression documented in `../../docs/dev/dependency-scans.md`. Use `mise run security:scan` for live supported findings; a finding exit is distinct from a fixture failure.
- Web deployment policy: `python3 scripts/dev/test_web_deploy.py`.
- Backup rehearsal: build `safeparts` with Cargo and put the built binary on `PATH`, then run `python3 scripts/dev/test_backup_rehearsal.py`. Requires Bash and standard Unix tools; accepts no production data.
- Release/workload policy: `mise run workflow:check` (includes retirement boundary, coverage-filter, RustSec-classifier, merge-gate, changelog fixture, changelog workflow, and actionlint tests). Docker input tests stage the Dockerfile's Cargo COPY inputs and run locked offline metadata; they do not replace the full image smoke test.
- Changelog regression tests: `python3 scripts/dev/test_changelog.py` and `python3 scripts/dev/test_changelog_workflow.py`.
- Run `mise run dx:verify` when changing DX checks.

## Child DOX Index

- No child AGENTS.md files yet.

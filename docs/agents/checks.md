# Agent Checks (Build / Lint / Test)

Source of truth:

- `.github/workflows/rust-ci.yml`
- `.github/workflows/desktop-windows.yml`
- `.github/workflows/web-ci.yml`
- `.github/workflows/release.yml`
- `.github/workflows/rustsec.yml`

The Rust workspace includes the desktop CXX bridge. The `v*` release workflow publishes CLI/TUI archives for Linux, macOS and Windows, separate from the desktop releases. Retired applications and their dedicated UniFFI bridge are excluded from supported setup, workspace, coverage, dependency policy, verification, and future release packaging.

## Shortcut tasks

- Environment doctor: `mise run doctor` warns if Playwright’s pinned headless Chromium cannot start. `mise run verify:safety` stops before expensive work in that case. Neither installs a browser. To install the pinned browser explicitly, run `(cd web && bun run test:a11y:install)`.
- DX structure checks: `mise run dx:verify`
- Rust gate: `mise run verify:rust`
- Developer safety checks: `mise run verify:safety` runs CLI, core mnemonic input, isolated bridge, RustSec classifier, dependency scan fixture and deployment tests, rebuilds WASM and runs focused Split and passphrase specs in Playwright. On macOS it also runs the [focused Qt checks](#qt-mac-app). This is separate from `verify`. Follow the [local browser policy](../../AGENTS.md#checks-mirrors-ci) before running it as an agent.
- Local aggregate gate: `mise run verify`; see [exact scope and additional checks](../dev/verification.md#one-command-checks)
- Production-only Rust coverage: `mise run coverage`
- Reviewed RustSec policy: `mise run audit`
- Release workflow policy and action lint: `mise run workflow:check`

## Workflow policy

- Policy, coverage-filter, RustSec classifier and dependency scan fixture tests plus repository checks: `mise run workflow:policy`. Both `workflow_policy` jobs (Rust CI and merge gate) run the dependency fixtures without live scans.
- Focused actionlint check for every active workflow: `mise run workflow:lint`
- Combined gate: `mise run workflow:check`

The release-workflow policy gate rejects mutable action references, moving build inputs, and write permissions outside the tag-only publication job. The ordinary Rust CI policy gate rejects compiler drift. Rust CI runs the same lightweight workflow gate as `workflow policy and actionlint`. Repository-wide mutable-action enforcement remains separate from branch-protection rule activation.

## Rust (Cargo)

**Prereqs**

- Use the Rust toolchain pinned in `mise.toml`, including the `rustfmt`, `clippy`, and `llvm-tools-preview` components plus the `wasm32-unknown-unknown` target.

**Build**

- Debug: `cargo build`
- Release: `cargo build --release`

**Lint**

- Clippy (recommended): `cargo clippy --all-targets --all-features`
- Deny warnings (CI-style): `cargo clippy --all-targets --all-features -- -D warnings`

**Format**

- Check formatting: `cargo fmt --all -- --check`
- Auto-format: `cargo fmt --all`

**Test (all)**

- `cargo test --all-features --workspace` (Linux Rust CI, including desktop capacity test hooks)
- Linux CI and `verify:safety` separately run `cargo test --release -p safeparts_desktop_bridge --features capacity-test-hooks --test operation protected_reinspection_at_retained_limit_allows_recovery -- --ignored --exact`. Require one pass: Cargo also exits successfully when the filter matches nothing.

**Run a single test (most important)**

- By test name substring: `cargo test <test_name_substring>`
- Exact module path: `cargo test gf256::tests::mul_matches_aes_vectors`
- Single test with output: `cargo test <pattern> -- --nocapture`
- Single crate (workspace): `cargo test -p safeparts_core <pattern>`
- Deterministic core security properties: `cargo test -p safeparts_core --test security_properties`
- Single file/module (common approach): `cargo test -p safeparts_core gf256::`
- Explicit CLI stdin/stdout paths: `cargo test -p safeparts --test e2e explicit_dash_paths_use_stdin_and_stdout`
- TUI app state: `cargo test -p safeparts_tui app::tests`
- WASM native boundary: `cargo test -p safeparts_wasm`
- WASM browser boundary (from `web/`): `bun run test:wasm`
- Single e2e test (CLI): `cargo test -p safeparts --test e2e <pattern>`

**Coverage**

- Reproduce CI metric and artifacts: `mise run coverage`
- Coverage filter tests: `python3 scripts/dev/test_rust_coverage.py`
- Reports: `target/coverage/production-summary.json`, `target/coverage/rust.lcov`, and `target/coverage/html/index.html`

**Dependency audit**

- Enforce policy: `mise run audit`
- Audit classifier tests: `python3 scripts/dev/test_rustsec_audit.py`
- Exception source of truth: `rustsec-policy.toml`

**Benchmarks (only if added)**

- `cargo bench`

## Qt Mac app

- Changes under `apps/desktop/` and `crates/safeparts_desktop_bridge/` trigger Rust CI. Linux runs `crates/safeparts_desktop_bridge/scripts/policy_guard.sh` in addition to workspace checks. Both host jobs test CLI/TUI behavior. Only `macos-native` installs Qt 6.9.1 and runs `desktop-file-io` and `desktop-paste-admission` (offscreen).
- On macOS, `verify:safety` runs both targets and `QT_QPA_PLATFORM=offscreen target/desktop-build/desktop-actions secondaryClicksPreserveCurrentModeAndInput passphraseEditsReuseAcceptedShares recoveryEditsRespectRetainedLimit recoveryFilesRespectRetainedLimit`. Run these four actions directly: the full CTest `desktop-actions` suite uses Cocoa and the system clipboard.
- Run `mise run desktop:test` on the [development Mac](../dev/verification.md#mac-desktop-release) for the guard, generated CXX contract and Qt actions. Neither `mise run verify` nor Rust CI builds the Mac app. [Local package checks](../dev/desktop-text-round-trip.md#local-apple-silicon-bundle-material) do not publish a release.

## Qt Windows app

- Follow [Windows development builds](../dev/desktop-windows.md) for the native PowerShell entry point, required kits, tests and staged launch. Keep tests that replace the clipboard opt-in on an isolated desktop. Windows CI does not publish a download.

## Dormant application reference

Tauri, SwiftUI, WinUI, and dedicated UniFFI source and tests remain reference only. Their old build commands are unsupported. There is no copied-UI parity, binding-refresh, or native promotion gate. Preserve user-owned files and secret-handling safeguards; see `docs/dev/README.md#dormant-reference`.

## React / TypeScript (Web UI)

**Location**: `web/`

**Package manager**

- CI uses `bun`.
- Lockfiles are committed: `web/bun.lock` and `web/help/bun.lock`.
- Do not add npm, pnpm, or yarn lockfiles for web packages unless the package-manager policy changes.
- Install deps: `bun install --frozen-lockfile`; complete [onboarding](../dev/onboarding.md#2-install-tools) for shell and tool prerequisites.

**WASM build (required before UI works)**

- From `web/`: `bun run build:wasm`

**Run / Build**

- Dev server (from `web/`): `bun run dev`
- Type check (from `web/`): `bun run typecheck`
- Production build (from `web/`): `bun run build`. Vite rejects orphaned `web/src/components/**/*.tsx` files, including direct children. Lazy imports count toward reachability.

**Notes**

- `web/src/wasm_pkg/` is generated by `wasm-pack` and is gitignored.
- In dev, Vite proxies `/help` to the docs server (see `web/vite.config.mjs`).

## Docs site (Astro + Starlight)

- Location: `web/help/` (served under `/help/`)
- Dev server: `bun run dev`
- Production build: `bun run build`

## Web tests (Playwright + axe a11y)

- Tests live under `web/tests/`; follow that subtree's contract.
- Set `PLAYWRIGHT_BASE_URL` for a separately started local server. Built-site checks use a plain static server, not Vite preview's `/help` proxy or retired desktop servers. See `docs/dev/verification.md`.
- Unless the user narrows the task, agents may run existing local Playwright suites, `verify:safety` and the pinned headless browser preflight without asking. Follow the [isolation rules](../../AGENTS.md#checks-mirrors-ci). For manual or exploratory checks use isolated local Stagehand (`browse env local`); ad hoc Playwright requires an explicit user request.
- Smoke suite (from `web/`): `bun run test:e2e:smoke`
- Full suite (from `web/`): `bun run test:e2e:full`
- Legacy/all-tests alias (from `web/`): `bun run test:a11y`

## OpenSpec tooling

- `openspec/` and `.opencode/` contain OpenSpec artifacts/tooling; avoid editing unless the task is explicitly about specs/tool config.

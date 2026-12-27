# Verification

Use the smallest check that proves your change, then run the broader gate before a PR when practical. The Rust workspace includes the desktop CXX bridge. Run the Qt app tests separately on [Mac](#mac-desktop-release) or [Windows](desktop-windows.md).

## One-command checks

Follow [onboarding](onboarding.md#2-install-tools) first, including `mise run setup` for web and help dependencies. Choose the check you need:

```bash
mise run doctor          # local environment diagnostics
mise run dx:verify       # docs, AGENTS, lockfile, and generated-artifact checks
mise run workflow:check  # workflow policy/support tests and actionlint
mise run verify:safety   # focused Rust, deployment and web checks, plus Qt on macOS
mise run verify          # local aggregate gate (scope below)
```

The Chromium preflight uses Playwright from `web/` to launch and close its pinned headless browser. It never installs a browser or calls `npx`. If the launch fails, `mise run doctor` warns and `mise run verify:safety` stops before builds or tests. To install the matching Chromium explicitly, run `(cd web && bun run test:a11y:install)` from the repository root.

Both `verify:safety` and `verify` build WASM and may need network access. `web/scripts/build-wasm.sh` runs `rustup target add wasm32-unknown-unknown` and uses `cargo install --locked --force` to install or replace `wasm-pack` or `wasm-bindgen-cli` in your Cargo bin directory if missing or at the wrong version. Builds write to `target/` and regenerate `web/src/wasm_pkg/`. `verify` also rebuilds `web/dist/`.

Once Chromium launches, `mise run verify:safety` covers:

- CLI and deployment tests, offline RustSec and dependency scan fixtures, core `mnemonic_input`, and an isolated Rust bridge release test for protected reinspection at the 160 MiB retained-input limit.
- A WASM rebuild and three browser specs without retries: `split-touch-focus`, `split-parameters` and `passphrase-line-breaks`.
- On [macOS](#mac-desktop-release), `desktop-file-io`, `desktop-paste-admission` and four local offscreen `desktop-actions` checks. Secondary clicks preserve input, passphrase edits reuse accepted shares, and the last two checks cover the combined input limit for editor changes and multi-file loads.

`mise run verify` is separate from `verify:safety` and runs only these task groups from `mise.toml`:

| Included group | Checks |
| --- | --- |
| `verify:rust` | Rust format, Clippy, and all-feature workspace tests |
| `web:build:site` | WASM build, app typecheck, app build, bilingual help build, required output routes |
| `dx:verify` | Documentation/AGENTS and developer-experience consistency checks |
| `workflow:check` | Offline workflow-policy/support fixtures and actionlint |

It is not a claim of full CI equivalence. Run additional checks for the affected surface:

| Not included in `verify` | Entry point |
| --- | --- |
| Desktop bridge policy and Qt actions | `crates/safeparts_desktop_bridge/scripts/policy_guard.sh` for the guard alone, `mise run desktop:test` for both |
| Rust coverage and floors | `mise run coverage` |
| Independent live RustSec audit | `mise run audit` |
| Live supported dependency scan | `mise run security:scan` (see [scope and identity reconciliation](dependency-scans.md#supported-scope)) |
| WASM browser bindings | `(cd web && bun run test:wasm)` |
| Browser end-to-end and accessibility | [Built-site recipe](#built-site-browser-suite) below |
| Docker image/runtime smoke | `bash web/tests/container-smoke.sh` |
| Native Windows/macOS CLI behavior | Host jobs in `.github/workflows/rust-ci.yml` |

`mise run workflow:check` runs workflow policy, coverage filtering, offline RustSec and dependency scan fixtures, changelog checks and actionlint. Rust CI and the PR merge gate both run the dependency fixtures in `workflow policy and actionlint`. Branch protection is managed outside this repository.

Changes under `apps/desktop/` or `crates/safeparts_desktop_bridge/` trigger Rust CI on pull requests and main pushes. The PR merge gate requires the matching Rust jobs. Linux runs `crates/safeparts_desktop_bridge/scripts/policy_guard.sh` and `cargo test --all-features --workspace`, including the bridge's `capacity-test-hooks` tests. Linux also runs `protected_reinspection_at_retained_limit_allows_recovery` separately. Capacity measurements still require the [fresh-process runner](desktop-text-round-trip.md#automated-issue-147-evidence). The `macos-native` job builds and runs only `desktop-file-io` and `desktop-paste-admission` for Qt. The separate [Windows workflow](../../.github/workflows/desktop-windows.yml) builds and tests MSVC stages on GitHub-hosted x64 and ARM64 runners. It does not verify MinGW-w64, publish a package or qualify a release.

Relevant Rust, desktop, dependency, and workflow pull requests also run `cargo test -p safeparts --all-features` on pinned Windows and native macOS runners. GitHub records the hosted job timings; documentation-only changes outside the Rust workflow path filters do not start those host jobs.

## Dependency reports

Run `mise run security:scan` for the supported Cargo, web and help lockfiles, including development dependencies. It writes JSON and a summary under `target/security/supported/`; vulnerabilities exit 1, while incomplete scans and operational failures exit 2. Keep `mise run audit` for the independent RustSec policy.

See [dependency scans](dependency-scans.md) for tool pins, database freshness, exact scope and artifacts. The offline orchestration fixtures run with `python3 scripts/dev/test_dependency_scan.py` and are included in `mise run workflow:policy`. Live scans are explicit local commands, not part of `mise run verify`.

## Rust

```bash
mise run fmt-check
mise run lint
mise run test
```

Direct commands:

```bash
cargo fmt --all -- --check
cargo clippy --all-targets --all-features -- -D warnings
cargo test --all-features
```

Coverage:

```bash
mise run coverage
```

Rust CI measures production lines in core, CLI and WASM only. It stops counting each file at its first `#[cfg(test)]` section. The gate requires 70% overall, 90% for core and 75% for CLI. WASM has no separate floor because its browser tests do not currently produce a stable LLVM profile.

Reports are written to `target/coverage/`: `production-summary.json` is the floor result, `rust.lcov` is machine-readable coverage, and `html/index.html` is the browsable report. CI uploads the directory as the `rust-coverage` artifact and runs the headless Chrome WASM suite separately.

Dependency audit:

```bash
mise run audit
```

The audit rejects failed commands and incomplete or inconsistent JSON reports. It also fails on vulnerabilities, unexpected unsound or unmaintained advisories, stale exceptions, and expired reviews. Warnings without an advisory ID cannot receive an exception. For a yanked package, update the locked version. `rustsec-policy.toml` is the exception source of truth. Each entry names the dependency path, practical exposure, upstream constraint, owner, and review date. The `rustsec audit` workflow runs on every pull request and on pushes to `main` that change audit inputs, including `crates/safeparts_desktop_bridge/Cargo.toml`. You can also run it manually.

Targeted examples:

```bash
cargo test -p safeparts_core encoding::
cargo test -p safeparts_core --test share_compatibility
cargo test -p safeparts --test e2e explicit_dash_paths_use_stdin_and_stdout
cargo test -p safeparts_wasm
(cd web && bun run test:wasm)
```

### Released Share packet fixtures

The compatibility test decodes immutable synthetic V1 and V2 Recovery share sets and reconstructs exact Secret bytes. Its [fixture README](../../crates/safeparts_core/tests/fixtures/share_compatibility/README.md) records provenance and the extension checklist.

When reviewing a new packet version, require a new fixture directory for every released concrete Share encoding. Compare the literals against the tagged release source, check `SHA256SUMS`, and confirm the test uses public decode and combine APIs. Do not approve regenerated or reformatted fixtures for an older version unless an explicit migration decision requires that change.

Run:

```bash
cargo test -p safeparts_core --test share_compatibility
(
  cd crates/safeparts_core/tests/fixtures/share_compatibility
  shasum -a 256 -c SHA256SUMS
)
```

Then run the core security properties and the full Rust gate.

## Windows desktop release

Follow the [Windows build guide](desktop-windows.md) for native file, paste admission, keyboard and Split/Combine tests. For 0.1.0 on x64, run the [MinGW-w64 portable checks](desktop-windows.md#build-the-x64-portable-candidate) from a clean checkout. Compare the EXE with its build record. Verify the extracted ZIP against the stage manifest and run `smoke_windows.ps1 -MinGW -AppDir <extracted-app-folder>` on the extracted folder. Check the final [desktop release files](surfaces/release.md#desktop-release) against the combined checksum manifest.

<a id="mac-desktop-beta"></a>

## Mac desktop release

For a bridge-only Rust change, run the guard and bridge tests without Qt:

```bash
crates/safeparts_desktop_bridge/scripts/policy_guard.sh
cargo test -p safeparts_desktop_bridge --all-features
```

To exercise the app, use an Apple silicon development Mac with mise, Xcode tools, CMake 3.21 or newer and Qt Widgets and Test (CMake requires Qt 6.9 or newer; 0.1.0 uses 6.9.1). Use only synthetic notes, files and clipboard contents:

```bash
mise run desktop:test
mise run desktop:run
```

`desktop:test` runs the generated-glue policy guard, a locked Rust release build, strict C++ compilation, the executable CXX ownership/error contract, and Qt user-action/lifecycle checks. Generated CXX files and CMake output stay under `target/`. The build dynamically links the selected Qt installation and restricts Qt plugin lookup to that installation at launch.

**First-load memory risk.** The reinspection checks start from an accepted protected set. They don’t establish a whole-app memory bound or change the input limits. In offscreen Qt 6.9.1 tests, process RSS reached 1 GiB before the first inspection finished with 160 MiB of shares padded with ASCII whitespace. With three 8 MiB shares, each on one unwrapped line, RSS reached 1 GiB before Qt even dispatched the inspection. The watchdog stopped both runs, so these readings are not completed-run peaks.

See the [feature matrix](feature-matrix.md#mac-desktop-release) for test coverage and the [local bundle guide](desktop-text-round-trip.md#local-apple-silicon-bundle-material) for staging, relocation and license checks. Those checks do not qualify the [public release](surfaces/release.md#mac-desktop-release) on a clean host, offline, at the minimum macOS version or under Gatekeeper.

## Web app

Build the complete static site from the repository root:

```bash
mise run web:build:site
# Same command without the task runner, using installed tools:
bash web/scripts/build-site.sh
```

This builds WASM, type-checks the app, builds Vite, then builds English and Arabic help. It fails if any build fails or if `web/dist/index.html`, `web/dist/help/index.html`, or `web/dist/help/ar/index.html` is missing or empty. `mise run verify` uses this combined task rather than running the app and help builds as siblings.

The production Vite build rejects any `.tsx` file under `web/src/components/` that the app never imports, including files directly in that directory and in `ui/`. Lazy imports count. The check covers whole files, not unused exports.

### Output semantics

| Command | Output |
| --- | --- |
| `mise run web:build` | Rebuilds WASM, type-checks, and replaces `web/dist/` with the app only. Deletes previously built help. |
| `(cd web && bun run build)` | Same app-only output; expects generated WASM to exist and does not type-check. |
| `mise run docs:build` or `(cd web/help && bun run build)` | Replaces only `web/dist/help/` with English and Arabic help. Does not build or verify the root app. `bun run help:build` from `web/` is an alias. |
| `mise run web:build:site` | Replaces `web/dist/` with the complete app and help, then checks the required routes. |

Use the combined command for publishable local output, including after an app-only rebuild. Do not run standalone app/help builds concurrently with it: they share the same output directory. This command does not publish, create deployment evidence, or run browser tests.

Additional focused checks from `web/`:

```bash
bun install --frozen-lockfile
bun run build:wasm
bun run typecheck
bun run build
bun run test:wasm
python3 ../scripts/dev/test_web_deploy.py
```

### Development-server automated suite

After [setup and Chromium installation](#one-command-checks), run this in Bash from the repository root. It starts fresh Vite and Astro servers, even if you've already built `web/dist/`. Free ports 5173 and 4321 first.

```bash
(
  cd web && bun run build:wasm &&
  CI=1 ASTRO_DEV_BACKGROUND=0 PLAYWRIGHT_BASE_URL= \
    SELENIUM_REMOTE_URL= PW_TEST_CONNECT_WS_ENDPOINT= PWDEBUG= \
    bun run test:e2e:full --retries=0
)
```

In either recipe, replace `test:e2e:full` with `test:e2e:smoke` for `@smoke` tests. `test:a11y` is an alias for the full suite. Keep the command-scoped settings: `CI=1` prevents dev server reuse, `--retries=0` overrides CI retries, and explicit empty values block shell or `.env` overrides. Use fresh local browser sessions, synthetic inputs and a mock or browser-isolated clipboard. Never use the system clipboard.

### Built-site browser suite

To test the combined `web/dist/` artifact as CI does, complete [setup and Chromium installation](#one-command-checks). In Bash from the repository root, build and serve a fresh copy on loopback:

```bash
mise run web:build:site &&
  python3 -m http.server 4173 --bind 127.0.0.1 --directory web/dist
```

Wait for this server to report that it's serving on `127.0.0.1:4173`. If the build or bind fails, stop. Never test against an existing listener. Leave the new server running and use a second Bash terminal at the repository root:

```bash
(
  cd web &&
  CI=1 PLAYWRIGHT_BASE_URL=http://127.0.0.1:4173 \
    SELENIUM_REMOTE_URL= PW_TEST_CONNECT_WS_ENDPOINT= PWDEBUG= \
    bun run test:e2e:full --retries=0
)
```

Stop the server with Ctrl+C afterward. Use a plain static server: Vite preview inherits the `/help` development proxy.

Use the [Web artifact deployment guide](../deployment/web-artifact.md) to prepare and dry-run the same credential-free provider package. Keep the site and evidence directories separate. `prepare` rejects overlapping paths before changing either directory and never deletes directories recursively.

For manual exploration, agents use isolated local Stagehand (`browse env local`) unless the user explicitly requests ad hoc Playwright. The [browser policy](../../AGENTS.md#checks-mirrors-ci) allows the checked-in Playwright suites and Chromium preflight locally.

For Docker self-hosting, run the clean build and offline runtime smoke from the repository root:

```bash
bash web/tests/container-smoke.sh
```

This checks the root app, SPA fallback, English and Arabic help, help 404 behavior, a hashed asset, security and cache headers, the unprivileged runtime, and both healthy and unhealthy container states.

## Help docs

From `web/help/`:

```bash
bun install --frozen-lockfile
bun run build
```

For route parity and accessibility coverage, follow the [built-site browser recipe](#built-site-browser-suite) from the repository root.

## Release packaging

Follow the [CLI archive checks](surfaces/release.md#useful-checks) to verify the checked-out version, build the archive and check its checksum.

The [remote dry run](../../scripts/release/README.md#authorized-remote-dry-run) requires explicit authorization. It keeps the platform archives and `SHA256SUMS.txt` for seven days. Only `v*` tag pushes publish CLI releases. Review the [workflow pins and permissions](surfaces/release.md#pinned-inputs-and-publication-permissions) before changing release inputs.

## DX checks

`mise run dx:verify` checks:

- AGENTS child indexes point to real paths.
- `docs/dev/feature-matrix.md` has required surface columns.
- Required surface guides and developer manuals are present.
- Bun package lock policy is not mixed with npm lockfiles.
- Generated artifact policy catches common drift.
- The Web release artifact and workflow follow the tested, immutable deployment policy.

## When to skip a check

If you skip a relevant check, record why in the PR or final handoff. Good reasons include missing host dependencies, a check that is unrelated to the changed surface, or a command that is too expensive for the current task. Do not hide failures.

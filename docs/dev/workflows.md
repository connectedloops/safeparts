# Workflows

Use these checklists to keep future changes predictable.

## Add or change a feature

1. Read the nearest `AGENTS.md` files.
2. Identify the source of truth. Most behavior starts in `crates/safeparts_core/`.
3. For multi-surface work, copy [change-checklist.md](change-checklist.md) into your issue, PR, or task notes.
4. Update [feature-matrix.md](feature-matrix.md) with intended surface coverage.
5. Add the lowest-level tests first.
6. Update each exposed supported boundary: CLI, TUI, Qt/CXX, WASM, web, help docs, and release packaging.
7. Update the nearest `AGENTS.md` if contracts changed.
8. Update developer docs under `docs/dev/`.
9. Update user docs only when the change is user-visible and the task includes that scope.
10. Run relevant checks from [verification.md](verification.md).

## Fix a bug

1. Reproduce it with the smallest failing test or command.
2. Fix the source of truth, not only the front-end symptom.
3. Add a regression test near the failure boundary.
4. Check that errors do not echo share text, passphrases, or recovered secrets.
5. Run targeted checks, then the broader gate if practical.

## Integrate Safeparts from another Rust project

1. Start with [Rust library integration](manuals/rust-library.md).
2. Use `safeparts_core` instead of shelling out when you need typed errors, custom storage, or metadata inspection.
3. Keep storage and audit policy in the host application.
4. Add tests for successful recovery, insufficient shares, malformed input, and wrong passphrases if passphrase protection is enabled.
5. Do not log share text, passphrases, or recovered bytes.

## Automate the CLI

1. Start with [CLI automation](manuals/cli-automation.md).
2. Use synthetic secrets for CI drills.
3. Use `--passphrase-file` instead of `--passphrase` in automation.
4. Write recovered bytes to private files, not stdout.
5. Treat CI-based production recovery as a break-glass exception that needs a security review.

## Add a share encoding

1. Add the core encode/decode implementation and strict validation.
2. Add round-trip, malformed input, checksum, and auto-detection tests where relevant.
3. Add CLI/TUI support if the encoding is part of the Rust toolchain.
4. Add WASM support through the shared core encoding API.
5. Decide whether the web or Qt app exposes it. Test each selected UI and its binding.
6. Update `docs/dev/feature-matrix.md`, `docs/dev/surfaces/core.md`, and affected surface guides.
7. Update help docs only if the encoding becomes user-visible in a released surface.

## Change web UI behavior

1. Read `web/AGENTS.md` and `web/src/AGENTS.md`.
2. Keep split/combine local to the browser.
3. Build WASM before running the app.
4. Keep accessibility labels, live regions, keyboard behavior, and RTL support intact.
5. Update help guidance when user-visible behavior changes. Retired applications have no parity requirement.
6. Run web build, typecheck, and the relevant browser checks.

## Work on the Qt Windows app

Follow the [Windows build guide](desktop-windows.md) on a native host. Test both the staged folder and the portable launcher on x64. ARM64 builds use the staged folder only.

## Work on the Qt Mac app

1. Read the [desktop contract](../../apps/desktop/AGENTS.md). Keep formats and reusable admission rules in `safeparts_core`; keep desktop operation ownership in `safeparts_desktop_bridge`.
2. Run `mise run desktop:test` after changing the CXX seam, worker, clipboard adapter, or UI actions.
3. Launch the development build with `mise run desktop:run`. Use synthetic notes and files only.
4. Run `mise run verify` separately. The desktop gate is host-specific and does not certify a release platform.
5. For [local bundle checks](desktop-text-round-trip.md#local-apple-silicon-bundle-material), use a clean checkout. These tasks do not produce or publish the [Mac release ZIP](surfaces/release.md#mac-desktop-release).

## Change CI verification triggers

1. Rust and Web verification run on pull requests for feature-branch updates, including draft pull requests.
2. Branches without pull requests do not receive automatic Rust or Web push verification; open a draft pull request when you need CI feedback before review.
3. Main-branch pushes still run Rust and Web verification, and Web deployment remains limited to main pushes or manual recovery dispatches.
4. Keep RustSec on every pull request, main pushes that touch dependency audit inputs, and manual recovery.
5. Keep path filters and the PR merge gate in sync. Changes under `apps/desktop/` or `crates/safeparts_desktop_bridge/` trigger Rust CI, including docs under those paths. Neither path alone triggers Web CI.

## Change Web deployment

1. Keep Rust, Bun, WASM tools, deployment CLIs, and GitHub actions pinned.
2. Install Web and help dependencies with `--frozen-lockfile`.
3. Build WASM, the application, and both help locales once.
4. Run the full checks against that output before preparing the artifact.
5. Run `python3 scripts/dev/test_web_deploy.py` and the credential-free package dry run in the [deployment guide](../deployment/web-artifact.md).
6. Keep Netlify and Cloudflare jobs independent, but make both download the same commit-named artifact.
7. Do not add provider build hooks, source rebuilds, or live installer commands.
8. Verify every configured provider serves the retained commit and content digests.

## Dormant application source

Tauri, SwiftUI, WinUI, and their dedicated UniFFI bridge are retired. Preserve their source and user-owned files as reference; supported feature work does not update or verify them. Reactivation requires a separate decision.

## Change CLI/TUI release packaging

1. Preserve CLI/TUI archives for Linux, macOS, and Windows.
2. Keep the `v*` workflow separate from the desktop releases and retired installers. Leave historical releases unchanged.
3. Run the CLI/TUI package checks and `mise run workflow:check`.
4. Verify archive layout, filenames, and the checksum manifest against the published asset set.
5. Preserve pinned inputs, read-only assembly, tag-only publication permissions, and artifact-only web deployment.
6. Update the release workflow, release guide, feature matrix, and public download guidance together.

## Change developer tooling

1. Keep scripts small and explicit about inputs and outputs.
2. Prefer read-only diagnostics for `doctor` and `dx:verify`.
3. Add commands to `mise.toml` when they are useful to most contributors.
4. Update `docs/dev/verification.md` and `docs/dev/troubleshooting.md` if the command changes how people work.

## Change docs or AGENTS

1. Keep public help docs and internal developer docs separate.
2. Apply the `humanizer` skill for contributor-facing prose.
3. Update child indexes when AGENTS files are added, removed, or moved.
4. Run `mise run dx:verify`.

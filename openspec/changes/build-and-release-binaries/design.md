## Context

The Rust workspace builds the `safeparts` CLI from `crates/safeparts/`.

The repository also contains a separate web UI under `web/` (Vite + React + a wasm build step) and an Astro/Starlight help site under `web/help/`.

The `v*` release workflow packages only the CLI. Desktop releases and web deployment are separate.

Key constraints from the proposal/specs:

- Release builds must be **stable** and gated by passing Rust tests.
- Provide local build tasks for macOS/Linux/Windows.
- Release build automation must not slow or interfere with web UI builds.
- CI and release workflows should be separated, and ideally use path filters.

## Goals / Non-Goals

**Goals:**
- Document how to build `safeparts` locally in release mode.
- Add a GitHub Actions workflow that builds, tests, packages, and publishes release assets for macOS/Linux/Windows on version tags.
- Add checksums for release assets.
- Separate workflows:
  - Rust CI (lint/test)
  - Web CI (build web app + docs)
  - CLI releases (publish on version tags, dry run on manual dispatch)
- Update README and docs with installation/download options per OS.

**Non-Goals:**
- Building and shipping the web UI as a release artifact.
- Adding auto-updaters.
- Supporting every possible CPU architecture immediately.

## Decisions

### Decision 1: Use GitHub Actions matrix builds for OS targets

Approach:

- Validate the release version against core, CLI, and WASM. Publish only on `v*` tag pushes.
- Run `cargo test --all-features --locked` before building release archives.
- Use pinned GitHub-hosted runners for Linux, Windows, Intel Mac and Apple silicon Mac builds.
- Build the CLI with `cargo build --release --locked -p safeparts` and the target where required.

Rationale:
- Native OS runners avoid cross-compilation complexity for the first iteration.

### Decision 2: Package artifacts as per-OS archives + checksums

Approach:

- Package per-OS outputs (e.g., `safeparts-<version>-<os>-<arch>.tar.gz` / `.zip` for Windows).
- Include one executable per archive: `safeparts.exe` on Windows or `safeparts` on Linux and macOS.
- Generate a checksum file (SHA-256) for all archives and upload alongside release assets.

Rationale:
- Users expect simple downloads and integrity verification.

### Decision 3: Keep web build independent from release builds

Approach:

- Do not add web steps to the release build tasks.
- Ensure release workflow does not invoke `bun`, `wasm-pack`, or Vite.
- Introduce a separate web CI workflow (path-filtered to `web/**`).

Rationale:
- Web changes should not start platform release builds.

### Decision 4: Separate CI workflows with path filters

Approach:

- Keep separate workflows in `.github/workflows/`:
  - `rust-ci.yml`: triggers on Rust-related paths; runs fmt/clippy/test.
  - `web-ci.yml`: triggers on `web/**`; runs Bun install + WASM build + web build + docs build.
  - `release.yml`: builds CLI archives on version tags or manual dispatch.

Rationale:
- Faster feedback and fewer unnecessary jobs.

### Decision 5: Provide local build tasks via documented commands

Approach:

- Document `cargo build --release -p safeparts` and the packaging script in `scripts/release/README.md`.

Alternatives considered:
- Add `make`/`just`: currently not present in the repo; adding one is acceptable but optional.

Rationale:
- Keep local flow simple and cross-platform.

## Risks / Trade-offs

- **Windows/macOS runner differences** → Keep packaging scripts minimal; avoid bash-only packaging on Windows.
- **Version drift** → Reject a version mismatch before packaging. Include the validated version in archive names.
- **Release workflow runtime** → If too slow, reduce redundant test runs, but keep at least one full test gate.
- **Binary naming** → Ensure archives contain consistent names per OS (and `.exe` on Windows).

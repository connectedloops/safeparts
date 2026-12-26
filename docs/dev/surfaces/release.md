# Release packaging

Contracts: [Qt app](../../../apps/desktop/AGENTS.md), [release scripts](../../../scripts/AGENTS.md) and [repository](../../../AGENTS.md).

## Desktop release

[Safeparts Desktop 0.1.0](https://github.com/connectedloops/safeparts/releases/tag/desktop-v0.1.0) includes Windows x64 and Apple silicon builds of the same Qt app. Use one GitHub release and one `SHA256SUMS.txt` covering the three app downloads and the four notice and source archives below. Check the final files against that manifest, not the local staging hashes.

Tag a commit on main as `desktop-v0.1.0` and publish a regular GitHub release with `--latest=false` so the terminal downloads stay at `/releases/latest`. Desktop tags do not trigger `release.yml`. Local staging and CI do not publish or qualify desktop builds.

### Windows x64

- Run `Safeparts-Portable-x64.exe` on its own, or extract `Safeparts-folder-x64.zip` and launch `Safeparts.exe` with its DLLs in place. Both executables are unsigned. Check for file version `0.1.0.7` and product version `0.1.0` on both. Windows ARM64 remains a development build.
- Build both downloads with MinGW-w64 (`build_windows.ps1 -MinGW -Portable`). The default MSVC build and Windows CI do not verify these files. Disclose that the launcher, Qt and GNU runtime DLLs lack CFG and CET compatibility.
- Safeparts' MIT license applies only to Safeparts. Include `Windows-Third-Party-Notices.zip` for dependency notices, `MinGW-Sources.zip` for MinGW runtime sources and `qtbase-everywhere-src-6.9.1.tar.xz` for Qt Base sources. Use the folder build to test replacement libraries.
- See [Windows packaging and verification](../desktop-windows.md) for build requirements, runtime checks and remaining qualification work.
- Windows can materialize an entire foreign clipboard item before Safeparts can check its size. Oversized and delayed-rendered input remain unverified.

## Mac desktop release

Check `Safeparts.app/Contents/Info.plist` for `CFBundleShortVersionString` `0.1.0` and `CFBundleVersion` `7`. The Qt 6.9.1 app targets macOS 15.5 on Apple silicon. It has an ad hoc signature and no Apple notarization. Testing on a development Mac leaves clean installs, offline use, minimum-version support and Gatekeeper behavior after download unverified.

- `Safeparts-Desktop-0.1.0-macos-arm64.zip` contains `Safeparts.app` and `Third-Party-Licenses.txt`.
- `LGPL-Sources.tar.xz` provides sources for bundled libraries. See [library sources and replacement limits](../desktop-macos-license-material.md#published-release) for the archive contents and the separate Qt links.
- [Local packaging](../desktop-text-round-trip.md#local-apple-silicon-bundle-material) stages an `.app` for testing. It neither assembles the public ZIP nor authorizes another release.
- AppKit can load an entire clipboard item into memory before Safeparts enforces the paste limit. The limit applies to input the app accepts.

## CLI and TUI archives

[`scripts/release/package.py`](../../../scripts/release/package.py) puts both `safeparts` and `safeparts-tui` in each platform archive. On `v*` tag pushes, [release.yml](../../../.github/workflows/release.yml) publishes Linux, Windows, Intel Mac and Apple silicon Mac archives and a `SHA256SUMS.txt` listing those archives. A manual dispatch produces only a short-lived dry-run artifact. Version validation covers core, CLI, TUI and WASM, not the desktop bridge or app.

Keep retired Tauri, SwiftUI, WinUI and UniFFI output out of this workflow. Leave historical assets unchanged. Netlify and Cloudflare deploy the [tested web artifact](../../deployment/web-artifact.md) separately.

## CLI/TUI change rules

- Keep packaging deterministic in inputs, layout, naming, and validation.
- Do not embed secrets in scripts, archives, or logs.
- Keep artifact names stable unless a release task changes them deliberately.
- Update local commands, CI behavior, and release docs together.

## Pinned inputs and publication permissions

The release workflow uses immutable commit SHAs for third-party actions. Each `uses:` line keeps the reviewed action version beside the SHA. CLI/TUI build jobs use the Rust version from `mise.toml` and fixed GitHub-hosted runner labels. They do not use Bun. Web builds and deployments have separate Bun/Node requirements.

Workflow permissions default to `contents: read`. Artifact assembly stays read-only. The separate `publish` job runs only for a pushed tag and is the only job granted `contents: write`. A manual dispatch still builds, validates, downloads, checksums, and uploads the full candidate, but it cannot create a GitHub Release.

`mise run workflow:check` tests this policy, runs the CI-support regression tests, and lints every active workflow with actionlint. Rust CI exposes the same lightweight gate as `workflow policy and actionlint` whenever workflow or supporting-script paths change.

## Update a pin safely

1. Read the upstream release notes and confirm the new action or tool version supports the fixed runner image.
2. Resolve the reviewed tag to its commit SHA. For an annotated tag, use the dereferenced value from `git ls-remote <repository-url> 'refs/tags/<version>^{}'`.
3. For `dtolnay/rust-toolchain`, resolve `refs/heads/stable`, review that commit, and update the date in its comment.
4. Update the SHA and version comment together.
5. Run `mise run workflow:check`, then start the release dry run and inspect the assembled artifact before merging.

Do not replace a SHA with a major tag, `stable`, `latest`, an `x` version, or a `*-latest` runner label.

## Update the Rust compiler safely

Treat a Rust compiler update as one coordinated change:

1. Update `mise.toml` first, including the required `rustfmt`, `clippy`, and `llvm-tools-preview` components and the `wasm32-unknown-unknown` target.
2. Set every `toolchain:` value in `.github/workflows/rust-ci.yml` and `.github/workflows/release.yml` to the same Rust version. In `.github/workflows/web-ci.yml`, update both `RUST_VERSION` and the Rust install step.
3. Search active build configuration for the old compiler version, including `web/Dockerfile` and its input-validation contract. If the `dtolnay/rust-toolchain` action pin changes, follow the pin-review steps above and update its reviewed-date comments in all affected workflows.
4. Run `mise run workflow:check`. Also review Web CI and container pins directly; do not assume the policy fixtures cover every duplicated value.
5. Run the Rust checks that the compiler will gate: `mise run fmt-check`, `mise run lint`, `mise run test`, and `mise run coverage` when practical.

## Useful checks

```bash
mise run workflow:check
cargo test --all-features
cargo build --release -p safeparts -p safeparts_tui
python3 scripts/release/package.py --version 0.3.1

# Full remote dry run; this assembles artifacts but does not publish a release.
gh workflow run release.yml --ref <branch> -f version=v0.3.1
gh run watch
```

Check archive layout and filenames, then verify `SHA256SUMS.txt` lists exactly the published assets. The remote dry run requires explicit authorization; local documentation checks do not require GitHub writes.

## When release behavior changes

Update:

- `scripts/release/README.md`
- [`docs/dev/verification.md`](../verification.md)
- [`docs/dev/feature-matrix.md`](../feature-matrix.md)
- supported CLI/TUI download guidance
- `.github/workflows/release.yml`

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="../../web/src/assets/lockup-white.svg" />
  <img src="../../web/src/assets/lockup.svg" width="144" height="34" alt="" />
</picture>

# CLI and TUI release builds

Safeparts publishes archives containing `safeparts` and `safeparts-tui` for Linux, Windows, Intel macOS, and Apple Silicon macOS. The web UI and help are deployed separately.

The [desktop prerelease](../../docs/dev/surfaces/release.md#desktop-prerelease) includes Windows x64 and Apple silicon Mac builds. Neither these scripts nor the `v*` release workflow builds or publishes the Qt app. The desktop tag `desktop-v0.1.0-beta.5` does not match `v*`. Keep the retired Tauri, SwiftUI, WinUI and UniFFI sources out of release builds and leave historical assets unchanged.

## Release workflow controls

Third-party actions in `.github/workflows/release.yml` are pinned to reviewed commit SHAs with version comments. Rust and host runner inputs are fixed. The workflow defaults to read-only repository access; only the tag-only `publish` job receives `contents: write`.

Before changing a release pin, follow the review and SHA-resolution steps in [`docs/dev/surfaces/release.md`](../../docs/dev/surfaces/release.md), then run:

```bash
mise run workflow:check
```

This checks release pins and permissions, supported workload boundaries, platform archive coverage, and checksum safety. Release version validation reads the core, CLI, TUI and WASM manifests, not the desktop bridge manifest. Dormant manifests may need repair before they can be built again.

To exercise the multi-platform path without publishing a GitHub Release, dispatch the workflow from the branch containing the proposed pins:

```bash
gh workflow run release.yml --ref <branch> -f version=v0.3.1
```

The dispatch uploads a seven-day `safeparts-release-dry-run-v0.3.1` artifact after the platform archives are downloaded and checksummed. Assembly rejects duplicate asset names and empty archive sets. Tag pushes publish `.tar.gz`, `.zip`, and `SHA256SUMS.txt` only.

## CLI and TUI archives

From the repository root:

```bash
RELEASE_VERSION=v0.3.1
python3 scripts/release/check-version.py "$RELEASE_VERSION"
cargo test --all-features --locked
cargo build --release --locked -p safeparts -p safeparts_tui
python3 scripts/release/package.py --version "$RELEASE_VERSION"
```

On Windows, run the packaging command with `py -3` instead of `python3`.

`--version` controls the archive name and must be passed as an argument or shell environment value, not embedded into generated shell text. Active release manifests and binaries must already carry the matching project version. The packager reads binaries from `target/release`, or `target/<triple>/release` with `--target`, and writes to `dist/release` by default.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="../../web/src/assets/lockup-white.svg" />
  <img src="../../web/src/assets/lockup.svg" width="144" height="34" alt="" />
</picture>

# CLI release builds

Safeparts publishes the `safeparts` CLI and its license in a ZIP archive for Windows and tar.gz archives for Linux, Intel Macs and Apple silicon Macs. The web UI and help are deployed separately.

The [desktop release](../../docs/dev/surfaces/release.md#desktop-release) includes Windows x64 and Apple silicon Mac builds. Neither these scripts nor the `v*` release workflow builds or publishes the Qt app. The desktop tag `desktop-v0.1.0` does not match `v*`. Keep the retired Tauri, SwiftUI, WinUI and UniFFI sources out of release builds and leave historical assets unchanged.

## Release workflow controls

Third-party actions in `.github/workflows/release.yml` are pinned to reviewed commit SHAs with version comments. Rust and host runner inputs are fixed. The workflow defaults to read-only repository access; only the tag-only `publish` job receives `contents: write`.

Before changing a release pin, follow the review and SHA-resolution steps in [`docs/dev/surfaces/release.md`](../../docs/dev/surfaces/release.md), then run:

```bash
mise run workflow:check
```

This checks release pins and permissions, supported workload boundaries, archive contents and checksums. Release version validation reads only the core, CLI and WASM manifests. Dormant manifests may need repair before they can be built again.

For the next CLI release, add the [prepared note](../../.github/RELEASE_NOTES.md) to the release description alongside GitHub's generated notes.

With explicit authorization, test the platform builds without publishing a GitHub Release. Use the version in the branch's release manifests in place of `v0.3.2` if it differs:

```bash
gh workflow run release.yml --ref <branch> -f version=v0.3.2
```

The dispatch uploads a seven-day `safeparts-release-dry-run-v0.3.2` artifact after the platform archives are downloaded and checksummed. Assembly rejects duplicate asset names and empty archive sets. Tag pushes publish `.tar.gz`, `.zip`, and `SHA256SUMS.txt` only.

## CLI archives

From the repository root:

```bash
RELEASE_VERSION=v0.3.2
python3 scripts/release/check-version.py "$RELEASE_VERSION"
cargo test --all-features --locked
cargo build --release --locked -p safeparts
python3 scripts/release/package.py --version "$RELEASE_VERSION"
```

On Windows, run the packaging command with `py -3` instead of `python3`.

`--version` controls the archive name and must be passed as an argument or shell environment value, not embedded into generated shell text. The release manifests and CLI must already carry the matching project version. The packager reads the CLI from `target/release`, or `target/<triple>/release` with `--target`, and writes to `dist/release` by default.

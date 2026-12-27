<picture>
  <source media="(prefers-color-scheme: dark)" srcset="../../web/src/assets/lockup-white.svg" />
  <img src="../../web/src/assets/lockup.svg" width="144" height="34" alt="" />
</picture>

# CLI release builds

Safeparts publishes the `safeparts` CLI and its license in a ZIP archive for Windows and tar.gz archives for Linux, Intel Macs and Apple silicon Macs. The web UI and help are deployed separately.

The [desktop release](../../docs/dev/surfaces/release.md#desktop-release) includes Windows x64 and Apple silicon Mac builds. Neither these scripts nor the `v*` release workflow builds or publishes the Qt app. The desktop tag `desktop-v0.1.0` does not match `v*`. Leave historical release assets unchanged.

## Release workflow controls

Third-party actions in `.github/workflows/release.yml` are pinned to reviewed commit SHAs with version comments. Rust and host runner inputs are fixed. The workflow defaults to read-only repository access; only the tag-only `publish` job receives `contents: write`.

Before changing a release pin, follow the review and SHA-resolution steps in [`docs/dev/surfaces/release.md`](../../docs/dev/surfaces/release.md), then run:

```bash
mise run workflow:check
```

This checks release pins and permissions, supported workload boundaries, archive contents and checksums. Release version validation reads the core, CLI and WASM manifests, not the desktop bridge manifest.

For the next CLI release, add the [prepared note](../../.github/RELEASE_NOTES.md) to the release description alongside GitHub's generated notes.

## CLI archives

Run this block from the repository root in Bash with Python 3.11 or newer. On Windows, use `py -3` in place of `python3`. Use the default host target: check that neither `CARGO_BUILD_TARGET` nor Cargo's `build.target` is set. The `&&` chain stops before packaging if validation, tests or the build fail.

```bash
unset RELEASE_VERSION &&
version=$(python3 -c 'import tomllib; print("v" + tomllib.load(open("crates/safeparts/Cargo.toml", "rb"))["package"]["version"])') &&
python3 scripts/release/check-version.py "$version" &&
cargo test --workspace --all-features --locked &&
cargo build --release --locked -p safeparts --target-dir target &&
python3 scripts/release/package.py --version "$version" &&
RELEASE_VERSION=$version
```

`check-version.py` checks the CLI version against all three release manifests. `package.py` checks the format of `--version` and uses it to name the archive. It doesn't verify the binary's version. Pass the value as a quoted argument, never as generated shell code.

`--target-dir target` puts the CLI binary in `target/release` where the packager looks, even if you normally build elsewhere. For an explicit target on the same OS, pass the same `--target` triple to Cargo and the packager, and set `--arch` on the packager to match the target architecture.

Check the archive in `dist/release` against `SHA256SUMS.txt` in that directory. Each local run replaces the checksum file with the entry for that archive.

## Authorized remote dry run

Only with explicit authorization, use the same Bash session after local packaging succeeds. Confirm that the branch already on GitHub points to the exact commit you tested and that your checkout has no local changes. Enter that remote branch name when prompted. This starts GitHub Actions, not a local check.

```bash
read -r -p 'Remote branch to dispatch: ' branch &&
gh workflow run release.yml --ref "${branch:?branch required}" -f "version=${RELEASE_VERSION:?complete local packaging first}"
```

Assembly rejects duplicate archive names and empty archive sets. Check the seven-day `safeparts-release-dry-run-${RELEASE_VERSION}` artifact: `SHA256SUMS.txt` should list every platform archive once by filename. Manual dispatch never publishes a GitHub Release. Only `v*` tag pushes publish `.tar.gz`, `.zip` and `SHA256SUMS.txt` files.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="web/src/assets/logo-header.svg" />
  <img src="web/src/assets/logo.svg" width="64" height="64" alt="Safeparts logo" />
</picture>

# Safeparts

Safeparts splits a secret into recovery shares. With a 2-of-3 setup, any two distinct, valid shares from the same split can recover it. If you enable passphrase protection, you also need the original passphrase.

- [Safeparts Desktop 0.1.0](https://github.com/connectedloops/safeparts/releases/tag/desktop-v0.1.0): split and recover notes or files on [Windows x64](#windows-app) or [Apple silicon Macs](#mac-app).
- [Web app](https://safeparts-web.mustafamohsen.workers.dev/): work with text locally in your browser.
- [Stable terminal downloads](https://github.com/connectedloops/safeparts/releases/latest): CLI and TUI for Linux, macOS, and Windows.
- Integration APIs: [Rust library](#rust-library) and [WASM bindings](docs/dev/surfaces/wasm.md).
- Help: [English](https://safeparts-web.mustafamohsen.workers.dev/help/) and [Arabic](https://safeparts-web.mustafamohsen.workers.dev/help/ar/). Changelog: [repository](CHANGELOG.md) or [docs page](https://safeparts-web.mustafamohsen.workers.dev/help/changelog/).

## What it's for

Use Safeparts when recovery should require cooperation:

- Password manager recovery keys / master keys
- 2FA backup codes
- API tokens, signing keys, emergency-access credentials
- Family / executor planning where no single person holds full access
- Team secrets that require separation of duties

The threshold (*k*) is the number of shares needed to recover; the share count (*n*) is the number you create. Limits: `1 <= k <= n <= 255`. Fewer than *k* shares do not reveal the secret contents, but packets expose metadata such as threshold and payload length. Losing too many shares makes recovery impossible.

Common starting points are 2 of 3 for personal recovery and 3 of 5 for teams. Pick a plan people can execute under stress.

## Install

<a name="windows-app-beta"></a>

### Windows app

On a Windows x64 PC, open the [desktop release](https://github.com/connectedloops/safeparts/releases/tag/desktop-v0.1.0). Choose `Safeparts-Portable-x64.exe` for a single file, or `Safeparts-folder-x64.zip` if you prefer to unpack the app yourself. Both builds are unsigned. Windows may ask for confirmation. We haven't verified the minimum Windows version or a clean, offline installation.

[Verify the checksum](https://safeparts-web.mustafamohsen.workers.dev/help/build-and-run/#windows) before opening the EXE or extracting the ZIP. For the ZIP, keep the files together and run `Safeparts.exe` in the extracted folder.

Both Windows downloads include the MinGW-w64 runtime. You don't need the Visual C++ Redistributable. The portable launcher, Qt libraries and GNU runtime DLLs don't support two Windows security features: Control Flow Guard (CFG) and Control-flow Enforcement Technology (CET).

<a name="mac-app-beta"></a>

### Mac app

[Download the Mac ZIP](https://github.com/connectedloops/safeparts/releases/download/desktop-v0.1.0/Safeparts-Desktop-0.1.0-macos-arm64.zip) for Apple silicon. The build targets macOS 15.5. It has an ad hoc signature. Apple hasn't notarized it, so macOS may ask for approval or block launch. We haven't verified a clean install, offline use, the minimum macOS version or Gatekeeper behavior after download.

Compare the ZIP's SHA-256 with `SHA256SUMS.txt` on the [desktop release page](https://github.com/connectedloops/safeparts/releases/tag/desktop-v0.1.0). Unzip it and move `Safeparts.app` to Applications.

### Try the desktop app

1. In **Split**, enter a sample note. Keep the defaults: 2 of 3, Words and no passphrase. Click **Split**.
2. Save each share to a separate file **before switching modes**. Switching clears unsaved work.
3. In **Combine**, leave the format on Auto, load any two of those files and click **Combine**. Check that you recover the note.

Choose **Inputs** to review the form, then scroll back to the result. Editing the inputs or settings clears it. For 4 of 5, raise **Shares to create** to 5 first, then set **Needed to recover** to 4. To add protection, turn on **Protect with passphrase** and confirm the passphrase.

Keep your original until you've verified recovery from your saved shares. For files, use Save to preserve the exact bytes. See the desktop guide in [English](https://safeparts-web.mustafamohsen.workers.dev/help/desktop/) or [Arabic](https://safeparts-web.mustafamohsen.workers.dev/help/ar/desktop/).

### Terminal tools (stable)

Choose the `safeparts-<version>-<platform>-<arch>` archive from the [latest terminal release](https://github.com/connectedloops/safeparts/releases/latest). It includes `safeparts` for scripts and `safeparts-tui` for interactive use. Follow the [installation and checksum steps](https://safeparts-web.mustafamohsen.workers.dev/help/build-and-run/). Older desktop installers are [retired](#existing-desktop-users).

## CLI quickstart

Run these examples in Bash. **Synthetic practice data only:** substituting real secrets, shares, or passphrases in shell arguments can leave them in shell history.

```bash
printf '%s' 'example secret' | safeparts split -k 2 -n 3 -e base64url
printf '%s\n%s\n' '<share1>' '<share2>' | safeparts combine
```

For actual material, use controlled files inside an approved temporary setup, verification, or recovery session:

```bash
safeparts split --in secret.bin -k 2 -n 3 -e base64url --out shares.txt
safeparts combine --in selected-shares.txt --out recovered.bin
```

These commands are not a complete backup procedure. `shares.txt` contains every generated share; `selected-shares.txt` brings recovery shares together. Treat both as sensitive temporary material, not the backup. Distribute shares into separate custody and complete the [saved-backup checkpoint](https://safeparts-web.mustafamohsen.workers.dev/help/it-devops-guide/break-glass/#verify-saved-backup) before retiring the working copy and removing temporary aggregates. Keep real recovered bytes out of terminal output.

For optional passphrase protection, use `--passphrase-file` (`-P`) rather than a shell argument. It removes all trailing CR and LF bytes; use the same input convention for split and recovery. See the [CLI guide](https://safeparts-web.mustafamohsen.workers.dev/help/cli/) for byte-preserving recovery caveats.

`split` supports `base64url` (CLI alias: `base64`), `base58check` (alias: `base58`), `mnemo-words`, and `mnemo-bip39`. `combine` auto-detects the encoding when you omit `--encoding`.

For the interactive workflow, run `safeparts-tui` or `safeparts tui` in a terminal. Press F1 for help and Ctrl+Q to quit. See the [TUI guide](https://safeparts-web.mustafamohsen.workers.dev/help/tui/) for shortcuts.

## Safety

Handle recovery shares as carefully as the secret.

- Don't paste real secrets or shares into chat, tickets, issues, logs, or screenshots.
- Keep fewer than the threshold number of shares in every account, device, location, administrator domain, and transport channel. Aggregate shares only during approved temporary setup, verification, or recovery sessions.
- Write down who holds each share and how to reach them.
- Practice with a synthetic secret, then verify the actual saved custody copies before relying on the backup. If verification fails or policy prevents it, keep the working copy and leave setup incomplete.
- After emergency recovery, assume the gathered shares were exposed. Rotate the underlying secret and re-split.

The web app processes secrets and recovery shares locally in your browser. Use a trusted browser and device; extensions, clipboard sync, and screen recording can still expose sensitive data. Loading the site also requires ordinary network requests. See the [security guide](https://safeparts-web.mustafamohsen.workers.dev/help/security/) for boundaries and cleanup limits.

Safeparts uses Shamir-style sharing over `GF(256)`. Optional passphrase protection uses Argon2id and ChaCha20-Poly1305 before splitting. A BLAKE3 digest detects corruption during recovery; it does not authenticate the sender or prevent replacement with another valid set. See [technical design](https://safeparts-web.mustafamohsen.workers.dev/help/technical-design/) for packet metadata and integrity limits.

Safeparts does not keep a backup for you. Anyone with enough valid shares and the passphrase, if used, can recover the secret. Mnemonic shares are encodings, **not wallet seeds**. The web UI offers `base64url` and `mnemo-words`; the CLI, TUI, and desktop app support all four encodings.

## Rust library

See the [Rust integration manual](docs/dev/manuals/rust-library.md) for dependency setup. A synthetic round trip:

```rust
use safeparts_core::{combine_shares, split_secret, CoreResult};

fn main() -> CoreResult<()> {
    let packets = split_secret(b"secret", 2, 3, None)?;
    let recovered = combine_shares(&packets[..2], None)?;
    assert_eq!(recovered, b"secret");
    Ok(())
}
```

For text conversion, use `safeparts_core::encoding::{encode_packet, parse_share_packets}`.

## Local development and self-hosting

Start with [onboarding](docs/dev/onboarding.md) for prerequisites, pinned tools, and installation side effects. Run the following Bash commands from the repository root after setup:

```bash
(cd web && bun run build:wasm && bun run dev)
```

Open http://localhost:5173.

### Help development

From the repository root, after installing help dependencies:

```bash
(cd web/help && bun run dev)
```

Open http://localhost:4321/help/. A standalone help build writes only `web/dist/help/`. For the app and bilingual help together, run `mise run web:build:site` from the root. Do not run the standalone app build afterward: it clears the help output.

### Docker self-hosting

The [Docker guide](docs/deployment/docker.md) covers building the static app and bilingual help into an unprivileged Nginx image, checking health and routes, and cleanup. Self-hosting does not add a secret-processing backend.

### Basic Rust checks

```bash
cargo fmt --all -- --check
cargo clippy --all-targets --all-features -- -D warnings
cargo test --all-features
```

These are not the full CI suite. See [verification](docs/dev/verification.md) for `mise run verify`, independent RustSec checks, browser test setup, and additional gates. The [developer index](docs/dev/README.md) maps supported surfaces and repository structure.

## Existing desktop users

The older Tauri, SwiftUI and WinUI apps are retired. Keep your saved recovery shares and any passphrase. You don't need to split again or install the new desktop app. Supported tools retain decoding for released Safeparts V1 and V2 shares.

Use CLI/TUI file output for all encodings and exact binary recovery; use the web app for text workflows. Keep originals until you have checked the recovered bytes in a trusted environment. Never send shares or passphrases to support.

For older apps, see the recovery section below the desktop instructions in the [desktop guide](https://safeparts-web.mustafamohsen.workers.dev/help/desktop/) ([Arabic](https://safeparts-web.mustafamohsen.workers.dev/help/ar/desktop/)) or the [dormant source references](docs/dev/README.md#dormant-reference).

## Contributing

Start with an issue to agree on scope and acceptance criteria. See [CONTRIBUTING.md](CONTRIBUTING.md) for the workflow and checks.

## Stewardship

Safeparts was created by [Mustafa Mohsen](https://github.com/mustafamohsen) and is maintained under the [Connected Loops](https://github.com/connectedloops) GitHub organization.

## License

The [MIT license](LICENSE) covers Safeparts only. Bundled libraries have their own licenses. See the [desktop release](https://github.com/connectedloops/safeparts/releases/tag/desktop-v0.1.0) for notices, sources and instructions for replacing shared libraries. For Windows, see `Windows-Third-Party-Notices.zip`, `MinGW-Sources.zip` and `qtbase-everywhere-src-6.9.1.tar.xz`. The Mac ZIP includes `Third-Party-Licenses.txt` alongside the app. We haven't tested a modified library build.

# Product Requirements Document (PRD)

## Title

**Safeparts** - Threshold secret sharing toolkit (Rust core, CLI, TUI, desktop betas, web and help)

---

## 1. Purpose & Scope

Safeparts is a cross-platform tool and library for splitting arbitrary secrets into
threshold-protected recovery shares (k-of-n). Shares are stored separately and can
be combined to reconstruct the original secret.

The project ships as a single repo with multiple deliverables:

- Rust core library: `crates/safeparts_core/`
- CLI: `crates/safeparts/` (`safeparts`)
- TUI: `crates/safeparts_tui/` (`safeparts-tui`) + a `safeparts tui` launcher
- Safeparts Desktop for Windows and Mac (Qt Widgets): `apps/desktop/` and `crates/safeparts_desktop_bridge/`
- WASM bindings for the browser: `crates/safeparts_wasm/`
- Web UI (Vite + React): `web/`
- Help website (Astro Starlight, i18n): `web/help/`

CLI/TUI archives support Linux, macOS, and Windows. [Safeparts Desktop 0.1.0 Beta 4](https://github.com/connectedloops/safeparts/releases/tag/desktop-v0.1.0-beta.4) targets Windows x64 and Apple silicon Macs. Tauri, native SwiftUI macOS,
native WinUI Windows, and their dedicated UniFFI bridge are retired. Their source
remains dormant reference outside supported builds, tests, packaging, and feature
parity.

Primary use cases:

- Backing up recovery keys, API tokens, secrets manager master keys, or any arbitrary
  bytes.
- Social recovery (distribute shares across trusted parties).
- Separation of duties (require multiple people to reconstruct).
- Geographic separation (reduce "single location" failure).

Non-goals:

- This is not a full secrets manager.
- This is not a wallet/seed product. Mnemonics are an encoding for share packets.

---

## 2. Functional Requirements

### 2.1 Core: Split / Combine

- Input: arbitrary bytes.
- Algorithm: Shamir-style secret sharing over GF(256).
- Parameters: `k` and `n` with `1 <= k <= n <= 255`.
- Output: `n` share packets with:
  - set ID (random)
  - `k`, `n`, share index `x`
  - payload bytes
  - optional crypto parameters
- Recovery: any `k` distinct, valid shares from the same split can recover the secret, with the original passphrase if protection was enabled.
- Integrity: metadata checks reject mixed sets; an unkeyed BLAKE3 tag detects corruption. It does not authenticate the sender or prevent replacement with another valid set.
- Optional encryption: encrypt-before-split using Argon2id -> ChaCha20-Poly1305.

### 2.2 Encodings

Safeparts defines a binary share packet format and supports multiple reversible
text encodings.

Implemented encodings in the Rust toolchain:

- `base64` / `base64url`: URL-safe, no padding
- `base58` / `base58check`: Base58 with checksum
- `mnemo-words`: single sentence using the BIP-39 word list as an alphabet + CRC16
- `mnemo-bip39`: valid BIP-39 mnemonics, may be multiple phrases per share

Web UI currently supports:

- `base64url`
- `mnemo-words`

The CLI, TUI and both desktop apps support all four encodings.

### 2.3 CLI

The CLI is non-interactive by default and script-friendly.

Commands:

```bash
safeparts split -k 2 -n 3 -e mnemo-words
safeparts combine --encoding base64
safeparts tui
```

Requirements:

- `split` reads from stdin by default, or `--in <file>`.
- `combine` reads shares from stdin by default, or `--in <file>`.
- `--out <file>` writes output to a file; otherwise stdout.
- Passphrase is provided via `--passphrase` or `--passphrase-file`.
- `combine` supports encoding auto-detection when `--encoding` is omitted.

### 2.4 TUI

The TUI provides an interactive workflow for:

- entering a secret
- selecting `k`, `n`, encoding, passphrase
- splitting and copying shares
- pasting shares and reconstructing

Requirements:

- Keyboard-first operation.
- Clipboard support (system clipboard when possible; OSC52 fallback where supported).
- Load/save secrets and shares from/to files.

### 2.5 Web UI

The Web UI is a static site built with Vite + React and uses WASM bindings for all
cryptographic operations.

Requirements:

- No backend required.
- Split and combine happen locally in the browser (WASM).
- Share encoding auto-detection when pasting shares in the combine UI.
- i18n: English + Arabic (RTL) UI.

### 2.6 Help Website

Safeparts includes a documentation site built with Astro Starlight.

Requirements:

- Served under `/help/` on the same domain as the main app.
- i18n: English + Arabic (RTL).
- Includes docs for the Web UI, CLI, TUI, desktop betas, recovery from retired apps,
  build/run instructions, encodings, and security notes.

### 2.7 Safeparts Desktop for Windows and Mac

- Split a note (UTF-8 with LF line endings) or one file (exact bytes). Default to 2 of 3, Words and no passphrase. Keep Needed to recover at or below Shares to create without changing the other count. The passphrase switch reveals two fields that must match exactly.
- Combine pasted or loaded shares using Auto by default or an explicit encoding. Recover unprotected V1/V2 and protected V2 shares within [desktop limits](docs/dev/feature-matrix.md#mac-desktop-beta).
- Save each share separately and recovered bytes exactly. Display and copy recovered text only when it is valid UTF-8. Inputs returns to the form without discarding results. Editing inputs or settings invalidates the result. Save before switching modes, which discards unsaved work.
- Run core operations locally on one worker through the Rust CXX adapter. Qt handles presentation and explicit clipboard and file access.

---

## 3. Non-Functional Requirements

Security:

- Threshold secrecy: fewer than `k` shares do not reveal secret contents. Packets expose metadata such as threshold, share count, encryption status, and payload length.
- Integrity: validate shared metadata and the reconstructed BLAKE3 tag, subject to the [documented integrity limits](web/help/src/content/docs/technical-design.mdx).
- Optional passphrase encryption uses modern KDF + AEAD.
- Zeroize secret material where practical (`zeroize`).
- Minimize sensitive logging. Treat shares and reconstructed secrets as secrets.

Local-first:

- Web UI runs entirely client-side.
- No cookies or analytics are required for core functionality.

Portability:

- The core and terminal tools support Linux, macOS, and Windows.
- The Windows x64 build comes as an unsigned portable EXE or ZIP. ARM64 remains a development target.
- The Mac build targets macOS 15.5 on Apple silicon. It has an ad hoc signature and no Apple notarization. Testing on a development Mac does not establish clean-install, offline, minimum-version or Gatekeeper behavior.
- Web and docs build into a single static bundle for easy self-hosting.

---

## 4. Repository & Build Model

Rust:

- Linux Rust CI checks the CXX bridge policy and runs formatting, Clippy and all-feature workspace tests, including the bridge. [Qt tests and packaging](docs/dev/verification.md#mac-desktop-beta) run separately on a development Mac.
- The `v*` release workflow publishes CLI/TUI archives and checksums only. The Windows and Mac builds share one `desktop-v*` prerelease and checksum manifest.

Web and help:

- Bun manages separate frozen locks for the app and help site; Node runs Astro and deployment tools.
- WASM must be built before the web app works.
- Follow [onboarding](docs/dev/onboarding.md) for prerequisites and [verification](docs/dev/verification.md#output-semantics) for build ordering. `mise run web:build:site` produces the complete app and bilingual help; standalone app builds clear existing help.

Deployment:

- Netlify and Cloudflare publish the same tested, retained static artifact without rebuilding source.
- The docs build output is placed in `web/dist/help/`.

---

## 5. Current Status vs Backlog

Implemented:

- Core split/combine + integrity + optional passphrase encryption.
- Base64url, Base58check, mnemo-words, mnemo-bip39 encodings in Rust.
- CLI + TUI.
- Windows and Mac desktop betas for text and files.
- WASM bindings.
- Web UI (split/combine) with encoding auto-detection.
- Help website under `/help/` with English/Arabic.

Backlog / future ideas (not required for current release):

- Web UI support for Base58check and mnemo-bip39.
- QR code export.
- Optional import/export compatibility with other tools.
- Improved CLI/TUI archive distribution and release integrity.

## Contributor workflow

See [CONTRIBUTING.md](CONTRIBUTING.md) for contribution steps and [AGENTS.md](AGENTS.md) for agent work contracts.


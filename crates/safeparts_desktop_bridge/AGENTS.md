# AGENTS.md — Desktop CXX adapter

## Purpose

Owns the generated CXX seam between the [Qt desktop app](../../apps/desktop/AGENTS.md) and `safeparts_core`.

## Ownership

- `src/bridge.rs`: declarations-only CXX interface and the sole generated-glue lint exception.
- `src/operation.rs`: safe Rust operation state, admission, core calls, ownership, and typed status mapping.
- `tests/`: public Rust operation checks.
- `scripts/policy_guard.sh`: deterministic generated-glue exception guard.

## Local Contracts

- Pin the CXX family to `1.0.195`; do not add `build.rs` or handwritten unsafe code.
- Keep `src/bridge.rs` declarations-only and pinned by the policy guard. Keep operation logic under `#![forbid(unsafe_code)]`.
- Rust owns share packets, retained recovery input, and authoritative recovered bytes. Complete recovery replacement crosses CXX incrementally: normally Rust stages each batch in zeroizing candidate ownership, Qt releases each consumed `SecureByteBuffer`, and finish parses once before an atomic commit. Rejection and unwind discard the pending replacement and preserve accepted state. Reset and destruction wipe both. CXX values are bounded copies with explicit owners. Secret creation is byte-oriented; Qt separately enforces its text-entry UTF-8/LF contract. Recovered presence is explicit, so valid empty legacy recovery is distinct from absent or failed output. The generated boundary exposes fresh exact-byte recovery access without paths or packet layout.
- Catch unwinds at every CXX operation entry and return content-free typed statuses. Never log secret or Recovery share content.
- Delegate packet grammar, version-preserving Auto/manual encoding detection, validation, interpolation, and integrity checks to `safeparts_core`; expose only bounded encoding/protection/count/status metadata.

## Work Guidance

- Add behavior through the existing operation interface. Do not expose packet layouts or create a second decoder.
- Run admission checks before allocation-heavy parsing and preserve accepted recovery batches after handled errors.
- Keep deterministic allocation/resource failpoints behind the opt-in `capacity-test-hooks` feature. Production desktop builds leave the feature disabled; each failpoint is one-shot, content-free, and must permit a later valid operation.
- Account with checked arithmetic for current operation-owned state and the next recovery phase: the prior accepted set, queued incoming Qt bytes, incrementally staged candidate bytes, decoded packets, parser workspace, and fixed UI/runtime headroom. Raw bytes, including whitespace, count toward each import and the 160 MiB retained-input limit; decoded-state preflight counts only non-whitespace token bytes. Preserve the published logical limits.
- For passphrase-only edits, Qt may call `refresh_protected_inspection` only while the accepted shares and requested encoding are current. Require a protected inspection and a generation newer than both inspection and recovery. Reject and discard any pending replacement, including an exact repeat. Success wipes recovered output and returns the same metadata at the new generation without transport, parsing or KDF work.
- For share or encoding edits, require complete replacement. Only when the full staging reservation fails may a protected inspection be repeated without another raw copy. Require the same requested encoding (Auto is distinct from manual), total size, batch count and ordered bytes. Only a complete match within one generation may refresh the inspection and clear prior output.

## Verification

Linux Rust CI runs the guard and all-feature workspace tests, including `capacity-test-hooks`. For the generated CXX contract and Qt actions, run `mise run desktop:test` on the [development Mac](../../docs/dev/verification.md#mac-desktop-beta) or follow the [Windows checks](../../docs/dev/desktop-windows.md).

- `mise exec -- cargo test -p safeparts_desktop_bridge`
- `mise exec -- cargo test -p safeparts_desktop_bridge --features capacity-test-hooks`
- Isolated protected reinspection with failure injection: `cargo test --release -p safeparts_desktop_bridge --features capacity-test-hooks --test operation protected_reinspection_at_retained_limit_allows_recovery -- --ignored --exact`
- `crates/safeparts_desktop_bridge/scripts/policy_guard.sh`
- `mise exec -- cargo clippy -p safeparts_desktop_bridge --all-targets --all-features -- -D warnings`
- `ctest --test-dir target/desktop-build --output-on-failure -R desktop-bridge-contract`

## Child DOX Index

- No child AGENTS.md files.

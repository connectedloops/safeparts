<picture>
  <source media="(prefers-color-scheme: dark)" srcset="web/src/assets/lockup-white.svg" />
  <img src="web/src/assets/lockup.svg" width="144" height="34" alt="" />
</picture>

# Contributing

Thanks for helping with Safeparts.

Start with the developer docs: [`docs/dev/README.md`](docs/dev/README.md).

Work on the Rust core, CLI, TUI, WASM, web, help or the [Qt desktop app](docs/dev/surfaces/release.md#desktop-release) for Windows x64 and Apple silicon Macs. The CLI and TUI support Linux, macOS and Windows. Leave the retired Tauri, SwiftUI, WinUI and UniFFI sources untouched.

## Before you edit

1. Read [`AGENTS.md`](AGENTS.md).
2. Read the nearest child `AGENTS.md` for the files you will touch.
3. Check the matching [surface guide](docs/dev/README.md#surface-guides).
4. If your change affects feature coverage, update [`docs/dev/feature-matrix.md`](docs/dev/feature-matrix.md).

## Local setup

Follow [onboarding](docs/dev/onboarding.md#2-install-tools) for the complete prerequisites, Bash examples, pinned tool setup, and installation side effects. It covers setup with or without mise.

## Checks

Run the checks for the area you changed. The local aggregate gate is:

```bash
mise run verify
```

[Verification](docs/dev/verification.md#one-command-checks) lists exactly what this gate runs and the additional CI checks it omits. For desktop changes, follow the [Mac](docs/dev/verification.md#mac-desktop-release) or [Windows](docs/dev/verification.md#windows-desktop-release) checks. Windows CI tests MSVC builds on x64 and ARM64 separately from `mise run verify`. Run the [MinGW-w64 checks](docs/dev/desktop-windows.md#build-the-x64-portable-candidate) locally for the Windows x64 release.

## Security-sensitive work

Do not put real secrets, real recovery shares, passphrases, or reconstructed secrets in issues, logs, tests, screenshots, or docs. Use synthetic examples only.

## Git workflow

- Create a feature branch for meaningful work.
- Keep commits small and scoped.
- Use conventional commit messages.
- Prefer rebase over merge.
- Do not push unless you intend to publish your branch.

## Pull request checklist

Before opening a PR, check:

- Relevant tests pass, or skipped checks are explained.
- The nearest `AGENTS.md` still matches the code.
- Developer docs are updated for workflow or surface changes.
- User-facing docs are updated only when the task calls for it.
- Generated artifacts and lockfiles match the repo policy.

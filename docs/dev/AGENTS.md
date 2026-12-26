# AGENTS.md — Developer Experience Docs

## Purpose

Owns contributor onboarding, local workflow docs, feature coverage maps, and surface-specific development guides.

## Ownership

- `README.md`: developer-docs entry point.
- `onboarding.md`: canonical prerequisites, shell assumptions, tool-install side effects, and first local setup path.
- `architecture.md`: repo map and data flow.
- `feature-matrix.md`: cross-surface feature coverage and future-update checklist.
- `workflows.md`: repeatable development workflows.
- `change-checklist.md`: multi-surface feature checklist template.
- `verification.md`: exact local aggregate gate, additional CI checks, and development-server versus built-site browser recipes.
- `desktop-text-round-trip.md`: Qt Mac beta development, local packaging and qualification limits.
- `desktop-windows.md`: MinGW-w64 x64 beta packaging and native checks, default MSVC development builds and the MSVC-only license script. Windows CI covers MSVC only.
- `desktop-macos-license-material.md`: published library sources, local bundle inventory and untested library replacement.
- `dependency-scans.md`: local supported dependency scope, scanner/database contract, fail-closed exits, artifacts and explicit retired-source coverage gaps.
- `generated-artifacts.md`: generated/tracked artifact policy.
- `branch-protection.md`: prepared PR merge-gate, required-check, rollout, rollback, and changelog-writer compatibility guidance.
- `troubleshooting.md`: common local setup and verification fixes.
- `surfaces/`: focused guides for each product or tooling surface.
- `manuals/`: longer guides for library integration and CLI automation.

## Local Contracts

- These docs are for contributors, not end users. Do not replace help-site content here.
- Update `feature-matrix.md` whenever a change adds, removes, or changes a feature surface.
- Keep every surface guide aligned with the nearest source `AGENTS.md` contract.
- Distinguish Linux Rust bridge checks, Windows staging and local Qt tests from release qualification. Keep the shared Windows and Mac prerelease separate from `v*` CLI/TUI releases. Retired application and UniFFI guides are concise dormant-reference notices; omit obsolete commands and parity obligations.
- Local dependency-report guidance must keep live scans separate from offline fixtures and the independent RustSec audit. Require exact name/version matches for every locked Cargo crate, including local crates, and every canonical Bun identity. Preserve Bun source-key mappings and distinguish lock records from identity/advisory counts. Retired inventory gaps are disclosed limitations, not a reinstated verification gate.
- Apply the `humanizer` skill before finalizing prose edits.

## Work Guidance

- Write in direct second person where useful: say what to run and where to look.
- Prefer tables and checklists for coverage rules.
- Link to repo files with relative paths.

## Verification

- Run `mise run dx:verify` after changing this subtree.
- Run command-specific checks when changing command examples.

## Child DOX Index

- `manuals/`: long-form developer manuals for Rust library integration and CLI automation.
- `surfaces/`: active guides for core, CLI, TUI, WASM, web, help docs, and release; dormant-reference notices for Tauri, SwiftUI, WinUI and mobile. The Qt app guides live directly under `dev/`.

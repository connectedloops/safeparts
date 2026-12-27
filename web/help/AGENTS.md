# AGENTS.md — Help Site

## Purpose

Owns the Astro + Starlight documentation site served under `/help/` in English and Arabic.

## Ownership

- `src/content/docs/`: user-facing documentation pages.
- `src/content/docs/ar/`: Arabic documentation pages.
- `src/components/`, `src/styles/`: documentation presentation support. Starlight uses the web app’s `../src/assets/logo-header.svg` in both locales.
- `DOCS_MAP.md` and `DOCS_STYLE.md`: local documentation structure and style references.

## Local Contracts

- Apply the `humanizer` skill before finalizing edits to user-facing docs.
- Keep English and Arabic documentation structures aligned when changing navigation or core user guidance.
- Keep recovery from existing shares (`recover/`) and practice with sample data (`getting-started/`) directly accessible from each home page and sidebar.
- Preserve the `/help/` base path behavior.
- Keep the screen theme dark in both locales, including the home hero, diagrams, search, and code blocks. Reserve mint for the header logo, actions, links, focus, and technical design diagram cues.
- Keep internal help navigation in the current tab. Open external HTTP(S) links in a new tab with `noopener noreferrer` and no added icons or text. `astro.config.mjs` handles Markdown links; set attributes directly in Astro components. App-entry links keep opener isolation and show one decorative external-link icon beside the short label. Announce the new tab only in the localized accessible name. Set these attributes directly on each link.
- Keep the explicit remark Markdown processor and HTML-aware compression when upgrading Astro; defaults differ in Astro 7. For dependency changes, read `../../docs/dev/surfaces/help-dependencies.md` for compatibility constraints, exposure assessment, and the all-severity scan including development dependencies.
- English/Arabic `changelog.md` pages are tracked generated Markdown, not hand-maintained MDX. Regenerate them with root `CHANGELOG.md` through `mise run changelog:generate`; see `scripts/dev/README.md#changelog-snapshots`. Preserve full history in both locales and original commit wording; localize only fixed presentation text.
- Link both `desktop/` guides from home, quickstart, and the sidebar. Distinguish the unsigned Windows x64 portable EXE and ZIP from the unnotarized Apple silicon Mac ZIP. Link both builds to the same GitHub release and distinguish build targets from verified minimums. Keep checksum verification in `build-and-run/`. Explain how Inputs preserves results, warn users to save before switching modes and retain originals until saved recovery is verified.
- For Windows x64, disclose the MinGW-w64 launcher's and bundled libraries' CFG/CET limitations in both `desktop/` guides. Keep optional notices and source downloads separate from required files in `build-and-run/`.
- Keep `desktop/#retired-apps` separate from current downloads. Preserve shares and passphrases from Tauri, SwiftUI, and WinUI; recommend web for UTF-8 text and CLI/TUI file output for exact bytes. Historical GUI installers are unsupported.
- English/Arabic security guidance describes browser writing-assistance restrictions as a limited mitigation, not control over extensions, browser-provider features, or clipboard safety; do not imply an observed disclosure.
- Standalone builds replace `web/dist/help/`, not the root app. Use the combined build owned by `../scripts/AGENTS.md` for publishable output; a later app build deletes help.
- Packet confidentiality guidance distinguishes public metadata from sensitive `payload` bytes; integrity checks do not authenticate the sender.
- Recovery setup guidance must separate synthetic practice from verification of actual saved custody copies before working-copy retirement. `it-devops-guide/break-glass.mdx` owns the checkpoint: exact byte comparison (Unix `cmp` or the documented Python procedure on Windows), intended passphrase protection, bounded coverage of every share, failure retention, controlled aggregation, and separated-custody cleanup. Keep both locales aligned.

## Work Guidance

- Assume competent readers. Give safety conditions where they change an action and link to the full procedure instead of repeating disclaimers. See `DOCS_STYLE.md` when writing either locale.
- Keep examples synthetic; never include real secrets or real share packets.
- Coordinate content structure changes with `DOCS_MAP.md` and style changes with `DOCS_STYLE.md`.

## Verification

- Install: `bun install --frozen-lockfile`
- Dev server: `bun run dev`
- Build: `bun run build`
- Saved-backup rehearsal: build the CLI with `cargo build -p safeparts`, put its target/debug directory on `PATH`, then run `python3 scripts/dev/test_backup_rehearsal.py` from the repository root. This executes the synthetic Bash example in both locales through the public CLI.

## Child DOX Index

- No child AGENTS.md files yet.

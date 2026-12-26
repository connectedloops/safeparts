# Safeparts help docs map

This file tracks the intended coverage, route parity, and page purpose for the help site under `web/help/`.

## Route map

Keep English and Arabic routes aligned.

- `/help/` <-> `/help/ar/`
- `/help/recover/` <-> `/help/ar/recover/`
- `/help/getting-started/` <-> `/help/ar/getting-started/`
- `/help/use-cases/` <-> `/help/ar/use-cases/`
- `/help/security/` <-> `/help/ar/security/`
- `/help/web-ui/` <-> `/help/ar/web-ui/`
- `/help/desktop/` <-> `/help/ar/desktop/`
- `/help/cli/` <-> `/help/ar/cli/`
- `/help/tui/` <-> `/help/ar/tui/`
- `/help/it-devops-guide/` <-> `/help/ar/it-devops-guide/`
- `/help/it-devops-guide/cli-runbooks/` <-> `/help/ar/it-devops-guide/cli-runbooks/`
- `/help/it-devops-guide/break-glass/` <-> `/help/ar/it-devops-guide/break-glass/`
- `/help/it-devops-guide/automation/` <-> `/help/ar/it-devops-guide/automation/`
- `/help/encodings/` <-> `/help/ar/encodings/`
- `/help/project/` <-> `/help/ar/project/`
- `/help/technical-design/` <-> `/help/ar/technical-design/`
- `/help/build-and-run/` <-> `/help/ar/build-and-run/`
- `/help/troubleshooting/` <-> `/help/ar/troubleshooting/`
- `/help/changelog/` <-> `/help/ar/changelog/`
- `/help/developer-guide/` <-> `/help/ar/developer-guide/`
- `/help/developer-guide/library-api/` <-> `/help/ar/developer-guide/library-api/`
- `/help/developer-guide/encodings-and-packets/` <-> `/help/ar/developer-guide/encodings-and-packets/`
- `/help/developer-guide/testing-and-errors/` <-> `/help/ar/developer-guide/testing-and-errors/`

## Sidebar structure

- Start here: recover from saved shares, practice with a sample note, troubleshooting.
- Plan a backup: recovery planning, security model, share encodings.
- Apps and installation: web app, Safeparts Desktop for Windows and Mac (beta), CLI, TUI, installation and self-hosting.
- Operations: operational model, CLI runbooks, break-glass, automation.
- Reference: how it works, technical design, changelog.
- Developers: Rust and WASM integration, API, packets, testing.

## Page charters

| Route | Audience | Job | Canonical topics |
| --- | --- | --- | --- |
| `/help/` | All visitors | Find a task or tool. | Direct recovery, practice, troubleshooting and download links, with the full sidebar. |
| `/help/recover/` | People with saved shares | Recover text or a file. | Required shares, passphrase, choosing a tool, exact file output and cleanup. |
| `/help/getting-started/` | First-time users | Split and recover a sample note. | Web defaults, observable result and link to verification of saved backups. |
| `/help/use-cases/` | Planners | Choose a practical recovery plan. | Threshold examples, holder selection, drills, handover and threshold changes. |
| `/help/security/` | Users and reviewers | Understand risk boundaries. | Threat model, storage rules, passphrases, local execution. |
| `/help/web-ui/` | Browser users | Use the web app safely. | Web-specific workflow and exposed encodings. |
| `/help/desktop/` | Desktop beta and former desktop users | Try the Windows or Mac beta or recover from a retired app. | Shared Windows x64 and Apple silicon prerelease, limitations, linked counts, passphrase switch, result navigation, sample split and recovery, original retention, separate `#retired-apps` migration guidance. |
| `/help/cli/` | CLI users | Run split/combine commands. | CLI syntax, encodings, passphrase file usage. |
| `/help/tui/` | Terminal users | Use the interactive terminal UI. | TUI features, offline workflow, shortcuts. |
| `/help/it-devops-guide/` | Operators | Decide where Safeparts belongs operationally. | Operational fit and minimum runbook questions. |
| `/help/it-devops-guide/cli-runbooks/` | Operators | Write a safe CLI runbook. | File patterns, passphrase files, cleanup. |
| `/help/it-devops-guide/break-glass/` | Incident teams | Design emergency recovery. | Custody, saved-backup verification before working-copy retirement, approval, recovery, rotation. |
| `/help/it-devops-guide/automation/` | Platform teams | Run scripts and CI drills safely. | Synthetic drills, executable saved-backup success/failure rehearsal, CI hygiene, guarded recovery. |
| `/help/encodings/` | All users | Choose a share text format. | Encoding trade-offs and surface availability. |
| `/help/project/` | Curious users | Understand the main mechanics. | Threshold sharing, packets, integrity, passphrases. |
| `/help/technical-design/` | Engineers and reviewers | Review implementation design. | Data flow, packet format, crypto choices, limits. |
| `/help/build-and-run/` | Installers and self-hosters | Install or build Safeparts. | Windows beta EXE and ZIP (`#windows-beta`), Mac beta ZIP (`#mac-beta`), CLI/TUI archives, checksum verification, historical installer distinction, Rust, web, Docker, docs. |
| `/help/changelog/` | Users and contributors | Read main-branch and published-release history. | Generated release groups, a separate group for desktop prereleases, original commit subjects, source links, and pointers to current installation and retired-desktop recovery; full copy also in root `CHANGELOG.md`. |
| `/help/troubleshooting/` | Users with errors | Diagnose failures safely. | Common errors, WASM setup, build fixes. |
| `/help/developer-guide/` | Developers | Choose how to integrate Safeparts. | Rust core and WASM bindings. |
| `/help/developer-guide/library-api/` | Rust integrators | Call the public API correctly. | Split, inspect a share set, combine, encoding, passphrase options, error redaction. |
| `/help/developer-guide/encodings-and-packets/` | Rust integrators | Store and parse packets. | Packet metadata, text encodings, storage pattern. |
| `/help/developer-guide/testing-and-errors/` | Rust integrators | Test integrations safely. | Synthetic tests, typed errors, logging limits. |

## Non-redundancy rules

- Explain threshold plans with examples first, such as 2 of 3 and 3 of 5. Use k/n notation mainly after that context exists.
- Keep storage and threat-model rules in security. Other pages link there and add only local handling notes.
- Keep encoding trade-offs in encodings. Interface pages list only their exposed formats.
- Keep passphrase behavior in security and technical design. Interface pages explain only how to provide a passphrase.
- Keep CLI command reference in CLI. Operations pages show commands only as part of a procedure.
- Keep the saved-backup checkpoint in break-glass. Setup pages link there; automation owns its synthetic rehearsal.
- Keep cryptographic detail in technical design. Beginner pages stay procedural.

# Feature matrix

Update this file when a feature is added, removed, exposed on a new surface, or intentionally left out of a surface.

Status keys: `Yes` means implemented and exposed; `Core` means implemented in core but not exposed here; `No` means not implemented; `Planned` means expected future work; `N/A` means not relevant.

## Current coverage

For the Qt app and CXX bridge, see [Mac desktop release](#mac-desktop-release) and [Windows desktop release](#windows-desktop-release). Retired applications and their dedicated UniFFI bridge are dormant reference, outside feature coverage and parity requirements. CLI/TUI archives support Linux, macOS, and Windows.

| Feature | Core | CLI | TUI | WASM | Web | Help docs | Tests | Update when changed |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Split/combine arbitrary bytes | Yes | Yes | Yes | Yes | Text input; recovered output requires valid UTF-8 | Yes | Rust, headless TUI, WASM-target, CLI e2e, web recovery smoke | Supported surface guides and text-only recovery guidance |
| Split clipboard copy is one Recovery share at a time | N/A | N/A | Yes | N/A | Yes | Yes | Headless TUI clipboard writes, web browser clipboard writes | TUI, web, and help docs |
| Released Safeparts V1/V2 Share packet decoding | Yes | Yes | Yes | Yes | Yes | N/A | Immutable core fixtures for every concrete Share encoding, metadata, exact bytes, and Passphrase protection | Core packet decoder, compatibility corpus, and core guide |
| Web immediately readable, exactly selectable results | N/A | N/A | N/A | Unchanged | Yes; state-backed Copy buttons and recovered-Secret shortcut | Unchanged | Browser Selection, clipboard writes, synthetic 4 KiB round trip, English/Arabic and motion preferences | Web output/copy contract and web guide |
| Secret-first Split Advanced panel | N/A | N/A | N/A | N/A | Visible Threshold/Share count inputs; one initially closed Advanced panel for optional protection and Words/Letters | English + Arabic | Split disclosure regression and local browser checks | Web Split and bilingual web guidance |
| Split result provenance | N/A | N/A | N/A | N/A | Yes | N/A | Rendered Web workflows and browser clipboard/status checks | Web result state and tests |
| CLI stdout errors | N/A | Exits with an error if flushing stdout fails | N/A | N/A | N/A | N/A | CLI flush failure tests | CLI output handling |
| CLI/TUI private atomic file output | N/A | Yes; rejects NUL-containing destinations before writing | Yes; rejects NUL-containing destinations before writing | N/A | N/A | N/A | CLI e2e and TUI file tests, including NUL-path rejection and Windows plus one native macOS Rust CI host job on relevant PRs | CLI and TUI guides |
| TUI Split/Recover result lifetime | N/A | N/A | Input changes and new attempts clear output; focus and no-op edits preserve it | N/A | N/A | N/A | Headless key events, clipboard reads/writes, file load/export/save, and protected-export recovery | TUI state contract and guide |
| TUI editor-owned text and navigation | N/A | N/A | Yes; F1 help, Alt+Left/Right operations | N/A | N/A | English + Arabic shortcuts | Headless key events, exact Secret/passphrase values, cursor navigation, focused controls, rendered shortcuts | TUI interaction contract, surface guide, and bilingual TUI help |
| TUI file-error recovery without session loss | N/A | N/A | Yes; failed loads retain input, failed saves retain output, same-session retry | N/A | N/A | Yes | Headless keyboard/file-outcome and rendered status tests | TUI guide and help |
| TUI terminal-state restoration | N/A | N/A | Yes | N/A | N/A | N/A | Injected setup, cleanup, and panic-path tests | TUI guide |
| Split counts `1 <= k <= n <= 255` | Yes | Yes | Yes | Checks integer JavaScript numbers and bounds before narrowing | Requires `2 <= k <= n <= 255`; rejects invalid pairs without lowering the threshold | English + Arabic | Core packet properties, WASM boundary tests, browser count edits | Core, CLI, TUI, WASM, web |
| BLAKE3 integrity tag | Yes | Yes | Yes | Yes | Yes | Yes | Core corruption and deterministic mutation properties | Core and technical docs |
| Recovery-share error redaction | Yes | Yes | Yes | Yes | Yes | N/A | CLI, TUI, and WASM sentinel tests | Core and surface error mappings |
| Localized coded recovery guidance and numbered accessible inputs | N/A | N/A | N/A | Stable recovery codes and safe numeric fields | Brief English and Arabic hints, one missing-share count by Add share, and a prompt at the passphrase field when required | English + Arabic troubleshooting | Public WASM error/redaction tests; real-WASM browser recovery and axe checks in both locales | WASM contract, web error mapping, recovery labels, help guidance |
| Passphrase protection | Yes | Split rejects empty values; `-P` strips only trailing CR/LF, preserving spaces and tabs. Combine accepts legacy empty values | Yes | Yes | Split rejects CR/LF immediately and flags mismatches when you leave the confirmation field. Combine preserves multiline pastes for older shares. | English and Arabic CLI and web guides | Core, headless TUI, WASM-target, CLI e2e, web masking/confirmation, line breaks and encrypted round trips | Security docs and every exposed UI |
| `base64url` share encoding | Yes | Yes, alias `base64` | Yes | Yes | Yes | Yes | Core deterministic encoding properties, WASM-target, CLI e2e | Encoding lists and UI choices |
| `base58check` share encoding | Yes | Yes, alias `base58` | Yes | Yes | Core | Yes | Core deterministic encoding properties, WASM-target, CLI e2e | Feature exposure notes if web adds it |
| `mnemo-words` share encoding | Yes | Yes | Yes | Yes | Yes | Yes | Core canonical framing and mutation properties, WASM-target, CLI e2e, web smoke | Encoding docs and UI choices |
| `mnemo-bip39` share encoding | Yes | Yes | Yes | Yes | Core | Yes | Core frame-order and mutation properties, WASM-target, CLI e2e | Feature exposure notes if web adds it |
| Mnemonic share input | Each nonempty line or blank-line-separated paragraph must decode. Trailing blank lines are allowed | Split writes one Recovery share per line. Combine accepts wrapped shares, even one word per line, with a blank line between shares | Yes, Auto and explicit; LF/CRLF; wrapped shares separated by blank lines | Core | Words | English/Arabic CLI, web and TUI guidance | Core and CLI `mnemonic_input`; real CLI output through headless TUI file loading (Threshold and full file); core framing and TUI rejection tests | Core parser contract, TUI guide, help docs |
| Auto encoding parse | Yes | Yes for combine | Yes for combine | Yes | Yes for combine | Yes | Core whitespace cases, headless TUI recovery, WASM-target inspection, CLI e2e, web smoke | Encoding parser docs and UI guidance |
| Web Combine share entry | N/A | N/A | N/A | N/A | Empty fields offer Paste in secure browsers with clipboard read support. If access fails, paste manually. Filled fields offer Clear. | N/A | English and Arabic at desktop and mobile widths, including denied clipboard access | Web Combine form and browser tests |
| Browser writing-assistance restrictions on sensitive inputs | N/A | N/A | N/A | N/A | Yes, Secret, Recovery shares, and passphrases | English/Arabic mitigation limits | Rendered browser attributes, dynamic fields, exact Unicode/clipboard input, and encoding detection | Web inputs, security help, and web surface guide |
| Safe deferred Threshold/Share count touch-focus selection | N/A | N/A | N/A | N/A | Yes | N/A | Coarse-pointer browser replacement, blur/unmount, bounds/steppers, result invalidation, fine-pointer caret, English/Arabic | Web focus handler and browser tests |
| Web local-only workflow | N/A | N/A | N/A | Yes | Yes | Yes | Web build and smoke tests | Web surface guide |
| Docker Web self-hosting | N/A | N/A | N/A | Yes | Yes | Yes | Clean image build, offline HTTP routes, headers, runtime user, and health failure smoke | Dockerfile, Nginx, deployment guide, and Web CI |
| Saved-backup setup checkpoint (guidance, not a product feature) | N/A | Existing commands | N/A | N/A | N/A | Yes, English + Arabic | Synthetic documented CLI rehearsal: saved files, every share, Passphrase failure, byte mismatch, correction, cleanup | Help setup/security pages and CLI automation manual |
| Predictable help navigation | N/A | N/A | N/A | N/A | App session behavior unchanged | Same-tab help navigation; isolated new tabs for external links and localized, announced app links | Bilingual link attributes, accessible names, popup opener isolation, help-page retention | Help components, app-entry labels, docs browser tests |
| English + Arabic user docs | N/A | N/A | N/A | N/A | Links to help | Yes | Docs build, docs a11y route parity | Help docs guide |
| Generated main/release changelog | N/A | N/A | N/A | N/A | Localized footer link | English/Arabic pages and root Markdown, with eligible desktop releases and prereleases listed separately | Isolated Git/release fixtures, writer policy, rendered docs, footer navigation/input retention and accessibility | Generator, CI handoff, tracked-output policy and web/help guides |
| Combined local static-site build | N/A | N/A | N/A | Rebuilt first | App built before help | English and Arabic in `web/dist/help/` | Task graph, destructive-writer rehearsal, final-route checks, actual combined builds | Web/help build contracts and verification guide |
| Release CLI/TUI archives | N/A | Yes | Yes | N/A | N/A | Yes | Release workflow, package script, and relevant-PR Windows/native macOS CLI/TUI behavior jobs | Release guide; retain Linux/macOS/Windows host support |
| Release input and permission policy | N/A | N/A | N/A | N/A | N/A | N/A | Workflow policy unit and repository tests, actionlint | Release workflow, version sources, and release guide |
| QR export | No | No | No | No | Planned | Planned | None yet | Add proposal, UI tests, docs |
| Web `base58check` and `mnemo-bip39` exposure | Core | Yes | Yes | Yes | Planned | Planned | Add web boundary tests | Web, help docs |
| Compatibility import/export | Planned | Planned | Planned | Planned | Planned | Planned | None yet | Add spec and migration notes |

## Mac desktop release

[Safeparts Desktop 0.1.0](surfaces/release.md#desktop-release) pairs the Apple silicon ZIP with the Windows x64 builds under one tag and checksum manifest. Split defaults to 2 of 3, Words and no passphrase. Combine defaults to Auto. The [English](https://safeparts-web.mustafamohsen.workers.dev/help/desktop/) and [Arabic](https://safeparts-web.mustafamohsen.workers.dev/help/ar/desktop/) guides also cover recovery from older apps.

Linux Rust CI runs the bridge policy guard, workspace tests and an isolated protected recovery test. The native macOS job tests `desktop-file-io` and `desktop-paste-admission` without building the Qt app. The [local Qt checks](verification.md#mac-desktop-release) below cover development builds, not every workflow in the release ZIP.

| Capability | Qt Mac app | Evidence | Deferred or unverified |
| --- | --- | --- | --- |
| Text and file Split/Combine | V2 output in Base64url, Base58Check, Words, or BIP-39, optionally protected by a confirmed passphrase; text uses UTF-8/LF and one selected file uses exact bytes; Auto/manual V1/V2 recovery accepts pasted or loaded share text | Public Rust and generated CXX cover protected/unprotected binary, valid empty recovery, and exact UTF-8 byte forms; Qt actions and immutable cross-surface fixtures cover the implemented boundaries. For the package built at `9db3d4a`, owner-guided Words checks covered unprotected text, protected text with wrong-passphrase retry, and exact-byte binary file recovery; a Base64url check covered unprotected text. Independent file checks matched the expected 25-byte text or 11-byte binary output; UI actions remain owner attestations | The owner stopped the manual campaign after representative checks. Base58Check, BIP-39, protected binary, Copy-specific clipboard assertions, broader combinations, lifecycle/storage/network behavior, and clean-host platform qualification were not manually tested; the checkpoint did not establish distribution readiness |
| Desktop direct file export | Save creates files with mode `0600` and rejects existing destinations unless they are single-link regular files owned by the user with mode `0600`. Per-share Save requests fresh encoding of retained packets; every recovery has Rust-authoritative exact-byte Save; valid UTF-8 additionally has inert display and Copy; incomplete UTF-8 is Save-only | Bounded adapter tests cover stream growth and open/read/write/flush/close failures; Qt covers cancellation, transactional import, stable repeated Copy/Save, failed-write retry, and stale-export rejection; the owner-approved issue 143 trace covers cancelled, failed, share, and recovered-file destinations | Direct writes deliberately provide no atomic rollback |
| Recovery share entry | Two to 255 numbered, bounded editable fields; Add/Remove and multi-file Load controls; core Auto detection or manual encoding; detected minimum expands fields; core metadata determines readiness; protected shares require a passphrase. Passphrase-only edits reuse the current protected inspection without resending shares. Edits that would exceed 160 MiB across fields leave the accepted text and recovery result intact | Qt actions cover aggregate admission at a scaled limit, all four encodings, Auto/manual selection, threshold endpoints, reordered and multi-share fields, complete loaded batches, empty/invalid/unreadable file rejection, malformed/duplicate/mixed/unsupported input, correction, invalidation, reset, secure queued-buffer release, and protected passphrase preservation | Full platform qualification |
| Processing lifecycle | One worker, explicit Combine, 250 ms typing debounce, coalesced paste and format changes, immediate file inspection, generation-based stale-result rejection, Start over/mode/close discard; cancelled file dialogs preserve the operation | Qt actions cover stale protected/unprotected success and error, stale file-export rejection before write, passphrase invalidation and clearing, file-dialog cancellation, failed-export retry, reset, and close/reopen; real maximum-policy Argon2 actions cover an in-flight wrong-passphrase edit plus correct-passphrase reset/mode/close, immediate output clearing, no clipboard/file side effects, busy-state resolution, buffer wiping, successful retry, responsive heartbeat, prompt close, and honest final-destruction wait | Forced-termination host storage observation remains pending |
| Admission | 1 MiB Secret and passphrase, 16 MiB raw UTF-8 clipboard/imported batch, 8 MiB generated share, 160 MiB retained input, token/share-count/logical-volume bounds, bounded actual file reads, token-only decoded-storage preflight, and a checked 160 MiB four-times UTF-8 presentation budget; raw whitespace still counts toward import/retention limits, while larger valid generated sets export on demand and retain only the latest copied share in a virtualized exact selectable 64-byte-row view. AppKit can materialize the entire clipboard item before the app checks its size | Rust covers dense compact-input rejection, maximum counts, declared-255 subsets, one-shot resource failures, real maximum-policy Argon2 recovery, retained input below, at and above 160 MiB, reinspection and recovery of unchanged protected inputs at that same limit, and separate maximum Base64url, Base58Check, Words, and BIP-39 modes; Qt constructor-injected one-shot policies cover every app-owned acquisition, editor conversion, transport, generated/recovered presentation, accessibility text-range, and clipboard boundary with denial/retry; fresh-process evidence hashes the exact executable, gates direct-process `/usr/bin/time -l` RSS/private footprint, samples one stable PID across every retained phase, and derives ownership lifetimes from emitted facts | Capacity measurements apply only to the tested development host. See [first-load memory risk](verification.md#mac-desktop-release) |
| Clipboard fidelity | Valid Unicode text survives the tested macOS action path; recovered Copy is a text handoff and may omit a UTF-8 BOM, while exact-byte fidelity belongs to Save. Qt owns bounded visible presentation text while Rust remains authoritative for validation, packets, generated Copy output, and recovered bytes | Offscreen `desktop-paste-admission` uses a fake native adapter for keyboard, context-menu, public-slot and MIME paste. Editor checks cover leading BOM preservation, copying and editing exact CRLF imports, and masked emoji edits | The [macOS beta exception](https://github.com/connectedloops/safeparts/issues/153#issuecomment-5835114298) covered only AppKit's initial full `NSData` allocation. Version 0.1.0 still has no pre-acquisition memory cap. Windows/Linux acquisition qualification remains open |
| Mac controls and layout | Contextual Open, focused share or recovered Save, Command+Return, Start over/Close, checked View and Share format menus, local Help/About, 700x560 window with a 600x480 minimum, linked Split controls that keep the recovery requirement at or below the total, live recovery summary, passphrase fields that open below the switch, result cards with Inputs to return without clearing the result, soft wrapping for share fields up to 8 KiB, temporary Copy checkmark and announcement, and Finder/Dock brand icon | Secondary clicks on mode tabs preserve the current mode and input. Focused Qt actions also cover initial fit, result scrolling, share reflow and exact selection copying, shortcut targets and cancellation, menu selection, local dialogs, Copy feedback timing and icon palette at 1x/2x; optional light/dark test-widget captures | Offscreen tests do not qualify native menus, Finder/Dock, or other platforms; no geometry persistence or Edit menu |
| Distribution | [Public Mac ZIP](surfaces/release.md#mac-desktop-release), Qt 6.9.1, ad hoc signature, macOS 15.5 build target | Release notes, checksums, notices and [library sources](desktop-macos-license-material.md#published-release). Separate local tasks inspect the staged `.app`, relocated launch and license inventory | No notarization. Clean-host, offline, minimum-version, Gatekeeper and modified-library tests remain unverified. Printing and Qt 6.11 remain deferred. |

## Windows desktop release

The [Windows Qt app](desktop-windows.md) shares the Mac app's linked Split counts, passphrase switch, formats, result cards, file workflows and Rust worker. Inputs returns to either form without clearing the result. Save before editing inputs or switching modes. It uses Windows clipboard and file APIs instead of AppKit and Unix file permissions. Exact-byte recovery uses Save.

The [Windows x64 release](surfaces/release.md#windows-x64) offers a [portable EXE](desktop-windows.md#build-the-x64-portable-candidate) and a ZIP with the same MinGW-w64 app, Qt and GNU runtime DLLs. The launcher, Qt and GNU runtime DLLs lack CFG and CET compatibility. ARM64 stages a folder for development only. Windows CI covers MSVC only. It checks simultaneous launches, extracted file hashes, private permissions, loaded DLLs and cleanup on x64. Mac test results do not qualify Windows. [Issue 148](https://github.com/connectedloops/safeparts/issues/148) tracks native acceptance, including clean-host offline use. Printing remains deferred.

## Required update checklist

When a feature changes, answer these before closing the task:

- Which surface owns the source of truth?
- Should CLI, TUI, the Qt app, WASM, web, help docs, and release packaging expose it now, later, or never?
- Which tests prove the core behavior and each exposed boundary?
- Does any `AGENTS.md` contract need a new rule?
- Does a developer guide need a new workflow or warning?
- Does user-facing documentation need an approved update?
- Does the change affect generated artifacts or release assets?

## Common future feature paths

### New share encoding

1. Implement encode/decode in `safeparts_core`.
2. Add parser and detection rules if auto encoding should support it.
3. Add core round-trip and negative tests.
4. Expose through CLI and TUI if the encoding is stable.
5. Add WASM bindings only through the core encoding API.
6. Decide whether the web and Qt apps expose it. Test the corresponding WASM or CXX boundary.
7. Update this matrix, surface guides, and relevant user docs.

### New UI workflow

1. Start in the web UI if it is a browser product feature.
2. Add browser accessibility coverage for stable flows.
3. Test the WASM boundary when it changes.
4. Update this matrix and the web surface guide.

### New release artifact

1. Obtain a scope decision before adding a supported artifact.
2. Add the build or packaging path in scripts or release CI.
3. Document local verification in `verification.md` and `surfaces/release.md`.
4. Update checksums and artifact naming rules.
5. Update this matrix.

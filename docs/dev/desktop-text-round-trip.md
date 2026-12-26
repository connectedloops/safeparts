# Safeparts Desktop for Mac

The [public Apple silicon release](surfaces/release.md#mac-desktop-release) uses [Qt Widgets](../../apps/desktop/AGENTS.md) and the [Rust CXX bridge](../../crates/safeparts_desktop_bridge/AGENTS.md). See [verification](verification.md#mac-desktop-release) for prerequisites. The commands below test development builds, not the downloaded ZIP.

The Mac and [Windows](desktop-windows.md) builds share the same Split and Combine forms and result cards. Save your work before switching modes.

## Run and test

Use synthetic text and binary files only. Run `desktop:test` in an isolated session with a disposable clipboard. The Cocoa action tests replace its contents.

```bash
mise run desktop:test
mise run desktop:run
```

The first command builds the Rust adapter and generated CXX source, compiles the Qt app with warnings denied, and runs the public CXX and Qt action suites. The second command builds and opens the same app.

Rust owns generated packets, recovery validation and state, authoritative recovered bytes, and the Argon2id and ChaCha20-Poly1305 policy for passphrase protection. Qt owns presentation and explicit OS I/O. It retains bounded editor text and at most one selected file Secret, generated Recovery share views, and Combine editors. Generated shares are encoded one at a time on the serialized worker when the complete set fits the checked 160 MiB presentation budget. Larger valid sets remain available through fresh authoritative Copy or Save requests; the UI clears and wipes the previous reveal before retaining the latest copied share in a virtualized fixed-segment view, without retaining a whole-share `QString` or text document during normal painting and navigation. A caller-requested accessibility full-range query is an explicit bounded handoff that can transiently create an at-most-8-MiB Latin-1-to-`QString` copy; it has the same allocator and forensic-erasure limits as other presentation handoffs. Reveal, replacement, and clear send exact insertion/removal notifications in transient chunks no larger than 64 KiB after the model reaches its corresponding final state. Assistive technology may retain external copies. After a Combine edit, the UI sends every complete nonempty field to the serialized worker, which validates and replaces Rust recovery state transactionally before returning one readiness result. Sensitive queued and selected-file bytes use `SecureByteBuffer`; its final shared owner overwrites the sole `QByteArray` allocation before release, including buffers still queued when the receiver is destroyed. Recovery admission uses checked arithmetic for current Rust-owned state and the next parser phase, including conservative pre-parse decoded storage, incoming bridge/Qt copies, parser workspace, and fixed UI/runtime headroom. The generated interface uses consuming `destroy_operation`; CXX vectors own returned copies. Every fallible operation entry catches Rust unwinds and returns a content-free status. The only `unsafe_code = "allow"` exception belongs to generated `cxx::bridge` expansion and is pinned by `crates/safeparts_desktop_bridge/scripts/policy_guard.sh`; handwritten operation code remains `forbid(unsafe_code)`.

## Text and file workflows

- Split either UTF-8 text or one exact-byte file into V2 Base64url, Base58check, Words, or BIP-39 recovery shares. File reads use the actual streamed bytes and stop after the inclusive operation limit plus one byte, so size metadata and growth during a read cannot cause truncation. Empty file creation is rejected. The source filename and filesystem metadata never enter the share packets.
- Optional passphrase protection is off by default. When enabled, Split requires an exact, nonempty confirmation and uses the same byte-oriented Rust operation for text and files. Split defaults to Words, with Needed to recover set to 2 and Shares to create set to 3. Combine defaults to Auto. Text Secret admission converts CRLF and lone CR to LF without trimming or Unicode normalization; file and passphrase bytes remain exact.
- Keep the admitted text Secret, or the selected file name and byte count, above the generated Recovery shares. Every row has Copy and Save actions backed by a fresh authoritative encoding of the retained packet. Repeated exports preserve the same set and share identities. The full set is shown only within the checked presentation budget; larger sets reveal only the latest copied share in an exact selectable 64-byte-row view and export every share on demand.
- Save writes one complete encoded recovery share directly to the selected file. There is no temporary staging, rename, rollback, automatic open, or source-file mutation. A cancelled dialog leaves the operation unchanged. Open, zero/short, write, flush, and close failures report failure and preserve the operation; a partial selected destination can remain.
- Start Combine with two numbered Recovery share editors. Paste or load complete UTF-8 share-text batches up to 16 MiB each. File acquisition is transactional: cancelled, unreadable, empty, oversized, or invalid-UTF-8 selections do not change the accepted fields. Loaded LF/CRLF and wrapped mnemonic framing reaches the same strict core parser as pasted input. Empty placeholders remain visible but do not override the core's distinct-share readiness result.
- Use core Auto encoding or an explicit share encoding to inspect unprotected V1/V2 and protected V2 input. Rust metadata decides readiness from every supplied nonempty batch. Malformed or trailing content, duplicates, mixed encodings or versions, mixed sets, unsupported versions or KDF parameters, excessive counts, and limits block recovery without silent filtering or repair. Unsupported or excessive KDF parameters are rejected before KDF work; stored parameters and packet metadata are never lowered or changed.
- Every successful recovery, including valid empty legacy output, offers Save backed by fresh Rust-authoritative bytes. Valid UTF-8 also has inert display and authoritative Copy. Arbitrary binary is Save-only, without replacement characters or guessed encoding. BOM, CRLF, NUL, composed and decomposed Unicode, whitespace, and file-origin UTF-8 bytes save unchanged. Saved output is never opened or executed automatically.
- Reject stale worker and export results by generation after Secret, split-setting, Recovery share, or passphrase edits, plus mode changes, Start over, and close. Failed protected retries expose no output. Lifecycle reset clears app-owned file, passphrase, pending destination, and presentation state; cancellation preserves the current operation.
- Passphrase editors are exact, masked, limited to 1 MiB of valid UTF-8, and expose no copy action or undo history. Missing passphrases remain a specific readiness condition. Wrong-passphrase and uncertain decryption failures share one content-free message and keep inputs available for correction.
- Immutable synthetic corpora cover UTF-8 and arbitrary-byte interoperability. The binary corpus pins unprotected output from desktop, CLI, TUI, and generated real WASM, plus protected desktop output, in all four encodings. Core and every applicable active boundary recover the exact 11-byte binary Secret. This is boundary evidence, not a claim that the web UI exposes binary files or protected file workflows.

Printing remains deferred. Closing [issue 151](https://github.com/connectedloops/safeparts/issues/151) did not verify clean-host, offline, minimum-version or Gatekeeper behavior.

## Mac controls and layout

The Mac window opens at 700x560 and shrinks to 600x480. The toolbar stays in place while the inputs and results scroll below it. Extra space goes to the editors and result cards. Qt uses the system scrollbar preference. The app does not save window geometry.

In Split, click the switch beside **Protect with passphrase** or focus it and press Space. Clicking the label or the rest of the row does nothing. The fields open below the switch. If there’s room on screen, the window grows downward to keep the switch in place.

In Split and Combine, share text up to 8 KiB per field wraps to fit the window. These visual breaks never add newlines to a selection, copy or saved file. Larger fields scroll horizontally so Qt need not reflow long lines on every edit.

You can’t require more shares than you create. For example, at 3 of 3, increase **Shares to create** before raising **Needed to recover**, or lower **Needed to recover** before reducing the total. The steppers accept clicks and keyboard input, not wheel changes. Split stays disabled until the source and settings are valid.

After Split or Combine, choose **Inputs** to return to the form without discarding the result. Scroll down to see it again. Editing the source or settings clears the result. Combine starts in Auto and shows the detected format only for the current inspection. Progress counts distinct shares, not filled fields. Add share focuses the new editor. Automatic expansion and file imports leave focus alone.

| macOS shortcut | Action |
| --- | --- |
| Command+O | Choose or replace a Secret file in Split, or load Recovery share files in Combine. Cancel keeps the current input. |
| Command+Return | Run Split or Combine when enabled and no result is retained. Return alone inserts a newline in an editor. |
| Command+S | Save the focused generated share, or save the recovered secret, including binary or empty output. With no clear target, Save is disabled. |
| Command+1 or Command+2 | Choose Split or Combine. Switching discards unsaved work. Choosing the active mode keeps it. |
| Command+N or Command+W | Start over or close the window. Both discard unsaved work. |

After a successful clipboard handoff, the Copy button shows a checkmark for about 1.5 seconds and announces the action without reading the clipboard back. This confirms the handoff, not how long the system retains the copy. Save preserves the exact bytes even when a file ends in an incomplete UTF-8 sequence. Those files have no text display or Copy action.

Help and About are local dialogs. The app has no Edit menu or session persistence.

The Finder/Dock icon is `apps/desktop/resources/Safeparts.icns`, derived from the active brand asset `web/public/icon-512.png`, not a retired app. To reproduce it with installed macOS tools:

```bash
mkdir -p target/desktop-polish-icon.iconset
for n in 16 32 128 256 512; do
  sips -z "$n" "$n" web/public/icon-512.png --out "target/desktop-polish-icon.iconset/icon_${n}x${n}.png"
  if [ "$n" -lt 512 ]; then
    d=$((n * 2))
    sips -z "$d" "$d" web/public/icon-512.png --out "target/desktop-polish-icon.iconset/icon_${n}x${n}@2x.png"
  fi
done
iconutil -c icns target/desktop-polish-icon.iconset -o apps/desktop/resources/Safeparts.icns
```

The source asset is 512 pixels; the icon does not invent a 1024-pixel artwork variant. CMake includes the icon in the bundle Resources and names it in Info.plist.

To capture the macOS test window in an isolated session with a disposable clipboard, configure `target/desktop-polish-build` with the same CMake options as `desktop:build`, then run:

```bash
QT_QPA_PLATFORM=cocoa DESKTOP_POLISH_SCREENSHOTS="$PWD/target/desktop-ux-evidence" \
  target/desktop-polish-build/desktop-actions productPolishLayoutAndMenus \
  resultsAndNewFieldsScrollIntoView checkedFormatMenuSupportsKeyboardAndReset \
  fileCommandsUseOnlyTheCurrentOperation copyFeedbackFollowsSuccessfulHandoff \
  copyGlyphTracksPaletteAndDevicePixelRatio localHelpAndAboutUseNativeMenuRoles
ctest --test-dir target/desktop-polish-build -R 'desktop-paste-admission|desktop-package-safety' --output-on-failure
```

`productPolishLayoutAndMenus` checks both initial forms in light and dark appearances at both window sizes. It reports the page scrollbar style, transient hint and overlap. `resultsAndNewFieldsScrollIntoView` captures the expanded form, generated shares, Copy feedback, Combine readiness, recovery and scrolling. Both tests capture only the test widget with synthetic inputs and remove the Qt appearance override on exit. They do not change OS settings. Offscreen rendering cannot verify Cocoa appearance. Printing, the owner manual campaign, and release qualification remain out of scope.

## Owner-guided package checkpoint

The owner ended the issue 151 manual campaign after representative checks of the package built from `9db3d4a6d237f4e58a21a94657ed054d9cf7e6a6` (manifest SHA-256 `3e60aecadff43e22c2d027b45727e88f808d6f5d99fc5f79089dc095af652e1c`, executable SHA-256 `a5d7ff6a1ff121efd9cb9d5dd7eacac2d1a2bb69b46c165c3ce10050b8bbc578`). Resume manual testing only on explicit owner direction. The owner's working assumption is that the package functions well enough for this development checkpoint. It does not turn untested cases into passes or authorize release, publication, or issue closure.

The owner performed the UI actions. Bounded file checks independently verified the saved outputs:

- Words, unprotected text, threshold 2 of 3: two saved shares loaded with Auto and the recovered file matched the 25-byte ASCII Secret `Safeparts manual test 123`, without a newline.
- Words, protected text, threshold 2 of 3: the owner observed a wrong-passphrase recovery error with no recovered Secret, then corrected the passphrase in the same session and recovered the expected display. The saved recovered file matched the same 25 bytes. The file check did not inspect share contents or prove protection metadata.
- Words, unprotected binary file, threshold 2 of 3: native Open, share Save, Auto Load, binary recovery, and recovered Save produced the exact 11-byte fixture with SHA-256 `2cea2d74f893f6d6a277afdb5912ef25660f511f0a0a793165318424f4d39aef`.
- Base64url, unprotected text, threshold 2 of 3: Advanced selection, two share Saves, Auto Load, recovery, and recovered Save produced the expected 25 bytes.

The text output hash in all three text cases was `5e1ac8f4ef2afd137ab9a35eb94f9aabe8ef9f12b10797468302b622696cad25`. The exact verification records are under `target/desktop-manual-checks/attempts/9db3d4a6d237-3e60aecadff4-38ffd5ec7c0f/`. The first Words verifier looked in an empty attempt-output directory; the owner then identified the files in Downloads. That retained missing-location record is not a product failure.

The owner also reported that startup showed Split and Combine, canceled recovered Save preserved the result and Save action, canceled Recovery-share Load preserved both shares and the binary result, and Start over cleared both fields and the result and disabled Combine. These are UI attestations, without independent filesystem-side-effect certification. The initial Combine view had a vertical scrollbar at the starting window height; it disappeared when the window was made slightly taller. This observation applies to that checkpoint.

Base58Check, BIP-39, protected binary, Copy-specific clipboard behavior, broader combinations, maximum and lifecycle cases, storage and network behavior, clean-host and offline use, minimum macOS, Gatekeeper, licenses, and replacement remain untested in this manual campaign. Historical issue 147 development evidence is separate. Qt 6.11, printing, and VM work remain deferred, and `distribution_ready` remains false.

## Local Apple-silicon bundle material

On an Apple-silicon development host with the existing pinned project tools and Qt installation, run:

```bash
mise run desktop:package:local
```

The task first recreates marker-owned CMake, Cargo, and generated-CXX directories, then builds `target/desktop-package/Safeparts.app` from the clean checkout. This prevents stale objects or bridge output from an earlier checkout from entering the bundle. It deploys the selected Qt runtime closure, normalizes every non-system load to an explicit loader-relative in-bundle path, ad-hoc signs it, and checks every Mach-O architecture, dependency, runpath, and deployment target. It rejects unresolved or escaping paths (including symlink escapes), Homebrew/build-tree runtime paths, and network-capable Qt components, then writes `manifest.json` and `SHA256SUMS`. The manifest binds the clean source commit to the fresh CMake cache and installed executable hashes and records tool versions, deployment targets, dependencies, plugins, and file hashes. Package commands only replace marker-owned staging directories under this repository's `target/`; they refuse other or unowned paths.

After packaging, capture bounded relocation evidence:

```bash
mise run desktop:package:smoke
```

This command requires the manifest's file and symlink set, types, hashes, and targets to match both the source bundle and relocated copy before and after execution. It refuses overlapping or unowned evidence paths, clears inherited Qt and dyld overrides for the child, and records loaded images using path-component containment. It requires the bundled Cocoa and macOS style plugins and Qt frameworks, rejects external Homebrew or Qt loads, samples idle RSS, and attempts one non-privileged private-footprint observation and one process-attributed `nettop` observation. Cleanup tracks the exact new process group even if its leader exits: TERM-resistant members are killed, recorded, and treated as a failed run, and group disappearance must be verified. Results are under `target/desktop-package-smoke/`. These are short development-host launch and idle observations. They are not clean-host or offline evidence, peak-memory qualification, full lifecycle coverage, or proof of network silence.

With owner-granted macOS Accessibility access for the repository helper, run `mise run desktop:package:workflows` to exercise representative synthetic operations through the relocated production app. The harness targets only the exact app PID, verifies package identity, deep strict signing, and bundled image loading, and uses bounded waits and process-group cleanup. Before any clipboard read, it writes and verifies a distinct synthetic sentinel; each Copy must then produce an exact-byte transition. The harness waits for exact synthetic share text in the editors and an enabled Combine action. The protected case observes the specific content-free failure status and resolved busy state before retrying. Dialog cancellation requires observed appearance, disappearance, preserved nonempty input state, and a responsive control. Each run writes a unique source- and manifest-bound attempt under `target/desktop-package-workflows/attempts/`; a failed attempt cannot replace earlier material. The runner canonicalizes the prospective root, rejects symlinks in every existing managed path component, and keeps all writes under the resolved repository `target/`. After every post-run check passes, it publishes `latest-success.json` with an attempt-unique, flushed and fsynced temporary file; concurrent successful publishers are last-replace-wins, not timestamp ordered. The harness contains Words-format protected and unprotected binary paths for native Open, two exact Recovery-share Saves, canceled Save with retry, multi-file Load, and exact recovered Save. Those file paths still require a durable matching live pass: Save-name entry now fails closed unless the native dialog exposes one semantic Save As field. Base64url, Base58Check, and BIP-39 packaged selection also remain pending and are not inferred from development-linked CTest.

For the exact deployed-closure license inventory, offline cached-input command, and replacement limitations, see [Local macOS bundle license material](desktop-macos-license-material.md).

Local staging is separate from the [published ZIP](surfaces/release.md#mac-desktop-release). It lacks notarization and clean-host, offline, minimum-version and Gatekeeper checks. Its deployment target is a build setting, not a support guarantee. The bundle includes the Safeparts MIT notice, but Qt LGPL/third-party notices, durable corresponding source and build configuration, and a reviewed replacement/relinking procedure remain explicit blockers in the manifest. Do not distribute this material until those obligations and the final signing/channel policy are resolved.

## Clipboard acquisition exception

For the macOS beta, the owner explicitly approved keeping Paste in [issue 153 comment 5835114298](https://github.com/connectedloops/safeparts/issues/153#issuecomment-5835114298). This is a narrow exception for the OS-owned first acquisition only. The development-host adapter calls `-[NSPasteboard dataForType:]`, which returns a complete `NSData`; AppKit provides no supported byte-length query, ranged read, or stream for a string pasteboard item. The app therefore cannot cap that initial materialization.

After acquisition, every editor Paste route uses the native adapter before admission: keyboard, the custom context menu, the editor's public Paste slot, and inherited Qt MIME insertion. The adapter rejects more than 16 MiB of raw UTF-8 or invalid UTF-8, and the editor then applies its unchanged resulting-size policy transactionally. Secret and passphrase fields accept up to 1 MiB each. A Recovery batch accepts up to 16 MiB. Pasting into Secret or Recovery share fields converts CRLF and lone CR to LF. Passphrases retain their exact bytes, and loaded Recovery share files keep their line endings and framing. The exception does not apply to file bounds, retained-input and presentation limits, KDF limits, authoritative Copy/Save bytes, lifecycle clearing, or zeroization. It does not establish a pre-acquisition memory bound.

## Automated issue 147 evidence

Use the named fresh-process runner when you need to reproduce a capacity case:

```bash
CAPACITY_CASE=maximum-retained mise run desktop:evidence:capacity
```

The final issue 147 source is `294e955cf78835cd291d07c2f6d972cf5e6d512d`. The runner resolves and hashes the exact native test executable, uses direct-process `/usr/bin/time -l` metrics as independent gates, and requires both maximum resident set size and peak private footprint to stay below 1 GiB. Periodic samples are supporting time-series evidence, not the peak gate.

The exact-retention case admits 160 MiB of Recovery share input, including padding whitespace, from 16 distinct Base64url shares. It recovers the exact 1 MiB synthetic Secret with SHA-256 `3f8a853cfd1416af3ab78fd914f7574dd86045f3f132294cf9ba47717130d3a8`, rejects 160 MiB plus one byte, and preserves the accepted operation after rejection. Across three repeated direct-process runs, the highest RSS was 459,603,968 bytes and the highest private footprint was 398,214,976 bytes.

The maximum-policy lifecycle test uses the accepted Argon2 endpoint: 262,144 KiB, time cost 10, and parallelism 4. In-flight edit, Start over, mode change, and close reject stale results without clipboard or file effects. The final close runs observed the actual worker recovery call start before close and finish before destruction returned. Their largest heartbeat gap was 67 ms, close took at most 41 ms, and the blocking destructor took at most 1,239 ms. This documents the current non-cancelling shutdown behavior rather than promising cancellation.

The named matrix covers maximum valid and Recovery workloads, maximum Words presentation, maximum accessibility handoff, maximum-policy recovery, the maximum Base58Check codec, and isolated maximum Base64url, Base58Check, Words, and BIP-39 cases. Qt tests inject one-shot failures at file acquisition, editor conversion, Recovery transport, generated and recovered presentation, accessibility text conversion, and clipboard handoff. Each denial is content-free and retryable. The generated real-browser WASM suite also passes all nine tests with matching ChromeDriver `153.0.8010.52`, including the 1 MiB Base58Check case.

Ignored development-host evidence is under `target/desktop-evidence/issue-147/`. The production/browser capacity manifest is `d82ee1a8d1227ffa52760a869fbcb2f9a93d38fc6fcc46cd74ad959cc43bf907`; the final accessibility-event manifest is `6be169c866d44b2d079ea4c203a27027dbfa194a048e46a676a76b49e82f18c8`; and the two final correction manifests are `0c36e5687a29a8c6fcced5318fc791feecb3cd8fb57673a80306b32f4c7e8221` and `5a70633950cd28692a52541cdca4b2096c51e6d253a30970c281cdebe064e0dd`. See `target/desktop-evidence/issue-147/final-slices-correction/` and `target/desktop-evidence/issue-147/final-review-correction/` for the repeated runs and timeout-cleanup proof.

This is macOS development-host evidence for the Qt app. It does not qualify Windows, Linux, Qt 6.11 packaging, signing, or release artifacts. AppKit still materializes a complete `NSData` before the app can enforce the clipboard limit.

## Automated issue 143 evidence

The issue 143 file-workflow implementation and host-evidence test baseline are pinned at `bf6536fd20599afcb17563fc471221922a65afbb`. At that commit, `mise run desktop:test` passed all three CTest targets. The complete Qt suite passed 35 phases, the file-I/O suite passed 8 phases, and generated CXX reported binary, empty, and byte-form coverage. Debug and release desktop operation suites each passed 25 tests. Core interoperability passed 4 tests, CLI passed 16 end-to-end tests, TUI passed 48 tests, and generated real WASM passed 8 tests in headless Chrome. All 21 binary fixture hashes matched. `mise run verify`, warnings-denied Clippy, formatting, the generated-CXX guard, RustSec audit, and DX verification passed. The fail-closed dependency scan remains nonzero only for the existing `sharp@0.34.5` findings in `web/bun.lock`; no exception or suppression was added.

Two later commits changed only the Split-form presentation and its focused Qt assertions. Commit `128061e2c0fbdc54c5d86ce271eb49c6569caed6` adjusted the threshold and share-count geometry and introduced a custom disclosure. Commit `de04becfcffe249136aef17cb4eeae2984100191` changed the disclosure painting and renamed it to Advanced. The complete desktop suite and `mise run verify` passed at each commit. The owner accepted the final `de04becfcffe249136aef17cb4eeae2984100191` candidate, whose executable has SHA-256 `8cfb60786399955f3ad9d1b94f4f6c909c30448a502d33fc045e8903747e8004`. The host observations below were not recaptured after `bf6536fd20599afcb17563fc471221922a65afbb`, and they do not qualify the final appearance on another platform or Qt version.

## Development-host evidence

Fresh issue 143 observations were captured at `bf6536fd20599afcb17563fc471221922a65afbb` on Apple-silicon macOS 15.5 (24F74), using Qt 6.9.1, CMake 4.0.1, Apple Clang 17, and Rust/Cargo 1.93.0. The evidence is under `target/desktop-evidence/issue-143/`. `SHA256SUMS.final` pins 35 artifacts and has SHA-256 `bb4451190e7289aaf3bbdc354bd62ef646f39d590ac5bceb6d4948ea45645ddd`.

- `actions.stdout` records 35 passing Qt phases with no failures or skips. The focused `file_workflow_storage_trace` run passed all 3 phases and exited 0.
- `network.csv` contains five one-second `nettop` samples filtered to the `desktop-actions` PID. Each sample contains only the CSV header, with no target TCP/UDP row or byte count. This sampling does not cover activity between samples, outside the capture interval, from independent OS services, or on another host.
- `loader.stderr`, `loader-summary.txt`, and `otool.txt` record the focused action's loaded images and direct dependency closure. The process loaded libraries with network, configuration, DBus, curl, TLS, and crypto capabilities. Their presence does not show that the process used those capabilities or initiated network activity.
- `/usr/bin/time -l` measured the standard maximum-valid action at a 135,253,184-byte peak memory footprint and a 301,924,352-byte maximum resident-set metric. The maximum Words action measured a 335,188,544-byte peak memory footprint and a 1,147,109,376-byte maximum resident-set metric. These issue 143 measurements are historical: the Words case exceeded the later issue 147 gate before batching and virtualized presentation were implemented. The corrected issue 147 fresh-process results are recorded above. None of these macOS observations is a cross-platform bound.
- The owner-approved `fs_usage` capture produced a 4,475,612-byte mixed-process trace with SHA-256 `d794da1c74cce1d534fb008de9c4069c0a0ba7e3b34fdc21687cf4327b231c45`. Filtering on the complete displayed `desktop-actions.` process/thread identity selected 4,651 rows, 1,199,958 bytes, with SHA-256 `7f3b3d3f2a623b822b5580555799d7d25a4a7afa2169d883eda95b452a0d92cc`.
- The selected rows show direct writes of 376 and 383 bytes to the two selected share files and 12 bytes to the selected recovered file. The cancelled Save opened no destination. The deliberately failed directory destination produced an open error and no data write. No staging path, rename, or unexpected app-attributed persistence appeared.
- The trace contains 25 descriptor-only writes. Associations to the selected files rely on adjacent trace rows and the focused test procedure; the analysis does not infer unknown descriptor paths. Synthetic source creation, evidence stdout redirection, and `QTemporaryDir` setup and cleanup are test-harness activity. One 219-byte local `AF_UNIX` syslog datagram was observed; it is not TCP or UDP evidence.

`fs_usage` is observational. The raw trace includes other processes, while the findings above apply only to selected `desktop-actions` rows and the capture interval. They do not certify another host, runtime, OS, future build, forced termination, or every descriptor path. These checks used Qt 6.9.1. They do not qualify Qt 6.11 or Windows/Linux packages.

The older issue 142 artifacts remain under `target/desktop-evidence/` at source commit `4c64d45914243bf8fd75e356d559a898a6a9ed0c`. They are historical evidence only and do not certify the issue 143 executable.

## TDD trace

- Red: `mise exec -- cargo test -p safeparts_core --test desktop_admission` failed because `inspect_share_set` did not exist (`/tmp/desktop140-core-red.log`). Green: the same test passed after core-owned inspection and version-preserving parsing were added.
- Red: `mise exec -- cargo test -p safeparts_desktop_bridge --test operation` failed because the operation module did not exist (`/tmp/desktop140-bridge-red.log`). Green: public-interface tests now pass for exact Unicode, admission/memory envelopes, trailing content, mixed sets, unsupported encoding, and unsupported V1 input.
- Red: strict CMake compilation first exposed mixed Qt 6.8/6.9 headers, then the Qt suite exposed an incorrect second create action. Green: CMake now binds headers to the selected Qt package and `ctest --test-dir target/desktop-build --output-on-failure` passes both generated-CXX and Qt action suites.
- Red: the Qt action suite preserved CR and did not cover modified-key text, replacement-only IME edits, or editor paste/cut model parity. Green: text admission uses LF and all covered mutation paths keep displayed text and authoritative bytes equal.
- Red: the created-share state replaced and cleared the source form, lacked row separators, and inherited malformed global button styling. Green: the compact native layout retains source text, separates on-demand share rows, and invalidates the generated state after edits.
- Red: the native labels diverged from the web UI, recovery accepted only opaque clipboard batches, copy controls used text, and the selector painted a focus border. Green: Split/Combine terminology, icon-only copy controls, bounded editable Recovery share fields, atomic worker replacement, and borderless keyboard switching pass Qt action tests.
- Red: Split results showed only `Recovery share N` placeholders. Green: actual encoded text is generated sequentially on the worker when the set fits the presentation budget. Larger valid sets remain exportable one authoritative share at a time; the latest copied share uses a virtualized exact selectable view, and every view clears on edits or stale completion.
- Red: the bridge hard-coded V2 Words and discarded wire versions for other decoders. Green: one core-owned strict parser retains V1/V2 versions across all four encodings; generated CXX and Qt tests cover Auto/manual inspection, stable generated output, protected-share recognition, and threshold-driven fields.
- Red: cross-tool coverage sampled two CLI directions and Auto reported a mixed-format batch in one editor as malformed. Green: pinned synthetic fixtures prove both directions between desktop and core library, CLI, TUI, and the generated real browser-WASM boundary for all four encodings, without claiming protected web UI behavior, while core-owned detection returns the mixed-format status before recovery.
- Red: asynchronous format inspection could apply the current empty-field state to an older request, while the copy test helper could accept stale clipboard text. Green: empty-field precedence is snapshotted by inspection generation, and repeated normal/loader-traced Qt loops wait for the requested authoritative share.
- Red (#142): the desktop recognized protected shares but had no exact passphrase entry or protected Split/Combine action path. Green: default-off creation and masked recovery preserve exact UTF-8 passphrase bytes, use core-owned protection, and pass released-fixture plus bidirectional all-encoding interoperability checks.
- Red (#142): passphrase edits and a failed retry could leave an older protected result eligible for display, and queued sensitive buffers needed a receiver-destruction check. Green: generation invalidation clears stale output, failed retries clear previously recovered text, lifecycle actions clear passphrase state, and the final queued-buffer owner wipes its allocation even when the receiver is destroyed.
- Red (#143): creation required UTF-8, successful empty recovery was indistinguishable from absent output, and Qt could not save authoritative bytes. Green: byte-oriented creation, explicit recovered presence, generated-CXX checks, and Qt file actions cover protected and unprotected binary files, valid empty recovery, and exact Save.
- Red (#143): file reads and direct writes lacked deterministic growth, short-write, cancellation, and stale-export checks. Green: the injected file adapter and named Qt actions cover actual-read overflow, every direct-write failure class, transactional import, stable repeated exports, and generation rejection before filesystem side effects.
- Red (#143): desktop binary interoperability stopped at local round trips. Green: a hash-pinned corpus records binary output from desktop, CLI, TUI, and generated real WASM in all four encodings; public boundary tests recover exact bytes in both directions where applicable.

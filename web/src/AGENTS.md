# AGENTS.md — Web Source

## Purpose

Owns the Vite + React browser application source and generated WASM package boundary.

## Ownership

- `App.tsx`, `main.tsx`: app shell and startup.
- `components/`: split/combine UI, shared controls, and visual components.
- `hooks/`, `context/`, `lib/`: browser UI support code.
- `i18n.ts`: English/Arabic UI strings and direction handling.
- `styles.css`, `assets/`: web styling and assets.
- `wasm.ts`: generated WASM package loader.
- `wasm_pkg/`: generated output from `bun run build:wasm`.

## Local Contracts

- Keep both input forms free of static subtitles. Use a visible Secret label with examples in the placeholder, a brief no-reset reminder beside passphrase confirmation, and the same compact inline Share format radios in both forms. Preserve conditional feedback and the custody warning on generated shares.
- Split and Combine use the same primary button layout on a separate row. Use full width on mobile and compact, end-aligned buttons from `sm` up, mirrored in RTL. Split always sits below Advanced.
- Split shows Secret, Threshold and Share count before the initially closed, borderless native Advanced disclosure. Keep its leading chevron beside the label, mirrored in RTL.
- Advanced contains optional passphrase/confirmation and Words/Letters controls. Closing it retains settings and results. An empty confirmation stays neutral. Show a mismatch beneath a nonempty confirmation after editing ends, not while typing. Reject line breaks immediately. Missing or mismatched confirmation blocks protected Split even when Advanced is closed.
- Split rejects CR/LF from native and button paste in either passphrase field. Rejection invalidates shares and blocks both submit paths until correction or explicit clearing; it is not an empty passphrase. Combine preserves pasted CR/LF for existing shares, announces their presence, and shows a read-only escaped representation until cleared. Never pass the display escapes to WASM.
- Split/combine stays local to the browser through WASM.
- Do not hand-edit `wasm_pkg/` unless the task explicitly targets generated artifacts.
- Keep the app dark from initial paint and the standalone launch screen through both workflows, regardless of system preference. Use the Tailwind canvas and navy surfaces, ink and muted text, and mint for actions and focus. The app and help headers share `assets/logo-header.svg`. Keep empty forms quiet and disabled. Pair amber invalid borders with one brief localized inline alert and accessible descriptions, not banners or repeated field messages.
- Preserve accessibility, keyboard behavior, live-region feedback, and RTL support when changing UI.
- Render each Recovery share and recovered Secret as one immediately complete, selectable text value with preserved Unicode and whitespace. Keep `EncryptedText` for decorative branding, outside security-bearing output.
- Copy buttons use result state, not presentation text. The Combine shortcut activates its `CopyButton` through `data-shortcut="copy-result"`; Split copies one Recovery share at a time and has no global copy action.
- Keep result text readable to assistive technology outside live regions; success announcements contain only status or Recovery share counts.
- Generated Recovery shares are valid only while the Secret, Threshold, Share count, Share encoding, and Passphrase protection match the completed Split operation; input changes must also reject late results.
- Display and copy recovered output only when it is valid UTF-8, and invalidate it whenever Recovery shares, Share encoding, or Passphrase protection changes.
- Keep changelog discovery unobtrusive in the footer. Use the existing help base/locale and a separate tab with opener isolation so in-progress input stays in place.
- Secret, Recovery-share (including dynamically added fields), and passphrase inputs explicitly disable spellchecking, autocorrection, and autocapitalization in both languages. Preserve entered text; browser settings are a mitigation, not a guarantee against extensions, provider features, or clipboard exposure.
- Recovery guidance uses validated WASM error codes and safe counts, never English prose matching or raw exception display/logging. Legacy string errors and unknown failures use a localized fallback. Translate current feedback at render time. For insufficient shares, highlight only the needed empty fields and give one count beside Add share even when all fields are filled. Put a missing passphrase alert at its input. Clear stale errors and highlights on edits.
- Combine stacks full-width Recovery shares above the optional passphrase at every width. Place Share format beside the heading when space permits.
- Each Recovery-share textarea is named by its localized visible field number; numbering follows current field order after add/remove. Keep share text LTR, mirror the placeholder and controls in Arabic, and separate Remove’s 28px hover surface from its 44px target.
- Show Paste on empty shares when secure clipboard reads are available. Read only on activation, ignore late reads after filling or removing the field, and focus it for manual paste on failure. Show Clear on filled shares.
- Recovery of non-UTF-8 output directs users to CLI file output in both languages.
- Editing Share count never changes the Threshold. Preserve drafts and invalidate results on every edit. Until both counts are integers satisfying `2 ≤ k ≤ n ≤ 255`, show localized feedback and block Split by button and shortcut.
- Coarse-pointer Threshold and Share count focus selects the current value after dispatch only while the original input remains connected and focused; fine-pointer caret behavior stays native.

## Work Guidance

- Follow `docs/agents/conventions.md` and `docs/dev/surfaces/web.md`.
- Keep WASM boundary types explicit and avoid `any` in new TypeScript code.
- Use project browser automation for manual smoke checks unless Playwright is explicitly requested.

## Verification

- `cd web && bun run build:wasm`
- `cd web && bun run typecheck`
- `cd web && bun run build`
- Browser smoke: use the [development-server recipe](../../docs/dev/verification.md#development-server-automated-suite) with `test:e2e:smoke`.

## Child DOX Index

- No child AGENTS.md files yet.

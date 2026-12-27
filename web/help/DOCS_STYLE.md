# Safeparts docs style

This maintainer-facing guide keeps the help site clear, current, and non-redundant.

## Voice

- Assume a competent reader. Start with the task, the decision or the error they see. Skip pep talks, quizzes and reminders about obvious steps.
- Explain a consequence where it affects a choice. For example, switching tabs clears split results, so the practice steps say when to save the shares.
- Keep precautions beside the relevant action. Link to the complete procedure for details. Avoid repeated disclaimers and routine warnings.
- Use the actual control labels and describe the expected result. Keep English and Arabic equally direct.

## Page quality bar

Each page must answer:

- Who is this for?
- What task or decision does it support?
- What belongs only on this page?
- What should link elsewhere instead of being repeated?
- What should the reader do next?

If a page cannot answer those questions, merge it, cut it, or narrow it.

## Non-redundancy

- One canonical home for each concept. The full root and bilingual changelogs intentionally duplicate generated history; `scripts/dev/changelog.py` owns their content.
- Repeat only the local action, not the whole explanation.
- Use links for background instead of restating previous pages.
- Do not keep a section because an older version had it.

Canonical homes:

- Recovery from existing shares: `recover.mdx`. Practice with sample data: `getting-started.mdx`. Background: `project.mdx`.
- Security rules: `security.mdx`.
- Encodings: `encodings.mdx`.
- CLI syntax: `cli.mdx`.
- Operations process: `it-devops-guide/**`.
- Cryptographic detail: `technical-design.mdx`.
- Rust API: `developer-guide/**`.

## Components

Use components when they improve scanning:

- Use a short link list for related tasks and a table to compare the same properties across choices. Skip cards that repeat a heading and its link.
- `<Steps>` for ordered procedures.
- In technical diagrams, use selectable labels in each language. Let related figures stack on narrow screens and keep the steps in reading order in both English and Arabic.
- Callouts only for sharp hazards that deserve interruption, such as break-glass rotation. Prefer normal prose for routine handling guidance.

Avoid decorative components and long procedural bullet lists.

## Threshold language

- Lead with operational wording: "2 of 3", "3 of 5", "required shares", and "total shares".
- Introduce <var>k</var> and <var>n</var> only after the reader has a concrete example.
- Use variables freely in technical design, API, and command references where they match code or flags.
- On client-facing pages, explain what the number choice means for people: who can recover, who can be unavailable, and what gets lost if shares disappear.

## Prose capitalization

Lowercase common concepts in running prose: secret, recovery share, threshold, share encoding, and passphrase protection. Preserve exact UI labels, named types, identifiers, and historical commit subjects. Use the same domain term consistently rather than cycling through synonyms.

## Inline tokens

- Variables: `<var>` for <var>k</var> and <var>n</var> after notation is introduced.
- Keys: `<kbd>`.
- UI and status strings: `<samp>`.
- Small labels: `<span class="token">...</span>`.
- Use `dir="ltr"` around whole expressions and shortcut combinations in Arabic pages, not just a variable or key. The theme isolates inline code as LTR for flags and API signatures; fenced command bytes remain unchanged.
- Use inline code only for code, commands, file paths, APIs, and package names.

## Links

Keep help links in the current tab. External HTTP(S) links open in a new tab without added icons or text. Use ordinary Markdown links in articles. In components, set `target="_blank"` and `rel="noopener noreferrer"` directly.

Links to the app also open in a new tab with the same protections. For these links only, show a short label and one decorative external-link icon. Put the new-tab notice only in the English or Arabic accessible name. Omit it from tooltips.

## Bilingual parity

- Keep a 1:1 file map: `docs/<slug>.mdx` and `docs/ar/<slug>.mdx`; generated changelogs use matching `.md` files.
- Keep section intent aligned. Arabic is not a summary of English.
- Keep navigation locale-relative.
- Preserve RTL quality and add `dir="ltr"` where needed.

## Safety examples

- Use synthetic secrets only.
- Do not include real share packets, real keys, real passphrases, or production-like credentials.
- Do not show workflows that place enough shares and the passphrase in one uncontrolled location without a warning.

# AGENTS.md — Web Tests

## Purpose

Owns browser smoke, end-to-end, docs route, and accessibility tests for the supported web app and help site, plus dormant desktop test reference source.

## Ownership

- `*.spec.ts`: Playwright and axe coverage used by CI. `desktop-*.spec.ts` is dormant reference source excluded by the standard Playwright config.
- `docs.smoke.spec.ts` and `docs.a11y.spec.ts`: bilingual help route/accessibility coverage, including generated changelog navigation, literal history text, LTR isolation, same-tab help navigation, isolated external links, and localized opener-isolated app links.
- `container-smoke.sh`: clean image build and offline runtime HTTP checks used by CI.
- `a11y-utils.ts`: shared accessibility and UI readiness helpers. Wait for the visible Split tab, not a development-only import or lazy WASM initialization.
- `tsconfig.json`: test TypeScript settings.

## Local Contracts

- Agents may run checked-in Playwright smoke and CI suites locally without prompting under the [root browser policy](../../AGENTS.md#checks-mirrors-ci). Manual smoke checks use isolated local Stagehand (`browse env local`) unless the user explicitly requests ad hoc Playwright.
- Use synthetic fixtures and a mock or browser-isolated clipboard. Never access the system clipboard.
- Sensitive-input coverage inspects live effective spellchecking and writing-assistance attributes in English and Arabic, including added Recovery-share fields, and checks exact input/paste content and Share encoding detection with synthetic data.
- `recovery-errors.e2e.spec.ts` checks Combine’s localized format choices, full-width single-column Recovery shares at desktop and narrow widths, and accessible numbering after adding and removing fields. Check Remove’s hover surface separately from its hit target, and exercise mirrored Paste/Clear controls without pre-granted clipboard access. Cover one localized missing-share hint with and without empty fields, selective highlighting, passphrase descriptions, language changes, and clearing errors on edits.
- `passphrase-line-breaks.e2e.spec.ts` uses a mock clipboard and native paste events with real WASM, zero retries, and both languages. Cover rejection in both Split fields, shortcut gating, output invalidation, and exact recovery of legacy multiline passphrases through Combine.
- Active suites require only web/help servers. Retained desktop tests are not smoke/full verification or web parity requirements.
- `docs.a11y.spec.ts` maps root and nested index pages to their directory URLs and requires HTTP 200 before checking each help page. Include both recovery guides in localized app-link checks.
- The 320px Arabic search layout check needs the built Pagefind UI. It runs with `PLAYWRIGHT_BASE_URL` pointing to the static site and skips the default Astro dev server.
- `retirement.e2e.spec.ts` covers bilingual Windows and Mac download discovery, shared release links, checksum guidance, Qt controls and the save-before-switching warning, CLI/TUI downloads, and recovery from retired apps.
- `split-parameters.e2e.spec.ts` exercises count validation through the generated JavaScript binding, including values that would wrap or truncate in a byte parameter. Keep retries off for this suite and `split-touch-focus.e2e.spec.ts` in CI.
- Generated WASM module mocks must match both `/src/wasm_pkg/safeparts_wasm.js` in dev and `/assets/safeparts_wasm-<hash>.js` in built artifacts, allow query strings, and assert interception. Match the public module URL without hardcoding hashes or minifier internals.
- Accessibility tests should fail on serious, critical, and total axe violations unless a task explicitly changes the policy.

## Work Guidance

- Follow `docs/dev/surfaces/web.md` and `docs/agents/conventions.md`.
- Prefer stable role/label selectors over brittle DOM snapshots.
- Add tests for stable workflows, not temporary UI experiments.
- Verify output with browser Selection and isolated clipboard writes, not hidden DOM copies. `readable-output.e2e.spec.ts` covers exact selection, state-backed copy, Unicode/whitespace, English/Arabic, motion preferences, and bounded DOM size for a synthetic 4 KiB Secret.
- Split tests open the single Advanced disclosure through its summary before interacting with hidden controls. `split-result-lifetime.e2e.spec.ts` covers visible basic count inputs and their result invalidation while Advanced is closed, initial closure, keyboard opening, retained hidden settings, bilingual Secret placeholders and compact format labels, the conditional passphrase notice, quiet confirmation while typing, inline feedback for nonempty mismatches on blur, disabled Split while a mismatch is hidden, and output preservation across disclosure toggles.
- `split-touch-focus.e2e.spec.ts` covers count editing on both pointer types. Wait for deferred touch focus, then type one digit at a time; bulk replacement alone masks intermediate threshold changes. Check generated `k` and `n` with real WASM `inspect_share`, invalid drafts, shortcut gating, steppers, result invalidation, focus safety, and both languages.

## Verification

- `cd web && bun run test:e2e:smoke`
- `cd web && bun run test:e2e:full`
- `cd web && bun run test:container`
- `cd web && bun run typecheck`

## Child DOX Index

- No child AGENTS.md files yet.

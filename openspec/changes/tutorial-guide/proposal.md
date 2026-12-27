## Why

The current help docs include `use-cases.mdx`, but it is short and reference-like. Users need a tutorial-style guide that explains the value of Safeparts, helps them choose between the Web UI and the CLI, and provides many concrete examples for both individuals and teams.

## What Changes

- Replace the current Use Cases page with a tutorial-style "Getting Started" guide focused on value, use cases, and safe operational patterns
- Provide the guide in both English and Arabic (maintaining parity across languages)
- Explain when to use the Web UI or the CLI based on the task and the user's experience
- Expand examples to cover personal, family, small team, and enterprise scenarios
- Update navigation so the new guide is discoverable from the docs homepage and sidebar

## Capabilities

### New Capabilities
- `help-getting-started-guide`: A bilingual (English/Arabic) tutorial-style guide that teaches k-of-n sharing through examples and directs users to the Web UI or CLI

### Modified Capabilities
- (none)

## Impact

- `web/help/src/content/docs/` (new/updated content and nav)
- `web/help/src/content/docs/ar/` (Arabic version kept in sync)
- `web/help/astro.config.mjs` (sidebar)
- `web/help/src/content/docs/index.mdx` (homepage card/link)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="../../web/src/assets/lockup-white.svg" />
  <img src="../../web/src/assets/lockup.svg" width="144" height="34" alt="" />
</picture>

# Developer scripts

Run these from the repository root.

```bash
python3 scripts/dev/doctor.py
python3 scripts/dev/verify_dx.py
python3 scripts/dev/test_retirement.py
python3 scripts/dev/test_rust_coverage.py
python3 scripts/dev/rust_coverage.py
python3 scripts/dev/test_rustsec_audit.py
python3 scripts/dev/rustsec_audit.py
python3 scripts/dev/test_workflow_policy.py
python3 scripts/dev/workflow_policy.py
```

The saved-backup documentation rehearsal executes the English and Arabic Bash examples against a built CLI. It uses synthetic data only and checks both verification outcomes, correction, and cleanup:

```bash
cargo build -p safeparts
PATH="${CARGO_TARGET_DIR:-$PWD/target}/debug:$PATH" python3 scripts/dev/test_backup_rehearsal.py
```

Mise shortcuts:

```bash
mise run doctor
mise run dx:verify
mise run coverage
mise run audit
mise run security:scan
mise run workflow:check
```

## Dependency reports

`mise run security:scan` checks the explicit supported Cargo, web and help graphs with development dependencies included. It writes JSON and a summary under `target/security/supported/`. See [dependency scans](../../docs/dev/dependency-scans.md) for prerequisites, freshness, exit codes and the separate retired-source inventory command. Run `python3 scripts/dev/test_dependency_scan.py` for offline orchestration fixtures. The RustSec audit remains independent.

## Changelog snapshots

Run `mise run changelog:generate` to refresh the full root `CHANGELOG.md` and the English and Arabic help changelogs. You need Git, Python 3, and authenticated GitHub CLI (`gh`) with permission to read public releases. The command fetches complete `origin/main` history and tags, captures all release API pages under `target/changelog/`, and writes only the three snapshots. Review and commit them together.

For repeatable generation without network access, supply a saved API response:

```bash
python3 scripts/dev/changelog.py --main-ref main --releases-json /path/to/releases.json
python3 scripts/dev/test_changelog.py
python3 scripts/dev/test_changelog_workflow.py
```

The JSON can be a release array or the page arrays from `gh api --paginate --slurp`. Use `--main-ref origin/main` for the remote-tracking branch. The generator rejects missing main, shallow history, and missing published-release tags; fetch complete history rather than substituting a feature branch. Normal help, offline, source-archive, and Docker builds use the committed pages and need neither Git nor GitHub access.

The generator skips drafts and unpublished releases. It lists releases by publication date, newest first, and breaks ties by tag name. It escapes release names and original commit subjects for Markdown and HTML.

- **Desktop releases** use `desktop-vMAJOR.MINOR.PATCH` on a commit reachable from main. Publish these as regular GitHub releases. They get a separate list of dated links.
- **Desktop prereleases** require the GitHub prerelease flag and a tag matching `desktop-vMAJOR.MINOR.PATCH-beta.N` or the historical Mac-only `desktop-macos-vMAJOR.MINOR.PATCH-beta.N`. Only these betas can appear after a rebase leaves the tagged commit outside main. Its Git tree must exactly match one on main.
- **Main history** excludes both desktop lists when assigning commits. All other releases need a tag on a commit reachable from main. Each commit appears once, under the earliest eligible release that contains it or under Unreleased if none does.

`.github/workflows/changelog.yml` regenerates on main pushes, successful trusted `release` workflow completion, and scheduled/manual repair. It excludes only commits with the exact subject `chore(changelog): update generated history` whose changes are limited to the three generated paths. A concurrent main update rejects the non-force push; the next run regenerates from current main. After a successful generated push it dispatches `web-ci.yml` on main, which builds, tests, and deploys its existing verified artifact. Scheduled/manual repair checks the Web runs for the current main commit: it dispatches when the handoff is missing or unsuccessful, waits when that exact commit is already running, and skips when both deployment jobs completed successfully. Only push or manual Web runs on main can deploy. The writer is restricted to `connectedloops/safeparts`; it never grants a job token to a fork or PR job.

The writer requests `contents: write` to commit snapshots and `actions: write` to inspect and dispatch the Web workflow, using `GITHUB_TOKEN` rather than a new secret. Repository policy must allow those permissions and bot pushes to main. If branch protection rejects the push, the workflow fails without bypassing it. A scheduled or manual changelog run still retries generation and dispatch when the current main commit lacks a healthy Web handoff.

## Diagnostics and verification

The diagnostic scripts are read-only. The coverage runner writes LCOV, JSON, and HTML reports under `target/coverage/` and fails when a production-code floor is missed. The RustSec runner checks `Cargo.lock` against `rustsec-policy.toml` and rejects unreviewed or expired exceptions. The workflow policy check rejects mutable release actions, moving toolchains and runners, retired workloads and installers, and write permissions outside the publication job. The merge-gate check evaluates changed paths against public check-run results so required PR protection can use the stable `verification gate` check instead of path-filtered workflow jobs. `mise run workflow:check` also tests supported workspace/task/CI boundaries, coverage filtering, RustSec classification, merge-gate outcomes, release version inputs, CLI archive contents, checksum safety, active workflow linting, and Docker Cargo inputs without requiring a Docker daemon.

Default verification covers core, CLI, WASM, web, help and the Rust desktop bridge. Run [Qt app tests](../../docs/dev/verification.md#mac-desktop-release) on an Apple silicon Mac and [Windows checks](../../docs/dev/desktop-windows.md) on Windows. The former desktop parity checker remains as dormant reference only; retired clients need not mirror supported features. The coverage gate enforces overall, core and CLI floors. It reports WASM coverage without a separate floor.

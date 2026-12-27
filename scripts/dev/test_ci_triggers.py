from __future__ import annotations

import tomllib
import unittest
from pathlib import Path

from merge_gate import RUST_PATHS

REPO_ROOT = Path(__file__).resolve().parents[2]
WORKFLOWS = REPO_ROOT / ".github" / "workflows"


class CiTriggerPolicyTests(unittest.TestCase):
    def workflow_text(self, name: str) -> str:
        return (WORKFLOWS / name).read_text(encoding="utf-8")

    def safety_task(self) -> str:
        tasks = tomllib.loads((REPO_ROOT / "mise.toml").read_text(encoding="utf-8"))["tasks"]
        return tasks["verify:safety"]["run"]

    def assert_push_limited_to_main(self, text: str) -> None:
        self.assertIn("  push:\n    branches: [main]\n    paths:\n", text)

    def assert_pr_keeps_path_filtering(self, text: str) -> None:
        self.assertIn("  pull_request:\n    paths:\n", text)
        self.assertNotIn("  pull_request:\n    branches:", text)

    def assert_paths_include(self, text: str, paths: tuple[str, ...]) -> None:
        for path in paths:
            with self.subTest(path=path):
                self.assertIn(f"      - '{path}'", text)

    def test_rust_and_web_verification_use_prs_for_feature_branch_updates(self) -> None:
        expected_paths = {
            "rust-ci.yml": (
                "Cargo.toml",
                "apps/desktop/**",
                "crates/safeparts/**",
                "crates/safeparts_core/**",
                "crates/safeparts_desktop_bridge/**",
                "crates/safeparts_wasm/**",
                "web/package.json",
                ".github/**",
            ),
            "web-ci.yml": (
                "web/**",
                "crates/safeparts_core/**",
                "crates/safeparts_wasm/**",
                "Cargo.toml",
                ".github/workflows/web-ci.yml",
            ),
        }
        for workflow, paths in expected_paths.items():
            with self.subTest(workflow=workflow):
                text = self.workflow_text(workflow)

                self.assert_push_limited_to_main(text)
                self.assert_pr_keeps_path_filtering(text)
                self.assert_paths_include(text, paths)

    def test_rust_push_and_pr_paths_match_the_merge_gate(self) -> None:
        triggers = self.workflow_text("rust-ci.yml").split("\njobs:", 1)[0]
        push, pr = triggers.split("  pull_request:\n")
        for event, block in (("push", push), ("pull_request", pr)):
            with self.subTest(event=event):
                paths = block.split("    paths:\n", 1)[1].splitlines()
                self.assertCountEqual(paths, [f"      - '{path}'" for path in RUST_PATHS])

    def test_rust_ci_checks_the_desktop_bridge_in_the_linux_workspace_job(self) -> None:
        rust = self.workflow_text("rust-ci.yml").split("\n  rust:\n", 1)[1]
        self.assertIn("run: crates/safeparts_desktop_bridge/scripts/policy_guard.sh\n", rust)
        self.assertIn("run: cargo test --all-features --workspace\n", rust)

    def test_protected_reinspection_runs_in_isolation_and_requires_a_pass(self) -> None:
        rust = self.workflow_text("rust-ci.yml").split("\n  rust:\n", 1)[1]
        test = "protected_reinspection_at_retained_limit_allows_recovery"
        steps = [step for step in rust.split("\n      - ") if test in step]
        self.assertEqual(len(steps), 1)
        self.assertNotIn("continue-on-error", steps[0])
        for commands in (steps[0], self.safety_task()):
            self.assertIn("set -euo pipefail", commands)
            self.assertIn(
                "cargo test --release -p safeparts_desktop_bridge --features capacity-test-hooks --test operation",
                commands,
            )
            self.assertIn(f"{test} -- --ignored --exact", commands)
            self.assertIn("1 passed;", commands)
            self.assertIn("exit !passed", commands)

    def test_safety_task_includes_mnemonic_and_passphrase_regressions(self) -> None:
        safety = self.safety_task()
        self.assertIn("cargo test -p safeparts --all-features", safety)
        self.assertIn("cargo test -p safeparts_core --test mnemonic_input", safety)
        self.assertIn("passphrase-line-breaks.e2e.spec.ts", safety)

    def test_web_recovery_triggers_remain_available(self) -> None:
        text = self.workflow_text("web-ci.yml")

        self.assertIn("  schedule:\n    - cron: '0 3 * * *'\n", text)
        self.assertIn("  workflow_dispatch:\n", text)

    def test_rustsec_keeps_all_prs_and_main_pushes(self) -> None:
        text = self.workflow_text("rustsec.yml")

        self.assertIn("  pull_request:\n  push:\n    branches: [main]\n", text)
        self.assert_paths_include(text, (
            "crates/safeparts/Cargo.toml",
            "crates/safeparts_core/Cargo.toml",
            "crates/safeparts_desktop_bridge/Cargo.toml",
            "crates/safeparts_wasm/Cargo.toml",
        ))
        self.assertIn("  workflow_dispatch:\n", text)
        self.assertNotIn("  schedule:", text)

    def test_rust_ci_owns_lightweight_workflow_validation(self) -> None:
        text = self.workflow_text("rust-ci.yml")

        self.assertIn("  workflow_policy:\n    name: workflow policy and actionlint\n", text)
        self.assertIn("scripts/dev/install_actionlint.sh \"$RUNNER_TEMP/actionlint-bin\"", text)
        self.assertNotIn("tool: actionlint@1.7.12", text)
        self.assertIn("python3 scripts/dev/test_rust_coverage.py", text)
        self.assertIn(
            "actionlint -config-file .github/actionlint.yaml .github/workflows/*.yml",
            text,
        )

    def test_policy_jobs_and_safety_run_dependency_fixtures(self) -> None:
        checks = {"verify:safety": self.safety_task()}
        for workflow, next_job in (
            ("rust-ci.yml", "terminal_behavior_hosts"),
            ("merge-gate.yml", "verification_gate"),
        ):
            policy = self.workflow_text(workflow).split("  workflow_policy:\n", 1)[1]
            checks[workflow] = policy.split(f"\n  {next_job}:\n", 1)[0]
        for name, commands in checks.items():
            with self.subTest(check=name):
                lines = [line.strip() for line in commands.splitlines()]
                self.assertIn("python3 scripts/dev/test_rustsec_audit.py", lines)
                self.assertIn("python3 scripts/dev/test_dependency_scan.py", lines)

    def test_merge_gate_reports_for_every_pr_and_waits_for_applicable_checks(self) -> None:
        text = self.workflow_text("merge-gate.yml")

        self.assertIn("  pull_request:\n", text)
        self.assertNotIn("  pull_request:\n    paths:", text)
        self.assertIn("  verification_gate:\n    name: verification gate\n", text)
        self.assertIn("if: always()", text)
        self.assertIn("checks: read", text)
        self.assertIn("pull-requests: read", text)
        self.assertIn("scripts/dev/install_actionlint.sh \"$RUNNER_TEMP/actionlint-bin\"", text)
        self.assertNotIn("tool: actionlint@1.7.12", text)
        self.assertIn("python3 scripts/dev/test_merge_gate.py", text)
        self.assertIn("python3 scripts/dev/merge_gate.py", text)
        self.assertIn("completed/(failure|cancelled|skipped|timed_out|action_required)", text)

    def test_rust_ci_runs_terminal_behavior_on_supported_hosts(self) -> None:
        text = self.workflow_text("rust-ci.yml")
        job = text.split("  terminal_behavior_hosts:\n", 1)[1].split(
            "\n  rust:\n", 1
        )[0]

        self.assertIn("name: terminal behavior (${{ matrix.id }})", job)
        self.assertIn("os: windows-2025", job)
        self.assertIn("os: macos-15\n            id: macos-native", job)
        self.assertIn("toolchain: '1.93.0'", job)
        self.assertEqual(
            [line.strip() for line in job.splitlines() if "cargo test" in line],
            ["run: cargo test -p safeparts --all-features"],
        )
        self.assertIn("sensitive_output_files_are_owner_only_even_when_overwritten", job)
        self.assertIn("failed_replace_removes_temporary_output", job)
        self.assertNotIn("cargo fmt", job)
        self.assertNotIn("cargo clippy", job)
        self.assertNotIn("rust_coverage.py", job)
        self.assertNotIn("test-wasm.sh", job)

    def test_only_native_macos_runs_the_focused_qt_targets(self) -> None:
        text = self.workflow_text("rust-ci.yml")
        job = text.split("  terminal_behavior_hosts:\n", 1)[1].split("\n  rust:\n", 1)[0]
        qt_steps = [
            step for step in job.split("\n      - ")
            if "install-qt-action" in step or "cmake --build" in step
        ]
        self.assertEqual(len(qt_steps), 2)
        install, check = qt_steps
        for step in qt_steps:
            self.assertIn("if: matrix.id == 'macos-native'\n", step)
            self.assertNotIn("continue-on-error", step)
        self.assertIn("jurplel/install-qt-action@b344308e4483fc892e0d27b3cd1b173ebdd95f06", install)
        self.assertIn("version: '6.9.1'", install)
        self.assertIn("archives: qtbase\n", install)
        self.assertNotIn("desktop-actions", check)
        macos = self.safety_task().split('if [ "$(uname -s)" = Darwin ]; then', 1)[1]
        safety = macos.split("else", 1)[0]
        build = "cmake --build target/desktop-build --target desktop-file-io desktop-paste-admission"
        self.assertIn(f"{build} -j2\n", check)
        self.assertIn(f"{build} desktop-actions -j2\n", safety)
        for commands in (check, safety):
            for target in ("desktop-file-io", "desktop-paste-admission"):
                self.assertIn(
                    "ctest --test-dir target/desktop-build --output-on-failure "
                    f"--no-tests=error -R '^{target}$'\n",
                    commands,
                )
        self.assertIn(
            "QT_QPA_PLATFORM=offscreen target/desktop-build/desktop-actions "
            "secondaryClicksPreserveCurrentModeAndInput passphraseEditsReuseAcceptedShares "
            "recoveryEditsRespectRetainedLimit recoveryFilesRespectRetainedLimit\n",
            safety,
        )

    def test_rustsec_ci_runs_classifier_regressions_before_audit(self) -> None:
        text = self.workflow_text("rustsec.yml")

        self.assertIn("python3 scripts/dev/test_rustsec_audit.py", text)
        self.assertLess(
            text.index("python3 scripts/dev/test_rustsec_audit.py"),
            text.index("python3 scripts/dev/rustsec_audit.py"),
        )


if __name__ == "__main__":
    unittest.main()

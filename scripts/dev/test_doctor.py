"""Exercise the configured task commands without installing browsers or running builds."""

import shutil
import subprocess
import sys
import tempfile
import tomllib
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TASKS = tomllib.loads((ROOT / "mise.toml").read_text())["tasks"]
INSTALL = "(cd web && bun run test:a11y:install)"


class BrowserPreflightTests(unittest.TestCase):
    def setUp(self) -> None:
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        (self.root / "scripts/dev").mkdir(parents=True)
        shutil.copy(ROOT / "scripts/dev/doctor.py", self.root / "scripts/dev")
        (self.root / "web/help").mkdir(parents=True)
        for lock in ("web/bun.lock", "web/help/bun.lock"):
            (self.root / lock).touch()

        self.bin = self.root / "bin"
        self.bin.mkdir()
        (self.bin / "python3").symlink_to(sys.executable)
        (self.bin / "node").symlink_to(shutil.which("node"))
        (self.bin / "awk").symlink_to(shutil.which("awk"))
        for tool in ("cargo", "rustup", "rustfmt", "rustc", "bun", "wasm-pack", "wasm-bindgen"):
            path = self.bin / tool
            path.write_text('''#!/bin/sh
case "$*" in
    *--version) echo "1.93.0 1.3.11 0.15.0 0.2.108" ;;
    "target list --installed") echo wasm32-unknown-unknown ;;
    test*) echo "cargo $*" >> "$EVENTS"; echo 'test result: ok. 1 passed;' ;;
    "run build:wasm") echo build >> "$EVENTS" ;;
    "run test:e2e:full"*)
        [ -z "${SELENIUM_REMOTE_URL-unset}${PW_TEST_CONNECT_WS_ENDPOINT-unset}${PWDEBUG-unset}" ] || exit 40
        [ "$PLAYWRIGHT_BROWSERS_PATH" = fixture-cache ] || exit 41
        echo suite >> "$EVENTS"; exit 42 ;;
    *) echo "${0##*/} $*" >> "$EVENTS"; exit 43 ;;
esac
''')
            path.chmod(0o755)

        for test in ("test_rustsec_audit", "test_dependency_scan", "test_web_deploy"):
            (self.root / f"scripts/dev/{test}.py").touch()
        self.events = self.root / "events"
        self.events.touch()
        self.package = self.root / "web/node_modules/@playwright/test"
        self.package.mkdir(parents=True)
        (self.package / "index.js").write_text('''
const log = event => require('node:fs').appendFileSync(process.env.EVENTS, event + '\\n');
exports.chromium = { async launch(options) {
  if (process.env.SELENIUM_REMOTE_URL || process.env.PW_TEST_CONNECT_WS_ENDPOINT) throw Error('remote');
  if (process.env.PWDEBUG !== '') throw Error('debug override');
  if (process.env.PLAYWRIGHT_BROWSERS_PATH !== 'fixture-cache') throw Error('wrong cache');
  if (!options.headless || options.channel || options.executablePath) throw Error('wrong browser');
  if (!process.env.PLAYWRIGHT_SKIP_VALIDATE_HOST_REQUIREMENTS) log('validate host');
  log('launch');
  if (process.env.FAIL) throw Error('private launch diagnostics');
  return { async close() { log('close'); } };
} };
''')

    def task(self, name: str, **env: str) -> subprocess.CompletedProcess[str]:
        return self.command(TASKS[name]["run"], **env)

    def command(self, script: str, **env: str) -> subprocess.CompletedProcess[str]:
        return subprocess.run(
            ["/bin/bash", "-c", script], cwd=self.root,
            env={
                "PATH": str(self.bin), "EVENTS": str(self.events),
                "SELENIUM_REMOTE_URL": "https://remote.invalid",
                "PW_TEST_CONNECT_WS_ENDPOINT": "ws://remote.invalid",
                "PWDEBUG": "1",
                "PLAYWRIGHT_BROWSERS_PATH": "fixture-cache", **env,
            },
            text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=20,
        )

    def test_doctor_warns_without_exposing_launch_errors(self) -> None:
        result = self.task("doctor", FAIL="1")
        self.assertEqual(result.returncode, 0, result.stdout)
        self.assertRegex(result.stdout, r"warn: .*Playwright.*Chromium")
        self.assertIn(INSTALL, result.stdout)
        self.assertNotIn("private launch diagnostics", result.stdout)
        self.assertEqual(self.events.read_text().splitlines(), ["launch"])

    def test_doctor_closes_browser_without_refreshing_validation_cache(self) -> None:
        result = self.task("doctor")
        self.assertEqual(result.returncode, 0, result.stdout)
        self.assertRegex(result.stdout, r"ok: .*Playwright.*Chromium")
        self.assertNotIn(INSTALL, result.stdout)
        self.assertEqual(self.events.read_text().splitlines(), ["launch", "close"])

    def test_missing_web_package_needs_setup_even_with_a_parent_install(self) -> None:
        (self.root / "web/node_modules").rename(self.root / "node_modules")
        for name, status in (("doctor", 0), ("verify:safety", 1)):
            with self.subTest(task=name):
                result = self.task(name)
                self.assertEqual(result.returncode, status, result.stdout)
                self.assertIn("mise run setup", result.stdout)
                self.assertIn(INSTALL, result.stdout)
                self.assertEqual(self.events.read_text(), "")

    def test_missing_node_reports_runtime_prerequisite(self) -> None:
        (self.bin / "node").unlink()
        for name, status in (("doctor", 0), ("verify:safety", 1)):
            with self.subTest(task=name):
                result = self.task(name)
                self.assertEqual(result.returncode, status, result.stdout)
                self.assertIn("mise install", result.stdout)
                self.assertIn(INSTALL, result.stdout)
                self.assertEqual(self.events.read_text(), "")

    def test_required_probe_ignores_remote_overrides_even_outside_mise(self) -> None:
        result = self.command("python3 scripts/dev/doctor.py --require-chromium")
        self.assertEqual(result.returncode, 0, result.stdout)
        self.assertEqual(self.events.read_text().splitlines(), ["validate host", "launch", "close"])

    def test_safety_stops_before_builds_unless_chromium_starts(self) -> None:
        result = self.task("verify:safety", FAIL="1")
        self.assertEqual(result.returncode, 1, result.stdout)
        self.assertRegex(result.stdout, r"error: .*Playwright.*Chromium")
        self.assertIn(INSTALL, result.stdout)
        self.assertNotIn("private launch diagnostics", result.stdout)
        self.assertEqual(self.events.read_text().splitlines(), ["validate host", "launch"])

    def test_safety_runs_local_suite_only_after_successful_preflight(self) -> None:
        result = self.task("verify:safety")
        self.assertEqual(result.returncode, 42, result.stdout)  # Stop at the stubbed browser suite.
        events = self.events.read_text().splitlines()
        self.assertEqual(events[:4], [
            "validate host", "launch", "close", "cargo test -p safeparts --all-features",
        ])
        self.assertEqual(events[-2:], ["build", "suite"])


if __name__ == "__main__":
    unittest.main()

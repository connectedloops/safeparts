import json
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import rustsec_audit


def warning(advisory: str, category: str = "unmaintained") -> dict:
    return {
        "kind": category,
        "advisory": {"id": advisory},
        "package": {"name": "synthetic-package", "version": "1.0.0"},
    }


# Policy-relevant fields from cargo-audit 0.22.2 --json.
CLEAN = {
    "database": {"advisory-count": 1, "last-commit": None, "last-updated": None},
    "lockfile": {"dependency-count": 1},
    "settings": {
        "target_arch": [], "target_os": [], "severity": None, "ignore": [],
        "informational_warnings": ["unmaintained", "unsound", "notice"],
    },
    "vulnerabilities": {"found": False, "count": 0, "list": []},
    "warnings": {},
}
VULNERABLE = CLEAN | {
    "vulnerabilities": {
        "found": True, "count": 1,
        "list": [{
            "advisory": {"id": "RUSTSEC-2020-0071"},
            "package": {"name": "time", "version": "0.1.44"},
        }],
    },
}


class RustSecCommandTests(unittest.TestCase):
    def setUp(self) -> None:
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.script = self.root / "scripts/dev/rustsec_audit.py"
        self.script.parent.mkdir(parents=True)
        shutil.copyfile(Path(__file__).with_name(self.script.name), self.script)
        self.policy = self.root / "rustsec-policy.toml"
        self.policy.write_text("schema = 1\n")
        cargo = self.root / "cargo"
        cargo.write_text(
            '#!/bin/sh\n[ "$*" = "audit --json" ] || exit 99\n'
            'printf "%s" "$REPORT"\necho private-stderr >&2\nexit "$STATUS"\n'
        )
        cargo.chmod(0o755)

    def audit(self, status: int, report: object) -> subprocess.CompletedProcess[str]:
        output = report if isinstance(report, str) else json.dumps(report)
        return subprocess.run(
            [sys.executable, str(self.script)], cwd=self.root,
            env={"PATH": str(self.root), "REPORT": output, "STATUS": str(status)},
            capture_output=True, text=True,
        )

    def assert_audit_failure(self, status: int, report: object) -> None:
        result = self.audit(status, report)
        self.assertEqual(result.returncode, 1, result.stdout)
        self.assertNotIn("RustSec policy passed", result.stdout)
        self.assertIn("error: cargo audit", result.stderr)
        self.assertIn(f"exit {status}", result.stderr)
        self.assertNotIn("Traceback", result.stderr)
        self.assertNotIn("private-", result.stdout + result.stderr)

    def test_operational_failure_cannot_pass_with_empty_or_clean_json(self) -> None:
        self.assert_audit_failure(2, {})
        self.assert_audit_failure(2, CLEAN)

    def test_clean_scan_passes(self) -> None:
        result = self.audit(0, CLEAN)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("RustSec policy passed", result.stdout)
        self.assertNotIn("private-", result.stdout + result.stderr)

    def test_duplicate_keys_cannot_hide_warnings(self) -> None:
        findings = {"unsound": [warning("RUSTSEC-2021-0145", "unsound")]}
        result = self.audit(0, CLEAN | {"warnings": findings})
        self.assertEqual(result.returncode, 1)
        self.assertIn("unexpected unsound advisory", result.stderr)
        shadowed = '{"warnings":' + json.dumps(findings) + ',' + json.dumps(CLEAN)[1:]
        self.assert_audit_failure(0, shadowed)
        self.assert_audit_failure(0, '{"private-field":1,"private-field":2,' + json.dumps(CLEAN)[1:])

    def test_informational_warnings_must_be_a_list(self) -> None:
        disabled = {"unmaintained": False, "unsound": False, "notice": False}
        settings = CLEAN["settings"] | {"informational_warnings": disabled}
        self.assert_audit_failure(0, CLEAN | {"settings": settings})

    def test_invalid_or_incomplete_scan_fails_even_on_success(self) -> None:
        for report in [
            "private-not-json", [], {},
            CLEAN | {"extra": float("nan")},
            *[{k: v for k, v in CLEAN.items() if k != missing} for missing in CLEAN],
            CLEAN | {"database": {"advisory-count": 0}},
            CLEAN | {"lockfile": {"dependency-count": False}},
            CLEAN | {"settings": {}},
            CLEAN | {"settings": CLEAN["settings"] | {"ignore": ["RUSTSEC-2020-0071"]}},
            CLEAN | {"warnings": []},
            CLEAN | {"vulnerabilities": {}},
        ]:
            with self.subTest(report=report):
                self.assert_audit_failure(0, report)

    def test_exit_one_with_vulnerabilities_reports_policy_failure(self) -> None:
        result = self.audit(1, VULNERABLE)
        self.assertEqual(result.returncode, 1)
        self.assertIn("RUSTSEC-2020-0071: vulnerability in time", result.stderr)
        self.assertNotIn("private-", result.stdout + result.stderr)

    def test_exit_and_vulnerability_summary_must_agree_with_list(self) -> None:
        self.assert_audit_failure(1, CLEAN)
        self.assert_audit_failure(0, VULNERABLE)
        for change in [
            {"found": True}, {"found": 0}, {"count": 1}, {"count": False}, {"list": {}},
        ]:
            with self.subTest(change=change):
                summary = CLEAN["vulnerabilities"] | change
                self.assert_audit_failure(0, CLEAN | {"vulnerabilities": summary})

    def test_reviewed_warning_passes_only_in_its_reported_category(self) -> None:
        self.policy.write_text('''schema = 1
[[exceptions]]
advisories = ["RUSTSEC-2024-0375"]
category = "unmaintained"
package = "synthetic-package"
dependency_path = "test"
exposure = "test"
constraint = "test"
owner = "test"
review_by = "9999-12-31"
''')
        item = warning("RUSTSEC-2024-0375")
        report = CLEAN | {"warnings": {"unmaintained": [item]}}
        result = self.audit(0, report)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("reviewed unmaintained: RUSTSEC-2024-0375", result.stdout)
        for change in [
            {"kind": "unsound"}, {"package": {"name": ""}}, {"advisory": {"id": []}},
            {"advisory": item["advisory"] | {"informational": "unsound"}},
            {"advisory": item["advisory"] | {"package": "other-package"}},
        ]:
            with self.subTest(change=change):
                warnings = {"unmaintained": [item | change]}
                self.assert_audit_failure(0, CLEAN | {"warnings": warnings})

    def test_malformed_findings_do_not_reach_policy(self) -> None:
        for items in [{}, [None], [{"kind": "unsound"}]]:
            with self.subTest(items=items):
                self.assert_audit_failure(0, CLEAN | {"warnings": {"unsound": items}})
        malformed = VULNERABLE["vulnerabilities"] | {"list": [{"advisory": None}]}
        self.assert_audit_failure(1, CLEAN | {"vulnerabilities": malformed})

    def test_yanked_warning_remains_an_actionable_policy_failure(self) -> None:
        item = {"kind": "yanked", "package": {"name": "example", "version": "1.0.0"}}
        for entry in [item, item | {"advisory": None}]:
            with self.subTest(entry=entry):
                result = self.audit(0, CLEAN | {"warnings": {"yanked": [entry]}})
                self.assertEqual(result.returncode, 1)
                self.assertIn("yanked warning for example 1.0.0: no advisory ID", result.stderr)


class RustSecAuditTests(unittest.TestCase):
    def test_reviewed_warning_passes(self) -> None:
        report = {
            "vulnerabilities": {"list": []},
            "warnings": {"unmaintained": [warning("RUSTSEC-TEST-0001")]},
        }
        exceptions = {
            "RUSTSEC-TEST-0001": {"category": "unmaintained", "owner": "test"}
        }

        errors, allowed = rustsec_audit.evaluate(report, exceptions)

        self.assertEqual(errors, [])
        self.assertEqual([item.advisory for item in allowed], ["RUSTSEC-TEST-0001"])

    def test_yanked_package_without_advisory_fails_alongside_other_findings(self) -> None:
        report = {
            "vulnerabilities": {
                "list": [
                    {
                        "advisory": {"id": "RUSTSEC-TEST-0002"},
                        "package": {"name": "vulnerable-package"},
                    }
                ]
            },
            "warnings": {
                "yanked": [
                    {
                        "kind": "yanked",
                        "package": {"name": "clipboard-win", "version": "5.4.1"},
                        "advisory": None,
                        "affected": None,
                        "versions": None,
                    }
                ],
                "unsound": [warning("RUSTSEC-TEST-0003", "unsound")],
            },
        }

        errors, allowed = rustsec_audit.evaluate(report, {})

        self.assertEqual(allowed, [])
        self.assertCountEqual(
            errors,
            [
                "RUSTSEC-TEST-0002: vulnerability in vulnerable-package",
                "yanked warning for clipboard-win 5.4.1: no advisory ID",
                "RUSTSEC-TEST-0003: unexpected unsound advisory in synthetic-package",
            ],
        )

    def test_warning_missing_advisory_cannot_match_exception(self) -> None:
        item = {"package": {"name": "synthetic-package", "version": "1.0.0"}}
        report = {"warnings": {"unmaintained": [item]}}
        exceptions = {"RUSTSEC-TEST-0001": {"category": "unmaintained"}}

        errors, allowed = rustsec_audit.evaluate(report, exceptions)

        self.assertEqual(allowed, [])
        self.assertIn(
            "unmaintained warning for synthetic-package 1.0.0: no advisory ID", errors
        )
        self.assertTrue(any("stale" in error for error in errors))

    def test_stale_exception_fails(self) -> None:
        report = {"vulnerabilities": {"list": []}, "warnings": {}}
        exceptions = {
            "RUSTSEC-TEST-0004": {"category": "unmaintained", "owner": "test"}
        }

        errors, _ = rustsec_audit.evaluate(report, exceptions)

        self.assertEqual(len(errors), 1)
        self.assertIn("stale", errors[0])


if __name__ == "__main__":
    unittest.main()

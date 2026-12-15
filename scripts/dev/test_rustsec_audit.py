import unittest

import rustsec_audit


def warning(advisory: str, category: str = "unmaintained") -> dict:
    return {
        "kind": category,
        "advisory": {"id": advisory},
        "package": {"name": "synthetic-package"},
    }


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

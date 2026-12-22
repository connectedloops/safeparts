#!/usr/bin/env python3
"""Enforce the repository RustSec policy against Cargo.lock."""

from __future__ import annotations

import json
import re
import subprocess
import sys
import tomllib
from dataclasses import dataclass
from datetime import date
from pathlib import Path
from typing import Any

REQUIRED_EXCEPTION_FIELDS = {
    "advisories",
    "category",
    "package",
    "dependency_path",
    "exposure",
    "constraint",
    "owner",
    "review_by",
}


@dataclass(frozen=True)
class Finding:
    advisory: str
    category: str
    package: str


def load_exceptions(path: Path, today: date) -> tuple[dict[str, dict[str, Any]], list[str]]:
    policy = tomllib.loads(path.read_text(encoding="utf-8"))
    errors: list[str] = []
    if policy.get("schema") != 1:
        errors.append("rustsec policy schema must be 1")

    by_advisory: dict[str, dict[str, Any]] = {}
    for index, exception in enumerate(policy.get("exceptions", []), 1):
        missing = REQUIRED_EXCEPTION_FIELDS - exception.keys()
        if missing:
            errors.append(
                f"exception {index} is missing fields: {', '.join(sorted(missing))}"
            )
            continue

        try:
            review_by = date.fromisoformat(exception["review_by"])
        except (TypeError, ValueError):
            errors.append(f"exception {index} has an invalid review_by date")
            continue
        if review_by < today:
            errors.append(
                f"exception {index} for {exception['package']} expired on {review_by}"
            )

        if exception["category"] not in {"unmaintained", "unsound"}:
            errors.append(
                f"exception {index} has unsupported category {exception['category']}"
            )

        for advisory in exception["advisories"]:
            if advisory in by_advisory:
                errors.append(f"duplicate policy entry for {advisory}")
            by_advisory[advisory] = exception

    return by_advisory, errors


def findings_from_report(report: dict[str, Any]) -> tuple[list[str], list[Finding]]:
    errors = [
        f"{item['advisory']['id']}: vulnerability in {item['package']['name']}"
        for item in report.get("vulnerabilities", {}).get("list", [])
    ]

    warnings = []
    for category, items in report.get("warnings", {}).items():
        for item in items:
            package = item["package"]
            advisory = (item.get("advisory") or {}).get("id")
            if not advisory:
                label = f"{package['name']} {package.get('version', '')}".rstrip()
                errors.append(f"{category} warning for {label}: no advisory ID")
                continue
            warnings.append(Finding(advisory, category, package["name"]))
    return errors, warnings


def evaluate(
    report: dict[str, Any], exceptions: dict[str, dict[str, Any]]
) -> tuple[list[str], list[Finding]]:
    errors, warnings = findings_from_report(report)
    allowed: list[Finding] = []
    observed = set()

    for finding in warnings:
        observed.add(finding.advisory)
        exception = exceptions.get(finding.advisory)
        if exception is None:
            errors.append(
                f"{finding.advisory}: unexpected {finding.category} advisory in {finding.package}"
            )
        elif exception["category"] != finding.category:
            errors.append(
                f"{finding.advisory}: reported as {finding.category}, policy says "
                f"{exception['category']}"
            )
        else:
            allowed.append(finding)

    for advisory in exceptions.keys() - observed:
        errors.append(
            f"{advisory}: policy exception is stale; remove it or explain the missing finding"
        )

    return errors, allowed


def validate_finding(item: dict[str, Any], category: str | None) -> None:
    package = item["package"]
    if not re.fullmatch(r"[\w-]+", package["name"]) or not re.fullmatch(
        r"[0-9]+\.[0-9]+\.[0-9]+(?:[-+][\w.+-]+)?", package["version"]
    ):
        raise ValueError
    if category is not None and item["kind"] != category:
        raise ValueError
    advisory = item.get("advisory")
    if category is not None and advisory is None:
        return  # Policy reports warnings without advisory IDs, including yanks.
    if (
        not re.fullmatch(r"RUSTSEC-[0-9]{4}-[0-9]{4}", advisory["id"])
        or advisory.get("informational", category) != category
        or advisory.get("package", package["name"]) != package["name"]
    ):
        raise ValueError


def validate_report(report: dict[str, Any], status: int) -> None:
    for count in (
        report["database"]["advisory-count"], report["lockfile"]["dependency-count"]
    ):
        if not isinstance(count, int) or isinstance(count, bool) or count <= 0:
            raise ValueError

    settings = report["settings"]
    informational = settings["informational_warnings"]
    if (
        settings["target_arch"] != []
        or settings["target_os"] != []
        or settings["ignore"] != []
        or settings["severity"] is not None
        or not isinstance(informational, list)
        or sorted(informational) != ["notice", "unmaintained", "unsound"]
    ):
        raise ValueError

    # cargo-audit 0.22.2 exits 1 for vulnerabilities, not informational warnings.
    vulnerabilities = report["vulnerabilities"]
    items = vulnerabilities["list"]
    count = vulnerabilities["count"]
    if (
        not isinstance(items, list)
        or not isinstance(count, int)
        or isinstance(count, bool)
        or count != len(items)
        or vulnerabilities["found"] is not bool(items)
        or bool(status) != bool(items)
    ):
        raise ValueError
    for item in items:
        validate_finding(item, None)

    warnings = report["warnings"]
    if not isinstance(warnings, dict):
        raise ValueError
    for category, entries in warnings.items():
        if not isinstance(entries, list) or category not in [*informational, "yanked"]:
            raise ValueError
        for item in entries:
            validate_finding(item, category)


def unique_fields(pairs: list[tuple[str, Any]]) -> dict[str, Any]:
    fields = dict(pairs)
    if len(fields) != len(pairs):
        raise ValueError  # A later field could hide earlier findings.
    return fields


def reject_nonfinite_number(_: str) -> None:
    raise ValueError


def audit_report(repo: Path) -> dict[str, Any]:
    command = ["cargo", "audit", "--json"]
    print("+", " ".join(command), flush=True)
    result = subprocess.run(command, cwd=repo, capture_output=True)
    if result.returncode not in (0, 1):
        raise RuntimeError(f"cargo audit failed (exit {result.returncode})")
    try:
        report = json.loads(
            result.stdout.decode("utf-8"),
            object_pairs_hook=unique_fields,
            parse_constant=reject_nonfinite_number,
        )
        validate_report(report, result.returncode)
        return report
    except (ValueError, KeyError, TypeError, RecursionError) as error:
        raise RuntimeError(
            f"cargo audit returned an invalid or incomplete JSON report (exit {result.returncode})"
        ) from error


def main() -> int:
    repo = Path(__file__).resolve().parents[2]
    exceptions, policy_errors = load_exceptions(
        repo / "rustsec-policy.toml", date.today()
    )
    if policy_errors:
        for error in policy_errors:
            print(f"error: {error}", file=sys.stderr)
        return 1

    try:
        report = audit_report(repo)
    except (OSError, RuntimeError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1

    errors, allowed = evaluate(report, exceptions)
    for finding in sorted(allowed, key=lambda item: item.advisory):
        exception = exceptions[finding.advisory]
        print(
            f"reviewed {finding.category}: {finding.advisory} "
            f"({finding.package}; owner: {exception['owner']}; review by: "
            f"{exception['review_by']})"
        )

    if errors:
        print("\nRustSec policy failures:", file=sys.stderr)
        for error in errors:
            print(f"- {error}", file=sys.stderr)
        return 1

    print(
        f"\nRustSec policy passed: 0 vulnerabilities, "
        f"{len(allowed)} reviewed target/upstream warnings"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

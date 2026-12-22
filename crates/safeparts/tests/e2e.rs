use assert_cmd::Command;
use predicates::prelude::*;

fn run_split(encoding: &str, k: u8, n: u8, input: &[u8], passphrase: Option<&str>) -> Vec<String> {
    let mut cmd = Command::new(assert_cmd::cargo::cargo_bin!("safeparts"));

    cmd.args([
        "split",
        "-k",
        &k.to_string(),
        "-n",
        &n.to_string(),
        "-e",
        encoding,
    ]);

    if let Some(passphrase) = passphrase {
        cmd.args(["-p", passphrase]);
    }

    let assert = cmd.write_stdin(input).assert().success();

    let stdout = String::from_utf8(assert.get_output().stdout.clone()).unwrap();
    stdout
        .lines()
        .map(str::trim)
        .filter(|l| !l.is_empty())
        .map(str::to_string)
        .collect()
}

#[test]
fn version_matches_package_release() {
    Command::new(assert_cmd::cargo::cargo_bin!("safeparts"))
        .arg("--version")
        .assert()
        .success()
        .stdout(predicate::str::contains(env!("CARGO_PKG_VERSION")));
}

fn run_combine(encoding: Option<&str>, shares: &[String], passphrase: Option<&str>) -> Vec<u8> {
    let stdin = shares.join("\n") + "\n";

    let mut cmd = Command::new(assert_cmd::cargo::cargo_bin!("safeparts"));
    cmd.arg("combine");

    if let Some(encoding) = encoding {
        cmd.args(["-e", encoding]);
    }

    if let Some(passphrase) = passphrase {
        cmd.args(["-p", passphrase]);
    }

    let assert = cmd.write_stdin(stdin).assert().success();
    assert.get_output().stdout.clone()
}

#[test]
fn cli_recovers_every_desktop_encoding() {
    const FIXTURES: &[&str] = &[
        include_str!(
            "../../safeparts_core/tests/fixtures/surface_interoperability/desktop/base64url.txt"
        ),
        include_str!(
            "../../safeparts_core/tests/fixtures/surface_interoperability/desktop/base58check.txt"
        ),
        include_str!(
            "../../safeparts_core/tests/fixtures/surface_interoperability/desktop/mnemo-words.txt"
        ),
        include_str!(
            "../../safeparts_core/tests/fixtures/surface_interoperability/desktop/mnemo-bip39.txt"
        ),
    ];

    for fixture in FIXTURES {
        let shares = fixture.lines().map(str::to_owned).collect::<Vec<_>>();
        assert_eq!(
            run_combine(None, &shares, None),
            b"synthetic desktop interoperability"
        );
    }
}

#[test]
fn cli_recovers_binary_desktop_fixtures_in_auto_and_manual_modes() {
    const SECRET: &[u8] = include_bytes!(
        "../../safeparts_core/tests/fixtures/binary_surface_interoperability/secret.bin"
    );
    const PASS: &str = "issue-143 synthetic binary interoperability passphrase";
    const FIXTURES: &[(&str, &str, Option<&str>)] = &[
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/binary_surface_interoperability/desktop/base64url.txt"
            ),
            "base64url",
            None,
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/binary_surface_interoperability/desktop/base58check.txt"
            ),
            "base58check",
            None,
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/binary_surface_interoperability/desktop/mnemo-words.txt"
            ),
            "mnemo-words",
            None,
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/binary_surface_interoperability/desktop/mnemo-bip39.txt"
            ),
            "mnemo-bip39",
            None,
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/binary_surface_interoperability/desktop-protected/base64url.txt"
            ),
            "base64url",
            Some(PASS),
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/binary_surface_interoperability/desktop-protected/base58check.txt"
            ),
            "base58check",
            Some(PASS),
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/binary_surface_interoperability/desktop-protected/mnemo-words.txt"
            ),
            "mnemo-words",
            Some(PASS),
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/binary_surface_interoperability/desktop-protected/mnemo-bip39.txt"
            ),
            "mnemo-bip39",
            Some(PASS),
        ),
    ];
    for &(fixture, encoding, passphrase) in FIXTURES {
        let shares = fixture.lines().map(str::to_owned).collect::<Vec<_>>();
        assert_eq!(run_combine(None, &shares, passphrase), SECRET);
        assert_eq!(run_combine(Some(encoding), &shares, passphrase), SECRET);
    }
}

fn assert_closed_stdout_failure(args: &[&str], input: &[u8]) {
    use std::io::{Write, pipe};
    use std::process::Stdio;

    let (reader, writer) = pipe().unwrap();
    drop(reader);
    let mut child = std::process::Command::new(assert_cmd::cargo::cargo_bin!("safeparts"))
        .args(args)
        .stdin(Stdio::piped())
        .stdout(writer)
        .stderr(Stdio::piped())
        .spawn()
        .unwrap();
    child.stdin.take().unwrap().write_all(input).unwrap();
    let output = child.wait_with_output().unwrap();
    assert!(!output.status.success(), "closed stdout: {}", output.status);
    assert!(String::from_utf8_lossy(&output.stderr).contains("stdout"));
}

#[test]
fn split_and_combine_fail_on_closed_stdout() {
    let input = b"\x00\xff\x01";
    let shares = run_split("base64", 2, 2, input, None);
    assert!(run_combine(None, &shares, None) == input);
    assert_closed_stdout_failure(&["split", "-k", "2", "-n", "2"], input);
    assert_closed_stdout_failure(&["combine"], shares.join("\n").as_bytes());
}

#[test]
fn explicit_dash_paths_use_stdin_and_stdout() {
    let input = b"explicit stdio paths";
    let mut split = Command::new(assert_cmd::cargo::cargo_bin!("safeparts"));
    let split_output = split
        .args([
            "split", "-k", "2", "-n", "3", "-e", "base64", "-i", "-", "-o", "-",
        ])
        .write_stdin(input.as_slice())
        .assert()
        .success()
        .get_output()
        .stdout
        .clone();
    let shares = String::from_utf8(split_output).unwrap();

    let mut combine = Command::new(assert_cmd::cargo::cargo_bin!("safeparts"));
    combine
        .args(["combine", "-i", "-", "-o", "-"])
        .write_stdin(shares)
        .assert()
        .success()
        .stdout(input.as_slice());
}

#[test]
fn e2e_round_trip_base58() {
    let input = b"hello e2e base58";
    let shares = run_split("base58", 2, 3, input, None);
    let recovered = run_combine(None, &shares[..2], None);
    assert_eq!(recovered, input);
}

#[test]
fn e2e_round_trip_base64() {
    let input = b"hello e2e base64";
    let shares = run_split("base64", 2, 3, input, None);
    let recovered = run_combine(None, &shares[..2], None);
    assert_eq!(recovered, input);
}

#[test]
fn auto_encoding_accepts_same_line_compact_shares() {
    for encoding in ["base64url", "base58check"] {
        let input = format!("synthetic same-line {encoding}");
        let shares = run_split(encoding, 2, 3, input.as_bytes(), None);
        let stdin = format!("{} \t {}", shares[0], shares[1]);
        let mut command = Command::new(assert_cmd::cargo::cargo_bin!("safeparts"));

        command
            .arg("combine")
            .write_stdin(stdin)
            .assert()
            .success()
            .stdout(input);
    }
}

#[test]
fn e2e_round_trip_mnemo_words() {
    let input = b"hello e2e mnemo words";
    let shares = run_split("mnemo-words", 2, 3, input, None);
    let recovered = run_combine(None, &shares[..2], None);
    assert_eq!(recovered, input);
}

#[test]
fn e2e_round_trip_mnemo_bip39() {
    let input = b"hello e2e mnemo bip39";
    let shares = run_split("mnemo-bip39", 2, 3, input, None);
    let recovered = run_combine(None, &shares[..2], None);
    assert_eq!(recovered, input);
}

#[test]
fn e2e_round_trip_encrypted_base64() {
    let input = b"hello e2e encrypted";
    let shares = run_split("base64", 2, 3, input, Some("passphrase"));
    let recovered = run_combine(None, &shares[..2], Some("passphrase"));
    assert_eq!(recovered, input);
}

#[test]
fn split_rejects_empty_passphrase_without_writing_shares() {
    let dir = tempfile::tempdir().unwrap();
    let pass = dir.path().join("pass");
    let out = dir.path().join("shares");
    let reject = |contents: Option<&str>| {
        let mut cmd = Command::new(assert_cmd::cargo::cargo_bin!("safeparts"));
        cmd.args(["split", "-k", "2", "-n", "2"]);
        if let Some(bytes) = contents {
            std::fs::write(&pass, bytes).unwrap();
            cmd.arg("-P").arg(&pass).arg("-o").arg(&out);
        } else {
            cmd.args(["-p", ""]);
        }
        let result = cmd.write_stdin("synthetic input").output().unwrap();
        assert!(!result.status.success());
        assert!(result.stdout.is_empty());
        assert!(result.stderr == b"Error: split passphrase must not be empty\n");
    };

    reject(None);
    reject(Some(""));
    assert!(!out.exists());
    std::fs::write(&out, "original").unwrap();
    reject(Some("\r\n\n\r"));
    assert!(std::fs::read(out).unwrap() == b"original");
}

#[test]
fn combine_recovers_legacy_empty_passphrase_shares() {
    use safeparts_core::encoding::{Encoding, encode_packet};

    let input = b"synthetic legacy input";
    let packets = safeparts_core::split_secret(input, 2, 2, Some(b"")).unwrap();
    let shares: Vec<_> = packets
        .iter()
        .map(|packet| encode_packet(packet, Encoding::Base64url).unwrap())
        .collect();
    assert!(run_combine(None, &shares, Some("")) == input);
}

#[test]
fn split_preserves_passphrase_whitespace_before_file_line_endings() {
    let dir = tempfile::tempdir().unwrap();
    let pass = dir.path().join("pass");
    std::fs::write(&pass, b" \t \r\n\n").unwrap();
    let result = Command::new(assert_cmd::cargo::cargo_bin!("safeparts"))
        .args(["split", "-k", "2", "-n", "2", "-P"])
        .arg(pass)
        .write_stdin("synthetic input")
        .output()
        .unwrap();
    assert!(result.status.success());
    let text = String::from_utf8(result.stdout).unwrap();
    let shares: Vec<_> = text.lines().map(str::to_owned).collect();
    assert!(run_combine(None, &shares, Some(" \t ")) == b"synthetic input");
}

#[test]
fn encrypted_without_passphrase_fails() {
    let input = b"hello";
    let shares = run_split("base64", 2, 3, input, Some("pw"));

    let stdin = format!("{}\n{}\n", shares[0], shares[1]);
    let mut cmd = Command::new(assert_cmd::cargo::cargo_bin!("safeparts"));
    cmd.args(["combine"])
        .write_stdin(stdin)
        .assert()
        .failure()
        .stderr(predicate::str::contains("passphrase required"));
}

#[test]
fn wrong_passphrase_fails() {
    let input = b"hello";
    let shares = run_split("base64", 2, 3, input, Some("pw"));

    let stdin = format!("{}\n{}\n", shares[0], shares[1]);
    let mut cmd = Command::new(assert_cmd::cargo::cargo_bin!("safeparts"));
    cmd.args(["combine", "-p", "wrong"])
        .write_stdin(stdin)
        .assert()
        .failure();
}

#[test]
fn combine_with_insufficient_shares_fails() {
    let input = b"insufficient";
    let shares = run_split("base64", 2, 3, input, None);

    let stdin = format!("{}\n", shares[0]);
    let mut cmd = Command::new(assert_cmd::cargo::cargo_bin!("safeparts"));
    cmd.args(["combine"])
        .write_stdin(stdin)
        .assert()
        .failure()
        .stderr(predicate::str::contains("need at least k shares"));
}

#[test]
fn malformed_share_errors_do_not_echo_input() {
    let sensitive = "SECRET-SHARE-TEXT";
    let mut command = Command::new(assert_cmd::cargo::cargo_bin!("safeparts"));

    command
        .args(["combine", "-e", "mnemo-words"])
        .write_stdin(sensitive)
        .assert()
        .failure()
        .stderr(predicate::str::contains(sensitive).not())
        .stderr(predicate::str::contains("could not be decoded"));
}

#[cfg(unix)]
#[test]
fn sensitive_output_files_are_owner_only_even_when_overwritten() {
    use std::fs;
    use std::os::unix::fs::PermissionsExt;

    let dir = tempfile::tempdir().unwrap();
    let shares_path = dir.path().join("shares.txt");
    let secret_path = dir.path().join("secret.bin");
    for path in [&shares_path, &secret_path] {
        fs::write(path, b"old").unwrap();
        fs::set_permissions(path, fs::Permissions::from_mode(0o644)).unwrap();
    }

    Command::new(assert_cmd::cargo::cargo_bin!("safeparts"))
        .args([
            "split",
            "-k",
            "1",
            "-n",
            "1",
            "-e",
            "base64url",
            "-o",
            shares_path.to_str().unwrap(),
        ])
        .write_stdin(b"synthetic private output")
        .assert()
        .success();
    assert_eq!(
        fs::metadata(&shares_path).unwrap().permissions().mode() & 0o077,
        0
    );

    Command::new(assert_cmd::cargo::cargo_bin!("safeparts"))
        .args([
            "combine",
            "-e",
            "base64url",
            "-i",
            shares_path.to_str().unwrap(),
            "-o",
            secret_path.to_str().unwrap(),
        ])
        .assert()
        .success();
    assert_eq!(
        fs::metadata(&secret_path).unwrap().permissions().mode() & 0o077,
        0
    );
    assert_eq!(fs::read(secret_path).unwrap(), b"synthetic private output");
}

#[test]
fn cli_recovers_every_protected_desktop_encoding() {
    const FIXTURES: &[&str] = &[
        include_str!(
            "../../safeparts_core/tests/fixtures/protected_surface_interoperability/desktop/base64url.txt"
        ),
        include_str!(
            "../../safeparts_core/tests/fixtures/protected_surface_interoperability/desktop/base58check.txt"
        ),
        include_str!(
            "../../safeparts_core/tests/fixtures/protected_surface_interoperability/desktop/mnemo-words.txt"
        ),
        include_str!(
            "../../safeparts_core/tests/fixtures/protected_surface_interoperability/desktop/mnemo-bip39.txt"
        ),
    ];
    for fixture in FIXTURES {
        let shares = fixture.lines().map(str::to_owned).collect::<Vec<_>>();
        assert_eq!(
            run_combine(
                None,
                &shares,
                Some("issue-142 synthetic interoperability passphrase")
            ),
            b"synthetic protected desktop interoperability"
        );
    }
}

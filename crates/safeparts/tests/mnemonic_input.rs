use assert_cmd::Command;

#[test]
fn combine_accepts_mnemonic_lines_and_wrapped_words_with_trailing_blanks() {
    let secret = b"synthetic CLI framing";
    for encoding in ["mnemo-words", "mnemo-bip39"] {
        let split = Command::new(assert_cmd::cargo::cargo_bin!("safeparts"))
            .args(["split", "-k", "2", "-n", "3", "-e", encoding])
            .write_stdin(secret.as_slice())
            .output()
            .unwrap();
        assert!(split.status.success());
        let shares = String::from_utf8(split.stdout).unwrap();
        let wrapped = shares.replace('\n', "\n\n").replace(' ', "\n");
        for layout in [format!("{shares}\n"), wrapped] {
            for ending in ["\n", "\r\n"] {
                let input = layout.replace('\n', ending);
                for explicit in [true, false] {
                    let mut combine = Command::new(assert_cmd::cargo::cargo_bin!("safeparts"));
                    combine.arg("combine");
                    if explicit {
                        combine.args(["-e", encoding]);
                    }
                    let output = combine.write_stdin(input.as_bytes()).output().unwrap();
                    assert!(output.status.success(), "{encoding}, explicit={explicit}");
                    assert!(output.stdout == secret);
                }
            }
        }
    }
}

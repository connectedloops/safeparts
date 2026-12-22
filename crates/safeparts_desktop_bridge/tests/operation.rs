use base64::Engine;
use safeparts_core::crypto::{CryptoWorkFactor, MAX_MEM_COST_KIB, MAX_PARALLELISM, MAX_TIME_COST};
use safeparts_core::encoding::{Encoding, encode_packet};
use safeparts_core::{split_secret, split_secret_with_work_factor};
#[cfg(feature = "capacity-test-hooks")]
use safeparts_desktop_bridge::CapacityFailpoint;
use safeparts_desktop_bridge::{Operation, OperationOutput, ShareEncoding, Status, new_operation};
use sha2::{Digest, Sha256};

const FIDELITY_TEXT: &str = "\0 leading\nline\u{00a0}space\u{2028}separator\u{2029}paragraph\ne\u{301} \u{1f600}\ntrailing \n";

fn replace_recovery(
    operation: &mut Operation,
    generation: u64,
    inputs: &[Vec<u8>],
    encoding: ShareEncoding,
) -> OperationOutput {
    let total = inputs.iter().map(Vec::len).sum::<usize>();
    let begun = operation.begin_recovery_replace(
        generation,
        u64::try_from(total).unwrap_or(u64::MAX),
        u16::try_from(inputs.len()).unwrap_or(u16::MAX),
        encoding,
    );
    if begun.status != Status::Ok {
        return begun;
    }
    for input in inputs {
        let staged = operation.stage_recovery_batch(generation, input);
        if staged.status != Status::Ok {
            return staged;
        }
    }
    operation.finish_recovery_replace(generation)
}

#[test]
fn complete_recovery_replacement_is_transactional() {
    let mut source = new_operation();
    assert!(
        source
            .create_words(1, b"transactional replacement", 2, 3)
            .status
            == Status::Ok
    );
    let first = source.encode_share(1, 0);
    let second = source.encode_share(1, 1);

    let mut recovery = new_operation();
    let mut inputs = [first.bytes, second.bytes];
    let ready = replace_recovery(&mut recovery, 2, &inputs, ShareEncoding::Auto);
    assert!(ready.status == Status::Ok);
    assert_eq!(ready.recovery_batch_count, 2);

    let wrong_format = replace_recovery(&mut recovery, 3, &inputs, ShareEncoding::Base64url);
    assert!(wrong_format.status == Status::MalformedInput);
    inputs[1][0] = b'!';
    let rejected = replace_recovery(&mut recovery, 4, &inputs, ShareEncoding::Auto);
    assert!(rejected.status == Status::MalformedInput);
    assert_eq!(rejected.recovery_batch_count, 2);

    let oversized = replace_recovery(
        &mut recovery,
        5,
        &[vec![b'x'; 16 * 1_048_576 + 1]],
        ShareEncoding::Auto,
    );
    assert!(oversized.status == Status::PasteTooLarge);
    assert_eq!(oversized.recovery_batch_count, 2);

    let token_limited = replace_recovery(
        &mut recovery,
        6,
        &["x ".repeat(1_048_577).into_bytes()],
        ShareEncoding::MnemoWords,
    );
    assert!(token_limited.status == Status::TokenLimit);
    assert_eq!(token_limited.recovery_batch_count, 2);

    let slash_heavy = replace_recovery(&mut recovery, 7, &[vec![b'/'; 4096]], ShareEncoding::Auto);
    assert!(slash_heavy.status == Status::MalformedInput);
    assert_eq!(slash_heavy.recovery_batch_count, 2);

    let recovered = recovery.recover(8);
    assert!(recovered.status == Status::Ok);
    assert_eq!(recovered.bytes, b"transactional replacement");
}

#[cfg(feature = "capacity-test-hooks")]
#[test]
fn one_shot_capacity_failpoints_preserve_state_and_allow_retry() {
    let mut source = new_operation();
    assert!(
        source
            .create(1, b"accepted state", 2, 2, ShareEncoding::Base64url)
            .status
            == Status::Ok
    );
    let shares = [
        source.encode_share(1, 0).bytes,
        source.encode_share(1, 1).bytes,
    ];
    let mut recovery = new_operation();
    assert!(replace_recovery(&mut recovery, 2, &shares, ShareEncoding::Auto).status == Status::Ok);

    for failpoint in [
        CapacityFailpoint::RecoveryRetain,
        CapacityFailpoint::RecoveryParse,
    ] {
        recovery.set_capacity_failpoint(failpoint);
        let failed = replace_recovery(&mut recovery, 3, &shares, ShareEncoding::Auto);
        assert!(failed.status == Status::ResourceLimit);
        let retried = recovery.recover(4);
        assert!(retried.status == Status::Ok);
        assert_eq!(retried.bytes, b"accepted state");
    }

    source.set_capacity_failpoint(CapacityFailpoint::ShareEncode);
    assert!(source.encode_share(5, 0).status == Status::ResourceLimit);
    assert!(source.encode_share(6, 0).status == Status::Ok);

    let mut protected_source = new_operation();
    assert!(
        protected_source
            .create_with_passphrase(
                7,
                b"protected retry",
                1,
                1,
                ShareEncoding::Base64url,
                b"synthetic passphrase",
            )
            .status
            == Status::Ok
    );
    let inputs = [protected_source.encode_share(7, 0).bytes];
    let mut protected_recovery = new_operation();
    let inspect = |op: &mut Operation, generation| {
        replace_recovery(op, generation, &inputs, ShareEncoding::Auto)
    };
    assert!(inspect(&mut protected_recovery, 8).status == Status::PassphraseRequired);
    for (generation, failpoint) in [
        (9, CapacityFailpoint::RecoveryRetain),
        (11, CapacityFailpoint::RecoveryParse),
    ] {
        protected_recovery.set_capacity_failpoint(failpoint);
        let refreshed = protected_recovery.refresh_protected_inspection(generation);
        assert!(refreshed.status == Status::PassphraseRequired);
        assert!(inspect(&mut protected_recovery, generation + 1).status == Status::ResourceLimit);
    }
    protected_recovery.set_capacity_failpoint(CapacityFailpoint::ProtectedKdf);
    let refreshed = protected_recovery.refresh_protected_inspection(13);
    assert!(refreshed.status == Status::PassphraseRequired);
    assert!(
        protected_recovery
            .recover_with_passphrase(13, b"synthetic passphrase")
            .status
            == Status::ResourceLimit
    );
    let recovered = protected_recovery.recover_with_passphrase(14, b"synthetic passphrase");
    assert!(recovered.status == Status::Ok);
    assert_eq!(recovered.bytes, b"protected retry");
}

#[test]
fn protected_recovery_accounts_for_the_maximum_accepted_kdf_memory() {
    let mut packets =
        match split_secret(b"maximum accepted KDF accounting", 1, 1, Some(b"synthetic")) {
            Ok(packets) => packets,
            Err(error) => panic!("split fixture failed: {error}"),
        };
    let Some(params) = packets[0].crypto_params.as_mut() else {
        panic!("protected fixture has no parameters");
    };
    params.mem_cost_kib = 262_144;
    let encoded = match encode_packet(&packets[0], Encoding::Base64url) {
        Ok(encoded) => encoded,
        Err(error) => panic!("fixture encoding failed: {error}"),
    };

    let mut operation = new_operation();
    let inspected = replace_recovery(
        &mut operation,
        1,
        &[encoded.into_bytes()],
        ShareEncoding::Auto,
    );
    assert!(inspected.status == Status::PassphraseRequired);
    assert!(operation.recover(2).status == Status::PassphraseRequired);
}

#[test]
#[ignore = "run through the fresh-process desktop capacity evidence task"]
fn maximum_policy_argon2_recovery_executes_exactly() {
    const SECRET: &[u8] = b"synthetic maximum-policy secret";
    const PASSPHRASE: &[u8] = b"synthetic maximum-policy passphrase";
    let work_factor = CryptoWorkFactor {
        mem_cost_kib: MAX_MEM_COST_KIB,
        time_cost: MAX_TIME_COST,
        parallelism: MAX_PARALLELISM,
    };
    let packets = split_secret_with_work_factor(SECRET, 1, 1, Some(PASSPHRASE), work_factor)
        .unwrap_or_else(|error| panic!("maximum-policy split failed: {error}"));
    let encoded = encode_packet(&packets[0], Encoding::Base64url)
        .unwrap_or_else(|error| panic!("maximum-policy encode failed: {error}"));

    let mut operation = new_operation();
    let inspected = replace_recovery(
        &mut operation,
        1,
        &[encoded.into_bytes()],
        ShareEncoding::Auto,
    );
    assert!(inspected.status == Status::PassphraseRequired);
    assert!(inspected.passphrase_protected);
    assert!(
        operation
            .recover_with_passphrase(2, b"wrong synthetic passphrase")
            .status
            == Status::IntegrityFailure
    );
    let recovered = operation.recover_with_passphrase(3, PASSPHRASE);
    assert!(recovered.status == Status::Ok);
    assert_eq!(recovered.bytes, SECRET);
}

#[test]
fn public_operation_round_trips_exact_utf8_and_encodes_on_demand() {
    let mut operation = new_operation();
    let created = operation.create_words(1, FIDELITY_TEXT.as_bytes(), 2, 3);
    assert!(created.status == Status::Ok);
    assert_eq!(created.share_count, 3);

    let first = operation.encode_share(1, 0);
    let second = operation.encode_share(1, 1);
    assert!(first.status == Status::Ok);
    assert!(second.status == Status::Ok);

    operation.reset(2);
    let first_inspection = operation.add_recovery_words(2, &first.bytes);
    assert!(first_inspection.status == Status::NotEnoughShares);
    assert!(!first_inspection.ready);
    let ready = operation.add_recovery_words(2, &second.bytes);
    assert!(ready.status == Status::Ok);
    assert!(ready.ready);

    let recovered = operation.recover_words(2);
    assert!(recovered.status == Status::Ok);
    assert_eq!(recovered.bytes, FIDELITY_TEXT.as_bytes());
}

#[test]
fn public_operation_rejects_duplicate_and_preserves_correctable_input() {
    let mut operation = new_operation();
    assert!(
        operation
            .create_words(7, b"synthetic duplicate", 2, 3)
            .status
            == Status::Ok
    );
    let first = operation.encode_share(7, 0);

    operation.reset(8);
    assert!(operation.add_recovery_words(8, &first.bytes).status == Status::NotEnoughShares);
    let duplicate = operation.add_recovery_words(8, &first.bytes);
    assert!(duplicate.status == Status::DuplicateShare);
    assert_eq!(duplicate.recovery_batch_count, 2);

    let corrected = operation.remove_recovery_batch(8, 1);
    assert!(corrected.status == Status::NotEnoughShares);
    assert_eq!(corrected.recovery_batch_count, 1);
}

#[test]
fn public_operation_rejects_trailing_mixed_sets_and_encodings() {
    let mut first_set = new_operation();
    assert!(
        first_set
            .create_words(1, b"synthetic first set", 2, 3)
            .status
            == Status::Ok
    );
    let first = first_set.encode_share(1, 0);

    let mut trailing = first.bytes.clone();
    trailing.extend_from_slice(b" abandon");
    let mut recovery = new_operation();
    assert!(recovery.add_recovery_words(2, &trailing).status == Status::MalformedInput);
    let failed = recovery.recover_words(2);
    assert!(failed.status == Status::MalformedInput);
    assert!(failed.bytes.is_empty());

    let mut second_set = new_operation();
    assert!(
        second_set
            .create_words(3, b"synthetic second set", 2, 3)
            .status
            == Status::Ok
    );
    let second = second_set.encode_share(3, 0);
    recovery.reset(4);
    assert!(recovery.add_recovery_words(4, &first.bytes).status == Status::NotEnoughShares);
    let malformed_after_valid = recovery.add_recovery_words(4, b"abandon");
    assert!(malformed_after_valid.status == Status::MalformedInput);
    assert_eq!(malformed_after_valid.recovery_batch_count, 2);
    let corrected = recovery.remove_recovery_batch(4, 1);
    assert!(corrected.status == Status::NotEnoughShares);
    assert_eq!(corrected.recovery_batch_count, 1);
    assert!(recovery.add_recovery_words(4, &second.bytes).status == Status::MixedShareSet);

    let packet = split_secret(b"synthetic mixed encoding", 1, 1, None)
        .unwrap_or_else(|error| panic!("synthetic split failed: {error}"));
    let words = encode_packet(&packet[0], Encoding::MnemoWords)
        .unwrap_or_else(|error| panic!("synthetic encode failed: {error}"));
    let base64 = encode_packet(&packet[0], Encoding::Base64url)
        .unwrap_or_else(|error| panic!("synthetic encode failed: {error}"));
    let mut mixed_encoding = new_operation();
    assert!(
        mixed_encoding
            .add_recovery(5, words.as_bytes(), ShareEncoding::Auto)
            .status
            == Status::Ok
    );
    assert!(
        mixed_encoding
            .add_recovery(5, base64.as_bytes(), ShareEncoding::Auto)
            .status
            == Status::MixedEncoding
    );

    let same_batch = format!("{words}\n\n{base64}");
    let mut mixed_batch = new_operation();
    let rejected = mixed_batch.add_recovery(6, same_batch.as_bytes(), ShareEncoding::Auto);
    assert!(rejected.status == Status::MixedEncoding);
    assert!(!rejected.ready);
    assert_eq!(rejected.recovery_batch_count, 1);
}

#[test]
fn public_operation_creates_and_recovers_every_encoding_and_released_version() {
    const ENCODINGS: &[(Encoding, ShareEncoding)] = &[
        (Encoding::Base64url, ShareEncoding::Base64url),
        (Encoding::Base58check, ShareEncoding::Base58check),
        (Encoding::MnemoWords, ShareEncoding::MnemoWords),
        (Encoding::MnemoBip39, ShareEncoding::MnemoBip39),
    ];
    for &(core_encoding, bridge_encoding) in ENCODINGS {
        let mut created = new_operation();
        assert!(
            created
                .create(1, FIDELITY_TEXT.as_bytes(), 2, 3, bridge_encoding)
                .status
                == Status::Ok
        );
        let first = created.encode_share(1, 0);
        let parsed = safeparts_core::encoding::decode_packet(
            std::str::from_utf8(&first.bytes).unwrap_or(""),
            core_encoding,
        );
        assert!(parsed.is_ok());
    }

    const FIXTURES: &[(&str, ShareEncoding)] = &[
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/share_compatibility/v1-unprotected/base64url.txt"
            ),
            ShareEncoding::Base64url,
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/share_compatibility/v1-unprotected/base58check.txt"
            ),
            ShareEncoding::Base58check,
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/share_compatibility/v1-unprotected/mnemo-words.txt"
            ),
            ShareEncoding::MnemoWords,
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/share_compatibility/v1-unprotected/mnemo-bip39.txt"
            ),
            ShareEncoding::MnemoBip39,
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/share_compatibility/v2-unprotected/base64url.txt"
            ),
            ShareEncoding::Base64url,
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/share_compatibility/v2-unprotected/base58check.txt"
            ),
            ShareEncoding::Base58check,
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/share_compatibility/v2-unprotected/mnemo-words.txt"
            ),
            ShareEncoding::MnemoWords,
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/share_compatibility/v2-unprotected/mnemo-bip39.txt"
            ),
            ShareEncoding::MnemoBip39,
        ),
    ];
    for &(fixture, manual) in FIXTURES {
        for requested in [ShareEncoding::Auto, manual] {
            let mut recovery = new_operation();
            let inspected = recovery.add_recovery(2, fixture.as_bytes(), requested);
            assert!(inspected.status == Status::Ok);
            assert!(inspected.ready);
            assert!(inspected.encoding == manual);
            assert!(recovery.recover(2).status == Status::InvalidUtf8);
        }
    }
}

#[test]
fn desktop_recovers_every_supported_surface_encoding() {
    const FIXTURES: &[(&str, &[u8])] = &[
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/surface_interoperability/cli/base64url.txt"
            ),
            b"synthetic CLI interoperability",
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/surface_interoperability/cli/base58check.txt"
            ),
            b"synthetic CLI interoperability",
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/surface_interoperability/cli/mnemo-words.txt"
            ),
            b"synthetic CLI interoperability",
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/surface_interoperability/cli/mnemo-bip39.txt"
            ),
            b"synthetic CLI interoperability",
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/surface_interoperability/tui/base64url.txt"
            ),
            b"synthetic TUI interoperability",
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/surface_interoperability/tui/base58check.txt"
            ),
            b"synthetic TUI interoperability",
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/surface_interoperability/tui/mnemo-words.txt"
            ),
            b"synthetic TUI interoperability",
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/surface_interoperability/tui/mnemo-bip39.txt"
            ),
            b"synthetic TUI interoperability",
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/surface_interoperability/web/base64url.txt"
            ),
            b"synthetic web interoperability",
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/surface_interoperability/web/base58check.txt"
            ),
            b"synthetic web interoperability",
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/surface_interoperability/web/mnemo-words.txt"
            ),
            b"synthetic web interoperability",
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/surface_interoperability/web/mnemo-bip39.txt"
            ),
            b"synthetic web interoperability",
        ),
    ];

    for &(fixture, expected) in FIXTURES {
        let mut operation = new_operation();
        let inspected = operation.add_recovery(30, fixture.as_bytes(), ShareEncoding::Auto);
        assert!(inspected.status == Status::Ok);
        assert!(inspected.ready);
        assert_eq!(operation.recover(30).bytes, expected);
    }
}

#[test]
fn public_operation_recognizes_protected_shares_without_recovering() {
    const PROTECTED: &[(&str, ShareEncoding)] = &[
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/share_compatibility/v2-passphrase-protected/base64url.txt"
            ),
            ShareEncoding::Base64url,
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/share_compatibility/v2-passphrase-protected/base58check.txt"
            ),
            ShareEncoding::Base58check,
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/share_compatibility/v2-passphrase-protected/mnemo-words.txt"
            ),
            ShareEncoding::MnemoWords,
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/share_compatibility/v2-passphrase-protected/mnemo-bip39.txt"
            ),
            ShareEncoding::MnemoBip39,
        ),
    ];
    for &(protected, expected_encoding) in PROTECTED {
        let mut operation = new_operation();
        let inspected = operation.add_recovery(3, protected.as_bytes(), ShareEncoding::Auto);
        assert!(inspected.status == Status::PassphraseRequired);
        assert!(inspected.passphrase_protected);
        assert!(!inspected.ready);
        assert!(inspected.encoding == expected_encoding);
        assert!(operation.recover(3).status == Status::PassphraseRequired);
    }
}

#[test]
fn public_operation_rejects_mixed_versions_and_honors_manual_encoding() {
    let v1 = include_str!(
        "../../safeparts_core/tests/fixtures/share_compatibility/v1-unprotected/mnemo-words.txt"
    )
    .lines()
    .next()
    .unwrap_or("");
    let v2 = include_str!(
        "../../safeparts_core/tests/fixtures/share_compatibility/v2-unprotected/mnemo-words.txt"
    )
    .lines()
    .next()
    .unwrap_or("");
    let mut mixed = new_operation();
    assert!(
        mixed
            .add_recovery(4, v1.as_bytes(), ShareEncoding::Auto)
            .status
            == Status::NotEnoughShares
    );
    assert!(
        mixed
            .add_recovery(4, v2.as_bytes(), ShareEncoding::Auto)
            .status
            == Status::MixedVersion
    );

    let base64 = include_str!(
        "../../safeparts_core/tests/fixtures/share_compatibility/v2-unprotected/base64url.txt"
    );
    let mut wrong_manual = new_operation();
    assert!(
        wrong_manual
            .add_recovery(5, base64.as_bytes(), ShareEncoding::MnemoWords)
            .status
            == Status::MalformedInput
    );
}

#[test]
fn public_operation_reports_unsupported_versions_separately() {
    let packet = split_secret(b"synthetic unsupported version", 1, 1, None)
        .unwrap_or_else(|error| panic!("synthetic split failed: {error}"));
    let mut binary = packet[0]
        .encode_binary()
        .unwrap_or_else(|error| panic!("synthetic packet encode failed: {error}"));
    binary[4] = 99;
    let encoded = base64::engine::general_purpose::URL_SAFE_NO_PAD.encode(binary);
    let mut operation = new_operation();
    let inspected = operation.add_recovery(10, encoded.as_bytes(), ShareEncoding::Base64url);
    assert!(inspected.status == Status::UnsupportedVersion);
    assert!(!inspected.ready);
    assert_eq!(inspected.recovery_batch_count, 1);
    assert!(operation.recover(10).status == Status::UnsupportedVersion);

    let exact_cxx_fixture = b"U01OMWMAAgMBrHCYZ3AswOEZZ2pD18UoyAAAAE4PXdVG9ykm_tyf_J5-HJ-_0WtdkvNhn-0vZQL6QwI6H7UZR6ES2tASrurEc-tXOUXN_QPIZSMQAQ1BHoHSBc8k5MjGtaOkiHOGApBppcI";
    let mut exact_operation = new_operation();
    assert!(
        exact_operation
            .add_recovery(11, exact_cxx_fixture, ShareEncoding::Base64url)
            .status
            == Status::UnsupportedVersion
    );
}

#[test]
fn public_operation_rejects_reconstructed_non_utf8_without_returning_bytes() {
    let packets = split_secret(&[0xff, 0xfe, 0xfd], 2, 3, None)
        .unwrap_or_else(|error| panic!("synthetic split failed: {error}"));
    let first = encode_packet(&packets[0], Encoding::MnemoWords)
        .unwrap_or_else(|error| panic!("synthetic encode failed: {error}"));
    let second = encode_packet(&packets[1], Encoding::MnemoWords)
        .unwrap_or_else(|error| panic!("synthetic encode failed: {error}"));

    let mut operation = new_operation();
    assert!(operation.add_recovery_words(1, first.as_bytes()).status == Status::NotEnoughShares);
    assert!(operation.add_recovery_words(1, second.as_bytes()).status == Status::Ok);
    let rejected = operation.recover_words(1);
    assert!(rejected.status == Status::InvalidUtf8);
    assert!(rejected.bytes.is_empty());
    assert!(operation.recovered_text(1).status == Status::NotEnoughShares);
}

#[test]
fn public_operation_covers_threshold_endpoints_and_reordered_subsets() {
    for (threshold, share_count) in [(1, 1), (1, 255), (255, 255)] {
        let mut operation = new_operation();
        let created = operation.create(20, b"x", threshold, share_count, ShareEncoding::Base64url);
        assert!(created.status == Status::Ok);
        assert_eq!(created.threshold, threshold);
        assert_eq!(created.share_count, u16::from(share_count));
        assert!(
            operation
                .encode_share(20, u16::from(share_count - 1))
                .status
                == Status::Ok
        );
    }

    let mut created = new_operation();
    assert!(
        created
            .create(
                21,
                b"shuffled non-leading subset",
                3,
                5,
                ShareEncoding::MnemoWords
            )
            .status
            == Status::Ok
    );
    let fifth = created.encode_share(21, 4);
    let second = created.encode_share(21, 1);
    let fourth = created.encode_share(21, 3);
    let mut recovery = new_operation();
    for share in [&fifth.bytes, &second.bytes] {
        assert!(
            recovery.add_recovery(22, share, ShareEncoding::Auto).status == Status::NotEnoughShares
        );
    }
    let ready = recovery.add_recovery(22, &fourth.bytes, ShareEncoding::Auto);
    assert!(ready.status == Status::Ok);
    assert!(ready.ready);
    assert_eq!(recovery.recover(22).bytes, b"shuffled non-leading subset");

    let mut over_count_source = new_operation();
    assert!(
        over_count_source
            .create(23, b"over count", 1, 2, ShareEncoding::Base64url)
            .status
            == Status::Ok
    );
    let first = over_count_source.encode_share(23, 0);
    let mut over_count = new_operation();
    assert!(
        over_count
            .add_recovery(24, &first.bytes, ShareEncoding::Auto)
            .status
            == Status::Ok
    );
    assert!(
        over_count
            .add_recovery(24, &first.bytes, ShareEncoding::Auto)
            .status
            == Status::DuplicateShare
    );
    assert!(
        over_count
            .add_recovery(24, &first.bytes, ShareEncoding::Auto)
            .status
            == Status::TooManyShares
    );
}

fn reinspect_protected_batches(batch_bytes: usize) {
    const SECRET: &[u8] = b"synthetic reinspection";
    const PASS: &[u8] = b"synthetic passphrase";
    let packets = split_secret(SECRET, 2, 10, Some(PASS))
        .unwrap_or_else(|_| panic!("protected split failed"));
    let mut inputs = packets
        .iter()
        .map(|packet| {
            let mut input = encode_packet(packet, Encoding::Base64url)
                .unwrap_or_else(|_| panic!("protected encoding failed"))
                .into_bytes();
            assert!(input.len() <= batch_bytes);
            input.resize(batch_bytes, b' ');
            input
        })
        .collect::<Vec<_>>();
    let mut operation = new_operation();
    let inspect_and_recover = |operation: &mut Operation, generation, inputs: &[Vec<u8>]| {
        let inspected = replace_recovery(operation, generation, inputs, ShareEncoding::Auto);
        assert!(inspected.status == Status::PassphraseRequired);
        assert_eq!(inspected.generation, generation);
        assert_eq!(inspected.supplied_count, 10);
        assert_eq!(inspected.recovery_batch_count, 10);
        assert!(inspected.encoding == ShareEncoding::Base64url);
        assert!(operation.recovered_bytes(generation).status == Status::NotEnoughShares);
        let recovered = operation.recover_bytes_with_passphrase(generation, PASS);
        assert!(recovered.status == Status::Ok);
        assert!(recovered.bytes == SECRET);
    };
    inspect_and_recover(&mut operation, 1, &inputs);

    if batch_bytes == 16 * 1_048_576 {
        // A valid whitespace edit is still a different replacement at the limit.
        inputs[9][batch_bytes - 1] = b'\t';
        let changed = replace_recovery(&mut operation, 2, &inputs, ShareEncoding::Auto);
        assert!(changed.status == Status::ResourceLimit);
        assert!(operation.recovered_bytes(2).bytes == SECRET);
        inputs[9][batch_bytes - 1] = b' ';

        inputs.swap(0, 1);
        let reordered = replace_recovery(&mut operation, 2, &inputs, ShareEncoding::Auto);
        assert!(reordered.status == Status::ResourceLimit);
        inputs.swap(0, 1);
        let manual = replace_recovery(&mut operation, 2, &inputs, ShareEncoding::Base64url);
        assert!(manual.status == Status::ResourceLimit);

        const TOTAL: u64 = 160 * 1_048_576;
        for (bytes, batches) in [(TOTAL - 1, 10), (TOTAL, 9)] {
            let begun = operation.begin_recovery_replace(2, bytes, batches, ShareEncoding::Auto);
            assert!(begun.status == Status::Ok);
            assert!(operation.stage_recovery_batch(2, &inputs[0]).status == Status::ResourceLimit);
        }
        let begin = |operation: &mut Operation| {
            let begun = operation.begin_recovery_replace(2, TOTAL, 10, ShareEncoding::Auto);
            assert!(begun.status == Status::Ok);
            assert!(operation.stage_recovery_batch(2, &inputs[0]).status == Status::Ok);
        };
        begin(&mut operation);
        assert!(operation.finish_recovery_replace(2).status == Status::ResourceLimit);
        begin(&mut operation);
        assert!(operation.stage_recovery_batch(3, &inputs[1]).status == Status::ResourceLimit);
        begin(&mut operation);
        let cancelled = operation.begin_recovery_replace(3, TOTAL + 1, 10, ShareEncoding::Auto);
        assert!(cancelled.status == Status::RetainedInputTooLarge);
        assert!(operation.finish_recovery_replace(2).status == Status::UnsupportedInput);
        assert!(operation.recovered_bytes(2).bytes == SECRET);

        #[cfg(feature = "capacity-test-hooks")]
        for failpoint in [
            CapacityFailpoint::RecoveryRetain,
            CapacityFailpoint::RecoveryParse,
        ] {
            operation.set_capacity_failpoint(failpoint);
            let failed = replace_recovery(&mut operation, 2, &inputs, ShareEncoding::Auto);
            assert!(failed.status == Status::ResourceLimit);
            assert!(operation.recovered_bytes(2).bytes == SECRET);
        }

        begin(&mut operation);
        for input in &inputs[1..] {
            assert!(operation.stage_recovery_batch(2, input).status == Status::Ok);
        }
        assert!(operation.recovered_bytes(2).bytes == SECRET);
        assert!(operation.recover_bytes_with_passphrase(3, PASS).status == Status::Ok);
        assert!(operation.finish_recovery_replace(2).status == Status::UnsupportedInput);
        assert!(operation.recovered_bytes(3).bytes == SECRET);
    }

    inspect_and_recover(&mut operation, 4, &inputs);

    // A passphrase edit cannot finish a partial replacement, including an exact repeat.
    let total = inputs.iter().map(Vec::len).sum::<usize>() as u64;
    let begun = operation.begin_recovery_replace(5, total, 10, ShareEncoding::Auto);
    assert!(begun.status == Status::Ok);
    assert!(operation.stage_recovery_batch(5, &inputs[0]).status == Status::Ok);
    assert!(operation.refresh_protected_inspection(6).status == Status::UnsupportedInput);
    assert!(operation.finish_recovery_replace(5).status == Status::UnsupportedInput);
    assert!(operation.recovered_bytes(4).bytes == SECRET);

    let refreshed = operation.refresh_protected_inspection(7);
    assert_eq!(refreshed.generation, 7);
    assert!(refreshed.status == Status::PassphraseRequired);
    assert!(refreshed.passphrase_protected && !refreshed.ready);
    assert!(refreshed.encoding == ShareEncoding::Base64url);
    assert_eq!(refreshed.threshold, 2);
    assert_eq!(refreshed.share_count, 10);
    assert_eq!(refreshed.supplied_count, 10);
    assert_eq!(refreshed.recovery_batch_count, 10);
    assert!(operation.recovered_bytes(7).status == Status::NotEnoughShares);
    assert!(operation.recovered_text(7).status == Status::NotEnoughShares);
    assert!(operation.recover(7).status == Status::PassphraseRequired);
    assert!(operation.recover_bytes_with_passphrase(9, PASS).bytes == SECRET);
    assert!(operation.refresh_protected_inspection(8).status == Status::UnsupportedInput);
    assert!(operation.recovered_bytes(9).bytes == SECRET);
}

#[test]
fn refresh_requires_a_current_protected_inspection_and_a_new_generation() {
    let mut operation = new_operation();
    let reject = |operation: &mut Operation, generation| {
        let rejected = operation.refresh_protected_inspection(generation);
        assert!(rejected.status == Status::UnsupportedInput);
        assert_eq!(rejected.generation, generation);
        assert!(!rejected.ready && !rejected.passphrase_protected);
    };
    reject(&mut operation, 1);
    let plain = include_bytes!(
        "../../safeparts_core/tests/fixtures/share_compatibility/v2-unprotected/base64url.txt"
    );
    assert!(operation.add_recovery(2, plain, ShareEncoding::Auto).ready);
    reject(&mut operation, 3);

    operation.reset(4);
    let protected = include_bytes!(
        "../../safeparts_core/tests/fixtures/share_compatibility/v2-passphrase-protected/base64url.txt"
    );
    let inspected = operation.add_recovery(5, protected, ShareEncoding::Base64url);
    assert!(inspected.status == Status::PassphraseRequired);
    reject(&mut operation, 4);
    reject(&mut operation, 5);
    assert!(operation.refresh_protected_inspection(7).status == Status::PassphraseRequired);
    reject(&mut operation, 6);
    let invalid = operation.add_recovery(8, b"!", ShareEncoding::Base64url);
    assert!(invalid.status == Status::MalformedInput);
    reject(&mut operation, 9);
    assert!(operation.recover(9).status == Status::MalformedInput);
}

#[test]
fn protected_reinspection_after_passphrase_edit_allows_recovery() {
    reinspect_protected_batches(1024);
}

#[test]
#[ignore = "run in isolation at the 160 MiB retained-input limit"]
fn protected_reinspection_at_retained_limit_allows_recovery() {
    reinspect_protected_batches(16 * 1_048_576);
}

#[test]
#[ignore = "run through the fresh-process desktop capacity evidence task"]
fn exact_retained_recovery_limit_is_transactional_and_recovers_maximum_secret() {
    const RETAINED_LIMIT: usize = 160 * 1_048_576;
    const SHARE_COUNT: usize = 16;
    let secret = (0..1_048_576usize)
        .map(|index| ((index * 131 + 17) % 251) as u8)
        .collect::<Vec<_>>();
    let expected_hash = Sha256::digest(&secret);
    let packets = split_secret(&secret, 2, SHARE_COUNT as u8, None)
        .unwrap_or_else(|error| panic!("maximum retained split failed: {error}"));
    let generated_packet_bytes = packets
        .iter()
        .map(|packet| {
            packet
                .encode_binary()
                .unwrap_or_else(|error| panic!("packet encoding failed: {error}"))
                .len()
        })
        .sum::<usize>();
    let mut shares = packets
        .iter()
        .map(|packet| {
            encode_packet(packet, Encoding::Base64url)
                .unwrap_or_else(|error| panic!("maximum retained encode failed: {error}"))
                .into_bytes()
        })
        .collect::<Vec<_>>();
    let encoded_non_whitespace_bytes = shares.iter().map(Vec::len).sum::<usize>();
    let dwell = || std::thread::sleep(std::time::Duration::from_millis(500));
    let target_batch = RETAINED_LIMIT / SHARE_COUNT;
    assert_eq!(target_batch * SHARE_COUNT, RETAINED_LIMIT);
    for share in &mut shares {
        assert!(share.len() < target_batch);
        share.resize(target_batch, b' ');
    }
    assert_eq!(shares.iter().map(Vec::len).sum::<usize>(), RETAINED_LIMIT);
    eprintln!(
        "capacity_facts raw_source_shares_bytes={RETAINED_LIMIT} encoded_non_whitespace_bytes={encoded_non_whitespace_bytes} generated_packet_bytes={generated_packet_bytes} decoded_packet_bytes={generated_packet_bytes} secret_bytes={} supplied_unique_shares={SHARE_COUNT} retained_limit_bytes={RETAINED_LIMIT}",
        secret.len()
    );

    shares[0].pop();
    {
        let mut below = new_operation();
        let inspected = replace_recovery(&mut below, 1, &shares, ShareEncoding::Base64url);
        assert!(inspected.status == Status::Ok);
        assert_eq!(inspected.supplied_count, SHARE_COUNT as u16);
        assert_eq!(
            Sha256::digest(&below.recover_bytes_with_passphrase(2, &[]).bytes),
            expected_hash
        );
    }
    shares[0].push(b' ');
    eprintln!(
        "capacity_phase=below_retained_complete retained_bytes={}",
        RETAINED_LIMIT - 1
    );
    dwell();
    eprintln!("capacity_phase=exact_retained_begin retained_bytes={RETAINED_LIMIT}");
    dwell();
    let mut operation = new_operation();
    let inspected = replace_recovery(&mut operation, 1, &shares, ShareEncoding::Base64url);
    assert!(inspected.status == Status::Ok);
    assert_eq!(inspected.supplied_count, SHARE_COUNT as u16);
    let recovered = operation.recover_bytes_with_passphrase(2, &[]);
    assert!(recovered.status == Status::Ok);
    assert_eq!(recovered.bytes.len(), secret.len());
    assert_eq!(Sha256::digest(&recovered.bytes), expected_hash);
    eprintln!(
        "capacity_phase=exact_retained_recovered supplied={} secret_bytes={} sha256={expected_hash:x}",
        inspected.supplied_count,
        recovered.bytes.len(),
    );
    dwell();

    shares[0].push(b' ');
    let rejected = replace_recovery(&mut operation, 3, &shares, ShareEncoding::Base64url);
    eprintln!("capacity_phase=above_limit status={}", rejected.status.repr);
    dwell();
    assert!(rejected.status == Status::RetainedInputTooLarge);
    let preserved = operation.recover_bytes_with_passphrase(4, &[]);
    eprintln!("capacity_phase=preserved status={}", preserved.status.repr);
    dwell();
    assert!(preserved.status == Status::Ok);
    assert_eq!(Sha256::digest(&preserved.bytes), expected_hash);
    eprintln!("capacity_phase=above_limit_preserved");
    dwell();
}

#[test]
#[ignore = "run through the fresh-process desktop capacity evidence task"]
fn maximum_base64_replacement_recovers_exact_bytes() {
    let secret = vec![0x5a; 1_048_576];
    let mut operation = new_operation();
    assert!(
        operation
            .create(1, &secret, 2, 16, ShareEncoding::Base64url)
            .status
            == Status::Ok
    );
    let mut shares = Vec::new();
    for index in 0..16 {
        let encoded = operation.encode_share(1, index);
        assert!(encoded.status == Status::Ok);
        shares.push(encoded.bytes);
    }
    let inspected = replace_recovery(&mut operation, 2, &shares, ShareEncoding::Auto);
    assert!(inspected.status == Status::Ok);
    assert_eq!(inspected.supplied_count, 16);
    let recovered = operation.recover(3);
    assert!(recovered.status == Status::Ok);
    assert_eq!(recovered.bytes, secret);
}

#[test]
fn declared_255_sets_recover_from_small_subsets_in_every_encoding() {
    for encoding in [
        ShareEncoding::Base64url,
        ShareEncoding::Base58check,
        ShareEncoding::MnemoWords,
        ShareEncoding::MnemoBip39,
    ] {
        let packets = split_secret(b"synthetic declared 255", 2, 255, None)
            .unwrap_or_else(|error| panic!("declared-255 split failed: {error}"));
        let core_encoding = match encoding {
            ShareEncoding::Base64url => Encoding::Base64url,
            ShareEncoding::Base58check => Encoding::Base58check,
            ShareEncoding::MnemoWords => Encoding::MnemoWords,
            ShareEncoding::MnemoBip39 => Encoding::MnemoBip39,
            ShareEncoding::Auto => unreachable!(),
            _ => unreachable!(),
        };
        let shares = packets[..2]
            .iter()
            .map(|packet| {
                encode_packet(packet, core_encoding)
                    .unwrap_or_else(|error| panic!("declared-255 encode failed: {error}"))
                    .into_bytes()
            })
            .collect::<Vec<_>>();
        let mut operation = new_operation();
        let inspected = replace_recovery(&mut operation, 1, &shares, ShareEncoding::Auto);
        assert!(inspected.status == Status::Ok);
        assert_eq!(inspected.share_count, 255);
        assert_eq!(inspected.supplied_count, 2);
        assert_eq!(operation.recover(2).bytes, b"synthetic declared 255");
    }
}

#[test]
fn maximum_supplied_count_recovers_without_using_declared_count_for_volume() {
    let packets = split_secret(b"x", 1, 255, None)
        .unwrap_or_else(|error| panic!("maximum-count split failed: {error}"));
    let shares = packets
        .iter()
        .map(|packet| {
            encode_packet(packet, Encoding::Base64url)
                .unwrap_or_else(|error| panic!("maximum-count encode failed: {error}"))
                .into_bytes()
        })
        .collect::<Vec<_>>();
    let mut operation = new_operation();
    let inspected = replace_recovery(&mut operation, 1, &shares, ShareEncoding::Auto);
    assert!(inspected.status == Status::Ok);
    assert_eq!(inspected.supplied_count, 255);
    assert_eq!(operation.recover(2).bytes, b"x");
}

fn run_maximum_pairwise_case(encoding: ShareEncoding, protected: bool, byte: u8) {
    eprintln!(
        "capacity_phase=create_begin encoding={} protected={protected}",
        encoding.repr
    );
    let secret = vec![byte; 1_048_576];
    let passphrase = protected.then_some(b"synthetic pairwise passphrase".as_slice());
    let mut operation = new_operation();
    let created = operation.create_with_passphrase(
        1,
        &secret,
        2,
        2,
        encoding,
        passphrase.unwrap_or_default(),
    );
    assert!(created.status == Status::Ok);
    eprintln!("capacity_phase=create_complete");
    let first = operation.encode_share(1, 0).bytes;
    eprintln!("capacity_phase=first_encode_complete bytes={}", first.len());
    let second = operation.encode_share(1, 1).bytes;
    eprintln!(
        "capacity_phase=second_encode_complete bytes={}",
        second.len()
    );
    let shares = [first, second];
    let inspected = replace_recovery(&mut operation, 2, &shares, ShareEncoding::Auto);
    eprintln!(
        "capacity_phase=inspection_complete status={}",
        inspected.status.repr
    );
    assert!(
        inspected.status
            == if protected {
                Status::PassphraseRequired
            } else {
                Status::Ok
            }
    );
    let recovered = operation.recover_bytes_with_passphrase(3, passphrase.unwrap_or_default());
    eprintln!(
        "capacity_phase=recovery_result status={} bytes={}",
        recovered.status.repr,
        recovered.bytes.len()
    );
    assert!(recovered.status == Status::Ok);
    assert_eq!(recovered.bytes, secret);
    eprintln!(
        "capacity_phase=recovery_complete bytes={}",
        recovered.bytes.len()
    );
}

#[test]
#[ignore = "run through the fresh-process desktop capacity evidence task"]
fn maximum_base64url_text_unprotected_recovers_exact_bytes() {
    run_maximum_pairwise_case(ShareEncoding::Base64url, false, b't');
}

#[test]
#[ignore = "run through the fresh-process desktop capacity evidence task"]
fn maximum_base58check_binary_protected_recovers_exact_bytes() {
    run_maximum_pairwise_case(ShareEncoding::Base58check, true, 0xff);
}

#[test]
#[ignore = "run through the fresh-process desktop capacity evidence task"]
fn maximum_words_text_protected_recovers_exact_bytes() {
    run_maximum_pairwise_case(ShareEncoding::MnemoWords, true, b'u');
}

#[test]
#[ignore = "run through the fresh-process desktop capacity evidence task"]
fn maximum_bip39_binary_unprotected_recovers_exact_bytes() {
    run_maximum_pairwise_case(ShareEncoding::MnemoBip39, false, 0x00);
}

#[test]
fn public_operation_keeps_maximum_create_exportable_in_every_encoding() {
    const ENCODINGS: &[ShareEncoding] = &[
        ShareEncoding::Base64url,
        ShareEncoding::Base58check,
        ShareEncoding::MnemoWords,
        ShareEncoding::MnemoBip39,
    ];
    let maximum_secret = vec![b'm'; 1_048_576];
    for &encoding in ENCODINGS {
        let mut operation = new_operation();
        assert!(
            operation
                .create(25, &maximum_secret, 2, 16, encoding)
                .status
                == Status::Ok
        );
        if encoding == ShareEncoding::MnemoWords {
            for index in 0..16 {
                let share = operation.encode_share(25, index);
                assert!(share.status == Status::Ok);
                assert!(!share.bytes.is_empty());
                assert!(share.bytes.len() <= 8 * 1_048_576);
            }
        }
    }

    // Exercise both ends of the identity range for every encoder without turning
    // this correctness test into the exhaustive maximum-workload benchmark owned
    // by issue 147 (BIP-39 maximum output contains tens of thousands of frames).
    let representative_secret = vec![b'r'; 1_024];
    for &encoding in ENCODINGS {
        let mut operation = new_operation();
        assert!(
            operation
                .create(26, &representative_secret, 2, 16, encoding)
                .status
                == Status::Ok
        );
        for index in [0, 15] {
            let share = operation.encode_share(26, index);
            assert!(share.status == Status::Ok);
            assert!(!share.bytes.is_empty());
        }
    }
}

#[test]
fn public_operation_enforces_create_admission_before_core_work() {
    let mut operation = new_operation();
    assert!(operation.create_words(1, b"", 2, 3).status == Status::EmptySecret);
    assert!(operation.create_words(2, &[b'x'; 1_048_577], 2, 3).status == Status::SecretTooLarge);
    assert!(
        operation.create_words(3, &[b'x'; 70_000], 2, 241).status == Status::LogicalVolumeTooLarge
    );

    let admitted = operation.create_words(4, &[b'x'; 1_048_576], 2, 16);
    assert!(admitted.status == Status::Ok);
    let encoded = operation.encode_share(4, 0);
    assert!(encoded.status == Status::Ok);
    assert!(encoded.bytes.len() <= 8 * 1_048_576);
    assert!(
        operation.create_words(5, &[b'x'; 1_048_576], 2, 17).status
            == Status::LogicalVolumeTooLarge
    );
}

#[test]
fn public_operation_preflights_dense_compact_decoder_storage() {
    const DENSE_BYTES: usize = 8 * 1_048_576;
    for (encoding, byte) in [
        (ShareEncoding::Base64url, b'A'),
        (ShareEncoding::Base58check, b'1'),
    ] {
        let mut operation = new_operation();
        let dense = vec![byte; DENSE_BYTES];
        let mut retained_count = 0;
        loop {
            let result = operation.add_recovery(9, &dense, encoding);
            if result.status == Status::ResourceLimit {
                assert_eq!(usize::from(result.recovery_batch_count), retained_count);
                assert!(retained_count < 20);
                break;
            }
            assert!(result.status == Status::MalformedInput);
            retained_count += 1;
            assert_eq!(usize::from(result.recovery_batch_count), retained_count);
            assert!(
                retained_count < 20,
                "resource admission did not precede retained-input limit"
            );
        }
    }
}

#[test]
fn public_operation_bounds_paste_tokens_and_recovery_memory() {
    let mut operation = new_operation();
    assert!(operation.create_words(0, &[b'm'; 1_048_576], 2, 16).status == Status::Ok);
    let too_large = vec![b'x'; 16 * 1_048_576 + 1];
    let rejected = operation.add_recovery_words(1, &too_large);
    assert!(rejected.status == Status::PasteTooLarge);
    assert_eq!(rejected.recovery_batch_count, 0);

    let too_many_tokens = "x ".repeat(1_048_577);
    let rejected = operation.add_recovery_words(2, too_many_tokens.as_bytes());
    assert!(rejected.status == Status::TokenLimit);
    assert_eq!(rejected.recovery_batch_count, 0);

    let maximum_batch = vec![b'x'; 16 * 1_048_576];
    let mut retained_count = 0;
    loop {
        let result = operation.add_recovery_words(3, &maximum_batch);
        if result.status == Status::ResourceLimit {
            assert_eq!(usize::from(result.recovery_batch_count), retained_count);
            assert!(retained_count < 10);
            break;
        }
        assert!(result.status == Status::MalformedInput);
        retained_count += 1;
        assert_eq!(usize::from(result.recovery_batch_count), retained_count);
    }

    // The conservative process budget may reject adversarial recovery text
    // before the independent 160 MiB retained-input ceiling. Rejection must not
    // retain the incoming batch.
    let rejected = operation.add_recovery_words(3, &maximum_batch);
    assert!(rejected.status == Status::ResourceLimit);
    assert_eq!(usize::from(rejected.recovery_batch_count), retained_count);
}

#[test]
fn protected_operation_preserves_exact_passphrase_and_safe_failures_in_all_encodings() {
    const SECRET: &[u8] = b"synthetic protected desktop secret";
    const PASSPHRASE: &[u8] = "  cafe\u{301} 🔐  ".as_bytes();
    for encoding in [
        ShareEncoding::Base64url,
        ShareEncoding::Base58check,
        ShareEncoding::MnemoWords,
        ShareEncoding::MnemoBip39,
    ] {
        let mut operation = new_operation();
        let created = operation.create_with_passphrase(1, SECRET, 2, 3, encoding, PASSPHRASE);
        assert!(created.status == Status::Ok);
        let first = operation.encode_share(1, 0);
        let second = operation.encode_share(1, 1);

        operation.reset(2);
        operation.add_recovery(2, &first.bytes, ShareEncoding::Auto);
        let inspected = operation.add_recovery(2, &second.bytes, ShareEncoding::Auto);
        assert!(inspected.status == Status::PassphraseRequired);
        assert!(inspected.passphrase_protected);
        assert!(!inspected.ready);

        let missing = operation.recover_with_passphrase(2, b"");
        assert!(missing.status == Status::PassphraseRequired);
        assert!(missing.bytes.is_empty());
        let wrong = operation.recover_with_passphrase(2, "  cafe 🔐  ".as_bytes());
        assert!(wrong.status == Status::IntegrityFailure);
        assert!(wrong.bytes.is_empty());
        let recovered = operation.recover_with_passphrase(2, PASSPHRASE);
        assert!(recovered.status == Status::Ok);
        assert_eq!(recovered.bytes, SECRET);
    }
}

#[test]
fn failed_protected_retry_clears_previously_recovered_text() {
    const SECRET: &[u8] = b"synthetic stale recovery regression";
    const PASSPHRASE: &[u8] = b"correct synthetic passphrase";

    let mut operation = new_operation();
    assert!(
        operation
            .create_with_passphrase(1, SECRET, 2, 3, ShareEncoding::Base64url, PASSPHRASE,)
            .status
            == Status::Ok
    );
    let first = operation.encode_share(1, 0);
    let second = operation.encode_share(1, 1);

    operation.reset(2);
    operation.add_recovery(2, &first.bytes, ShareEncoding::Auto);
    assert!(
        operation
            .add_recovery(2, &second.bytes, ShareEncoding::Auto)
            .status
            == Status::PassphraseRequired
    );
    let recovered = operation.recover_with_passphrase(2, PASSPHRASE);
    assert!(recovered.status == Status::Ok);
    assert_eq!(recovered.bytes, SECRET);
    assert_eq!(operation.recovered_text(2).bytes, SECRET);

    let failed = operation.recover_with_passphrase(3, b"wrong synthetic passphrase");
    assert!(failed.status == Status::IntegrityFailure);
    assert!(failed.bytes.is_empty());
    let stale = operation.recovered_text(3);
    assert!(stale.status == Status::NotEnoughShares);
    assert!(stale.bytes.is_empty());
}

#[test]
fn passphrase_utf8_and_inclusive_byte_boundary_are_enforced_publicly() {
    let invalid_utf8 = [0xff];
    let mut invalid = new_operation();
    assert!(
        invalid
            .create_with_passphrase(
                1,
                b"synthetic invalid utf8",
                1,
                1,
                ShareEncoding::Base64url,
                &invalid_utf8,
            )
            .status
            == Status::InvalidUtf8
    );
    assert!(invalid.recover_with_passphrase(1, &invalid_utf8).status == Status::InvalidUtf8);

    let maximum = vec![b'x'; 1_048_576];
    let mut boundary = new_operation();
    assert!(
        boundary
            .create_with_passphrase(
                2,
                b"synthetic exact passphrase boundary",
                1,
                1,
                ShareEncoding::Base64url,
                &maximum,
            )
            .status
            == Status::Ok
    );
}

#[test]
fn passphrases_over_the_inclusive_limit_are_rejected() {
    let too_large = vec![b'x'; 1_048_577];
    let mut operation = new_operation();
    let created = operation.create_with_passphrase(
        1,
        b"synthetic limit",
        1,
        1,
        ShareEncoding::Base64url,
        &too_large,
    );
    assert!(created.status == Status::PassphraseTooLarge);
    assert!(operation.recover_with_passphrase(2, &too_large).status == Status::PassphraseTooLarge);
}

#[test]
fn desktop_recovers_every_protected_supported_surface_encoding() {
    const PASS: &[u8] = b"issue-142 synthetic interoperability passphrase";
    const FIXTURES: &[(&str, &[u8])] = &[
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/protected_surface_interoperability/cli/base64url.txt"
            ),
            b"synthetic protected CLI interoperability",
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/protected_surface_interoperability/cli/base58check.txt"
            ),
            b"synthetic protected CLI interoperability",
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/protected_surface_interoperability/cli/mnemo-words.txt"
            ),
            b"synthetic protected CLI interoperability",
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/protected_surface_interoperability/cli/mnemo-bip39.txt"
            ),
            b"synthetic protected CLI interoperability",
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/protected_surface_interoperability/tui/base64url.txt"
            ),
            b"synthetic protected TUI interoperability",
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/protected_surface_interoperability/tui/base58check.txt"
            ),
            b"synthetic protected TUI interoperability",
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/protected_surface_interoperability/tui/mnemo-words.txt"
            ),
            b"synthetic protected TUI interoperability",
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/protected_surface_interoperability/tui/mnemo-bip39.txt"
            ),
            b"synthetic protected TUI interoperability",
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/protected_surface_interoperability/wasm/base64url.txt"
            ),
            b"synthetic protected WASM interoperability",
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/protected_surface_interoperability/wasm/base58check.txt"
            ),
            b"synthetic protected WASM interoperability",
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/protected_surface_interoperability/wasm/mnemo-words.txt"
            ),
            b"synthetic protected WASM interoperability",
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/protected_surface_interoperability/wasm/mnemo-bip39.txt"
            ),
            b"synthetic protected WASM interoperability",
        ),
    ];
    for &(fixture, expected) in FIXTURES {
        let mut operation = new_operation();
        let inspected = operation.add_recovery(80, fixture.as_bytes(), ShareEncoding::Auto);
        assert!(inspected.status == Status::PassphraseRequired);
        assert!(inspected.passphrase_protected);
        let recovered = operation.recover_with_passphrase(80, PASS);
        assert!(recovered.status == Status::Ok);
        assert_eq!(recovered.bytes, expected);
    }
}

#[test]
fn released_protected_fixture_recovers_exact_binary_and_metadata() {
    const PASS: &[u8] = b"issue-60 synthetic fixture passphrase";
    const EXPECTED: &[u8] = b"\xffSafeparts V2 protected synthetic Secret\0\x01\x02\n";
    const FIXTURES: &[(&str, ShareEncoding)] = &[
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/share_compatibility/v2-passphrase-protected/base64url.txt"
            ),
            ShareEncoding::Base64url,
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/share_compatibility/v2-passphrase-protected/base58check.txt"
            ),
            ShareEncoding::Base58check,
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/share_compatibility/v2-passphrase-protected/mnemo-words.txt"
            ),
            ShareEncoding::MnemoWords,
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/share_compatibility/v2-passphrase-protected/mnemo-bip39.txt"
            ),
            ShareEncoding::MnemoBip39,
        ),
    ];
    for &(fixture, encoding) in FIXTURES {
        for requested in [ShareEncoding::Auto, encoding] {
            let mut op = new_operation();
            let inspected = op.add_recovery(90, fixture.as_bytes(), requested);
            assert!(inspected.status == Status::PassphraseRequired);
            assert!(inspected.passphrase_protected);
            assert!(inspected.encoding == encoding);
            let recovered = op.recover_bytes_with_passphrase(90, PASS);
            assert!(recovered.status == Status::Ok);
            assert_eq!(recovered.bytes, EXPECTED);
            let text = op.recovered_text(91);
            assert!(text.status == Status::InvalidUtf8);
            assert!(text.bytes.is_empty());
        }
    }
}

#[test]
fn byte_creation_round_trips_binary_in_every_encoding_with_and_without_protection() {
    let secret = b"\0\xff\xfe\r\nexact-binary";
    for encoding in [
        ShareEncoding::Base64url,
        ShareEncoding::Base58check,
        ShareEncoding::MnemoWords,
        ShareEncoding::MnemoBip39,
    ] {
        for passphrase in [&b""[..], &b"exact passphrase"[..]] {
            let mut operation = new_operation();
            let created = operation.create_with_passphrase(1, secret, 2, 3, encoding, passphrase);
            assert!(created.status == Status::Ok);
            let first = operation.encode_share(1, 0);
            let first_again = operation.encode_share(1, 0);
            let second = operation.encode_share(1, 1);
            assert_eq!(first.bytes, first_again.bytes);
            operation.reset(2);
            operation.add_recovery(2, &first.bytes, ShareEncoding::Auto);
            let inspected = operation.add_recovery(2, &second.bytes, ShareEncoding::Auto);
            assert!(matches!(
                inspected.status,
                Status::Ok | Status::PassphraseRequired
            ));
            let recovered = operation.recover_bytes_with_passphrase(2, passphrase);
            assert!(recovered.status == Status::Ok);
            assert_eq!(recovered.bytes, secret);
            assert_eq!(operation.recovered_bytes(2).bytes, secret);
            assert!(operation.recovered_text(2).status == Status::InvalidUtf8);
        }
    }
}

#[test]
fn valid_empty_legacy_recovery_is_present_and_failed_retry_clears_it() {
    let packets = match split_secret(b"", 1, 1, None) {
        Ok(packets) => packets,
        Err(error) => panic!("synthetic empty legacy packet failed: {error}"),
    };
    let encoded = match encode_packet(&packets[0], Encoding::Base64url) {
        Ok(encoded) => encoded,
        Err(error) => panic!("empty fixture encoding failed: {error}"),
    };
    let mut operation = new_operation();
    assert!(
        operation
            .add_recovery(1, encoded.as_bytes(), ShareEncoding::Auto)
            .status
            == Status::Ok
    );
    let recovered = operation.recover_bytes_with_passphrase(1, b"");
    assert!(recovered.status == Status::Ok);
    assert!(recovered.bytes.is_empty());
    assert!(operation.recovered_bytes(1).status == Status::Ok);
    assert!(operation.recovered_text(1).status == Status::Ok);

    operation.add_recovery(2, b"malformed", ShareEncoding::Auto);
    assert!(operation.recovered_bytes(2).status == Status::NotEnoughShares);
}

#[test]
fn desktop_recovers_foreign_binary_fixtures_in_auto_and_manual_modes() {
    const SECRET: &[u8] = include_bytes!(
        "../../safeparts_core/tests/fixtures/binary_surface_interoperability/secret.bin"
    );
    const FIXTURES: &[(&str, ShareEncoding)] = &[
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/binary_surface_interoperability/cli/base64url.txt"
            ),
            ShareEncoding::Base64url,
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/binary_surface_interoperability/cli/base58check.txt"
            ),
            ShareEncoding::Base58check,
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/binary_surface_interoperability/cli/mnemo-words.txt"
            ),
            ShareEncoding::MnemoWords,
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/binary_surface_interoperability/cli/mnemo-bip39.txt"
            ),
            ShareEncoding::MnemoBip39,
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/binary_surface_interoperability/tui/base64url.txt"
            ),
            ShareEncoding::Base64url,
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/binary_surface_interoperability/tui/base58check.txt"
            ),
            ShareEncoding::Base58check,
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/binary_surface_interoperability/tui/mnemo-words.txt"
            ),
            ShareEncoding::MnemoWords,
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/binary_surface_interoperability/tui/mnemo-bip39.txt"
            ),
            ShareEncoding::MnemoBip39,
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/binary_surface_interoperability/wasm/base64url.txt"
            ),
            ShareEncoding::Base64url,
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/binary_surface_interoperability/wasm/base58check.txt"
            ),
            ShareEncoding::Base58check,
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/binary_surface_interoperability/wasm/mnemo-words.txt"
            ),
            ShareEncoding::MnemoWords,
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/binary_surface_interoperability/wasm/mnemo-bip39.txt"
            ),
            ShareEncoding::MnemoBip39,
        ),
    ];
    for &(fixture, encoding) in FIXTURES {
        for requested in [ShareEncoding::Auto, encoding] {
            let mut operation = new_operation();
            let inspected = operation.add_recovery(1, fixture.as_bytes(), requested);
            assert!(inspected.status == Status::Ok);
            assert!(inspected.encoding == encoding);
            assert!(inspected.supplied_count == 3);
            let recovered = operation.recover_bytes_with_passphrase(1, b"");
            assert!(recovered.status == Status::Ok);
            assert_eq!(recovered.bytes, SECRET);
        }
    }
}

#[test]
fn desktop_recovers_immutable_protected_binary_fixtures() {
    const SECRET: &[u8] = include_bytes!(
        "../../safeparts_core/tests/fixtures/binary_surface_interoperability/secret.bin"
    );
    const PASS: &[u8] = b"issue-143 synthetic binary interoperability passphrase";
    const FIXTURES: &[(&str, ShareEncoding)] = &[
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/binary_surface_interoperability/desktop-protected/base64url.txt"
            ),
            ShareEncoding::Base64url,
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/binary_surface_interoperability/desktop-protected/base58check.txt"
            ),
            ShareEncoding::Base58check,
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/binary_surface_interoperability/desktop-protected/mnemo-words.txt"
            ),
            ShareEncoding::MnemoWords,
        ),
        (
            include_str!(
                "../../safeparts_core/tests/fixtures/binary_surface_interoperability/desktop-protected/mnemo-bip39.txt"
            ),
            ShareEncoding::MnemoBip39,
        ),
    ];
    for &(fixture, encoding) in FIXTURES {
        for requested in [ShareEncoding::Auto, encoding] {
            let mut operation = new_operation();
            let inspected = operation.add_recovery(1, fixture.as_bytes(), requested);
            assert!(inspected.status == Status::PassphraseRequired);
            assert!(inspected.encoding == encoding);
            let recovered = operation.recover_bytes_with_passphrase(1, PASS);
            assert!(recovered.status == Status::Ok);
            assert_eq!(recovered.bytes, SECRET);
        }
    }
}

#[test]
fn byte_recovery_preserves_utf8_byte_forms_exactly() {
    for secret in [
        &b"\xef\xbb\xbfBOM\r\nNUL\0tail\n"[..],
        "NFC é / NFD e\u{301}\n".as_bytes(),
    ] {
        let packets = match split_secret(secret, 1, 1, None) {
            Ok(packets) => packets,
            Err(error) => panic!("synthetic exact-byte packet failed: {error}"),
        };
        let encoded = match encode_packet(&packets[0], Encoding::MnemoWords) {
            Ok(encoded) => encoded,
            Err(error) => panic!("exact-byte fixture encoding failed: {error}"),
        };
        let mut operation = new_operation();
        operation.add_recovery(1, encoded.as_bytes(), ShareEncoding::Auto);
        let recovered = operation.recover_bytes_with_passphrase(1, b"");
        assert_eq!(recovered.bytes, secret);
        assert_eq!(operation.recovered_bytes(1).bytes, secret);
    }
}

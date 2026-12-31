// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

//! Shared by the fuzz targets: the fixed honest statement, and what the
//! checker may accept.
//!
//! Every input is checked against two statements:
//!
//! * the true one. Since it is true, accepting a proof for it is never a
//!   forgery; but the only proof the fuzzer starts from is the honest one,
//!   so anything else that is accepted means some part of the proof is not
//!   checked. That is reported.
//! * a false one of the same shape (the same key, with one bit of the
//!   message or of the commitment changed). Accepting anything for it is a
//!   forgery.
//!
//! The statement comes from `examples/kit_fixture.rs`; point
//! `QSAGG_FUZZ_FIXTURE` at its output directory (default: `fixture` next to
//! this crate's `Cargo.toml`).

use std::sync::LazyLock;

use p3_batch_stark::CommonData;
use qsagg::ffi::{PROFILES, parse_claims};
use qsagg::mldsa::Claim;
use qsagg::{Config, Proof};

pub struct Fixture {
    pub claims: Vec<Claim>,
    /// Claims of the same shape that no valid signature stands behind.
    pub false_claims: Vec<Vec<Claim>>,
    /// Per setting: the honest proof as the node carries it (settings byte
    /// first), the proof system's configuration, and the data that depends
    /// only on the shape of the statement.
    pub settings: Vec<(Vec<u8>, Config, CommonData<Config>)>,
}

pub static FIXTURE: LazyLock<Fixture> = LazyLock::new(|| {
    let dir = std::env::var("QSAGG_FUZZ_FIXTURE")
        .unwrap_or_else(|_| concat!(env!("CARGO_MANIFEST_DIR"), "/fixture").to_string());
    let read = |name: &str| {
        std::fs::read(format!("{dir}/{name}"))
            .unwrap_or_else(|_| panic!("{dir}/{name} is missing: run contrib/soundness/fuzz.sh, which makes it"))
    };
    let raw = read("claims.bin");
    let claims = parse_claims(&raw).expect("fixture claims");
    // One claim: scheme byte, key, 4-byte message length, message, commitment.
    assert_eq!(claims.len(), 1, "the fixture is one signature");
    let msg_at = 1 + claims[0].st.pk.len() + 4;
    let false_claims = [msg_at, raw.len() - 1]
        .into_iter()
        .map(|at| {
            let mut b = raw.clone();
            b[at] ^= 1;
            parse_claims(&b).expect("changed claims still parse")
        })
        .collect();
    let settings = PROFILES
        .iter()
        .enumerate()
        .map(|(id, p)| {
            let cfg = p.config();
            let common = qsagg::setup(p, &cfg, &claims).common;
            (read(&format!("proof{id}.bin")), cfg, common)
        })
        .collect();
    let f = Fixture { claims, false_claims, settings };
    for (proof, cfg, common) in &f.settings {
        let p: Proof = postcard::from_bytes(&proof[1..]).expect("fixture proof");
        qsagg::verify(cfg, common, &f.claims, &p).expect("the fixture proof must verify");
        for c in &f.false_claims {
            assert!(qsagg::verify(cfg, common, c, &p).is_err(), "the fixture proof verifies for a false statement");
        }
    }
    f
});

/// Checks `bytes` as a proof, the way `qsagg::ffi::verify_bytes` does but
/// without its catch-all for panics, so that a panic inside the checker
/// stops the fuzzer and is reported.
///
/// Panics if the bytes are accepted for a false statement, or if they are
/// accepted for the true one without being the honest proof.
pub fn must_not_accept(bytes: &[u8]) {
    let f = &*FIXTURE;
    let Some((&id, body)) = bytes.split_first() else { return };
    let Some((honest, cfg, common)) = f.settings.get(id as usize) else { return };
    let Ok(proof) = postcard::from_bytes::<Proof>(body) else { return };
    // One of the false statements, picked by the input so that both are used.
    let which = bytes.iter().fold(0usize, |a, &b| a.wrapping_add(b as usize)) % f.false_claims.len();
    assert!(
        qsagg::verify(cfg, common, &f.false_claims[which], &proof).is_err(),
        "FORGERY: A PROOF WAS ACCEPTED FOR A FALSE STATEMENT"
    );
    if qsagg::verify(cfg, common, &f.claims, &proof).is_ok() {
        // The statement is true, so this is no forgery. It is expected in
        // one case only: these bytes decode to the honest proof (a number
        // can be written in more than one way, so the bytes may differ).
        let again = postcard::to_allocvec(&proof).expect("a decoded proof encodes");
        assert!(again == honest[1..], "ACCEPTED A PROOF THAT IS NOT THE HONEST ONE");
    }
}

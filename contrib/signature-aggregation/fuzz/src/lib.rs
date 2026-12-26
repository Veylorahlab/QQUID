// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

//! Shared by the fuzz targets: the fixed honest statement, and the check
//! that the verifier accepts nothing but the honest proof for it.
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
    let claims = parse_claims(&read("claims.bin")).expect("fixture claims");
    let settings = PROFILES
        .iter()
        .enumerate()
        .map(|(id, p)| {
            let cfg = p.config();
            let common = qsagg::setup(p, &cfg, &claims).common;
            (read(&format!("proof{id}.bin")), cfg, common)
        })
        .collect();
    let f = Fixture { claims, settings };
    for (proof, cfg, common) in &f.settings {
        let p: Proof = postcard::from_bytes(&proof[1..]).expect("fixture proof");
        qsagg::verify(cfg, common, &f.claims, &p).expect("the fixture proof must verify");
    }
    f
});

/// Checks `bytes` as a proof for the fixed statement, the way
/// `qsagg::ffi::verify_bytes` does but without its catch-all for panics, so
/// that a panic inside the checker stops the fuzzer and is reported.
///
/// Panics if anything is accepted that is not the honest proof itself.
pub fn must_not_accept(bytes: &[u8]) {
    let f = &*FIXTURE;
    let Some((&id, body)) = bytes.split_first() else { return };
    let Some((honest, cfg, common)) = f.settings.get(id as usize) else { return };
    let Ok(proof) = postcard::from_bytes::<Proof>(body) else { return };
    if qsagg::verify(cfg, common, &f.claims, &proof).is_ok() {
        // Accepting is right in one case only: these bytes decode to the
        // honest proof (the encoding allows a number to be written in more
        // than one way, so the bytes themselves may differ).
        let again = postcard::to_allocvec(&proof).expect("a decoded proof encodes");
        assert!(again == honest[1..], "ACCEPTED A PROOF THAT IS NOT THE HONEST ONE");
    }
}

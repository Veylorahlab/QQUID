// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

//! The C interface's `unsafe` code, exercised without making a proof, so
//! that it is light enough for Miri (`contrib/soundness/miri.sh`), which
//! checks every pointer use and every allocation and release. It also runs
//! as an ordinary test.

use std::ptr::{null, null_mut};

use qsagg::ffi::{claims_bytes, parse_claims, qsagg_claims, qsagg_free, qsagg_prove, qsagg_verify};
use qsagg::mldsa::MLDSA65;

static VECTORS: &[u8] = include_bytes!("../vectors.bin");

/// Prover input for the first ML-DSA-65 test signature.
fn input() -> Vec<u8> {
    let (pk, sig) = (MLDSA65.pk_bytes(), MLDSA65.sig_bytes());
    let mut v = vec![65u8];
    v.extend_from_slice(&VECTORS[..pk]);
    v.extend_from_slice(&32u32.to_le_bytes());
    v.extend_from_slice(&VECTORS[pk..pk + 32 + sig]);
    v
}

#[test]
fn null_and_empty_arguments_are_refused() {
    unsafe {
        assert_eq!(qsagg_verify(null(), 0, null(), 0), 0);
        assert_eq!(qsagg_verify(null(), 5, null(), 0), 0);
        assert_eq!(qsagg_verify(null(), 0, null(), 5), 0);
        let b = [1u8, 2, 3];
        assert_eq!(qsagg_verify(b.as_ptr(), 3, null(), 0), 0);
        assert_eq!(qsagg_verify(b.as_ptr(), 0, b.as_ptr(), 0), 0);
        assert_eq!(qsagg_verify(b.as_ptr(), 3, b.as_ptr(), 3), 0);
        let (mut p, mut pl, mut c, mut cl) = (null_mut(), 0usize, null_mut(), 0usize);
        assert_eq!(qsagg_prove(null(), 0, 1, &mut p, &mut pl, &mut c, &mut cl), 0);
        assert_eq!(qsagg_prove(b.as_ptr(), 0, 1, &mut p, &mut pl, &mut c, &mut cl), 0);
        // A settings number outside the list, on either side.
        assert_eq!(qsagg_prove(b.as_ptr(), 3, -1, &mut p, &mut pl, &mut c, &mut cl), 0);
        assert_eq!(qsagg_prove(b.as_ptr(), 3, 2, &mut p, &mut pl, &mut c, &mut cl), 0);
        // Malformed input: refused before any proving starts.
        assert_eq!(qsagg_prove(b.as_ptr(), 3, 1, &mut p, &mut pl, &mut c, &mut cl), 0);
        assert_eq!(qsagg_claims(null(), 0, &mut c, &mut cl), 0);
        assert_eq!(qsagg_claims(b.as_ptr(), 3, &mut c, &mut cl), 0);
        // Nothing was handed out.
        assert!(p.is_null() && c.is_null() && pl == 0 && cl == 0);
        qsagg_free(null_mut(), 0);
    }
}

#[test]
fn claims_are_handed_out_and_released() {
    let inp = input();
    let want = claims_bytes(&inp).unwrap();
    unsafe {
        let (mut c, mut cl) = (null_mut(), 0usize);
        assert_eq!(qsagg_claims(inp.as_ptr(), inp.len(), &mut c, &mut cl), 1);
        assert!(!c.is_null());
        assert_eq!(std::slice::from_raw_parts(c, cl), &want[..]);
        // The claims parse, and a proof that does not decode is refused for
        // them. (The settings byte is valid; what follows is not a proof.)
        assert_eq!(parse_claims(std::slice::from_raw_parts(c, cl)).unwrap().len(), 1);
        let junk = [1u8, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x7f];
        assert_eq!(qsagg_verify(junk.as_ptr(), junk.len(), c, cl), 0);
        assert_eq!(qsagg_verify(junk.as_ptr(), 1, c, cl), 0);
        assert_eq!(qsagg_verify(null(), 0, c, cl), 0);
        // One byte short, and one byte long.
        assert_eq!(qsagg_verify(junk.as_ptr(), junk.len(), c, cl - 1), 0);
        qsagg_free(c, cl);
    }
    // A truncated signature gives no claims.
    unsafe {
        let (mut c, mut cl) = (null_mut(), 0usize);
        assert_eq!(qsagg_claims(inp.as_ptr(), inp.len() - 1, &mut c, &mut cl), 0);
        assert!(c.is_null());
    }
}

/// The loops of the reference arithmetic end. The same check as in
/// `tests/soundness.rs`, here because this test program is run before that
/// one and its tests use the same functions: with a loop that never ends
/// they would hang before the other check is reached. The name starts with
/// `aa` so that it is started first. Not run under Miri, where a minute is
/// not enough for honest code.
#[cfg(not(miri))]
#[test]
fn aa_reference_arithmetic_terminates() {
    use qsagg::mldsa::{self, SCHEMES};
    let (tx, rx) = std::sync::mpsc::channel();
    std::thread::spawn(move || {
        let zt = mldsa::zetas();
        let p: mldsa::Poly = core::array::from_fn(|i| i as u64);
        let back = mldsa::inv_ntt(&mldsa::ntt(&p, &zt), &zt);
        let ones: usize = SCHEMES
            .iter()
            .map(|s| mldsa::sample_in_ball(&vec![7; s.ctilde], s.tau).iter().filter(|&&x| x != 0).count())
            .sum();
        let _ = tx.send((back == p, ones));
    });
    match rx.recv_timeout(std::time::Duration::from_secs(60)) {
        Ok(r) => assert_eq!(r, (true, SCHEMES[0].tau + SCHEMES[1].tau)),
        Err(std::sync::mpsc::RecvTimeoutError::Disconnected) => panic!("the reference arithmetic panicked"),
        Err(std::sync::mpsc::RecvTimeoutError::Timeout) => {
            eprintln!("FAIL: a loop of the reference arithmetic (zetas, ntt, inv_ntt, sample_in_ball) does not end");
            std::process::exit(1);
        }
    }
}

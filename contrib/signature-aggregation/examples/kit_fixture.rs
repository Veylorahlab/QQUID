// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

//! Writes the fixed honest statement the fuzz targets work against: one
//! ML-DSA-65 signature from `vectors.bin`, proved with each network setting.
//!
//!     cargo run --release --example kit_fixture -- <directory>
//!
//! Files: `claims.bin`, `proof0.bin` (compact setting), `proof1.bin`
//! (low-memory setting), `input.bin` (the prover's input).
use qsagg::ffi::{PROFILES, prove_bytes, verify_bytes};
use qsagg::mldsa::MLDSA65;

fn main() {
    let dir = std::env::args().nth(1).expect("usage: kit_fixture <directory>");
    std::fs::create_dir_all(&dir).unwrap();
    let v = std::fs::read(concat!(env!("CARGO_MANIFEST_DIR"), "/vectors.bin")).unwrap();
    let (pk, sig) = (MLDSA65.pk_bytes(), MLDSA65.sig_bytes());
    let mut input = vec![65u8];
    input.extend_from_slice(&v[..pk]);
    input.extend_from_slice(&32u32.to_le_bytes());
    input.extend_from_slice(&v[pk..pk + 32]);
    input.extend_from_slice(&v[pk + 32..pk + 32 + sig]);
    std::fs::write(format!("{dir}/input.bin"), &input).unwrap();
    for id in 0..PROFILES.len() as u8 {
        let (proof, claims) = prove_bytes(&input, id).unwrap();
        assert!(verify_bytes(&proof, &claims));
        std::fs::write(format!("{dir}/proof{id}.bin"), &proof).unwrap();
        std::fs::write(format!("{dir}/claims.bin"), &claims).unwrap();
        println!("setting {id}: proof of {} bytes verifies", proof.len());
    }
}

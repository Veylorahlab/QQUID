// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

//! Everything that turns bytes from the network into values: the proof
//! decoder, the claim parser, and the prover's input parser. None may panic,
//! and a proof that decodes must encode and decode again to the same bytes.
#![no_main]
use libfuzzer_sys::fuzz_target;
use qsagg::Proof;
use qsagg::ffi::{claims_bytes, encode_claims, parse_claims};

fuzz_target!(|data: &[u8]| {
    if let Ok(p) = postcard::from_bytes::<Proof>(data) {
        let a = postcard::to_allocvec(&p).expect("a decoded proof encodes");
        let q = postcard::from_bytes::<Proof>(&a).expect("an encoded proof decodes");
        assert_eq!(a, postcard::to_allocvec(&q).unwrap(), "encoding is not stable");
    }
    // The first byte picks which parser sees the rest, so that inputs for
    // one do not have to pass as inputs for the other.
    let Some((&which, rest)) = data.split_first() else { return };
    if which % 2 == 0 {
        if let Some(claims) = parse_claims(rest) {
            // What parsed must describe exactly the bytes it came from.
            let mut msgs: Vec<&[u8]> = Vec::new();
            let mut b = rest;
            for c in &claims {
                let pk = c.st.pk.len();
                let len = u32::from_le_bytes(b[1 + pk..5 + pk].try_into().unwrap()) as usize;
                msgs.push(&b[5 + pk..5 + pk + len]);
                b = &b[5 + pk + len + c.st.s.w1_bytes()..];
            }
            assert_eq!(encode_claims(&claims, &msgs), rest, "claims do not encode back");
        }
    } else if let Some(c) = claims_bytes(rest) {
        assert!(parse_claims(&c).is_some(), "claims made from signatures do not parse");
    }
});

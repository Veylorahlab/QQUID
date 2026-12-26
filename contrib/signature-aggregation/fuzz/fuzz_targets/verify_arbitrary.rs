// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

//! The checker on arbitrary bytes, for a fixed honest statement. It must not
//! panic, and must accept nothing but the honest proof.
#![no_main]
use libfuzzer_sys::fuzz_target;

fuzz_target!(|data: &[u8]| {
    qsagg_fuzz::must_not_accept(data);
});

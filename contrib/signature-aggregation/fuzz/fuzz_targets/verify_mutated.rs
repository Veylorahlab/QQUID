// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

//! The checker on an honest proof with changes applied to it. The fuzzer's
//! input is read as a list of edits: almost every result still decodes, so
//! this reaches the checks behind the decoder, which arbitrary bytes rarely
//! do. It must not panic, and must accept nothing but the honest proof.
#![no_main]
use libfuzzer_sys::fuzz_target;
use qsagg_fuzz::FIXTURE;

/// Edit: one kind byte, a 3-byte position (scaled to the proof), a value.
const EDIT: usize = 8;

fuzz_target!(|data: &[u8]| {
    let Some((&which, edits)) = data.split_first() else { return };
    let f = &*FIXTURE;
    let honest = &f.settings[which as usize % f.settings.len()].0;
    let mut p = honest.clone();
    for e in edits.chunks_exact(EDIT).take(16) {
        if p.len() < 2 {
            break;
        }
        // The settings byte stays: byte 0 is not edited.
        let pos = u32::from_le_bytes([e[1], e[2], e[3], 0]) as usize;
        let at = 1 + pos * (p.len() - 1) / (1 << 24);
        let val = u32::from_le_bytes([e[4], e[5], e[6], e[7]]);
        match e[0] % 9 {
            0 => p[at] ^= 1 << (val % 8),
            1 => p[at] = val as u8,
            2 => p[at] = p[at].wrapping_add(1),
            3 => p[at] = p[at].wrapping_sub(1),
            // An 8-byte word: field elements and hash words are stored so.
            4 => {
                if at + 8 <= p.len() {
                    let w = u64::from_le_bytes(p[at..at + 8].try_into().unwrap());
                    p[at..at + 8].copy_from_slice(&w.wrapping_add(val as u64).to_le_bytes());
                }
            }
            // Exchange two 32-byte blocks (two hashes, or four field elements).
            5 => {
                let other = 1 + (val as usize) % (p.len() - 1);
                if at + 32 <= p.len() && other + 32 <= p.len() && at.abs_diff(other) >= 32 {
                    for i in 0..32 {
                        p.swap(at + i, other + i);
                    }
                }
            }
            // Copy a block from elsewhere in the proof.
            6 => {
                let other = 1 + (val as usize) % (p.len() - 1);
                let n = 1 + (val as usize >> 24) % 64;
                if at + n <= p.len() && other + n <= p.len() {
                    p.copy_within(other..other + n, at);
                }
            }
            7 => p.truncate(at.max(1)),
            _ => {
                p.insert(at, val as u8);
            }
        }
    }
    qsagg_fuzz::must_not_accept(&p);
});

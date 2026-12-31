//! C interface for the checker, so the node can call it.
//!
//! Claims are passed as one byte string: for each signature, in block order,
//! a scheme byte (65 or 87), the public key, a 4-byte little-endian message
//! length, the message, and the commitment `w1`.

use std::panic::{AssertUnwindSafe, catch_unwind};

use crate::mldsa::{Claim, MLDSA65, MLDSA87, Statement};
use crate::{Params, Proof};

/// Settings the network would allow, by number. Both reach 128 bits by the
/// library's proven estimate (`src/bin/security.rs`).
/// 0: compact proofs, about twice the prover memory.
/// 1: low memory, proofs about 30% larger, faster to make.
pub const PROFILES: [Params; 2] = [
    Params { log_blowup: 3, queries: 75, query_pow: 16, log_arity: 3, log_final: 0 },
    Params { log_blowup: 2, queries: 120, query_pow: 16, log_arity: 3, log_final: 0 },
];

/// The settings a prover uses unless told otherwise.
pub const DEFAULT_PROFILE: u8 = 1;
pub const NETWORK_PARAMS: Params = PROFILES[DEFAULT_PROFILE as usize];

/// Parses the claim list. `None` on any malformed input.
pub fn parse_claims(mut b: &[u8]) -> Option<Vec<Claim>> {
    let mut out = Vec::new();
    while !b.is_empty() {
        let s = match b[0] {
            65 => MLDSA65,
            87 => MLDSA87,
            _ => return None,
        };
        b = &b[1..];
        let pk = b.get(..s.pk_bytes())?;
        b = &b[s.pk_bytes()..];
        let len = u32::from_le_bytes(b.get(..4)?.try_into().ok()?) as usize;
        b = &b[4..];
        let msg = b.get(..len)?;
        b = &b[len..];
        let w1 = b.get(..s.w1_bytes())?;
        b = &b[s.w1_bytes()..];
        out.push(Claim::new(Statement::new(pk, msg)?, w1)?);
    }
    (!out.is_empty()).then_some(out)
}

/// Serialises claims in the format `parse_claims` reads.
pub fn encode_claims(claims: &[Claim], msgs: &[&[u8]]) -> Vec<u8> {
    let mut v = Vec::new();
    for (c, m) in claims.iter().zip(msgs) {
        v.push(c.st.s.name.parse().unwrap());
        v.extend_from_slice(&c.st.pk);
        v.extend_from_slice(&(m.len() as u32).to_le_bytes());
        v.extend_from_slice(m);
        v.extend_from_slice(&c.w1_bytes());
    }
    v
}

/// Checks a proof against claims, both as bytes. Never panics.
pub fn verify_bytes(proof: &[u8], claims: &[u8]) -> bool {
    catch_unwind(AssertUnwindSafe(|| {
        let Some(claims) = parse_claims(claims) else { return false };
        let Some((&id, proof)) = proof.split_first() else { return false };
        let Some(params) = PROFILES.get(id as usize) else { return false };
        let Ok(proof) = postcard::from_bytes::<Proof>(proof) else { return false };
        let cfg = params.config();
        let data = crate::setup(params, &cfg, &claims);
        crate::verify(&cfg, &data.common, &claims, &proof).is_ok()
    }))
    .unwrap_or(false)
}

/// Returns 1 if the proof is valid for the claims, 0 otherwise.
///
/// # Safety
/// Each pointer must be valid for reads of its length, or be null with length 0.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn qsagg_verify(
    proof: *const u8,
    proof_len: usize,
    claims: *const u8,
    claims_len: usize,
) -> i32 {
    let slice = |p: *const u8, n: usize| {
        if n == 0 { &[][..] } else { unsafe { std::slice::from_raw_parts(p, n) } }
    };
    if (proof.is_null() && proof_len > 0) || (claims.is_null() && claims_len > 0) {
        return 0;
    }
    verify_bytes(slice(proof, proof_len), slice(claims, claims_len)) as i32
}

/// Parsed prover input: the claims, the decoded signatures and the messages.
type Parsed<'a> = (Vec<Claim>, Vec<crate::mldsa::Witness>, Vec<&'a [u8]>);

/// Parses prover input. Per signature, in block order: scheme byte, public
/// key, 4-byte little-endian message length, message, signature. `None` if
/// the input is malformed or empty.
fn parse_signatures(input: &[u8]) -> Option<Parsed<'_>> {
    use crate::mldsa::{Witness, commitment};
    let mut b = input;
    let (mut claims, mut wits, mut msgs) = (Vec::new(), Vec::new(), Vec::new());
    while !b.is_empty() {
        let s = match b[0] {
            65 => MLDSA65,
            87 => MLDSA87,
            _ => return None,
        };
        b = &b[1..];
        let pk = b.get(..s.pk_bytes())?;
        b = &b[s.pk_bytes()..];
        let len = u32::from_le_bytes(b.get(..4)?.try_into().ok()?) as usize;
        b = &b[4..];
        let msg = b.get(..len)?;
        b = &b[len..];
        let w = Witness::decode(&s, b.get(..s.sig_bytes())?)?;
        b = &b[s.sig_bytes()..];
        let st = Statement::new(pk, msg)?;
        claims.push(Claim::new(st.clone(), &commitment(&st, &w))?);
        wits.push(w);
        msgs.push(msg);
    }
    (!claims.is_empty()).then_some((claims, wits, msgs))
}

/// The claims for the signatures in `input` (the format `prove_bytes` takes),
/// without making a proof. This is what a node needs to work out the short
/// forms a proved block would carry for a transaction it already holds.
pub fn claims_bytes(input: &[u8]) -> Option<Vec<u8>> {
    let (claims, _, msgs) = parse_signatures(input)?;
    Some(encode_claims(&claims, &msgs))
}

/// Makes a proof. Input per signature, in block order: scheme byte, public
/// key, 4-byte little-endian message length, message, signature. Returns the
/// proof and the claims, or `None` if the input is malformed. A signature that
/// does not verify still gives a proof, which the checker then refuses.
pub fn prove_bytes(input: &[u8], profile: u8) -> Option<(Vec<u8>, Vec<u8>)> {
    let params = PROFILES.get(profile as usize)?;
    let (claims, wits, msgs) = parse_signatures(input)?;
    let cfg = params.config();
    let data = crate::setup(params, &cfg, &claims);
    let proof = crate::prove(&cfg, &data, &claims, &wits);
    Some((proof_bytes(profile, &proof)?, encode_claims(&claims, &msgs)))
}

/// A proof as bytes: the settings number, then the serialised proof.
pub fn proof_bytes(profile: u8, proof: &Proof) -> Option<Vec<u8>> {
    let mut v = vec![profile];
    v.extend(postcard::to_allocvec(proof).ok()?);
    Some(v)
}

fn leak(v: Vec<u8>, out: *mut *mut u8, len: *mut usize) {
    let b = v.into_boxed_slice();
    unsafe {
        *len = b.len();
        *out = Box::into_raw(b) as *mut u8;
    }
}

/// Returns 1 and fills the four outputs on success; free them with
/// `qsagg_free`. Returns 0 on malformed input.
///
/// # Safety
/// `input` must be valid for reads of `input_len`; outputs must be writable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn qsagg_prove(
    input: *const u8,
    input_len: usize,
    profile: i32,
    proof: *mut *mut u8,
    proof_len: *mut usize,
    claims: *mut *mut u8,
    claims_len: *mut usize,
) -> i32 {
    if input.is_null() || input_len == 0 || !(0..PROFILES.len() as i32).contains(&profile) {
        return 0;
    }
    let data = unsafe { std::slice::from_raw_parts(input, input_len) };
    match catch_unwind(|| prove_bytes(data, profile as u8)).ok().flatten() {
        Some((p, c)) => {
            leak(p, proof, proof_len);
            leak(c, claims, claims_len);
            1
        }
        None => 0,
    }
}

/// Returns 1 and fills the claims for the signatures in `input` (as
/// `qsagg_prove` takes them) without proving; free them with `qsagg_free`.
/// Returns 0 on malformed input.
///
/// # Safety
/// `input` must be valid for reads of `input_len`; outputs must be writable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn qsagg_claims(
    input: *const u8,
    input_len: usize,
    claims: *mut *mut u8,
    claims_len: *mut usize,
) -> i32 {
    if input.is_null() || input_len == 0 {
        return 0;
    }
    let data = unsafe { std::slice::from_raw_parts(input, input_len) };
    match catch_unwind(|| claims_bytes(data)).ok().flatten() {
        Some(c) => {
            leak(c, claims, claims_len);
            1
        }
        None => 0,
    }
}

/// Frees a buffer returned by `qsagg_prove` or `qsagg_claims`.
///
/// # Safety
/// `ptr` and `len` must come from one output of `qsagg_prove`, freed once.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn qsagg_free(ptr: *mut u8, len: usize) {
    if !ptr.is_null() {
        drop(unsafe { Box::from_raw(std::ptr::slice_from_raw_parts_mut(ptr, len)) });
    }
}

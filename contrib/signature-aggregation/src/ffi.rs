//! C interface for the checker, so the node can call it.
//!
//! Claims are passed as one byte string: for each signature, in block order,
//! a scheme byte (65 or 87), the public key, a 4-byte little-endian message
//! length, the message, and the commitment `w1`.

use std::panic::{AssertUnwindSafe, catch_unwind};

use crate::mldsa::{Claim, MLDSA65, MLDSA87, Statement};
use crate::{Params, Proof};

/// Settings the network would fix by rule. Prototype values.
pub const NETWORK_PARAMS: Params =
    Params { log_blowup: 3, queries: 75, query_pow: 16, log_arity: 3, log_final: 0 };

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
        let Ok(proof) = postcard::from_bytes::<Proof>(proof) else { return false };
        let cfg = NETWORK_PARAMS.config();
        let data = crate::setup(&NETWORK_PARAMS, &cfg, &claims);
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

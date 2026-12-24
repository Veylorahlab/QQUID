//! Writes a proof and its claims for the C test: `fixture.proof`, `fixture.claims`.
use qsagg::ffi::{DEFAULT_PROFILE, NETWORK_PARAMS, encode_claims, proof_bytes};
use qsagg::mldsa::{Claim, MLDSA65, MLDSA87, Statement, Witness, commitment};

fn main() {
    let mut claims = Vec::new();
    let mut msgs = Vec::new();
    let mut wits = Vec::new();
    for (s, file) in [(MLDSA65, "vectors.bin"), (MLDSA87, "vectors87.bin")] {
        let v = std::fs::read(file).unwrap();
        let (pk, sig) = (s.pk_bytes(), s.sig_bytes());
        for c in v.chunks(pk + 32 + sig).take(3) {
            let st = Statement::new(&c[..pk], &c[pk..pk + 32]).unwrap();
            let w = Witness::decode(&s, &c[pk + 32..]).unwrap();
            claims.push(Claim::new(st.clone(), &commitment(&st, &w)).unwrap());
            msgs.push(c[pk..pk + 32].to_vec());
            wits.push(w);
        }
    }
    let cfg = NETWORK_PARAMS.config();
    let data = qsagg::setup(&NETWORK_PARAMS, &cfg, &claims);
    let proof = qsagg::prove(&cfg, &data, &claims, &wits);
    let m: Vec<&[u8]> = msgs.iter().map(Vec::as_slice).collect();
    std::fs::write("fixture.proof", proof_bytes(DEFAULT_PROFILE, &proof).unwrap()).unwrap();
    std::fs::write("fixture.claims", encode_claims(&claims, &m)).unwrap();
}

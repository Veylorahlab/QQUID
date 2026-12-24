//! Security estimate from the library's own published bounds.
use p3_air::BaseAir;
use p3_batch_stark::security::num_batched_openings;
use p3_security::grinding::GrindingSites;
use p3_security::logup::{self, LogUpAir};
use p3_security::shape::{InstanceShape, StarkAirParams};
use p3_security::stark::proven_security_report;
use p3_uni_stark::OpeningShape;
use qsagg::{Params, Val, airs::QAir, mldsa::*, setup};


fn main() {
    let v = std::fs::read("vectors.bin").unwrap();
    let st = Statement::new(&v[..MLDSA65.pk_bytes()], &v[MLDSA65.pk_bytes()..MLDSA65.pk_bytes() + 32]).unwrap();
    let w = Witness::decode(&MLDSA65, &v[MLDSA65.pk_bytes() + 32..][..MLDSA65.sig_bytes()]).unwrap();
    let w1 = commitment(&st, &w);
    let st = Claim::new(st, &w1).unwrap();
    for (b, q, pow) in [(1, 180, 16), (1, 240, 20), (2, 120, 16), (3, 60, 16), (3, 75, 16), (3, 80, 20), (4, 45, 16), (4, 56, 16), (5, 46, 16)] {
        let p = Params { log_blowup: b, queries: q, query_pow: pow, log_arity: 3, log_final: 0 };
        let data = setup(&p, &p.config(), std::slice::from_ref(&st));
        for log_n in [0usize, 10] {
            let airs = QAir::<Val>::all(std::slice::from_ref(&st));
            let (mut funcs, mut inter, mut height) = (0, 0, 0);
            for (a, l) in airs.iter().zip(&data.common.lookups) {
                funcs += num_batched_openings(a.width(), !a.main_next_row_columns().is_empty(), a.preprocessed_width(), false, 8, l.len(), 3, OpeningShape::new());
                inter += l.iter().map(|x| x.elements.len()).sum::<usize>();
                height = height.max(a.height().trailing_zeros() as usize);
            }
            let height = height.max(12 + log_n);
            let shape = InstanceShape { log_trace_length: height, modulus_bits: 191, collision_resistance: 128, num_batched_functions: funcs };
            let air = StarkAirParams { num_constraints: 8000, max_constraint_degree: 9, num_quotient_chunks: 8, max_combo: 2 };
            let lk = LogUpAir { num_interactions: inter, max_message_width: 5 };
            let term = logup::security_term(&lk, &shape, &GrindingSites::NONE).unwrap();
            let r = proven_security_report(&p.fri(()).security_regime(), &air, &shape, &[term], &GrindingSites::NONE);
            let (reg, t) = r.binding();
            println!("blowup {} queries {q} pow {pow} signatures {}: proven {:.1} bits (limit: {} {reg:?}), conjectured {}", 1 << b, 1 << log_n, r.security_bits(), t.label, p.fri(()).conjectured_soundness_bits());
        }
    }
}

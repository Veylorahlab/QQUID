use qsagg::{airs::QAir, mldsa::{Claim, PK_BYTES, SIG_BYTES, Statement, W1_BYTES, Witness, commitment}, *};
use std::time::Instant;
use p3_air::BaseAir;

fn main() {
    let arg = |i: usize, d: usize| std::env::args().nth(i).map_or(d, |s| s.parse().unwrap());
    let n = arg(1, 1);
    let p = Params { log_blowup: arg(2, 3), queries: arg(3, 75), query_pow: arg(4, 16), log_arity: arg(5, 3), log_final: arg(6, 0) };
    let path = std::env::var("QSAGG_VECTORS").unwrap_or_else(|_| "vectors.bin".into());
    let v = std::fs::read(path).expect("vectors");
    let recs: Vec<&[u8]> = v.chunks(PK_BYTES + 32 + SIG_BYTES).cycle().take(n).collect();
    let st = |c: &[u8]| Statement::new(&c[..PK_BYTES], &c[PK_BYTES..PK_BYTES + 32]).unwrap();
    let wits: Vec<_> = recs.iter().map(|c| Witness::decode(&c[PK_BYTES + 32..]).unwrap()).collect();
    let w1: Vec<_> = recs.iter().zip(&wits).map(|(c, w)| commitment(&st(c), w)).collect();
    // From here on `sts` holds only public data.
    let t = Instant::now();
    let sts: Vec<_> = recs.iter().zip(&w1).map(|(c, w)| Claim::new(st(c), w).unwrap()).collect();
    let t_expand = t.elapsed();
    let cfg = p.config();
    let t = Instant::now();
    let data = setup(&p, &cfg, &sts);
    let t_setup = t.elapsed();
    if std::env::var("SHOW").is_ok() {
        for (a, l) in QAir::<Val>::all(&sts).iter().zip(&data.common.lookups) {
            println!("  {:9} rows {:8} main {:5} fixed {:3} lookup columns {}", a.name(), a.height(), a.width(), a.preprocessed_width(), 3 * (l.len() + 1));
        }
    }
    let t = Instant::now();
    let tr = trace::generate(&sts, &wits);
    let t_trace = t.elapsed();
    let t = Instant::now();
    let proof = prove_traces(&cfg, &data, &sts, &tr);
    let t_prove = t.elapsed();
    let bytes = postcard::to_allocvec(&proof).unwrap();
    let proof: Proof = postcard::from_bytes(&bytes).unwrap();
    let t = Instant::now();
    let r = qsagg::verify(&cfg, &data.common, &sts, &proof);
    let t_ver = t.elapsed();
    println!("n={n} {p:?}\n  verify: {r:?}\n  proof {} bytes + commitments {} = {} (plain signatures {})\n  setup {t_setup:?} expand {t_expand:?} trace {t_trace:?} prove {t_prove:?} check {t_ver:?}", bytes.len(), n * W1_BYTES, bytes.len() + n * W1_BYTES, n * SIG_BYTES);
    if let Ok(s) = std::fs::read_to_string("/proc/self/status") {
        s.lines().filter(|l| l.starts_with("VmHWM")).for_each(|l| println!("  {l}"));
    }
}

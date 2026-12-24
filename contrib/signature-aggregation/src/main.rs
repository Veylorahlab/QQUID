use std::time::Instant;

use p3_air::BaseAir;
use qsagg::mldsa::{Claim, MLDSA65, MLDSA87, Scheme, Statement, Witness, commitment};
use qsagg::{airs::QAir, *};

/// `count` records from a vector file, repeated as needed.
fn records(s: &Scheme, file: &str, count: usize) -> Vec<(Statement, Witness)> {
    let v = std::fs::read(file).unwrap_or_else(|_| panic!("{file}"));
    let (pk, sig) = (s.pk_bytes(), s.sig_bytes());
    v.chunks(pk + 32 + sig)
        .cycle()
        .take(count)
        .map(|c| {
            let st = Statement::new(&c[..pk], &c[pk..pk + 32]).unwrap();
            (st, Witness::decode(s, &c[pk + 32..]).unwrap())
        })
        .collect()
}

fn main() {
    let args: Vec<String> = std::env::args().collect();
    let arg = |i: usize, d: usize| args.get(i).map_or(d, |s| s.parse().unwrap());
    // "64" is 64 ML-DSA-65 signatures, "64+16" adds 16 ML-DSA-87 signatures.
    let counts = args.get(1).map_or("1".to_string(), |s| s.clone());
    let (n65, n87) = match counts.split_once('+') {
        Some((a, b)) => (a.parse().unwrap(), b.parse().unwrap()),
        None => (counts.parse().unwrap(), 0),
    };
    let p = Params {
        log_blowup: arg(2, 2),
        queries: arg(3, 120),
        query_pow: arg(4, 16),
        log_arity: arg(5, 3),
        log_final: arg(6, 0),
    };
    let mut recs = records(&MLDSA65, "vectors.bin", n65);
    recs.extend(records(&MLDSA87, "vectors87.bin", n87));
    let n = recs.len();
    let plain: usize = recs.iter().map(|(st, _)| st.s.sig_bytes()).sum();
    let w1: Vec<_> = recs.iter().map(|(st, w)| commitment(st, w)).collect();
    let wits: Vec<Witness> = recs.iter().map(|(_, w)| w.clone()).collect();
    // From here on `claims` holds only public data.
    let t = Instant::now();
    let claims: Vec<_> =
        recs.into_iter().zip(&w1).map(|((st, _), w)| Claim::new(st, w).unwrap()).collect();
    let t_expand = t.elapsed();
    let commit: usize = w1.iter().map(Vec::len).sum();
    let cfg = p.config();
    let t = Instant::now();
    let data = setup(&p, &cfg, &claims);
    let t_setup = t.elapsed();
    if std::env::var("SHOW").is_ok() {
        for (a, l) in QAir::<Val>::all(&claims).iter().zip(&data.common.lookups) {
            println!(
                "  {:9} rows {:8} main {:5} fixed {:3} lookup columns {}",
                a.name(),
                a.height(),
                a.width(),
                a.preprocessed_width(),
                3 * (l.len() + 1)
            );
        }
    }
    let t = Instant::now();
    let tr = trace::generate(&claims, &wits);
    let t_trace = t.elapsed();
    let t = Instant::now();
    let proof = prove_traces(&cfg, &data, &claims, &tr);
    let t_prove = t.elapsed();
    let bytes = postcard::to_allocvec(&proof).unwrap();
    let proof: Proof = postcard::from_bytes(&bytes).unwrap();
    let t = Instant::now();
    let r = qsagg::verify(&cfg, &data.common, &claims, &proof);
    let t_ver = t.elapsed();
    println!(
        "n={n65}+{n87} {p:?}\n  verify: {r:?}\n  proof {} bytes + commitments {commit} = {} (plain signatures {plain})\n  setup {t_setup:?} expand {t_expand:?} trace {t_trace:?} prove {t_prove:?} check {t_ver:?}",
        bytes.len(),
        bytes.len() + commit,
    );
    let _ = n;
    if let Ok(s) = std::fs::read_to_string("/proc/self/status") {
        s.lines().filter(|l| l.starts_with("VmHWM")).for_each(|l| println!("  {l}"));
    }
}

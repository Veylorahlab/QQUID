//! Attempts to get a false statement, or a corrupted witness, past the checks.

use std::collections::HashMap;
use std::sync::LazyLock;

use p3_air::{BaseAir, SymbolicExpression, check_all_constraints};
use p3_field::{PrimeCharacteristicRing, PrimeField64};
use p3_lookup::{Kind, Lookups};
use p3_matrix::{Matrix, dense::RowMajorMatrix};
use qsagg::airs::QAir;
use qsagg::mldsa::{self, Claim, MLDSA65, MLDSA87, SCHEMES, Scheme, Statement, Witness, commitment};
use qsagg::{Params, Proof, Val, prove, setup, trace, verify};
use rand::rngs::StdRng;
use rand::{RngExt, SeedableRng};

static V65: LazyLock<Vec<u8>> =
    LazyLock::new(|| std::fs::read(concat!(env!("CARGO_MANIFEST_DIR"), "/vectors.bin")).unwrap());
static V87: LazyLock<Vec<u8>> =
    LazyLock::new(|| std::fs::read(concat!(env!("CARGO_MANIFEST_DIR"), "/vectors87.bin")).unwrap());

fn rec(s: &Scheme, i: usize) -> (&'static [u8], &'static [u8], &'static [u8]) {
    let (pk, len) = (s.pk_bytes(), s.pk_bytes() + 32 + s.sig_bytes());
    let v: &'static [u8] = if *s == MLDSA65 { &V65 } else { &V87 };
    let r = &v[i * len..][..len];
    (&r[..pk], &r[pk..pk + 32], &r[pk + 32..])
}
fn load(s: &Scheme, i: usize) -> (Statement, Witness) {
    let (pk, m, sig) = rec(s, i);
    (Statement::new(pk, m).unwrap(), Witness::decode(s, sig).unwrap())
}

const P: Params = Params { log_blowup: 2, queries: 120, query_pow: 16, log_arity: 3, log_final: 0 };

/// Evaluates every constraint and every bus directly, without a proof.
/// Returns the first table or bus that objects.
struct Checker {
    airs: Vec<QAir<Val>>,
    lookups: Vec<Lookups<Val>>,
    pre: Vec<Option<RowMajorMatrix<Val>>>,
    pv: Vec<Vec<Val>>,
}

impl Checker {
    fn new(sts: &[Claim]) -> Self {
        let airs = QAir::<Val>::all(sts);
        let mut pv = vec![vec![]; airs.len()];
        pv[0] = qsagg::claims_digest(sts);
        Self {
            lookups: airs.iter().map(Lookups::from_air::<qsagg::Challenge, _>).collect(),
            pre: airs.iter().map(|a| a.preprocessed_trace()).collect(),
            airs,
            pv,
        }
    }

    fn constraints(&self, t: usize, m: &RowMajorMatrix<Val>) -> bool {
        check_all_constraints(&self.airs[t], m, &self.pv[t], Some(1)).is_ok()
    }

    /// Signed bus contributions of the given rows of one table.
    fn buses(&self, t: usize, m: &RowMajorMatrix<Val>, rows: &[usize], bal: &mut Balance, sign: Val) {
        let pre = self.pre[t].as_ref().unwrap();
        for &r in rows {
            for l in self.lookups[t].iter() {
                let Kind::Global(name) = &l.kind else { unreachable!() };
                for (e, mult) in l.elements.iter().zip(&l.multiplicities) {
                    let ev = |x: &SymbolicExpression<Val>| eval(x, m, pre, r);
                    let c = ev(mult) * sign;
                    if c != Val::ZERO {
                        let key = (name.clone(), e.iter().map(|x| ev(x).as_canonical_u64()).collect());
                        let slot = bal.entry(key).or_insert(Val::ZERO);
                        *slot += c;
                    }
                }
            }
        }
    }

    fn balance(&self, tr: &[RowMajorMatrix<Val>]) -> Balance {
        let mut b = Balance::new();
        for (t, m) in tr.iter().enumerate() {
            self.buses(t, m, &(0..m.height()).collect::<Vec<_>>(), &mut b, Val::ONE);
        }
        b.retain(|_, v| *v != Val::ZERO);
        b
    }

    fn accepts(&self, tr: &[RowMajorMatrix<Val>]) -> bool {
        self.balance(tr).is_empty() && tr.iter().enumerate().all(|(t, m)| self.constraints(t, m))
    }
}

type Balance = HashMap<(String, Vec<u64>), Val>;

fn eval(e: &SymbolicExpression<Val>, m: &RowMajorMatrix<Val>, pre: &RowMajorMatrix<Val>, r: usize) -> Val {
    let main = m.row_slice(r).unwrap();
    let next = m.row_slice((r + 1) % m.height()).unwrap();
    let p = pre.row_slice(r).unwrap();
    walk(e, &main, &next, &p)
}

fn walk(e: &SymbolicExpression<Val>, m: &[Val], n: &[Val], p: &[Val]) -> Val {
    use p3_air::symbolic::{BaseEntry, BaseLeaf, SymbolicExpr::*};
    match e {
        Leaf(BaseLeaf::Constant(c)) => *c,
        Leaf(BaseLeaf::Variable(v)) => match v.entry {
            BaseEntry::Main { offset: 0 } => m[v.index],
            BaseEntry::Main { offset: 1 } => n[v.index],
            BaseEntry::Preprocessed { offset: 0 } => p[v.index],
            _ => unreachable!("lookup reads an unexpected column"),
        },
        Leaf(_) => unreachable!("lookup reads a selector"),
        Add { x, y, .. } => walk(x, m, n, p) + walk(y, m, n, p),
        Sub { x, y, .. } => walk(x, m, n, p) - walk(y, m, n, p),
        Mul { x, y, .. } => walk(x, m, n, p) * walk(y, m, n, p),
        Neg { x, .. } => -walk(x, m, n, p),
    }
}

fn claim(st: &Statement, w: &Witness) -> Claim {
    Claim::new(st.clone(), &commitment(st, w)).unwrap()
}
fn load_claim(s: &Scheme, i: usize) -> (Claim, Witness) {
    let (st, w) = load(s, i);
    (claim(&st, &w), w)
}

#[test]
fn reference_verifier_agrees_with_checker() {
    for s in SCHEMES {
        for i in 0..16 {
            let (cl, w) = load_claim(&s, i);
            assert!(mldsa::verify(&cl.st, &w));
            assert_eq!(cl.c, mldsa::sample_in_ball(&w.c_tilde, s.tau));
            let c = Checker::new(std::slice::from_ref(&cl));
            assert!(c.accepts(&trace::generate(&[cl], &[w])));
        }
    }
    // Both parameter sets in one batch, interleaved.
    let (cl, w): (Vec<_>, Vec<_>) =
        (0..6).map(|i| load_claim(&SCHEMES[i % 2], i)).unzip();
    assert!(Checker::new(&cl).accepts(&trace::generate(&cl, &w)));
}

/// Bad signatures of every kind. The cheater may publish any commitment, so
/// try both the honest one and the one that the bad signature leads to.
#[test]
fn invalid_signatures_do_not_satisfy_the_constraints() {
    for s in SCHEMES {
        invalid_signatures(&s);
    }
}

fn invalid_signatures(s: &Scheme) {
    let mut rng = StdRng::seed_from_u64(1);
    let zb = s.z_bound();
    let (st, w) = load(s, 0);
    let honest = claim(&st, &w);
    let mut n = 0;
    let mut check = |bad: Witness, what: &str| {
        assert!(!mldsa::verify(&st, &bad), "{what}: reference accepts");
        for cl in [honest.clone(), claim(&st, &bad)] {
            let c = Checker::new(std::slice::from_ref(&cl));
            assert!(!c.accepts(&trace::generate(&[cl], &[bad.clone()])), "{what}");
            n += 1;
        }
    };
    for _ in 0..40 {
        let mut b = w.clone();
        let (p, i) = (rng.random_range(0..s.l), rng.random_range(0..256));
        b.z[p][i] += if b.z[p][i] == zb { -1 } else { 1 };
        check(b, "z changed by one");
        let mut b = w.clone();
        b.h[rng.random_range(0..s.k)][rng.random_range(0..256)] ^= 1;
        check(b, "hint bit");
        let mut b = w.clone();
        for p in b.z.iter_mut().flatten() {
            *p = rng.random_range(-zb..=zb);
        }
        check(b, "random z");
    }
    let (_, other) = load(s, 1);
    check(other, "signature by another key");
    println!("ML-DSA-{}: {n} invalid signatures refused", s.name);
}

/// A claim whose equation holds but whose `z` is too long or whose hint is too
/// heavy must fail on that rule alone.
#[test]
fn bounds_are_enforced_on_their_own() {
    for s in SCHEMES {
        bounds(&s);
    }
}

fn bounds(s: &Scheme) {
    // With an all-zero key matrix the equation puts no condition on z.
    let (mut st, w) = load(s, 0);
    for p in st.a_hat.iter_mut().flatten() {
        *p = [0; 256];
    }
    let run = |w: &Witness| {
        let mut cl = claim(&st, w);
        // Match the published value to what this witness opens to.
        let wv = mldsa::compute_w(&st, w, &cl.c);
        for r in 0..s.k {
            for j in 0..256 {
                cl.w1[r][j] = mldsa::use_hint(w.h[r][j], wv[r][j]) as u64;
            }
        }
        let c = Checker::new(std::slice::from_ref(&cl));
        let tr = trace::generate(&[cl], &[w.clone()]);
        (c.accepts(&tr), c.balance(&tr))
    };
    assert!(run(&w).0);
    let b = s.z_bound();
    for (v, ok) in [(b, true), (-b, true), (b + 1, false), (-b - 1, false), (mldsa::GAMMA1, false), (900_000, false)] {
        let mut x = w.clone();
        x.z[s.l - 1][255] = v;
        assert_eq!(run(&x).0, ok, "z = {v}");
    }
    let o = s.omega;
    for (count, ok) in [(0, true), (o, true), (o + 1, false), (200, false)] {
        let mut x = w.clone();
        x.h = vec![[0; 256]; s.k];
        x.h.iter_mut().flatten().step_by(7).take(count).for_each(|h| *h = 1);
        let (accepted, bal) = run(&x);
        assert_eq!(accepted, ok, "{count} hints");
        assert_eq!(bal.keys().any(|(n, _)| n == "r12"), !ok);
    }
}

/// Changes single cells everywhere. Every change must be noticed.
#[test]
fn every_witness_cell_matters() {
    let mut rng = StdRng::seed_from_u64(2);
    let (cl, w): (Vec<_>, Vec<_>) = [load_claim(&MLDSA65, 3), load_claim(&MLDSA87, 3)].into_iter().unzip();
    let c = Checker::new(&cl);
    let tr = trace::generate(&cl, &w);
    let base = c.balance(&tr);
    assert!(base.is_empty());
    let mut missed: HashMap<(String, usize), Vec<usize>> = HashMap::new();
    let mut tried = 0;
    for (t, m) in tr.iter().enumerate() {
        let (h, wd) = (m.height(), m.width());
        let rounds = if wd == 1 { 80 } else { 40 };
        for col in 0..wd {
            for _ in 0..rounds {
                // Only rows that belong to the signature.
                // Transform tables: only rows that belong to a signature.
                let used = match t { 1 => 11 * 64, 3 => 15 * 64, _ => h };
                let r = rng.random_range(0..used);
                let mut m2 = m.clone();
                let old = m2.values[r * wd + col];
                let new = match rng.random_range(0..4) {
                    0 => old + Val::ONE,
                    1 => old - Val::ONE,
                    2 => Val::ONE - old,
                    _ => Val::from_u64(rng.random()),
                };
                if new == old {
                    continue;
                }
                m2.values[r * wd + col] = new;
                tried += 1;
                let mut d = Balance::new();
                c.buses(t, m, &[(r + h - 1) % h, r], &mut d, -Val::ONE);
                c.buses(t, &m2, &[(r + h - 1) % h, r], &mut d, Val::ONE);
                d.retain(|_, v| *v != Val::ZERO);
                if d.is_empty() && c.constraints(t, &m2) {
                    missed.entry((c.airs[t].name(), col)).or_default().push(r);
                }
            }
        }
    }
    println!("{tried} single-cell changes, {} not noticed: {missed:?}", missed.len());
    assert!(missed.is_empty());
}

/// Real proofs against wrong statements.
#[test]
fn proof_is_bound_to_key_message_commitment_and_count() {
    let cfg = P.config();
    let (cl, w) = load_claim(&MLDSA65, 0);
    let one = std::slice::from_ref(&cl);
    let data = setup(&P, &cfg, one);
    let proof = prove(&cfg, &data, one, &[w.clone()]);
    verify(&cfg, &data.common, one, &proof).unwrap();
    let (pk, m, _) = rec(&MLDSA65, 0);
    let flip = |b: &[u8], at: usize| {
        let mut v = b.to_vec();
        v[at] ^= 1;
        v
    };
    let w1 = cl.w1_bytes();
    for (p, m, w1) in [
        (pk.to_vec(), flip(m, 0), w1.clone()),
        (flip(pk, 100), m.to_vec(), w1.clone()),
        (flip(pk, 0), m.to_vec(), w1.clone()),
        (rec(&MLDSA65, 1).0.to_vec(), m.to_vec(), w1.clone()),
        (pk.to_vec(), m.to_vec(), flip(&w1, 0)),
        (pk.to_vec(), m.to_vec(), flip(&w1, 767)),
    ] {
        let bad = Claim::new(Statement::new(&p, &m).unwrap(), &w1).unwrap();
        assert!(verify(&cfg, &data.common, &[bad], &proof).is_err());
    }
    // Same proof presented as covering two signatures.
    let two = [cl.clone(), cl.clone()];
    let data2 = setup(&P, &cfg, &two);
    assert!(verify(&cfg, &data2.common, &two, &proof).is_err());
    // Two signatures in the wrong order.
    let (c1, w1) = load_claim(&MLDSA65, 1);
    let pr = prove(&cfg, &data2, &[cl.clone(), c1.clone()], &[w.clone(), w1]);
    verify(&cfg, &data2.common, &[cl.clone(), c1.clone()], &pr).unwrap();
    assert!(verify(&cfg, &data2.common, &[c1, cl.clone()], &pr).is_err());
    // Mixed parameter sets: order still matters, and a proof for one set says
    // nothing about the other.
    let (d, wd) = load_claim(&MLDSA87, 0);
    let mixed = [cl.clone(), d.clone()];
    let dm = setup(&P, &cfg, &mixed);
    let pm = prove(&cfg, &dm, &mixed, &[w, wd]);
    verify(&cfg, &dm.common, &mixed, &pm).unwrap();
    assert!(verify(&cfg, &dm.common, &[d.clone(), cl.clone()], &pm).is_err());
    let d87 = setup(&P, &cfg, std::slice::from_ref(&d));
    assert!(verify(&cfg, &d87.common, std::slice::from_ref(&d), &proof).is_err());
}

/// Real proofs from a prover that holds one bad signature in a batch.
#[test]
fn one_bad_signature_spoils_the_batch() {
    let cfg = P.config();
    // Two of each parameter set.
    let (sts, wits): (Vec<_>, Vec<_>) =
        (0..4).map(|i| load_claim(&SCHEMES[i / 2], i)).unzip();
    let data = setup(&P, &cfg, &sts);
    verify(&cfg, &data.common, &sts, &prove(&cfg, &data, &sts, &wits)).unwrap();
    // Counts that are not powers of two leave unused rows.
    let data3 = setup(&P, &cfg, &sts[..3]);
    let p3 = prove(&cfg, &data3, &sts[..3], &wits[..3]);
    verify(&cfg, &data3.common, &sts[..3], &p3).unwrap();
    assert!(verify(&cfg, &data.common, &sts, &p3).is_err());
    for (i, f) in [
        (0usize, Box::new(|w: &mut Witness| w.z[2][7] -= 1) as Box<dyn Fn(&mut Witness)>),
        (1, Box::new(|w| w.h[3][9] ^= 1)),
        (2, Box::new(|w| w.z[6][255] += 1)),
        (3, Box::new(|w| w.z[0][0] = 600_000)),
    ] {
        let mut bad = wits.clone();
        f(&mut bad[i]);
        // With the honest commitment, and with the one the bad signature gives.
        let mut own = sts.clone();
        own[i] = claim(&sts[i].st, &bad[i]);
        for cl in [&sts, &own] {
            let p = prove(&cfg, &data, cl, &bad);
            assert!(verify(&cfg, &data.common, cl, &p).is_err());
        }
    }
    let mut swapped = wits;
    swapped.swap(0, 1);
    let p = prove(&cfg, &data, &sts, &swapped);
    assert!(verify(&cfg, &data.common, &sts, &p).is_err());
}

/// Damaged proof bytes must give an error, never acceptance or a crash.
#[test]
fn damaged_proofs_are_refused() {
    let cfg = P.config();
    let (cl, w) = load_claim(&MLDSA65, 0);
    let sts = [cl];
    let data = setup(&P, &cfg, &sts);
    let bytes = postcard::to_allocvec(&prove(&cfg, &data, &sts, &[w])).unwrap();
    let mut rng = StdRng::seed_from_u64(3);
    let (mut undecodable, mut refused) = (0, 0);
    for i in 0..400 {
        let mut b = bytes.clone();
        if i % 8 == 0 {
            b.truncate(rng.random_range(0..bytes.len()));
        } else {
            // Half of the damage goes to the small head of the proof.
            let span = if i % 2 == 0 { 4096 } else { bytes.len() };
            let at = rng.random_range(0..span);
            b[at] ^= 1 << rng.random_range(0..8);
        }
        match postcard::from_bytes::<Proof>(&b) {
            Err(_) => undecodable += 1,
            Ok(p) => {
                // A flip can be a second encoding of the same number; compare values.
                if postcard::to_allocvec(&p).unwrap() == bytes {
                    println!("byte change decodes to the same proof");
                    continue;
                }
                assert!(verify(&cfg, &data.common, &sts, &p).is_err(), "damaged proof {i} accepted");
                refused += 1;
            }
        }
    }
    println!("{undecodable} undecodable, {refused} refused by the check");
}

/// The decomposition constraints admit exactly one witness for every residue,
/// and it is the one the standard prescribes.
#[test]
fn decomposition_is_unique_for_every_residue() {
    let q = mldsa::Q as i64;
    let mut seen = vec![false; q as usize];
    for r1 in 0..16i64 {
        for pos in 0..2i64 {
            for s in 0..1i64 << 18 {
                let e = (r1 == 0) as i64;
                if !(0..1 << 18).contains(&(s + 256 - e * (1 - pos))) {
                    continue;
                }
                let r0 = if pos == 1 { s + 1 } else { -s };
                let r = mldsa::modq(r1 * mldsa::ALPHA + r0);
                assert!(!std::mem::replace(&mut seen[r as usize], true), "two witnesses for {r}");
                assert_eq!(mldsa::decompose(r), (r1, r0));
            }
        }
    }
    assert!(seen.iter().all(|&x| x));
}

/// The C entry point: the valid case, and garbage of every shape.
#[test]
fn c_interface_refuses_garbage() {
    use qsagg::ffi::{NETWORK_PARAMS, PROFILES, encode_claims, parse_claims, proof_bytes, prove_bytes, verify_bytes};
    let cfg = NETWORK_PARAMS.config();
    let (cl, w): (Vec<_>, Vec<_>) = (0..2).map(|i| load_claim(&SCHEMES[i], i)).unzip();
    let msgs: Vec<&[u8]> = (0..2).map(|i| rec(&SCHEMES[i], i).1).collect();
    let claims = encode_claims(&cl, &msgs);
    assert_eq!(parse_claims(&claims).unwrap().len(), 2);
    let data = setup(&NETWORK_PARAMS, &cfg, &cl);
    let raw = prove(&cfg, &data, &cl, &w);
    let proof = proof_bytes(1, &raw).unwrap();
    assert!(verify_bytes(&proof, &claims));
    // The settings byte is bound: the same proof under the other settings, or
    // under an unknown number, is refused.
    for id in [0u8, 2, 255] {
        assert!(!verify_bytes(&proof_bytes(id, &raw).unwrap(), &claims));
    }
    assert!(!verify_bytes(&postcard::to_allocvec(&raw).unwrap(), &claims));
    // Both settings prove and check through the byte interface.
    for id in 0..PROFILES.len() as u8 {
        let mut input = Vec::new();
        for i in 0..2 {
            let (pk, msg, sig) = rec(&SCHEMES[i], i);
            input.push(SCHEMES[i].name.parse::<u8>().unwrap());
            input.extend_from_slice(pk);
            input.extend_from_slice(&(msg.len() as u32).to_le_bytes());
            input.extend_from_slice(msg);
            input.extend_from_slice(sig);
        }
        let (p, c) = prove_bytes(&input, id).unwrap();
        assert_eq!(p[0], id);
        assert_eq!(c, claims);
        assert!(verify_bytes(&p, &c));
        // The claims alone, without proving, are the same bytes.
        assert_eq!(qsagg::ffi::claims_bytes(&input).unwrap(), claims);
    }
    assert!(prove_bytes(&[65], 2).is_none());
    assert!(qsagg::ffi::claims_bytes(&[65]).is_none());
    assert!(qsagg::ffi::claims_bytes(&[]).is_none());
    let mut rng = StdRng::seed_from_u64(4);
    for _ in 0..200 {
        let mut c = claims.clone();
        match rng.random_range(0..3) {
            0 => c.truncate(rng.random_range(0..c.len())),
            1 => {
                let at = rng.random_range(0..c.len());
                c[at] ^= 1 << rng.random_range(0..8);
            }
            _ => c.extend((0..rng.random_range(1..50)).map(|_| rng.random::<u8>())),
        }
        assert!(!verify_bytes(&proof, &c));
        let junk: Vec<u8> = (0..rng.random_range(0..5000)).map(|_| rng.random()).collect();
        assert!(!verify_bytes(&junk, &claims));
    }
    assert!(!verify_bytes(&proof, &[]));
}

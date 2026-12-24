//! Attempts to get a false statement, or a corrupted witness, past the checks.

use std::collections::HashMap;
use std::sync::LazyLock;

use p3_air::{BaseAir, SymbolicExpression, check_all_constraints};
use p3_field::{PrimeCharacteristicRing, PrimeField64};
use p3_lookup::{Kind, Lookups};
use p3_matrix::{Matrix, dense::RowMajorMatrix};
use qsagg::airs::{QAir, ball};
use qsagg::mldsa::{self, PK_BYTES, SIG_BYTES, Statement, Witness};
use qsagg::{Params, Proof, Val, prove, setup, trace, verify};
use rand::rngs::StdRng;
use rand::{RngExt, SeedableRng};

const REC: usize = PK_BYTES + 32 + SIG_BYTES;
static VECTORS: LazyLock<Vec<u8>> =
    LazyLock::new(|| std::fs::read(concat!(env!("CARGO_MANIFEST_DIR"), "/vectors.bin")).unwrap());

fn rec(i: usize) -> (&'static [u8], &'static [u8], &'static [u8]) {
    let r = &VECTORS[i * REC..][..REC];
    (&r[..PK_BYTES], &r[PK_BYTES..PK_BYTES + 32], &r[PK_BYTES + 32..])
}
fn load(i: usize) -> (Statement, Witness) {
    let (pk, m, s) = rec(i);
    (Statement::new(pk, m).unwrap(), Witness::decode(s).unwrap())
}

const P: Params = Params { log_blowup: 3, queries: 75, query_pow: 16, log_arity: 3, log_final: 0 };

/// Evaluates every constraint and every bus directly, without a proof.
/// Returns the first table or bus that objects.
struct Checker {
    airs: Vec<QAir<Val>>,
    lookups: Vec<Lookups<Val>>,
    pre: Vec<Option<RowMajorMatrix<Val>>>,
    pv: Vec<Vec<Val>>,
}

impl Checker {
    fn new(sts: &[Statement]) -> Self {
        let airs = QAir::<Val>::all(sts);
        let mut pv = vec![vec![]; airs.len()];
        pv[0] = qsagg::statement_digest(sts);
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

#[test]
fn reference_verifier_agrees_with_checker() {
    for i in 0..16 {
        let (st, w) = load(i);
        assert!(mldsa::verify(&st, &w));
        let c = Checker::new(std::slice::from_ref(&st));
        assert!(c.accepts(&trace::generate(&[st], &[w])));
    }
}

/// Bad signatures of every kind, with the prover doing its best.
#[test]
fn invalid_signatures_do_not_satisfy_the_constraints() {
    let mut rng = StdRng::seed_from_u64(1);
    let (st, w) = load(0);
    let c = Checker::new(std::slice::from_ref(&st));
    let mut n = 0;
    let mut check = |bad: Witness, what: &str| {
        assert!(!mldsa::verify(&st, &bad), "{what}: reference accepts");
        assert!(!c.accepts(&trace::generate(std::slice::from_ref(&st), &[bad])), "{what}");
        n += 1;
    };
    for _ in 0..40 {
        let mut b = w.clone();
        b.z[rng.random_range(0..5)][rng.random_range(0..256)] += 1;
        check(b, "z changed by one");
        let mut b = w.clone();
        b.c_tilde[rng.random_range(0..48)] ^= 1 << rng.random_range(0..8);
        check(b, "c_tilde bit");
        let mut b = w.clone();
        b.h[rng.random_range(0..6)][rng.random_range(0..256)] ^= 1;
        check(b, "hint bit");
    }
    for v in [mldsa::Z_BOUND + 1, -mldsa::Z_BOUND - 1, mldsa::GAMMA1, 1 - mldsa::GAMMA1] {
        let mut b = w.clone();
        b.z[0][0] = v;
        check(b, "z out of range");
    }
    let (_, other) = load(1);
    check(other, "signature by another key");
    println!("{n} invalid signatures refused");
}

/// 56 hints must trip the count rule itself, whatever else goes wrong.
#[test]
fn too_many_hints_are_refused() {
    let (st, mut w) = load(0);
    // Any extra hints also change w1, so look at the count rule by itself.
    let mut left = 56 - w.h.iter().flatten().map(|&x| x as usize).sum::<usize>();
    'o: for r in w.h.iter_mut() {
        for x in r.iter_mut() {
            if left == 0 {
                break 'o;
            }
            if *x == 0 {
                *x = 1;
                left -= 1;
            }
        }
    }
    let c = Checker::new(std::slice::from_ref(&st));
    let b = c.balance(&trace::generate(&[st], &[w]));
    assert!(b.keys().any(|(n, _)| n == "r8"), "count rule did not fire");
}

/// Changes single cells everywhere. Every change must be noticed.
#[test]
fn every_witness_cell_matters() {
    let mut rng = StdRng::seed_from_u64(2);
    let (st, w) = load(3);
    let c = Checker::new(std::slice::from_ref(&st));
    let tr = trace::generate(&[st], &[w]);
    let base = c.balance(&tr);
    assert!(base.is_empty());
    let mut missed: HashMap<(String, usize), Vec<usize>> = HashMap::new();
    let mut tried = 0;
    for (t, m) in tr.iter().enumerate() {
        let (h, wd) = (m.height(), m.width());
        let rounds = if wd > 1000 { 1 } else if wd == 1 { 40 } else { 24 };
        for col in 0..wd {
            for _ in 0..rounds {
                // Only rows that belong to the signature.
                let used = match t {
                    1 => 3072,
                    3 => 119,
                    4 => 192,
                    _ => h,
                };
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
    let mut unexplained = 0;
    for ((name, col), rows) in &missed {
        // Cells the constraints deliberately ignore.
        let idle = match (name.as_str(), *col) {
            // Sampling rows after the 49th accepted byte, or rejected bytes.
            ("ball", ball::S | ball::V | ball::TS) => true,
            // Sign bits 49..64 are recombined but unused; rows 64.. are padding.
            ("ball", ball::SB | ball::ACC) => rows.iter().all(|&r| r >= 63),
            // Export flag of the hash table, not used here.
            ("keccak", 24) => true,
            _ => false,
        };
        if !idle {
            unexplained += 1;
            println!("NOT NOTICED: {name} column {col} rows {rows:?}");
        } else {
            println!("idle cell: {name} column {col} rows {rows:?}");
        }
    }
    println!("{tried} single-cell changes, {unexplained} unexplained");
    assert_eq!(unexplained, 0);
}

/// Real proofs against wrong statements.
#[test]
fn proof_is_bound_to_key_message_and_count() {
    let cfg = P.config();
    let (st, w) = load(0);
    let data = setup(&cfg, std::slice::from_ref(&st));
    let proof = prove(&cfg, &data, std::slice::from_ref(&st), &[w.clone()]);
    verify(&cfg, &data.common, std::slice::from_ref(&st), &proof).unwrap();
    let (pk, m, _) = rec(0);
    let mut m2 = m.to_vec();
    m2[0] ^= 1;
    let mut pk_t = pk.to_vec();
    pk_t[100] ^= 1;
    let mut pk_rho = pk.to_vec();
    pk_rho[0] ^= 1;
    for (p, m) in [(pk, &m2[..]), (&pk_t, m), (&pk_rho, m), (rec(1).0, m)] {
        let bad = Statement::new(p, m).unwrap();
        assert!(verify(&cfg, &data.common, &[bad], &proof).is_err());
    }
    // Same proof presented as covering two signatures.
    let two = [st.clone(), st.clone()];
    let data2 = setup(&cfg, &two);
    assert!(verify(&cfg, &data2.common, &two, &proof).is_err());
    // Two signatures in the wrong order.
    let (s1, w1) = load(1);
    let pr = prove(&cfg, &data2, &[st.clone(), s1.clone()], &[w, w1]);
    verify(&cfg, &data2.common, &[st.clone(), s1.clone()], &pr).unwrap();
    assert!(verify(&cfg, &data2.common, &[s1, st], &pr).is_err());
}

/// Real proofs from a prover that holds one bad signature in a batch.
#[test]
fn one_bad_signature_spoils_the_batch() {
    let cfg = P.config();
    let (sts, wits): (Vec<_>, Vec<_>) = (0..4).map(load).unzip();
    let data = setup(&cfg, &sts);
    verify(&cfg, &data.common, &sts, &prove(&cfg, &data, &sts, &wits)).unwrap();
    for (i, f) in [
        (0usize, Box::new(|w: &mut Witness| w.z[2][7] -= 1) as Box<dyn Fn(&mut Witness)>),
        (1, Box::new(|w| w.h[3][9] ^= 1)),
        (2, Box::new(|w| w.c_tilde[0] ^= 1)),
        (3, Box::new(|w| w.z[0][0] = 600_000)),
    ] {
        let mut bad = wits.clone();
        f(&mut bad[i]);
        let p = prove(&cfg, &data, &sts, &bad);
        assert!(verify(&cfg, &data.common, &sts, &p).is_err());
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
    let (st, w) = load(0);
    let sts = [st];
    let data = setup(&cfg, &sts);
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

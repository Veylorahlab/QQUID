// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

//! Soundness kit: systematic attempts to get a wrong witness, a wrong
//! signature or a wrong public input past the checks.
//!
//! Driven by `contrib/soundness/run-all.sh`; see doc/audit/SOUNDNESS-KIT.md.
//! Environment:
//!
//! * `QSAGG_KIT_MODE`: `quick` (default), `full`, or `mutants` (smallest,
//!   used as the test command of cargo-mutants).
//! * `QSAGG_KIT_OUT`: directory for the signature cases that are compared
//!   with the node's own ML-DSA code (`contrib/soundness/mldsa_ref.c`).
//!
//! Every test prints lines starting with `KIT` that the runner collects.
//! These tests can find holes. They cannot show that there are none.

use std::collections::{BTreeSet, HashMap};
use std::panic::{AssertUnwindSafe, catch_unwind};
use std::sync::LazyLock;

use p3_air::symbolic::{AirLayout, BaseEntry, BaseLeaf, SymbolicExpr, SymbolicExpression};
use p3_air::{BaseAir, check_all_constraints};
use p3_batch_stark::verify_batch;
use p3_field::{PrimeCharacteristicRing, PrimeField64};
use p3_lookup::{InteractionSymbolicBuilder, Kind, Lookups};
use p3_matrix::Matrix;
use p3_matrix::dense::RowMajorMatrix;
use qsagg::airs::{self, QAir, SigLayout, nt, sig_pre};
use qsagg::ffi::{NETWORK_PARAMS, PROFILES, encode_claims, proof_bytes, verify_bytes};
use qsagg::mldsa::{
    self, Claim, GAMMA1, MLDSA65, MLDSA87, Poly, Q, SCHEMES, Scheme, Statement, Witness, commitment,
};
use qsagg::{Challenge, Params, Proof, Val, claims_digest, prove, setup, trace, verify};
use rand::rngs::StdRng;
use rand::{RngExt, SeedableRng};

// ---------------------------------------------------------------------------
// Settings and test vectors
// ---------------------------------------------------------------------------

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
enum Mode {
    Mutants,
    Quick,
    Full,
}

fn mode() -> Mode {
    match std::env::var("QSAGG_KIT_MODE").as_deref() {
        Ok("full") => Mode::Full,
        Ok("mutants") => Mode::Mutants,
        _ => Mode::Quick,
    }
}

static V65: LazyLock<Vec<u8>> =
    LazyLock::new(|| std::fs::read(concat!(env!("CARGO_MANIFEST_DIR"), "/vectors.bin")).unwrap());
static V87: LazyLock<Vec<u8>> =
    LazyLock::new(|| std::fs::read(concat!(env!("CARGO_MANIFEST_DIR"), "/vectors87.bin")).unwrap());

/// Key, message and signature number `i` of a parameter set.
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
fn claim(st: &Statement, w: &Witness) -> Claim {
    Claim::new(st.clone(), &commitment(st, w)).unwrap()
}
fn load_claim(s: &Scheme, i: usize) -> (Claim, Witness) {
    let (st, w) = load(s, i);
    (claim(&st, &w), w)
}
fn scheme_byte(s: &Scheme) -> u8 {
    s.name.parse().unwrap()
}

const P64: u128 = 0xffff_ffff_0000_0001;

fn fe(x: i128) -> Val {
    Val::from_u64(x.rem_euclid(P64 as i128) as u64)
}

// ---------------------------------------------------------------------------
// A row-level evaluator of the constraints and buses
// ---------------------------------------------------------------------------

/// Which columns an expression reads.
#[derive(Default, Clone)]
struct Deps {
    cur: BTreeSet<usize>,
    nxt: BTreeSet<usize>,
    periodic: BTreeSet<usize>,
}

fn deps(e: &SymbolicExpression<Val>, d: &mut Deps) {
    use SymbolicExpr::*;
    match e {
        Leaf(BaseLeaf::Variable(v)) => match v.entry {
            BaseEntry::Main { offset: 0 } => {
                d.cur.insert(v.index);
            }
            BaseEntry::Main { offset: 1 } => {
                d.nxt.insert(v.index);
            }
            BaseEntry::Periodic => {
                d.periodic.insert(v.index);
            }
            _ => {}
        },
        Leaf(_) => {}
        Add { x, y, .. } | Sub { x, y, .. } | Mul { x, y, .. } => {
            deps(x, d);
            deps(y, d);
        }
        Neg { x, .. } => deps(x, d),
    }
}

/// One table with everything needed to evaluate a single row.
struct Table {
    air: QAir<Val>,
    name: String,
    pre: RowMajorMatrix<Val>,
    periodic: Vec<Vec<Val>>,
    pv: Vec<Val>,
    constraints: Vec<SymbolicExpression<Val>>,
    /// Per main column: constraints that read it in the current / next row.
    c_cur: Vec<Vec<usize>>,
    c_nxt: Vec<Vec<usize>>,
    /// Per periodic column: constraints that read it.
    c_per: Vec<Vec<usize>>,
    lookups: Lookups<Val>,
    /// Per main column: is it read by any bus message or multiplicity?
    l_cur: Vec<bool>,
    /// True if any bus expression reads the next row.
    l_reads_next: bool,
}

impl Table {
    fn new(air: QAir<Val>, pv: Vec<Val>) -> Self {
        let width = BaseAir::<Val>::width(&air);
        let b = InteractionSymbolicBuilder::<Val, Challenge>::from_air(&air, AirLayout::from_air(&air));
        let constraints = b.base_constraints();
        let lookups = Lookups::from_air::<Challenge, _>(&air);
        let periodic = air.periodic_columns().into_owned();
        let (mut c_cur, mut c_nxt) = (vec![vec![]; width], vec![vec![]; width]);
        let mut c_per = vec![vec![]; periodic.len()];
        for (i, c) in constraints.iter().enumerate() {
            let mut d = Deps::default();
            deps(c, &mut d);
            d.cur.iter().for_each(|&x| c_cur[x].push(i));
            d.nxt.iter().for_each(|&x| c_nxt[x].push(i));
            d.periodic.iter().for_each(|&x| c_per[x].push(i));
        }
        let mut l_cur = vec![false; width];
        let mut l_reads_next = false;
        for l in lookups.iter() {
            assert!(matches!(l.kind, Kind::Global(_)), "only global buses are expected");
            for e in l.elements.iter().flatten().chain(&l.multiplicities) {
                let mut d = Deps::default();
                deps(e, &mut d);
                d.cur.iter().for_each(|&x| l_cur[x] = true);
                l_reads_next |= !d.nxt.is_empty();
                assert!(d.periodic.is_empty(), "a bus reads a public column");
            }
        }
        Self {
            name: air.name(),
            pre: air.preprocessed_trace().unwrap(),
            periodic,
            pv,
            constraints,
            c_cur,
            c_nxt,
            c_per,
            lookups,
            l_cur,
            l_reads_next,
            air,
        }
    }

    fn width(&self) -> usize {
        self.c_cur.len()
    }

    fn eval(&self, e: &SymbolicExpression<Val>, m: &RowMajorMatrix<Val>, r: usize) -> Val {
        let (h, w) = (m.height(), m.width());
        let n = (r + 1) % h;
        let pw = self.pre.width();
        self.walk(e, &m.values[r * w..][..w], &m.values[n * w..][..w], &self.pre.values[r * pw..][..pw], r, h)
    }

    fn walk(&self, e: &SymbolicExpression<Val>, m: &[Val], n: &[Val], p: &[Val], r: usize, h: usize) -> Val {
        use SymbolicExpr::*;
        match e {
            Leaf(BaseLeaf::Constant(c)) => *c,
            Leaf(BaseLeaf::Variable(v)) => match v.entry {
                BaseEntry::Main { offset: 0 } => m[v.index],
                BaseEntry::Main { offset: 1 } => n[v.index],
                BaseEntry::Preprocessed { offset: 0 } => p[v.index],
                BaseEntry::Periodic => {
                    let c = &self.periodic[v.index];
                    c[r % c.len()]
                }
                BaseEntry::Public => self.pv[v.index],
                _ => unreachable!("unexpected column offset"),
            },
            Leaf(BaseLeaf::IsFirstRow) => Val::from_bool(r == 0),
            Leaf(BaseLeaf::IsLastRow) => Val::from_bool(r == h - 1),
            Leaf(BaseLeaf::IsTransition) => Val::from_bool(r != h - 1),
            Add { x, y, .. } => self.walk(x, m, n, p, r, h) + self.walk(y, m, n, p, r, h),
            Sub { x, y, .. } => self.walk(x, m, n, p, r, h) - self.walk(y, m, n, p, r, h),
            Mul { x, y, .. } => self.walk(x, m, n, p, r, h) * self.walk(y, m, n, p, r, h),
            Neg { x, .. } => -self.walk(x, m, n, p, r, h),
        }
    }

    /// Does any of the listed constraints fail in row `r`?
    fn violated(&self, m: &RowMajorMatrix<Val>, r: usize, which: &[usize]) -> bool {
        which.iter().any(|&i| self.eval(&self.constraints[i], m, r) != Val::ZERO)
    }

    /// Every constraint in every row, with the row evaluator.
    fn all_rows_hold(&self, m: &RowMajorMatrix<Val>) -> bool {
        let all: Vec<usize> = (0..self.constraints.len()).collect();
        (0..m.height()).all(|r| !self.violated(m, r, &all))
    }

    /// Every constraint in every row, with the library's own checker.
    fn library_accepts(&self, m: &RowMajorMatrix<Val>) -> bool {
        check_all_constraints(&self.air, m, &self.pv, Some(1)).is_ok()
    }

    /// Signed bus contributions of one row.
    fn buses(&self, m: &RowMajorMatrix<Val>, r: usize, bal: &mut Balance, sign: Val) {
        for l in self.lookups.iter() {
            let Kind::Global(name) = &l.kind else { unreachable!() };
            for (e, mult) in l.elements.iter().zip(&l.multiplicities) {
                let c = self.eval(mult, m, r) * sign;
                if c != Val::ZERO {
                    let key = (name.clone(), e.iter().map(|x| self.eval(x, m, r).as_canonical_u64()).collect());
                    *bal.entry(key).or_insert(Val::ZERO) += c;
                }
            }
        }
    }

    /// Is row `r` one that carries a signature? Rows after the last signature
    /// are unused by design.
    fn active(&self, r: usize) -> bool {
        let pw = self.pre.width();
        match &self.air {
            QAir::Sig { .. } => self.pre.values[r * pw + sig_pre::ACT] == Val::ONE,
            QAir::Ntt { .. } => self.pre.values[r * pw + nt::pre::ACT] == Val::ONE,
            QAir::Range(_) => true,
        }
    }
}

type Balance = HashMap<(String, Vec<u64>), Val>;

struct Checker {
    tables: Vec<Table>,
}

/// How a change was noticed.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
enum Caught {
    No,
    Constraint,
    Bus,
    Both,
}

impl Checker {
    fn new(claims: &[Claim]) -> Self {
        let airs = QAir::<Val>::all(claims);
        let digest = claims_digest(claims);
        let tables = airs
            .into_iter()
            .enumerate()
            .map(|(i, a)| Table::new(a, if i == 0 { digest.clone() } else { vec![] }))
            .collect();
        Self { tables }
    }

    fn balance(&self, tr: &[RowMajorMatrix<Val>]) -> Balance {
        let mut b = Balance::new();
        for (t, m) in self.tables.iter().zip(tr) {
            for r in 0..m.height() {
                t.buses(m, r, &mut b, Val::ONE);
            }
        }
        b.retain(|_, v| *v != Val::ZERO);
        b
    }

    /// The whole statement: every bus balanced and every constraint held,
    /// by the library's checker.
    fn accepts(&self, tr: &[RowMajorMatrix<Val>]) -> bool {
        self.balance(tr).is_empty() && self.tables.iter().zip(tr).all(|(t, m)| t.library_accepts(m))
    }

    /// Applies `cells` (row, column, new value) to table `t`, reports how the
    /// change is noticed, and restores the table. The traces must balance
    /// before the change, so a difference on the transform bus is an
    /// imbalance. "Bus" in the result means the transform bus, or a lookup
    /// of a value outside its range table.
    fn try_change(&self, t: usize, m: &mut RowMajorMatrix<Val>, cells: &[(usize, usize, Val)]) -> Caught {
        let tab = &self.tables[t];
        let (h, w) = (m.height(), m.width());
        let mut rows = BTreeSet::new();
        for &(r, _, _) in cells {
            rows.insert(r);
            if tab.l_reads_next {
                rows.insert((r + h - 1) % h);
            }
        }
        let mut d = Balance::new();
        for &r in &rows {
            tab.buses(m, r, &mut d, -Val::ONE);
        }
        let old: Vec<Val> = cells.iter().map(|&(r, c, _)| m.values[r * w + c]).collect();
        for &(r, c, v) in cells {
            m.values[r * w + c] = v;
        }
        for &r in &rows {
            tab.buses(m, r, &mut d, Val::ONE);
        }
        d.retain(|_, v| *v != Val::ZERO);
        // A value looked up in a range table is only as fixed as the table's
        // counts, and the counts are the prover's to choose. So a change
        // from one in-range value to another does not count as noticed by
        // the range bus: the prover would adjust the counts to match. What
        // does count is a lookup of a value the table does not hold.
        if !matches!(tab.air, QAir::Range(_)) {
            d.retain(|(name, key), _| match name.as_str() {
                "r12" => key[0] >= 1 << 12,
                "r16" => key[0] >= 1 << 16,
                _ => true,
            });
        }
        let mut constraint = false;
        for &(r, c, _) in cells {
            if tab.violated(m, r, &tab.c_cur[c]) || tab.violated(m, (r + h - 1) % h, &tab.c_nxt[c]) {
                constraint = true;
                break;
            }
        }
        for (&(r, c, _), &o) in cells.iter().zip(&old) {
            m.values[r * w + c] = o;
        }
        match (constraint, !d.is_empty()) {
            (false, false) => Caught::No,
            (true, false) => Caught::Constraint,
            (false, true) => Caught::Bus,
            (true, true) => Caught::Both,
        }
    }
}

/// Claims and witnesses for `n65` + `n87` signatures, interleaved.
fn batch(n65: usize, n87: usize) -> (Vec<Claim>, Vec<Witness>) {
    let mut v = Vec::new();
    for i in 0..n65.max(n87) {
        if i < n65 {
            v.push(load_claim(&MLDSA65, i % 16));
        }
        if i < n87 {
            v.push(load_claim(&MLDSA87, i % 16));
        }
    }
    v.into_iter().unzip()
}

// ---------------------------------------------------------------------------
// 1. Constraint mutation harness
// ---------------------------------------------------------------------------

#[derive(Default)]
struct Tally {
    tried: u64,
    by_constraint: u64,
    by_bus: u64,
    by_both: u64,
    missed: Vec<String>,
    pad_tried: u64,
    pad_constraint: u64,
    pad_inert: u64,
    pad_live: Vec<String>,
    /// Changes that give a second table satisfying everything, with every
    /// value the row passes on unchanged. See `SECOND_WITNESS`.
    second_witness: u64,
}

impl Tally {
    fn caught(&self) -> u64 {
        self.by_constraint + self.by_bus + self.by_both
    }
    fn add(&mut self, c: Caught, what: impl Fn() -> String) {
        self.tried += 1;
        match c {
            Caught::No => {
                if self.missed.len() < 50 {
                    self.missed.push(what());
                } else {
                    self.missed.push(String::new());
                }
            }
            Caught::Constraint => self.by_constraint += 1,
            Caught::Bus => self.by_bus += 1,
            Caught::Both => self.by_both += 1,
        }
    }
    /// A change in a row past the last signature. It must not reach a bus:
    /// such a row is allowed to hold anything only because nothing reads it.
    fn add_padding(&mut self, c: Caught, what: impl Fn() -> String) {
        self.pad_tried += 1;
        match c {
            Caught::No => self.pad_inert += 1,
            Caught::Constraint => self.pad_constraint += 1,
            Caught::Bus | Caught::Both => self.pad_live.push(what()),
        }
    }
    fn merge(&mut self, o: Tally) {
        self.tried += o.tried;
        self.by_constraint += o.by_constraint;
        self.by_bus += o.by_bus;
        self.by_both += o.by_both;
        self.missed.extend(o.missed);
        self.pad_tried += o.pad_tried;
        self.pad_constraint += o.pad_constraint;
        self.pad_inert += o.pad_inert;
        self.pad_live.extend(o.pad_live);
        self.second_witness += o.second_witness;
    }
}

/// Replacement values for a cell that holds `old`. The first two are always
/// tried; of the rest, quick mode takes one per cell in rotation and full
/// mode takes all.
fn replacements(old: Val, rng: &mut StdRng, pick: usize, all: bool) -> Vec<Val> {
    let o = old.as_canonical_u64() as i128;
    let q = Q as i128;
    let edge = [
        0,
        1,
        P64 as i128 - 1,
        o - 1,
        -o,
        1 - o,
        o + (1 << 16),
        o - (1 << 16),
        o + (1 << 12),
        o + q,
        o - q,
        (1 << 16) - 1,
        1 << 16,
        (1 << 12) - 1,
        1 << 12,
        q,
        q - 1,
        1 << 32,
        o + (1 << 32),
        (1 << 32) - 1,
        (P64 as i128 - 1) / 2,
        P64 as i128 - (1 << 16),
    ];
    let mut v = vec![old + Val::ONE, Val::from_u64(rng.random())];
    if all {
        v.extend(edge.iter().map(|&x| fe(x)));
    } else {
        v.push(fe(edge[pick % edge.len()]));
    }
    v.retain(|&x| x != old);
    v.dedup();
    v
}

/// Rows to change in a table. Small tables: every row. Large tables: the
/// first and last rows of every signature or transform, the rows on either
/// side of every boundary between them, the first unused row, the table's
/// first and last row, and random rows.
fn rows_to_try(tab: &Table, h: usize, rng: &mut StdRng, m: Mode) -> Vec<usize> {
    let small = match m {
        Mode::Mutants => 0,
        Mode::Quick => 1024,
        Mode::Full => 4096,
    };
    if h <= small {
        return (0..h).collect();
    }
    let (unit, random) = match (&tab.air, m) {
        (QAir::Sig { .. }, Mode::Mutants) => (256, 4),
        (QAir::Ntt { .. }, Mode::Mutants) => (64, 4),
        (QAir::Sig { .. }, _) => (256, 64),
        (QAir::Ntt { .. }, _) => (64, 96),
        (QAir::Range(_), _) => return (0..h).collect(),
    };
    let mut rows = BTreeSet::from([0, 1, h - 2, h - 1]);
    let units: Vec<usize> = if m == Mode::Mutants {
        vec![0, h / unit / 2]
    } else {
        (0..h / unit).collect()
    };
    for u in units {
        let b = u * unit;
        rows.extend([b, b + 1, b + unit / 2, b + unit - 2, b + unit - 1]);
        if unit == 64 {
            // Each transform has four double layers of 16 rows.
            rows.extend([b + 15, b + 16, b + 31, b + 32, b + 47, b + 48]);
        }
    }
    for _ in 0..random {
        rows.insert(rng.random_range(0..h));
    }
    rows.into_iter().filter(|&r| r < h).collect()
}

fn single_cells(c: &Checker, tr: &mut [RowMajorMatrix<Val>], label: &str, m: Mode) -> Tally {
    let mut total = Tally::default();
    let mut rng = StdRng::seed_from_u64(0x51);
    for t in 0..tr.len() {
        let tab = &c.tables[t];
        let (h, w) = (tr[t].height(), tr[t].width());
        let rows = rows_to_try(tab, h, &mut rng, m);
        let mut tally = Tally::default();
        let mut cross = 0;
        for &r in &rows {
            let active = tab.active(r);
            for col in 0..w {
                if m == Mode::Mutants && (r + col) % 3 != 0 && w > 1 {
                    continue;
                }
                let old = tr[t].values[r * w + col];
                for new in replacements(old, &mut rng, r + col, m == Mode::Full) {
                    let how = c.try_change(t, &mut tr[t], &[(r, col, new)]);
                    let what = || format!("{label} {} row {r} column {col}: {old} -> {new}", tab.name);
                    if active {
                        tally.add(how, what);
                    } else {
                        tally.add_padding(how, what);
                    }
                    // Compare the row evaluator with the library's checker
                    // on a sample, and on everything that was not noticed.
                    let sample = cross < 24 && rng.random_range(0..2000) == 0;
                    if sample || (how == Caught::No && active) {
                        cross += 1;
                        tr[t].values[r * w + col] = new;
                        let lib = tab.library_accepts(&tr[t]);
                        tr[t].values[r * w + col] = old;
                        let ours = matches!(how, Caught::Constraint | Caught::Both);
                        assert_eq!(!lib, ours, "row evaluator and library disagree: {}", what());
                    }
                }
            }
        }
        println!(
            "KIT mutation trace={label} table={} kind=single rows={}/{h} tried={} caught={} by_constraint={} by_bus={} by_both={} missed={} unused_rows_tried={} unused_caught={} unused_inert={} unused_reaching_a_bus={}",
            tab.name,
            rows.len(),
            tally.tried,
            tally.caught(),
            tally.by_constraint,
            tally.by_bus,
            tally.by_both,
            tally.missed.len(),
            tally.pad_tried,
            tally.pad_constraint,
            tally.pad_inert,
            tally.pad_live.len(),
        );
        total.merge(tally);
    }
    total
}

/// The change that went unnoticed before the remainder was compared with Q.
///
/// The remainder `t` of a product `twiddle * x` used to be checked only to
/// be below 2^24, so `t + Q` (with the quotient one lower) passed too. For
/// the second butterfly of a group, the remainder feeds only the two
/// products of the group's second layer, where the extra `Q` disappeared
/// into their quotients: the four values the group passes on did not change
/// at all, and the result was a second table for the same claims. The
/// constraints now require `t < Q` (see `eval_ntt`), so this change must be
/// noticed like any other, whichever value the zero flag is given. The
/// harness counts the cases where it is not, and the count must be zero.
const SECOND_WITNESS: &str = "other_remainder_of_second_butterfly_row_recomputed";

/// The honest transform row for the four inputs `a`, as `trace.rs` fills it.
/// `alt` picks, for butterfly `alt.0`, the other remainder `t + Q` (with the
/// quotient one lower) when its limbs fit, which the product equation alone
/// allows. The zero flag of that product then follows the low limb as in an
/// honest row when `alt.1` is true and is the opposite otherwise.
fn ntt_row(a: [u64; 4], tw: [u64; 3], alt: Option<(usize, bool)>) -> Option<[u64; nt::GW]> {
    let mut row = [0u64; nt::GW];
    let mut a = a;
    row[..4].copy_from_slice(&a);
    let pairs = [(0, 2, tw[0]), (1, 3, tw[0]), (0, 1, tw[1]), (2, 3, tw[2])];
    for (m, (x, y, tw)) in pairs.into_iter().enumerate() {
        let prod = tw * a[y];
        let (mut r, mut k) = (prod % Q, prod / Q);
        let mut flag_follows = true;
        if let Some((am, follows)) = alt {
            if am == m {
                if k == 0 || r + Q >= 1 << 24 {
                    return None;
                }
                r += Q;
                k -= 1;
                flag_follows = follows;
            }
        }
        let zero = ((r & 0xfff == 0) == flag_follows) as u64;
        row[4 + nt::MW * m..][..nt::MW].copy_from_slice(&[r & 0xfff, r >> 12, k & 0xfff, k >> 12, zero]);
        let u = a[x];
        a[x] = u + r;
        a[y] = u + 3 * Q - r;
    }
    Some(row)
}

/// Changes to several related cells at once, chosen so that the obvious
/// single-row rule still holds and something else has to notice.
fn related_cells(c: &Checker, claims: &[Claim], tr: &mut [RowMajorMatrix<Val>], label: &str, m: Mode) -> Tally {
    let mut total = Tally::default();
    let mut rng = StdRng::seed_from_u64(0x52);
    let per_kind = match m {
        Mode::Mutants => 6,
        Mode::Quick => 60,
        Mode::Full => 600,
    };
    for t in 0..tr.len() {
        let tab = &c.tables[t];
        let (h, w) = (tr[t].height(), tr[t].width());
        let act: Vec<usize> = (0..h).filter(|&r| tab.active(r)).collect();
        let mut tally = Tally::default();
        // (kind, must the row rules alone stay satisfied?, cells)
        let mut changes: Vec<(&str, bool, Vec<(usize, usize, Val)>)> = Vec::new();
        let get = |m: &RowMajorMatrix<Val>, r: usize, col: usize| m.values[r * w + col];
        let int = |m: &RowMajorMatrix<Val>, r: usize, col: usize| m.values[r * w + col].as_canonical_u64() as i128;
        match &tab.air {
            QAir::Sig { s, .. } => {
                let lay = SigLayout::new(s);
                let group: Vec<&Claim> = claims.iter().filter(|c| c.st.s == *s).collect();
                for _ in 0..per_kind {
                    let r = act[rng.random_range(0..act.len())];
                    let m0 = &tr[t];
                    // z: low limb and the low limb of its range witness move together.
                    let b = lay.z(rng.random_range(0..s.l));
                    let d = if int(m0, r, b) < 65535 && int(m0, r, b + 5) < 65535 { 1 } else { -1 };
                    changes.push(("z_and_range_witness", true, vec![(r, b, fe(int(m0, r, b) + d)), (r, b + 5, fe(int(m0, r, b + 5) + d))]));
                    // z: the same number written with an oversized low limb.
                    let bit = int(m0, r, b + 1);
                    let d = if bit == 1 { 1 } else { -1 };
                    changes.push(("z_same_value_other_limbs", true, vec![(r, b, fe(int(m0, r, b) + d * 65536)), (r, b + 1, fe(bit - d))]));
                    // w: remainder and its range witness move together.
                    let b = lay.w(rng.random_range(0..s.k));
                    let (so, co) = (b + airs::W_SLO, b + airs::W_CLO);
                    let d = if int(m0, r, so) < 65535 && int(m0, r, co) < 65535 { 1 } else { -1 };
                    changes.push(("w_remainder_and_range_witness", true, vec![(r, so, fe(int(m0, r, so) + d)), (r, co, fe(int(m0, r, co) + d))]));
                    // hint: flipped, with the signed hint and the running count kept consistent.
                    let (ho, hd, pos) = (b + airs::W_H, b + airs::W_HD, int(m0, r, b + airs::W_POS));
                    let nh = 1 - int(m0, r, ho);
                    changes.push(("hint_and_signed_hint", false, vec![(r, ho, fe(nh)), (r, hd, fe(nh * (2 * pos - 1)))]));
                    changes.push((
                        "hint_signed_hint_and_count",
                        false,
                        vec![(r, ho, fe(nh)), (r, hd, fe(nh * (2 * pos - 1))), (r, lay.hc(), fe(int(m0, r, lay.hc()) + 2 * nh - 1))],
                    ));
                    // sign bit flipped with the signed hint following it.
                    let h_ = int(m0, r, ho);
                    changes.push(("sign_and_signed_hint", false, vec![(r, b + airs::W_POS, fe(1 - pos)), (r, hd, fe(h_ * (1 - 2 * pos)))]));
                    // quotient of the pointwise product: same number, other limbs.
                    let i = rng.random_range(0..s.k);
                    let (lo, hi) = (int(m0, r, lay.kap(i)), int(m0, r, lay.kap(i) + 1));
                    let d = if hi > 0 { 1 } else { -1 };
                    changes.push(("quotient_same_value_other_limbs", true, vec![(r, lay.kap(i), fe(lo + d * 65536)), (r, lay.kap(i) + 1, fe(hi - d))]));
                    // transformed z plus Q, with every quotient adjusted: the
                    // pointwise rule still holds, only the bus can object.
                    let l = rng.random_range(0..s.l);
                    let (sig, j) = (r / 256, r % 256);
                    let mut cells = vec![(r, lay.zh(l), get(m0, r, lay.zh(l)) + Val::from_u64(Q))];
                    for i in 0..s.k {
                        let kap = int(m0, r, lay.kap(i)) + 65536 * int(m0, r, lay.kap(i) + 1) + group[sig].st.a_hat[i][l][j] as i128;
                        cells.push((r, lay.kap(i), fe(kap & 0xffff)));
                        cells.push((r, lay.kap(i) + 1, fe(kap >> 16)));
                    }
                    changes.push(("transformed_z_plus_q_with_quotients", true, cells));
                    // transformed w plus Q with its quotient one lower.
                    let i = rng.random_range(0..s.k);
                    let kap = int(m0, r, lay.kap(i)) + 65536 * int(m0, r, lay.kap(i) + 1) - 1;
                    changes.push((
                        "transformed_w_plus_q_with_quotient",
                        true,
                        vec![(r, lay.wh(i), get(m0, r, lay.wh(i)) + Val::from_u64(Q)), (r, lay.kap(i), fe(kap & 0xffff)), (r, lay.kap(i) + 1, fe(kap >> 16))],
                    ));
                    // two whole rows exchanged, inside one signature or across two.
                    let r2 = act[rng.random_range(0..act.len())];
                    if r2 != r {
                        let mut cells = Vec::new();
                        for col in 0..w {
                            cells.push((r, col, get(m0, r2, col)));
                            cells.push((r2, col, get(m0, r, col)));
                        }
                        cells.retain(|&(r, col, v)| get(m0, r, col) != v);
                        changes.push(("two_rows_exchanged", false, cells));
                    }
                }
            }
            QAir::Ntt { .. } => {
                let pw = tab.pre.width();
                for _ in 0..per_kind {
                    let r = act[rng.random_range(0..act.len())];
                    let g = rng.random_range(0..airs::G);
                    let m0 = &tr[t];
                    let base = g * nt::GW;
                    let a: [u64; 4] = core::array::from_fn(|i| get(m0, r, base + i).as_canonical_u64());
                    let tw: [u64; 3] = core::array::from_fn(|i| tab.pre.values[r * pw + nt::pre::TW + 3 * g + i].as_canonical_u64());
                    let honest = ntt_row(a, tw, None).unwrap();
                    assert!((0..nt::GW).all(|i| get(m0, r, base + i).as_canonical_u64() == honest[i]), "the test's copy of the row rule is out of date");
                    let diff = |new: [u64; nt::GW]| -> Vec<(usize, usize, Val)> {
                        (0..nt::GW)
                            .filter(|&i| new[i] != honest[i])
                            .map(|i| (r, base + i, Val::from_u64(new[i])))
                            .collect()
                    };
                    // The other remainder of one product: t + Q, quotient - 1,
                    // with the zero flag set either way.
                    let mb = rng.random_range(0..4);
                    for follows in [true, false] {
                        if let Some(row) = ntt_row(a, tw, Some((mb, follows))) {
                            let kind = if mb == 1 { SECOND_WITNESS } else { "other_remainder_rest_recomputed" };
                            changes.push((kind, true, diff(row)));
                            // Only that product's columns, the rest of the row untouched.
                            let at = base + 4 + nt::MW * mb;
                            let cells: Vec<_> = diff(row).into_iter().filter(|&(_, col, _)| (at..at + nt::MW).contains(&col)).collect();
                            changes.push(("other_remainder_limbs_only", false, cells));
                        }
                    }
                    // One input plus Q (or another value), the row recomputed.
                    let i = rng.random_range(0..4);
                    for d in [Q, 1, 3 * Q] {
                        let mut a2 = a;
                        a2[i] += d;
                        changes.push(("input_changed_row_recomputed", true, diff(ntt_row(a2, tw, None).unwrap())));
                    }
                    // Two rows exchanged.
                    let r2 = act[rng.random_range(0..act.len())];
                    if r2 != r {
                        let mut cells = Vec::new();
                        for col in 0..w {
                            cells.push((r, col, get(m0, r2, col)));
                            cells.push((r2, col, get(m0, r, col)));
                        }
                        cells.retain(|&(r, col, v)| get(m0, r, col) != v);
                        if !cells.is_empty() {
                            changes.push(("two_rows_exchanged", false, cells));
                        }
                    }
                }
            }
            QAir::Range(_) => {
                for _ in 0..per_kind {
                    let (a, b) = (rng.random_range(0..h), rng.random_range(0..h));
                    if a != b {
                        let m0 = &tr[t];
                        changes.push(("count_moved_between_values", false, vec![(a, 0, get(m0, a, 0) + Val::ONE), (b, 0, get(m0, b, 0) - Val::ONE)]));
                    }
                }
            }
        }
        // Any two cells of one row, any values.
        if w > 1 {
            for _ in 0..per_kind * 4 {
                let r = act[rng.random_range(0..act.len())];
                let (c1, c2) = (rng.random_range(0..w), rng.random_range(0..w));
                if c1 == c2 {
                    continue;
                }
                let v = |rng: &mut StdRng, old: Val| match rng.random_range(0..4) {
                    0 => old + Val::ONE,
                    1 => old - Val::ONE,
                    2 => Val::ONE - old,
                    _ => Val::from_u64(rng.random()),
                };
                let (o1, o2) = (tr[t].values[r * w + c1], tr[t].values[r * w + c2]);
                let (n1, n2) = (v(&mut rng, o1), v(&mut rng, o2));
                if n1 != o1 && n2 != o2 {
                    changes.push(("two_random_cells_of_a_row", false, vec![(r, c1, n1), (r, c2, n2)]));
                }
            }
        }
        let mut kinds: HashMap<&str, (u64, u64, u64)> = HashMap::new();
        for (kind, rules_hold, cells) in &changes {
            let how = c.try_change(t, &mut tr[t], cells);
            if *rules_hold {
                // This change was built to pass the row rules. If it does
                // not, the test's own model of the rules is wrong.
                assert!(matches!(how, Caught::Bus | Caught::No), "{label} {} {kind}: expected the row rules to hold: {cells:?}", tab.name);
            }
            let e = kinds.entry(kind).or_default();
            e.0 += 1;
            e.1 += (how != Caught::No) as u64;
            e.2 += (how == Caught::Bus) as u64;
            if *kind == SECOND_WITNESS && how == Caught::No {
                // Counted on its own, so the result line names it, and
                // refused at the end of the test.
                tally.second_witness += 1;
            }
            tally.add(how, || format!("{label} {} {kind}: {cells:?}", tab.name));
        }
        let mut kinds: Vec<_> = kinds.into_iter().collect();
        kinds.sort();
        for (kind, (tried, caught, bus_only)) in kinds {
            let unnoticed = if kind == SECOND_WITNESS { "second_witness_same_statement" } else { "missed" };
            println!("KIT mutation trace={label} table={} kind={kind} tried={tried} caught={caught} only_the_bus_objects={bus_only} {unnoticed}={}", tab.name, tried - caught);
        }
        total.merge(tally);
    }
    total
}

#[test]
fn mutation_harness() {
    let m = mode();
    let shapes: &[(usize, usize)] = match m {
        Mode::Mutants => &[(1, 1)],
        Mode::Quick => &[(1, 0), (0, 1), (3, 0), (2, 1)],
        Mode::Full => &[(1, 0), (0, 1), (3, 0), (2, 1), (5, 3), (16, 0), (0, 9)],
    };
    let mut total = Tally::default();
    let mut dead = Vec::new();
    for &(n65, n87) in shapes {
        let label = format!("{n65}x65+{n87}x87");
        let (claims, wits) = batch(n65, n87);
        let c = Checker::new(&claims);
        let mut tr = trace::generate(&claims, &wits);
        // The starting point is honest, by both evaluators.
        assert!(c.balance(&tr).is_empty());
        for (t, m) in c.tables.iter().zip(&tr) {
            assert!(t.library_accepts(m) && t.all_rows_hold(m), "{label} {}: honest trace refused", t.name);
        }
        // A column no rule and no bus reads could hold anything.
        for t in &c.tables {
            for col in 0..t.width() {
                if t.c_cur[col].is_empty() && t.c_nxt[col].is_empty() && !t.l_cur[col] {
                    dead.push(format!("{label} {} column {col}", t.name));
                }
            }
            println!("KIT shape trace={label} table={} rows={} columns={} constraints={} bus_messages={}", t.name, t.pre.height(), t.width(), t.constraints.len(), t.lookups.iter().map(|l| l.elements.len()).sum::<usize>());
        }
        total.merge(single_cells(&c, &mut tr, &label, m));
        total.merge(related_cells(&c, &claims, &mut tr, &label, m));
        // Nothing was left changed.
        assert!(c.balance(&tr).is_empty());
    }
    let coverage = 100.0 * total.caught() as f64 / total.tried.max(1) as f64;
    println!(
        "KIT-RESULT mutation tried={} caught={} coverage={coverage:.4}% missed={} second_witness_same_statement={} columns_nothing_reads={} unused_rows_tried={} unused_inert={} unused_caught={} unused_reaching_a_bus={}",
        total.tried,
        total.caught(),
        total.missed.len(),
        total.second_witness,
        dead.len(),
        total.pad_tried,
        total.pad_inert,
        total.pad_constraint,
        total.pad_live.len(),
    );
    for x in total.missed.iter().filter(|x| !x.is_empty()) {
        println!("KIT-MISSED {x}");
    }
    for x in dead.iter().chain(&total.pad_live) {
        println!("KIT-MISSED {x}");
    }
    assert!(dead.is_empty(), "columns that nothing reads: {dead:?}");
    assert!(total.pad_live.is_empty(), "an unused row reaches a bus");
    assert_eq!(total.second_witness, 0, "a second table for the same claims satisfies everything");
    assert!(total.missed.is_empty(), "{} changes were not noticed", total.missed.len());
    assert!(total.tried > 0);
}

/// Every public number the constraints are built from must matter: the key
/// matrix, the challenge times `t1`, and the commitment, coefficient by
/// coefficient. A public value no rule reads could be replaced freely.
#[test]
fn every_public_coefficient_matters() {
    let m = mode();
    let (claims, wits) = batch(1, 1);
    let mut c = Checker::new(&claims);
    let tr = trace::generate(&claims, &wits);
    let mut rng = StdRng::seed_from_u64(0x53);
    let (mut tried, mut missed) = (0u64, Vec::new());
    for t in 0..c.tables.len() {
        let ncol = c.tables[t].periodic.len();
        for col in 0..ncol {
            assert!(!c.tables[t].c_per[col].is_empty(), "public column {col} of {} is read by no rule", c.tables[t].name);
            let rows: Vec<usize> = if m == Mode::Mutants { vec![0, 77, 255] } else { (0..256).collect() };
            for r in rows {
                let old = c.tables[t].periodic[col][r];
                for new in [old + Val::ONE, old - Val::ONE, Val::from_u64(rng.random_range(0..Q))] {
                    if new == old {
                        continue;
                    }
                    c.tables[t].periodic[col][r] = new;
                    let which = c.tables[t].c_per[col].clone();
                    tried += 1;
                    if !c.tables[t].violated(&tr[t], r, &which) {
                        missed.push(format!("{} public column {col} row {r}", c.tables[t].name));
                    }
                    c.tables[t].periodic[col][r] = old;
                }
            }
        }
    }
    println!("KIT-RESULT public_coefficients tried={tried} caught={} missed={}", tried - missed.len() as u64, missed.len());
    for x in missed.iter().take(50) {
        println!("KIT-MISSED {x}");
    }
    assert!(missed.is_empty());
}

/// The transform bus carries values between rows by address. For that to
/// force equality, every address must be written exactly once and read
/// exactly once, and neither the address nor the count may depend on
/// anything the prover chooses.
#[test]
fn bus_addresses_are_fixed_and_used_once() {
    for (n65, n87) in [(1, 1), (3, 2)] {
        let (claims, wits) = batch(n65, n87);
        let c = Checker::new(&claims);
        let tr = trace::generate(&claims, &wits);
        let mut writes: HashMap<(String, u64), i64> = HashMap::new();
        let mut reads: HashMap<(String, u64), i64> = HashMap::new();
        let mut checked = 0;
        for (t, m) in c.tables.iter().zip(&tr) {
            for l in t.lookups.iter() {
                let Kind::Global(name) = &l.kind else { unreachable!() };
                for (e, mult) in l.elements.iter().zip(&l.multiplicities) {
                    let mut d = Deps::default();
                    deps(mult, &mut d);
                    if name.starts_with("ntt") {
                        deps(&e[0], &mut d);
                        assert!(d.cur.is_empty() && d.nxt.is_empty(), "{}: an address or count on {name} reads a witness column", t.name);
                        checked += 1;
                    } else if matches!(t.air, QAir::Range(_)) {
                        // The table side: its value is fixed, its count is the prover's.
                        let mut dv = Deps::default();
                        deps(&e[0], &mut dv);
                        assert!(dv.cur.is_empty() && dv.nxt.is_empty());
                    } else {
                        assert!(d.cur.is_empty() && d.nxt.is_empty(), "{}: a range check count reads a witness column", t.name);
                        checked += 1;
                    }
                    if !name.starts_with("ntt") {
                        continue;
                    }
                    for r in 0..m.height() {
                        let k = t.eval(mult, m, r);
                        if k == Val::ZERO {
                            continue;
                        }
                        let key = (name.clone(), t.eval(&e[0], m, r).as_canonical_u64());
                        if k == Val::ONE {
                            *writes.entry(key).or_default() += 1;
                        } else {
                            assert_eq!(k, -Val::ONE);
                            *reads.entry(key).or_default() += 1;
                        }
                    }
                }
            }
        }
        assert_eq!(writes.len(), reads.len());
        for (k, n) in &writes {
            assert_eq!(*n, 1, "address {k:?} written {n} times");
            assert_eq!(reads.get(k), Some(&1), "address {k:?} not read exactly once");
        }
        // 9 layers boundaries are not all used: inputs, three inner hand-overs, outputs.
        let expect: usize = [(n65, MLDSA65), (n87, MLDSA87)].iter().map(|(n, s)| n * airs::polys(s) * 256 * 5).sum();
        assert_eq!(writes.len(), expect);
        println!("KIT-RESULT bus_addresses trace={n65}x65+{n87}x87 addresses={} each_written_once_and_read_once=yes fixed_expressions={checked}", writes.len());
    }
}

// ---------------------------------------------------------------------------
// 2. Invalid signatures, against the reference and the node's own verifier
// ---------------------------------------------------------------------------

/// FIPS 204 signature encoding. `None` if the hint cannot be encoded.
fn encode_sig(s: &Scheme, w: &Witness) -> Option<Vec<u8>> {
    let mut out = w.c_tilde.clone();
    let mut bits = vec![0u8; 640 * s.l];
    for (p, poly) in w.z.iter().enumerate() {
        for (i, &z) in poly.iter().enumerate() {
            let v = GAMMA1 - z;
            if !(0..1 << 20).contains(&v) {
                return None;
            }
            for b in 0..20 {
                let at = p * 5120 + 20 * i + b;
                bits[at / 8] |= (((v >> b) & 1) as u8) << (at % 8);
            }
        }
    }
    out.extend(bits);
    let mut hb = vec![0u8; s.omega + s.k];
    let mut idx = 0;
    for (p, row) in w.h.iter().enumerate() {
        for (j, &h) in row.iter().enumerate() {
            if h != 0 {
                if idx == s.omega {
                    return None;
                }
                hb[idx] = j as u8;
                idx += 1;
            }
        }
        hb[s.omega + p] = idx as u8;
    }
    out.extend(hb);
    Some(out)
}

struct Case {
    name: String,
    scheme: u8,
    pk: Vec<u8>,
    msg: Vec<u8>,
    sig: Vec<u8>,
    /// What the case was built to be, where that is known in advance.
    expect: Option<bool>,
    /// A commitment someone could publish for this key and message with a
    /// real signature, if one is known: the forced trace is tried against it.
    honest: Option<Vec<u8>>,
}

fn scheme_of(b: u8) -> Option<Scheme> {
    match b {
        65 => Some(MLDSA65),
        87 => Some(MLDSA87),
        _ => None,
    }
}

/// The reference verifier in `mldsa.rs`, from bytes.
fn reference_accepts(c: &Case) -> bool {
    let Some(s) = scheme_of(c.scheme) else { return false };
    if c.pk.len() != s.pk_bytes() {
        return false;
    }
    let Some(st) = Statement::new(&c.pk, &c.msg) else { return false };
    let Some(w) = Witness::decode(&s, &c.sig) else { return false };
    mldsa::verify(&st, &w)
}

/// Can a trace be made for this case that satisfies every constraint and
/// balances every bus? Tried with the commitment the signature leads to and,
/// if given, with an honest commitment for the same key and message.
///
/// The proof does not carry the challenge seed `c_tilde`: its statement is
/// "a signature with this commitment exists that FIPS 204 accepts". So for
/// every commitment the constraints accept, the signature is completed with
/// the seed that commitment hashes to and returned, and the caller checks it
/// with the reference verifier and with the node's own code.
fn constraints_accept(c: &Case) -> Vec<(&'static str, bool, Option<Vec<u8>>)> {
    let Some(s) = scheme_of(c.scheme) else { return vec![] };
    if c.pk.len() != s.pk_bytes() {
        return vec![];
    }
    let Some(st) = Statement::new(&c.pk, &c.msg) else { return vec![] };
    let Some(w) = Witness::decode(&s, &c.sig) else { return vec![] };
    let mut claims = vec![("own_commitment", claim(&st, &w))];
    if let Some(h) = &c.honest {
        claims.push(("honest_commitment", Claim::new(st.clone(), h).unwrap()));
    }
    let mut out = Vec::new();
    for (which, cl) in claims {
        let ck = Checker::new(std::slice::from_ref(&cl));
        let w1 = cl.w1_bytes();
        let ok = ck.accepts(&trace::generate(&[cl], std::slice::from_ref(&w)));
        let mut done = w.clone();
        mldsa::shake256(&[&st.mu, &w1], &mut done.c_tilde);
        out.push((which, ok, encode_sig(&s, &done)));
    }
    out
}

/// A key with `t1 = 0`. For such a key `w = A z`, the challenge drops out,
/// and anyone can make signatures that FIPS 204 accepts, with any `z` and
/// hint they like. That makes it possible to build valid signatures that sit
/// exactly on the bounds, and invalid ones one step outside, without a
/// secret key. (Such a key protects nothing; that is its owner's problem.)
fn degenerate_pk(s: &Scheme, seed: u8) -> Vec<u8> {
    let mut pk = vec![0u8; s.pk_bytes()];
    pk[..32].iter_mut().enumerate().for_each(|(i, b)| *b = seed.wrapping_mul(31).wrapping_add(i as u8));
    pk
}

/// Completes `(z, h)` to a signature for a degenerate key: the challenge
/// seed is the hash of the commitment they lead to.
fn degenerate_sig(st: &Statement, z: Vec<[i64; 256]>, h: Vec<[u8; 256]>) -> Witness {
    let mut w = Witness { c_tilde: vec![0; st.s.ctilde], z, h };
    let w1 = commitment(st, &w);
    mldsa::shake256(&[&st.mu, &w1], &mut w.c_tilde);
    w
}

fn signature_cases(m: Mode) -> Vec<Case> {
    let mut rng = StdRng::seed_from_u64(0x54);
    let mut v: Vec<Case> = Vec::new();
    let reps = match m {
        Mode::Mutants => 1,
        Mode::Quick => 6,
        Mode::Full => 40,
    };
    for s in SCHEMES {
        let sb = scheme_byte(&s);
        let zb = s.z_bound();
        let other = if s == MLDSA65 { MLDSA87 } else { MLDSA65 };
        let mut push = |name: &str, pk: &[u8], msg: &[u8], sig: Vec<u8>, expect: Option<bool>, honest: Option<Vec<u8>>| {
            v.push(Case { name: format!("{}:{name}", s.name), scheme: sb, pk: pk.to_vec(), msg: msg.to_vec(), sig, expect, honest });
        };
        let nvalid = if m == Mode::Mutants { 1 } else if m == Mode::Quick { 4 } else { 16 };
        for i in 0..nvalid {
            let (pk, msg, sig) = rec(&s, i);
            push(&format!("valid_{i}"), pk, msg, sig.to_vec(), Some(true), None);
        }
        let (pk, msg, sig) = rec(&s, 0);
        let (st, w) = load(&s, 0);
        let honest = Some(commitment(&st, &w));
        let enc = |w: &Witness| encode_sig(&s, w).unwrap();
        for i in 0..reps {
            let mut b = w.clone();
            let (p, j) = (rng.random_range(0..s.l), rng.random_range(0..256));
            b.z[p][j] += if b.z[p][j] >= zb { -1 } else { 1 };
            push(&format!("z_plus_one_{i}"), pk, msg, enc(&b), Some(false), honest.clone());
            let mut b = w.clone();
            b.z[p][j] = -b.z[p][j] - 1;
            push(&format!("z_sign_changed_{i}"), pk, msg, enc(&b), Some(false), honest.clone());
            let mut b = w.clone();
            b.h[rng.random_range(0..s.k)][rng.random_range(0..256)] ^= 1;
            if let Some(e) = encode_sig(&s, &b) {
                push(&format!("hint_bit_{i}"), pk, msg, e, Some(false), honest.clone());
            }
            let mut b = w.clone();
            for z in b.z.iter_mut().flatten() {
                *z = rng.random_range(-zb..=zb);
            }
            push(&format!("random_z_{i}"), pk, msg, enc(&b), Some(false), honest.clone());
            let mut b = w.clone();
            let at = rng.random_range(0..b.c_tilde.len());
            b.c_tilde[at] ^= 1 << rng.random_range(0..8);
            push(&format!("challenge_seed_bit_{i}"), pk, msg, enc(&b), Some(false), honest.clone());
            let mut raw = sig.to_vec();
            let at = rng.random_range(0..raw.len());
            raw[at] ^= 1 << rng.random_range(0..8);
            push(&format!("signature_bit_{i}"), pk, msg, raw, Some(false), honest.clone());
            let mut k = pk.to_vec();
            let at = rng.random_range(0..k.len());
            k[at] ^= 1 << rng.random_range(0..8);
            push(&format!("key_bit_{i}"), &k, msg, sig.to_vec(), Some(false), None);
            let mut mm = msg.to_vec();
            let at = rng.random_range(0..mm.len());
            mm[at] ^= 1 << rng.random_range(0..8);
            push(&format!("message_bit_{i}"), pk, &mm, sig.to_vec(), Some(false), None);
        }
        // Another key's signature, another message's signature, inputs exchanged.
        let (pk1, msg1, sig1) = rec(&s, 1);
        push("signature_of_another_key", pk, msg, sig1.to_vec(), Some(false), honest.clone());
        push("key_of_another_signature", pk1, msg, sig.to_vec(), Some(false), None);
        push("message_of_another_signature", pk, msg1, sig.to_vec(), Some(false), None);
        push("key_and_message_exchanged_with_signature", pk1, msg1, sig.to_vec(), Some(false), None);
        // Message edge cases.
        push("empty_message", pk, &[], sig.to_vec(), Some(false), None);
        push("zero_message", pk, &[0; 32], sig.to_vec(), Some(false), None);
        push("message_of_ff", pk, &[0xff; 32], sig.to_vec(), Some(false), None);
        push("message_one_byte_short", pk, &msg[..31], sig.to_vec(), Some(false), None);
        push("message_64_bytes", pk, &[msg, msg].concat(), sig.to_vec(), Some(false), None);
        // Signature edge cases.
        push("zero_signature", pk, msg, vec![0; s.sig_bytes()], Some(false), honest.clone());
        push("signature_of_ff", pk, msg, vec![0xff; s.sig_bytes()], Some(false), honest.clone());
        push("empty_signature", pk, msg, vec![], Some(false), None);
        push("signature_one_byte_short", pk, msg, sig[..sig.len() - 1].to_vec(), Some(false), None);
        push("signature_one_byte_long", pk, msg, [sig, &[0]].concat(), Some(false), None);
        let mut b = w.clone();
        b.z = vec![[0; 256]; s.l];
        push("zero_z", pk, msg, enc(&b), Some(false), honest.clone());
        let mut b = w.clone();
        b.h = vec![[0; 256]; s.k];
        push("no_hints", pk, msg, enc(&b), None, honest.clone());
        let mut b = w.clone();
        b.c_tilde = vec![0; s.ctilde];
        push("zero_challenge_seed", pk, msg, enc(&b), Some(false), honest.clone());
        // Hint encodings that strict decoding must refuse.
        let hint_at = s.ctilde + 640 * s.l;
        let mut raw = sig.to_vec();
        raw[hint_at + s.omega - 1] = 7;
        push("hint_padding_not_zero", pk, msg, raw, Some(false), None);
        let mut raw = sig.to_vec();
        raw.swap(hint_at, hint_at + 1);
        push("hint_positions_out_of_order", pk, msg, raw, Some(false), None);
        let mut raw = sig.to_vec();
        raw[hint_at + s.omega] = s.omega as u8 + 1;
        push("hint_count_too_large", pk, msg, raw, Some(false), None);
        let mut raw = sig.to_vec();
        raw[hint_at + s.omega + s.k - 1] = 0;
        push("hint_counts_decreasing", pk, msg, raw, Some(false), None);
        // Key edge cases.
        push("zero_key", &vec![0; s.pk_bytes()], msg, sig.to_vec(), Some(false), None);
        push("key_of_ff", &vec![0xff; s.pk_bytes()], msg, sig.to_vec(), Some(false), None);
        push("key_one_byte_short", &pk[..pk.len() - 1], msg, sig.to_vec(), Some(false), None);
        push("key_one_byte_long", &[pk, &[0]].concat(), msg, sig.to_vec(), Some(false), None);
        // The two parameter sets mixed up.
        let (opk, omsg, osig) = rec(&other, 0);
        push("signature_of_the_other_parameter_set", pk, msg, osig.to_vec(), Some(false), None);
        push("key_of_the_other_parameter_set", opk, msg, sig.to_vec(), Some(false), None);
        push("key_and_signature_of_the_other_parameter_set", opk, omsg, osig.to_vec(), Some(false), None);
        let mut cut = osig.to_vec();
        cut.resize(s.sig_bytes(), 0);
        push("other_parameter_set_signature_cut_to_size", pk, msg, cut, Some(false), None);
        let mut cut = opk.to_vec();
        cut.resize(s.pk_bytes(), 0);
        push("other_parameter_set_key_cut_to_size", &cut, msg, sig.to_vec(), Some(false), None);

        // Degenerate key: valid signatures on the bounds, invalid ones just outside.
        for d in 0..reps.min(8) as u8 {
            let dpk = degenerate_pk(&s, d);
            let dmsg: Vec<u8> = (0..if d % 2 == 0 { 32 } else { 64 }).map(|i| i as u8 ^ d).collect();
            let dst = Statement::new(&dpk, &dmsg).unwrap();
            let zero_h = vec![[0u8; 256]; s.k];
            let rand_z = |rng: &mut StdRng| -> Vec<[i64; 256]> { (0..s.l).map(|_| core::array::from_fn(|_| rng.random_range(-zb..=zb))).collect() };
            let rand_h = |rng: &mut StdRng, n: usize| {
                let mut h = vec![[0u8; 256]; s.k];
                let mut left = n;
                while left > 0 {
                    let c = &mut h[rng.random_range(0..s.k)][rng.random_range(0..256)];
                    if *c == 0 {
                        *c = 1;
                        left -= 1;
                    }
                }
                h
            };
            let put = |name: &str, z: Vec<[i64; 256]>, h: Vec<[u8; 256]>, ok: bool, v: &mut Vec<Case>| {
                let w = degenerate_sig(&dst, z, h);
                if let Some(sig) = encode_sig(&s, &w) {
                    v.push(Case { name: format!("{}:weak_key_{d}:{name}", s.name), scheme: sb, pk: dpk.clone(), msg: dmsg.clone(), sig, expect: Some(ok), honest: None });
                }
            };
            put("zero_z_no_hints", vec![[0; 256]; s.l], zero_h.clone(), true, &mut v);
            put("random_z_no_hints", rand_z(&mut rng), zero_h.clone(), true, &mut v);
            put("z_all_at_upper_bound", vec![[zb; 256]; s.l], zero_h.clone(), true, &mut v);
            put("z_all_at_lower_bound", vec![[-zb; 256]; s.l], zero_h.clone(), true, &mut v);
            put("random_z_full_hint_weight", rand_z(&mut rng), rand_h(&mut rng, s.omega), true, &mut v);
            put("random_z_one_hint", rand_z(&mut rng), rand_h(&mut rng, 1), true, &mut v);
            for (name, val) in [("one_above_upper_bound", zb + 1), ("one_below_lower_bound", -zb - 1), ("gamma1", GAMMA1), ("lowest_encodable", -GAMMA1 + 1), ("far_above", zb + 100)] {
                let mut z = rand_z(&mut rng);
                z[rng.random_range(0..s.l)][rng.random_range(0..256)] = val;
                put(&format!("z_{name}"), z, zero_h.clone(), false, &mut v);
            }
            for (name, val) in [("at_upper_bound", zb), ("at_lower_bound", -zb)] {
                let mut z = rand_z(&mut rng);
                z[rng.random_range(0..s.l)][rng.random_range(0..256)] = val;
                put(&format!("z_one_coefficient_{name}"), z, rand_h(&mut rng, s.omega / 2), true, &mut v);
            }
        }
    }
    // Valid signatures made by the node's own code, with 32- and 64-byte
    // messages, if the runner has made them.
    if let Ok(dir) = std::env::var("QSAGG_KIT_OUT")
        && let Ok(b) = std::fs::read(format!("{dir}/ref_valid.bin"))
    {
        let mut b = &b[..];
        let take = |b: &mut &[u8]| -> Vec<u8> {
            let n = u32::from_le_bytes(b[..4].try_into().unwrap()) as usize;
            let v = b[4..4 + n].to_vec();
            *b = &b[4 + n..];
            v
        };
        let mut i = 0;
        while !b.is_empty() {
            let scheme = b[0];
            b = &b[1..];
            let (pk, msg, sig) = (take(&mut b), take(&mut b), take(&mut b));
            v.push(Case { name: format!("{scheme}:made_by_the_node_code_{i}"), scheme, pk, msg, sig, expect: Some(true), honest: None });
            i += 1;
        }
    }
    v
}

#[test]
fn invalid_signatures_differential() {
    let m = mode();
    let cases = signature_cases(m);
    let mut file = Vec::new();
    let mut lines = String::new();
    let mut index = 0;
    let mut record = |c: &Case, sig: &[u8], r: bool, name: &str| {
        file.push(c.scheme);
        for part in [&c.pk[..], &c.msg[..], sig] {
            file.extend((part.len() as u32).to_le_bytes());
            file.extend(part.iter());
        }
        lines.push_str(&format!("{index} {} {name}\n", r as u8));
        index += 1;
    };
    let (mut valid, mut refused, mut exists, mut bad) = (0, 0, 0, Vec::new());
    for c in &cases {
        let r = reference_accepts(c);
        let verdicts = constraints_accept(c);
        let own = verdicts.first().is_some_and(|v| v.1);
        record(c, &c.sig, r, &c.name);
        if let Some(e) = c.expect
            && e != r
        {
            bad.push(format!("{}: built to be {e}, reference says {r}", c.name));
        }
        if r && !own {
            bad.push(format!("{}: a valid signature does not satisfy the constraints", c.name));
        }
        let mut by_existence = false;
        for (which, ok, done) in &verdicts {
            if !ok {
                continue;
            }
            // Accepted: then the completed signature must be a valid one.
            let done = done.as_ref().expect("an accepted witness can be encoded");
            let again = Case { name: String::new(), scheme: c.scheme, pk: c.pk.clone(), msg: c.msg.clone(), sig: done.clone(), expect: None, honest: None };
            if !reference_accepts(&again) {
                bad.push(format!("{} ({which}): SOUNDNESS: the constraints accept, but no valid signature results", c.name));
            }
            if !r {
                by_existence = true;
                record(c, done, true, &format!("{}:completed_for_{which}", c.name));
            }
        }
        match (r, by_existence) {
            (true, _) => valid += 1,
            (false, true) => exists += 1,
            (false, false) => refused += 1,
        }
    }
    if let Ok(dir) = std::env::var("QSAGG_KIT_OUT") {
        std::fs::create_dir_all(&dir).unwrap();
        std::fs::write(format!("{dir}/sig_cases.bin"), &file).unwrap();
        std::fs::write(format!("{dir}/sig_verdicts.txt"), &lines).unwrap();
    }
    println!(
        "KIT-RESULT signatures cases={} valid_and_accepted={valid} invalid_and_refused={refused} accepted_because_a_valid_signature_with_that_commitment_exists={exists} disagreements={} exported_for_the_node_code={index}",
        cases.len(),
        bad.len()
    );
    for b in &bad {
        println!("KIT-MISSED {b}");
    }
    assert!(bad.is_empty(), "{bad:?}");
    assert!(valid > 0 && refused > 0);
}

/// Real proofs. A batch with one bad signature must not give a proof that
/// verifies, whatever commitment is published for it; the same batch with a
/// valid signature in its place must.
#[test]
fn honest_prover_cannot_prove_a_bad_signature() {
    let m = mode();
    let p = NETWORK_PARAMS;
    let cfg = p.config();
    let mut results = Vec::new();
    // Returns whether a proof came out and verified.
    let run = |claims: &[Claim], wits: &[Witness]| -> bool {
        let data = setup(&p, &cfg, claims);
        match catch_unwind(AssertUnwindSafe(|| prove(&cfg, &data, claims, wits))) {
            Ok(proof) => verify(&cfg, &data.common, claims, &proof).is_ok(),
            Err(_) => false,
        }
    };
    for s in SCHEMES {
        if m == Mode::Mutants && s == MLDSA87 {
            continue;
        }
        let zb = s.z_bound();
        let (good, gw) = load_claim(&s, 0);
        let (st1, w1) = load(&s, 1);
        let honest1 = claim(&st1, &w1);
        let mut bad: Vec<(&str, Statement, Witness, Option<Claim>)> = Vec::new();
        let mut b = w1.clone();
        b.z[0][0] += if b.z[0][0] >= zb { -1 } else { 1 };
        bad.push(("z_plus_one", st1.clone(), b, Some(honest1.clone())));
        let mut b = w1.clone();
        b.h[1][5] ^= 1;
        bad.push(("hint_bit", st1.clone(), b, Some(honest1.clone())));
        if m != Mode::Mutants {
            let (st2, w2) = load(&s, 2);
            bad.push(("signature_of_another_key", st1.clone(), w2.clone(), Some(honest1.clone())));
            let (pk1, msg1, _) = rec(&s, 1);
            let mut mm = msg1.to_vec();
            mm[0] ^= 1;
            bad.push(("wrong_message", Statement::new(pk1, &mm).unwrap(), w1.clone(), None));
            bad.push(("wrong_key", Statement::new(&st2.pk, msg1).unwrap(), w1.clone(), None));
            let mut b = w1.clone();
            b.z = vec![[0; 256]; s.l];
            b.h = vec![[0; 256]; s.k];
            bad.push(("zero_z_no_hints", st1.clone(), b, Some(honest1.clone())));
        }
        // Weak key: the equation holds for any z, so only the bounds can refuse.
        let dst = Statement::new(&degenerate_pk(&s, 9), &[7; 32]).unwrap();
        let mut z = vec![[zb; 256]; s.l];
        let on_bound = degenerate_sig(&dst, z.clone(), vec![[0; 256]; s.k]);
        z[s.l - 1][255] = zb + 1;
        bad.push(("weak_key_z_one_above_bound", dst.clone(), degenerate_sig(&dst, z, vec![[0; 256]; s.k]), None));
        let mut h = vec![[0u8; 256]; s.k];
        h.iter_mut().flatten().step_by(5).take(s.omega + 1).for_each(|x| *x = 1);
        bad.push(("weak_key_one_hint_too_many", dst.clone(), degenerate_sig(&dst, vec![[1; 256]; s.l], h.clone()), None));
        // The matching valid ones, to show the refusals above are the bounds.
        *h.iter_mut().flatten().find(|x| **x == 1).unwrap() = 0;
        let full_weight = degenerate_sig(&dst, vec![[1; 256]; s.l], h);
        for (name, w) in [("weak_key_z_on_bound", on_bound), ("weak_key_full_hint_weight", full_weight)] {
            assert!(mldsa::verify(&dst, &w));
            let ok = run(&[good.clone(), claim(&dst, &w)], &[gw.clone(), w]);
            results.push((format!("{}:{name}", s.name), true, ok));
        }
        for (name, st, w, honest) in bad {
            assert!(!mldsa::verify(&st, &w), "{name}: the reference accepts");
            let mut claims = vec![claim(&st, &w)];
            claims.extend(honest);
            for (i, cl) in claims.into_iter().enumerate() {
                let which = if i == 0 { "own_commitment" } else { "honest_commitment" };
                // In first and in second place.
                let ok = run(&[good.clone(), cl.clone()], &[gw.clone(), w.clone()]);
                results.push((format!("{}:{name}:{which}:second", s.name), false, ok));
                if m == Mode::Full {
                    let ok = run(&[cl, good.clone()], &[w.clone(), gw.clone()]);
                    results.push((format!("{}:{name}:{which}:first", s.name), false, ok));
                }
            }
        }
    }
    if m != Mode::Mutants {
        // The witnesses of the two parameter sets given in the wrong order
        // cannot even be laid out; the same signature twice is fine.
        let (c65, w65) = load_claim(&MLDSA65, 0);
        let (c65b, w65b) = load_claim(&MLDSA65, 1);
        results.push(("65:same_signature_twice".into(), true, run(&[c65.clone(), c65.clone()], &[w65.clone(), w65.clone()])));
        results.push(("65:witnesses_exchanged".into(), false, run(&[c65.clone(), c65b.clone()], &[w65b.clone(), w65.clone()])));
        results.push(("65:second_claim_proved_with_first_witness".into(), false, run(&[c65, c65b], &[w65.clone(), w65])));
    }
    let wrong: Vec<_> = results.iter().filter(|(_, want, got)| want != got).collect();
    for (name, want, got) in &results {
        println!("KIT prover case={name} should_verify={want} verified={got}");
    }
    println!("KIT-RESULT prover cases={} forged_accepted={} valid_refused={}", results.len(), wrong.iter().filter(|x| !x.1).count(), wrong.iter().filter(|x| x.1).count());
    assert!(wrong.is_empty(), "{wrong:?}");
}

// ---------------------------------------------------------------------------
// 3. Binding of public inputs and of the proof's own parts
// ---------------------------------------------------------------------------

/// Fixes the type of a freshly decoded value to that of `like`.
fn typed<T>(_like: &T, y: T) -> T {
    y
}

/// A copy of a value that only has a serialised form.
macro_rules! copy {
    ($x:expr) => {{
        let y = postcard::from_bytes(&postcard::to_allocvec($x).unwrap()).unwrap();
        typed($x, y)
    }};
}

/// Changes one bit of the serialised form of a value so that it still
/// decodes, to a different value.
macro_rules! damage {
    ($x:expr, $rng:expr) => {{
        let bytes = postcard::to_allocvec(&*$x).unwrap();
        assert!(!bytes.is_empty());
        let mut done = false;
        for _ in 0..10_000 {
            let mut b = bytes.clone();
            let at = $rng.random_range(0..b.len());
            b[at] ^= 1 << $rng.random_range(0..8);
            if let Ok(y) = postcard::from_bytes(&b) {
                let y = typed(&*$x, y);
                if postcard::to_allocvec(&y).unwrap() != bytes {
                    *$x = y;
                    done = true;
                    break;
                }
            }
        }
        assert!(done, "no decodable change found");
    }};
}

#[test]
fn public_inputs_and_proof_parts_are_bound() {
    let m = mode();
    let mut rng = StdRng::seed_from_u64(0x55);
    let p = NETWORK_PARAMS;
    let cfg = p.config();
    let schemes = [MLDSA65, MLDSA87];
    let (claims, wits): (Vec<_>, Vec<_>) = schemes.iter().map(|s| load_claim(s, 0)).unzip();
    let recs: Vec<_> = schemes.iter().map(|s| rec(s, 0)).collect();
    let data = setup(&p, &cfg, &claims);
    let proof = prove(&cfg, &data, &claims, &wits);
    verify(&cfg, &data.common, &claims, &proof).unwrap();
    let mut n = 0u64;
    let mut accepted: Vec<String> = Vec::new();
    let mut groups: Vec<(String, u64)> = Vec::new();
    let refuse = |name: String, ok: bool, n: &mut u64, accepted: &mut Vec<String>| {
        *n += 1;
        if ok {
            accepted.push(name);
        }
    };
    let rebuild = |i: usize, pk: &[u8], msg: &[u8], w1: &[u8]| -> Vec<Claim> {
        let mut c = claims.clone();
        c[i] = Claim::new(Statement::new(pk, msg).unwrap(), w1).unwrap();
        c
    };

    // --- Each public input of each claim.
    let before = n;
    for i in 0..claims.len() {
        let (pk, msg, _) = recs[i];
        let w1 = claims[i].w1_bytes();
        // Every byte of the commitment (the signature's short form), one bit each.
        let step = match m {
            Mode::Mutants => 97,
            Mode::Quick => 13,
            Mode::Full => 1,
        };
        let mut at: Vec<usize> = (0..w1.len()).step_by(step).collect();
        at.push(w1.len() - 1);
        for a in at {
            let mut x = w1.clone();
            x[a] ^= 1 << rng.random_range(0..8);
            let c = rebuild(i, pk, msg, &x);
            refuse(format!("claim {i}: commitment byte {a}"), verify(&cfg, &data.common, &c, &proof).is_ok(), &mut n, &mut accepted);
        }
        // The message (the signature hash, which names the transaction and input).
        let at: Vec<usize> = if m == Mode::Mutants { vec![0] } else { (0..msg.len()).collect() };
        for a in at {
            let mut x = msg.to_vec();
            x[a] ^= 1 << rng.random_range(0..8);
            let c = rebuild(i, pk, &x, &w1);
            refuse(format!("claim {i}: message byte {a}"), verify(&cfg, &data.common, &c, &proof).is_ok(), &mut n, &mut accepted);
        }
        for x in [vec![], vec![0; 32], msg[..31].to_vec(), [msg, &[0]].concat(), [msg, msg].concat()] {
            let c = rebuild(i, pk, &x, &w1);
            refuse(format!("claim {i}: message of {} bytes", x.len()), verify(&cfg, &data.common, &c, &proof).is_ok(), &mut n, &mut accepted);
        }
        // The key: the matrix seed and every row of t1.
        let step = match m {
            Mode::Mutants => 401,
            Mode::Quick => 61,
            Mode::Full => 7,
        };
        let mut at: Vec<usize> = (0..pk.len()).step_by(step).collect();
        at.extend([31, 32, pk.len() - 1]);
        for a in at {
            let mut x = pk.to_vec();
            x[a] ^= 1 << rng.random_range(0..8);
            let c = rebuild(i, &x, msg, &w1);
            refuse(format!("claim {i}: key byte {a}"), verify(&cfg, &data.common, &c, &proof).is_ok(), &mut n, &mut accepted);
        }
        let c = rebuild(i, rec(&schemes[i], 1).0, msg, &w1);
        refuse(format!("claim {i}: another key"), verify(&cfg, &data.common, &c, &proof).is_ok(), &mut n, &mut accepted);
    }
    groups.push(("each public input of each claim".into(), n - before));

    // --- The list of claims: count, order, repeats.
    let before = n;
    let other: Vec<Claim> = schemes.iter().map(|s| load_claim(s, 1).0).collect();
    let lists: Vec<(&str, Vec<Claim>)> = vec![
        ("first claim only", vec![claims[0].clone()]),
        ("second claim only", vec![claims[1].clone()]),
        ("order exchanged", vec![claims[1].clone(), claims[0].clone()]),
        ("first claim repeated at the end", vec![claims[0].clone(), claims[1].clone(), claims[0].clone()]),
        ("second claim repeated at the end", vec![claims[0].clone(), claims[1].clone(), claims[1].clone()]),
        ("first claim twice", vec![claims[0].clone(), claims[0].clone()]),
        ("one more claim of the first set", vec![claims[0].clone(), claims[1].clone(), other[0].clone()]),
        ("one more claim of the second set", vec![claims[0].clone(), other[1].clone(), claims[1].clone()]),
        ("first claim replaced", vec![other[0].clone(), claims[1].clone()]),
        ("second claim replaced", vec![claims[0].clone(), other[1].clone()]),
    ];
    for (name, list) in lists {
        let d = setup(&p, &cfg, &list);
        refuse(format!("claim list: {name}"), verify(&cfg, &d.common, &list, &proof).is_ok(), &mut n, &mut accepted);
    }
    if m != Mode::Mutants {
        // Two claims of one parameter set: order and repeats inside one table.
        let (a, wa) = load_claim(&MLDSA65, 2);
        let (b, wb) = load_claim(&MLDSA65, 3);
        let two = [a.clone(), b.clone()];
        let d2 = setup(&p, &cfg, &two);
        let p2 = prove(&cfg, &d2, &two, &[wa, wb]);
        verify(&cfg, &d2.common, &two, &p2).unwrap();
        for (name, list) in [("exchanged", [b.clone(), a.clone()]), ("first twice", [a.clone(), a.clone()]), ("second twice", [b.clone(), b.clone()])] {
            refuse(format!("claim list of one set: {name}"), verify(&cfg, &d2.common, &list, &p2).is_ok(), &mut n, &mut accepted);
        }
    }
    groups.push(("the list of claims: count, order, repeats".into(), n - before));

    // --- The two ways the claims reach the check, each on its own. The
    // verifier rebuilds the public columns from the claims, and the digest of
    // the claims goes into the transcript. Either one changed alone must be
    // refused, so that neither is the only thing holding.
    let before = n;
    let airs = QAir::<Val>::all(&claims);
    let pv = |c: &[Claim]| {
        let mut v = vec![vec![]; airs.len()];
        v[0] = claims_digest(c);
        v
    };
    verify_batch(&cfg, &airs, &proof, &pv(&claims), &data.common).unwrap();
    for i in 0..claims.len() {
        let (pk, msg, _) = recs[i];
        let mut w1 = claims[i].w1_bytes();
        w1[5] ^= 4;
        let mut mm = msg.to_vec();
        mm[3] ^= 1;
        for (name, c) in [("commitment", rebuild(i, pk, msg, &w1)), ("message", rebuild(i, pk, &mm, &claims[i].w1_bytes()))] {
            let airs2 = QAir::<Val>::all(&c);
            refuse(format!("claim {i} {name}: public columns changed, digest kept"), verify_batch(&cfg, &airs2, &proof, &pv(&claims), &data.common).is_ok(), &mut n, &mut accepted);
            refuse(format!("claim {i} {name}: digest changed, public columns kept"), verify_batch(&cfg, &airs, &proof, &pv(&c), &data.common).is_ok(), &mut n, &mut accepted);
        }
    }
    for k in 0..airs::DIGEST_LEN {
        let mut v = pv(&claims);
        v[0][k] += Val::ONE;
        refuse(format!("digest word {k} changed"), verify_batch(&cfg, &airs, &proof, &v, &data.common).is_ok(), &mut n, &mut accepted);
    }
    groups.push(("public columns and transcript digest, separately".into(), n - before));

    // --- Settings and version.
    let before = n;
    let msgs: Vec<&[u8]> = recs.iter().map(|r| r.1).collect();
    let cb = encode_claims(&claims, &msgs);
    let good = proof_bytes(qsagg::ffi::DEFAULT_PROFILE, &proof).unwrap();
    assert!(verify_bytes(&good, &cb));
    for id in 0..=255u8 {
        if id != qsagg::ffi::DEFAULT_PROFILE && (m != Mode::Mutants || id < 4) {
            let b = proof_bytes(id, &proof).unwrap();
            refuse(format!("settings byte {id}"), verify_bytes(&b, &cb), &mut n, &mut accepted);
        }
    }
    refuse("no settings byte".into(), verify_bytes(&good[1..], &cb), &mut n, &mut accepted);
    refuse("empty proof".into(), verify_bytes(&[], &cb), &mut n, &mut accepted);
    refuse("settings byte only".into(), verify_bytes(&good[..1], &cb), &mut n, &mut accepted);
    refuse("empty claims".into(), verify_bytes(&good, &[]), &mut n, &mut accepted);
    let mut tag = cb.clone();
    tag[0] = 87;
    refuse("scheme byte of the first claim changed".into(), verify_bytes(&good, &tag), &mut n, &mut accepted);
    assert_eq!(PROFILES.len(), 2, "a new settings number needs new cases here");
    let variants = [
        ("one query fewer", Params { queries: p.queries - 1, ..p }),
        ("one query more", Params { queries: p.queries + 1, ..p }),
        ("one bit less proof of work", Params { query_pow: p.query_pow - 1, ..p }),
        ("one bit more proof of work", Params { query_pow: p.query_pow + 1, ..p }),
        ("larger blowup", Params { log_blowup: p.log_blowup + 1, ..p }),
        ("smaller folding", Params { log_arity: p.log_arity - 1, ..p }),
        ("longer final polynomial", Params { log_final: p.log_final + 1, ..p }),
    ];
    for (name, q) in variants {
        if m == Mode::Mutants && !name.contains("query") {
            continue;
        }
        let c2 = q.config();
        let d2 = setup(&q, &c2, &claims);
        let ok = catch_unwind(AssertUnwindSafe(|| verify(&c2, &d2.common, &claims, &proof).is_ok())).unwrap_or(false);
        refuse(format!("checked with other settings: {name}"), ok, &mut n, &mut accepted);
    }
    groups.push(("settings and version".into(), n - before));

    // --- Every part of the proof itself.
    let before = n;
    let reps = match m {
        Mode::Mutants => 1,
        Mode::Quick => 3,
        Mode::Full => 12,
    };
    let mut part = |name: &str, f: &dyn Fn(&mut Proof, &mut StdRng), n: &mut u64, accepted: &mut Vec<String>| {
        for _ in 0..reps {
            let mut q: Proof = copy!(&proof);
            f(&mut q, &mut rng);
            assert_ne!(postcard::to_allocvec(&q).unwrap(), postcard::to_allocvec(&proof).unwrap(), "{name}: nothing changed");
            let ok = catch_unwind(AssertUnwindSafe(|| verify(&cfg, &data.common, &claims, &q).is_ok())).unwrap_or(false);
            refuse(format!("proof part: {name}"), ok, n, accepted);
        }
    };
    let one = Challenge::ONE;
    part("commitment to the tables", &|q, r| damage!(&mut q.commitments.main, r), &mut n, &mut accepted);
    part("commitment to the bus columns", &|q, r| damage!(q.commitments.permutation.as_mut().unwrap(), r), &mut n, &mut accepted);
    part("commitment to the quotient", &|q, r| damage!(&mut q.commitments.quotient_chunks, r), &mut n, &mut accepted);
    part("a table's size", &|q, r| {
        let i = r.random_range(0..q.degree_bits.len());
        q.degree_bits[i] += 1;
    }, &mut n, &mut accepted);
    part("a table's size, down", &|q, r| {
        let i = r.random_range(0..q.degree_bits.len());
        q.degree_bits[i] -= 1;
    }, &mut n, &mut accepted);
    part("bus total of a table", &|q, r| {
        let i = r.random_range(0..q.lookup_terminals.len());
        q.lookup_terminals[i].as_mut().unwrap().0 += one;
    }, &mut n, &mut accepted);
    part("bus totals of two tables, sum kept", &|q, r| {
        let i = r.random_range(0..q.lookup_terminals.len());
        let j = (i + 1) % q.lookup_terminals.len();
        q.lookup_terminals[i].as_mut().unwrap().0 += one;
        q.lookup_terminals[j].as_mut().unwrap().0 -= one;
    }, &mut n, &mut accepted);
    part("opened table value", &|q, r| {
        let i = r.random_range(0..q.opened_values.instances.len());
        let v = &mut q.opened_values.instances[i].base_opened_values.trace_local;
        let j = r.random_range(0..v.len());
        v[j] += one;
    }, &mut n, &mut accepted);
    part("opened next-row value", &|q, _| {
        let v = q.opened_values.instances[0].base_opened_values.trace_next.as_mut().unwrap();
        v[0] += one;
    }, &mut n, &mut accepted);
    part("opened fixed-column value", &|q, r| {
        let i = r.random_range(0..q.opened_values.instances.len());
        q.opened_values.instances[i].base_opened_values.preprocessed.as_mut().unwrap().local[0] += one;
    }, &mut n, &mut accepted);
    part("opened quotient value", &|q, r| {
        let i = r.random_range(0..q.opened_values.instances.len());
        q.opened_values.instances[i].base_opened_values.quotient_chunks[0][0] += one;
    }, &mut n, &mut accepted);
    part("opened bus-column value", &|q, r| {
        let i = r.random_range(0..q.opened_values.instances.len());
        q.opened_values.instances[i].permutation_local[0] += one;
    }, &mut n, &mut accepted);
    part("opened bus-column next-row value", &|q, r| {
        let i = r.random_range(0..q.opened_values.instances.len());
        q.opened_values.instances[i].permutation_next[0] += one;
    }, &mut n, &mut accepted);
    part("proof of work before the bus challenges", &|q, _| q.lookup_pow_witness = Some(q.lookup_pow_witness.unwrap() + Val::ONE), &mut n, &mut accepted);
    part("proof of work before the evaluation point", &|q, _| q.ood_pow_witness += Val::ONE, &mut n, &mut accepted);
    part("proof of work before the queries", &|q, _| q.opening_proof.query_pow_witness += Val::ONE, &mut n, &mut accepted);
    part("folding commitment", &|q, r| {
        let i = r.random_range(0..q.opening_proof.commit_phase_commits.len());
        damage!(&mut q.opening_proof.commit_phase_commits[i], r);
    }, &mut n, &mut accepted);
    part("final polynomial", &|q, _| q.opening_proof.final_poly[0] += one, &mut n, &mut accepted);
    part("query openings of the tables", &|q, r| damage!(&mut q.opening_proof.input_openings, r), &mut n, &mut accepted);
    part("query openings of the folding", &|q, r| {
        let i = r.random_range(0..q.opening_proof.commit_phase_openings.len());
        damage!(&mut q.opening_proof.commit_phase_openings[i], r);
    }, &mut n, &mut accepted);
    part("whole opening proof, any bit", &|q, r| damage!(&mut q.opening_proof, r), &mut n, &mut accepted);
    part("whole proof, any bit", &|q, r| damage!(q, r), &mut n, &mut accepted);
    groups.push(("every part of the proof".into(), n - before));

    for (g, k) in &groups {
        println!("KIT binding group=\"{g}\" cases={k}");
    }
    println!("KIT-RESULT binding cases={n} refused={} accepted={}", n - accepted.len() as u64, accepted.len());
    for a in &accepted {
        println!("KIT-MISSED accepted: {a}");
    }
    assert!(accepted.is_empty(), "accepted: {accepted:?}");
}

// Kept so that the unused-import lint does not hide a real mistake when the
// layout constants change.
#[allow(dead_code)]
fn _layout_is_used(_: Poly) {}

//! Constraint system for a batch of ML-DSA-65 and ML-DSA-87 verifications.
//!
//! Each signature `(c_tilde, z, h)` is replaced in public by the commitment
//! `w1`. The verifier recomputes `c_tilde = H(mu || w1)` and the challenge `c`
//! itself, so no hash function is needed inside the proof. What is proven, for
//! public `A`, `t1`, `c` and `w1`, is knowledge of a short `z` and a hint `h`
//! of weight at most omega with `UseHint(h, A z - c t1 2^d) = w1`.
//!
//! Tables:
//! Each parameter set present in the batch gets its own `Sig` and `Ntt` table
//! and its own transform bus; the range tables are shared.
//!
//! * `Sig`: 256 rows per signature. Ranges of `z`, decomposition of
//!   `w = Az - c t1 2^d`, hints, the pointwise product and the hint count.
//! * `Ntt`: forward transforms of the 5 `z` and 6 `w` polynomials.
//! * `Range(12|16)`: fixed lookup tables.
//!
//! All arithmetic modulo `Q` is written as an identity over the integers whose
//! two sides are bounded well below the field size, so equality in the field
//! implies equality over the integers.

use std::borrow::Cow;

use p3_air::{Air, AirBuilder, BaseAir, WindowAccess};
use p3_field::{Field, PrimeCharacteristicRing};
use p3_lookup::{Count, InteractionBuilder};
use p3_matrix::dense::RowMajorMatrix;

use crate::mldsa::{self, ALPHA, Claim, Q, SCHEMES, Scheme};

/// Groups per row of the transform table. A group takes four values through two
/// layers, which is four butterflies.
pub const G: usize = 4;
pub const NTT_ROWS: usize = 4 * 64 / G;
/// Offset that keeps the pointwise quotient non-negative.
pub const KAPPA_OFF: u64 = 1 << 28;
pub const DIGEST_LEN: usize = 8;
/// High limb of the largest remainder: `Q - 1 = T_HI_MAX * 2^12`.
pub const T_HI_MAX: u64 = (Q - 1) >> 12;
const _: () = assert!(T_HI_MAX << 12 == Q - 1);

/// Transforms per signature: `z`, then `w`.
pub const fn polys(s: &Scheme) -> usize {
    s.l + s.k
}

/// Address of layer `layer`, index `idx` of transform `poly` (counted over the
/// whole table) on the transform bus of one parameter set.
pub fn ntt_addr(poly: usize, layer: usize, idx: usize) -> u64 {
    (poly * 4096 + layer * 256 + idx) as u64
}

fn ntt_bus(s: &Scheme) -> &'static str {
    match s.name {
        "65" => "ntt65",
        "87" => "ntt87",
        _ => unreachable!(),
    }
}

/// Column layout of the `Sig` table of one parameter set.
#[derive(Clone, Copy, Debug)]
pub struct SigLayout {
    pub k: usize,
    pub l: usize,
}

/// Offsets inside a `z` group: lo, 4 bits, lo', 4 bits.
pub const ZW: usize = 10;
/// Offsets inside a `w` group: s_lo, 2 bits, chk_lo, 2 bits, pos, r1 bits, e1, e, h, hd.
pub const WW: usize = 15;
pub const W_SLO: usize = 0;
pub const W_SB: usize = 1;
pub const W_CLO: usize = 3;
pub const W_CB: usize = 4;
pub const W_POS: usize = 6;
pub const W_R: usize = 7;
pub const W_E1: usize = 11;
pub const W_E: usize = 12;
pub const W_H: usize = 13;
pub const W_HD: usize = 14;

impl SigLayout {
    pub const fn new(s: &Scheme) -> Self {
        Self { k: s.k, l: s.l }
    }
    pub const fn z(&self, i: usize) -> usize {
        i * ZW
    }
    pub const fn w(&self, i: usize) -> usize {
        self.l * ZW + i * WW
    }
    pub const fn zh(&self, i: usize) -> usize {
        self.w(self.k) + i
    }
    pub const fn wh(&self, i: usize) -> usize {
        self.zh(self.l) + i
    }
    pub const fn kap(&self, i: usize) -> usize {
        self.wh(self.k) + 2 * i
    }
    pub const fn hc(&self) -> usize {
        self.kap(self.k)
    }
    pub const fn width(&self) -> usize {
        self.hc() + 1
    }
    /// Public columns: `A`, then `c t1 2^d`, both transformed, then `w1`.
    pub const fn pub_a(&self, r: usize, c: usize) -> usize {
        r * self.l + c
    }
    pub const fn pub_u(&self, r: usize) -> usize {
        self.k * self.l + r
    }
    pub const fn pub_w1(&self, r: usize) -> usize {
        self.k * self.l + self.k + r
    }
}

pub mod sig_pre {
    pub const FIRST: usize = 0;
    pub const LAST: usize = 1;
    pub const NTT: usize = 2;
    pub const ACT: usize = 3;
    pub const WIDTH: usize = 4;
}

/// Column layout of the `Ntt` table.
pub mod nt {
    use super::G;
    /// Columns per modular product: t_lo, t_hi, k_lo, k_hi, and the flag
    /// "t_lo is zero" that the comparison of the remainder with Q needs.
    pub const MW: usize = 5;
    /// Offset of that flag inside a product's columns.
    pub const M_ZERO: usize = 4;
    /// per group: 4 inputs, then the columns of 4 products
    pub const GW: usize = 4 + 4 * MW;
    pub const WIDTH: usize = G * GW;
    pub mod pre {
        use super::G;
        pub const ACT: usize = 0;
        /// Distance between neighbouring inputs of a group.
        pub const STEP: usize = 1;
        pub const ADDR: usize = 2;
        /// Three twiddles per group.
        pub const TW: usize = ADDR + G;
        pub const WIDTH: usize = TW + 3 * G;
    }
}

/// Positions `(first index, step, twiddle index of the outer layer)` of group
/// `g` in double layer `pair`.
pub fn group(pair: usize, g: usize) -> (usize, usize, usize) {
    let step = 64 >> (2 * pair);
    let (block, off) = (g / step, g % step);
    (4 * step * block + off, step, (1 << (2 * pair)) + block)
}

#[derive(Clone)]
pub enum QAir<F> {
    Sig { s: Scheme, n: usize, digest: bool, periodic: Vec<Vec<F>> },
    Ntt { s: Scheme, n: usize },
    Range(usize),
}

/// Bus tag of the range table with `bits` bits.
fn range_bus(bits: usize) -> &'static str {
    match bits {
        12 => "r12",
        16 => "r16",
        _ => unreachable!(),
    }
}

impl<F: Field> QAir<F> {
    /// All tables for the given claims, in a fixed order: per parameter set
    /// present, its `Sig` and `Ntt` tables; then the range tables. Claims of
    /// one parameter set keep their relative order.
    pub fn all(claims: &[Claim]) -> Vec<Self> {
        assert!(!claims.is_empty());
        let mut out = Vec::new();
        for s in SCHEMES {
            let group: Vec<&Claim> = claims.iter().filter(|c| c.st.s == s).collect();
            if group.is_empty() {
                continue;
            }
            let n = group.len();
            let lay = SigLayout::new(&s);
            let height = (256 * n).next_power_of_two();
            let col = |f: &dyn Fn(&Claim) -> &mldsa::Poly| -> Vec<F> {
                let mut v: Vec<F> =
                    group.iter().flat_map(|c| f(c).iter().map(|&x| F::from_u64(x))).collect();
                v.resize(height, F::ZERO);
                v
            };
            let mut p = Vec::with_capacity(lay.pub_w1(lay.k));
            for r in 0..s.k {
                for l in 0..s.l {
                    p.push(col(&|c| &c.st.a_hat[r][l]));
                }
            }
            p.extend((0..s.k).map(|r| col(&|c| &c.u_hat[r])));
            p.extend((0..s.k).map(|r| col(&|c| &c.w1[r])));
            // The first table carries the digest of every claim.
            out.push(Self::Sig { s, n, digest: out.is_empty(), periodic: p });
            out.push(Self::Ntt { s, n });
        }
        out.push(Self::Range(12));
        out.push(Self::Range(16));
        out
    }

    pub fn height(&self) -> usize {
        match self {
            Self::Sig { n, .. } => (n * 256).next_power_of_two(),
            Self::Ntt { s, n } => (n * polys(s) * NTT_ROWS).next_power_of_two(),
            Self::Range(b) => 1 << b,
        }
    }

    pub fn name(&self) -> String {
        match self {
            Self::Sig { s, .. } => format!("sig{}", s.name),
            Self::Ntt { s, .. } => format!("ntt{}", s.name),
            Self::Range(b) => format!("range{b}"),
        }
    }
}

impl<F: Field> BaseAir<F> for QAir<F> {
    fn width(&self) -> usize {
        match self {
            Self::Sig { s, .. } => SigLayout::new(s).width(),
            Self::Ntt { .. } => nt::WIDTH,
            Self::Range(_) => 1,
        }
    }

    fn preprocessed_width(&self) -> usize {
        match self {
            Self::Sig { .. } => sig_pre::WIDTH,
            Self::Ntt { .. } => nt::pre::WIDTH,
            Self::Range(_) => 1,
        }
    }

    fn preprocessed_next_row_columns(&self) -> Vec<usize> {
        vec![]
    }

    fn main_next_row_columns(&self) -> Vec<usize> {
        match self {
            Self::Sig { s, .. } => (0..SigLayout::new(s).width()).collect(),
            _ => vec![],
        }
    }

    fn num_periodic_columns(&self) -> usize {
        match self {
            Self::Sig { periodic, .. } => periodic.len(),
            _ => 0,
        }
    }

    fn periodic_columns(&self) -> Cow<'_, [Vec<F>]> {
        match self {
            Self::Sig { periodic, .. } => Cow::Borrowed(periodic),
            _ => Cow::Borrowed(&[]),
        }
    }

    fn num_public_values(&self) -> usize {
        match self {
            // Digest of every claim: binds the periodic columns to the transcript.
            Self::Sig { digest: true, .. } => DIGEST_LEN,
            _ => 0,
        }
    }

    fn preprocessed_trace(&self) -> Option<RowMajorMatrix<F>> {
        let w = BaseAir::<F>::preprocessed_width(self);
        let mut v = F::zero_vec(w * self.height());
        let f = F::from_u64;
        match self {
            Self::Sig { s, n, .. } => {
                use sig_pre::*;
                for (r, row) in v.chunks_exact_mut(w).take(n * 256).enumerate() {
                    let (i, j) = (r / 256, r % 256);
                    row[FIRST] = F::from_bool(j == 0);
                    row[LAST] = F::from_bool(j == 255);
                    row[ACT] = F::ONE;
                    row[NTT] = f(ntt_addr(i * polys(s), 0, j));
                }
            }
            Self::Ntt { s, n } => {
                use nt::pre::*;
                let z = mldsa::zetas();
                for (r, row) in v.chunks_exact_mut(w).take(n * polys(s) * NTT_ROWS).enumerate() {
                    let p = r / NTT_ROWS;
                    let g = r % NTT_ROWS * G;
                    let pair = g / 64;
                    row[ACT] = F::ONE;
                    for i in 0..G {
                        let (at, step, tw) = group(pair, g % 64 + i);
                        row[STEP] = f(step as u64);
                        row[ADDR + i] = f(ntt_addr(p, 2 * pair, at));
                        for (t, k) in [tw, 2 * tw, 2 * tw + 1].into_iter().enumerate() {
                            row[TW + 3 * i + t] = f(z[k]);
                        }
                    }
                }
            }
            Self::Range(_) => {
                for (r, c) in v.iter_mut().enumerate() {
                    *c = f(r as u64);
                }
            }
        }
        Some(RowMajorMatrix::new(v, w))
    }
}

impl<F: Field, AB: InteractionBuilder<F = F>> Air<AB> for QAir<F> {
    fn eval(&self, b: &mut AB) {
        match self {
            Self::Sig { s, .. } => eval_sig(b, s),
            Self::Ntt { s, .. } => eval_ntt(b, ntt_bus(s)),
            Self::Range(bits) => {
                let m: AB::Expr = b.main().current_slice()[0].into();
                let v: AB::Expr = b.preprocessed().current_slice()[0].into();
                b.push_interaction(range_bus(*bits), [v], Count::provided(-m));
            }
        }
    }
}

fn cur<AB: AirBuilder>(b: &AB) -> Vec<AB::Expr> {
    b.main().current_slice().iter().map(|&x| x.into()).collect()
}
fn nxt<AB: AirBuilder>(b: &AB) -> Vec<AB::Expr> {
    b.main().next_slice().iter().map(|&x| x.into()).collect()
}
fn pre<AB: AirBuilder>(b: &AB) -> Vec<AB::Expr> {
    b.preprocessed().current_slice().iter().map(|&x| x.into()).collect()
}
fn k<AB: AirBuilder>(x: u64) -> AB::Expr {
    AB::Expr::from_u64(x)
}
/// Little-endian recombination in base `2^bits`.
fn compose<AB: AirBuilder>(v: &[AB::Expr], bits: usize) -> AB::Expr {
    v.iter().rev().fold(AB::Expr::ZERO, |a, x| a * k::<AB>(1 << bits) + x.clone())
}
fn range<AB: InteractionBuilder>(b: &mut AB, bits: usize, v: AB::Expr, m: AB::Expr) {
    b.push_interaction(range_bus(bits), [v], Count::bounded(m, 1));
}
fn send<AB: InteractionBuilder>(b: &mut AB, bus: &str, f: Vec<AB::Expr>, m: AB::Expr) {
    b.push_interaction(bus, f, Count::bounded(m, 1));
}
fn recv<AB: InteractionBuilder>(b: &mut AB, bus: &str, f: Vec<AB::Expr>, m: AB::Expr) {
    b.push_interaction(bus, f, Count::bounded(-m, 1));
}

fn eval_sig<AB: InteractionBuilder>(b: &mut AB, sc: &Scheme) {
    use sig_pre as pre;
    let lay = SigLayout::new(sc);
    let bus = ntt_bus(sc);
    let zb = sc.z_bound() as u64;
    let (c, n, p) = (cur(b), nxt(b), pre(b));
    let per: Vec<AB::Expr> = b.periodic_values().iter().map(|&x| x.into()).collect();
    let one = AB::Expr::ONE;
    // Rows past the last signature are unused and unconstrained.
    let act = p[pre::ACT].clone();
    let two16 = k::<AB>(1 << 16);
    let ntt_in = |poly: usize| p[pre::NTT].clone() + k::<AB>(4096 * poly as u64);
    let ntt_out = |poly: usize| p[pre::NTT].clone() + k::<AB>(4096 * poly as u64 + 2048);

    // |z| <= gamma1 - beta - 1, stored as z + bound.
    for i in 0..sc.l {
        let v = &c[lay.z(i)..][..ZW];
        for x in v[1..5].iter().chain(&v[6..10]) {
            b.assert_bool(x.clone());
        }
        range(b, 16, v[0].clone(), act.clone());
        range(b, 16, v[5].clone(), act.clone());
        let z = v[0].clone() + two16.clone() * compose::<AB>(&v[1..5], 1);
        let slack = (1 << 20) - 1 - 2 * zb;
        b.when(act.clone()).assert_eq(
            z.clone() + k::<AB>(slack),
            v[5].clone() + two16.clone() * compose::<AB>(&v[6..10], 1),
        );
        let val = z + k::<AB>(Q - zb);
        send(b, bus, vec![ntt_in(i), val], act.clone());
        recv(b, bus, vec![ntt_out(i), c[lay.zh(i)].clone()], act.clone());
    }

    let mut hsum = AB::Expr::ZERO;
    let mut hsum_next = AB::Expr::ZERO;
    for i in 0..sc.k {
        let v = &c[lay.w(i)..][..WW];
        for x in v[W_SB..W_CLO]
            .iter()
            .chain(&v[W_CB..W_E1])
            .chain([&v[W_H]])
        {
            b.assert_bool(x.clone());
        }
        // w = r1 * alpha + r0 with r0 = s + 1 (pos) or r0 = -s.
        let s = v[W_SLO].clone() + two16.clone() * compose::<AB>(&v[W_SB..W_CLO], 1);
        let pos = v[W_POS].clone();
        let e = v[W_E].clone();
        let r = &v[W_R..W_E1];
        let not = |x: &AB::Expr| AB::Expr::ONE - x.clone();
        b.when(act.clone()).assert_eq(v[W_E1].clone(), not(&r[0]) * not(&r[1]));
        b.when(act.clone()).assert_eq(e.clone(), v[W_E1].clone() * not(&r[2]) * not(&r[3]));
        range(b, 16, v[W_SLO].clone(), act.clone());
        range(b, 16, v[W_CLO].clone(), act.clone());
        // s <= gamma2 - 1, or s <= gamma2 when r1 = 0 and r0 <= 0.
        b.when(act.clone()).assert_eq(
            s.clone() + k::<AB>(256) - e * not(&pos),
            v[W_CLO].clone() + two16.clone() * compose::<AB>(&v[W_CB..W_POS], 1),
        );
        let r1 = compose::<AB>(r, 1);
        let w = r1.clone() * k::<AB>(ALPHA as u64) + pos.clone() * (s.double() + one.clone()) - s;
        send(b, bus, vec![ntt_in(sc.l + i), w + k::<AB>(Q)], act.clone());
        recv(b, bus, vec![ntt_out(sc.l + i), c[lay.wh(i)].clone()], act.clone());
        // UseHint. The public value is a nibble, so it is the reduced result.
        b.when(act.clone()).assert_eq(v[W_HD].clone(), v[W_H].clone() * (pos.double() - one.clone()));
        let x = r1 + v[W_HD].clone() - per[lay.pub_w1(i)].clone();
        b.when(act.clone()).assert_zero(x.clone() * (x.clone() - k::<AB>(16)) * (x + k::<AB>(16)));
        hsum += v[W_H].clone();
        hsum_next += n[lay.w(i) + W_H].clone();

        // Pointwise product in the transform domain.
        let mut acc = -per[lay.pub_u(i)].clone() - c[lay.wh(i)].clone();
        for l in 0..sc.l {
            acc += per[lay.pub_a(i, l)].clone() * c[lay.zh(l)].clone();
        }
        let (lo, hi) = (c[lay.kap(i)].clone(), c[lay.kap(i) + 1].clone());
        range(b, 16, lo.clone(), act.clone());
        range(b, 16, hi.clone(), act.clone());
        b.when(act.clone()).assert_eq(acc, (lo + two16.clone() * hi - k::<AB>(KAPPA_OFF)) * k::<AB>(Q));
    }

    // At most omega hints.
    b.when(p[pre::FIRST].clone()).assert_eq(c[lay.hc()].clone(), hsum);
    b.when(act - p[pre::LAST].clone())
        .assert_eq(n[lay.hc()].clone(), c[lay.hc()].clone() + hsum_next);
    range(b, 12, k::<AB>(sc.omega as u64) - c[lay.hc()].clone(), p[pre::LAST].clone());
}

fn eval_ntt<AB: InteractionBuilder>(b: &mut AB, bus: &str) {
    use nt::*;
    let (c, p) = (cur(b), pre(b));
    let act = p[pre::ACT].clone();
    let step = p[pre::STEP].clone();
    for g in 0..G {
        let v = &c[g * GW..][..GW];
        let addr: [AB::Expr; 4] =
            core::array::from_fn(|i| p[pre::ADDR + g].clone() + step.clone() * k::<AB>(i as u64));
        // t = twiddle * x mod Q, with 0 <= t < Q and a 28-bit quotient.
        //
        // The remainder is t = t_lo + 2^12 t_hi with both limbs below 2^12.
        // Q - 1 = 2046 * 2^12, so t <= Q - 1 holds exactly when
        //   t_lo = 0 and t_hi <= 2046, or t_lo >= 1 and t_hi <= 2045.
        // The flag z says which: with z = 1 the first lookup below is of
        // -t_lo, which is in the table only for t_lo = 0, and with z = 0 it
        // is of 2^12 - t_lo, which is in the table only for t_lo >= 1. The
        // second lookup is of 2045 + z - t_hi. Every value looked up is a
        // small integer, so membership in the table is a statement about
        // integers. The remainder, and with it the quotient and z, is the
        // only one that satisfies this.
        let mul = |b: &mut AB, m: usize, tw: usize, x: AB::Expr| {
            let l = &v[4 + MW * m..][..MW];
            for i in 0..3 {
                range(b, 12, l[i].clone(), act.clone());
            }
            range(b, 16, l[3].clone(), act.clone());
            let z = l[M_ZERO].clone();
            b.assert_bool(z.clone());
            range(b, 12, k::<AB>(4096) * (AB::Expr::ONE - z.clone()) - l[0].clone(), act.clone());
            range(b, 12, k::<AB>(T_HI_MAX - 1) + z - l[1].clone(), act.clone());
            let t = l[0].clone() + k::<AB>(4096) * l[1].clone();
            let q = l[2].clone() + k::<AB>(4096) * l[3].clone();
            b.assert_eq(p[pre::TW + 3 * g + tw].clone() * x, q * k::<AB>(Q) + t.clone());
            t
        };
        let up = k::<AB>(3 * Q);
        let t0 = mul(b, 0, 0, v[2].clone());
        let t1 = mul(b, 1, 0, v[3].clone());
        let y0 = v[0].clone() + t0.clone();
        let y1 = v[1].clone() + t1.clone();
        let y2 = v[0].clone() - t0 + up.clone();
        let y3 = v[1].clone() - t1 + up.clone();
        let t2 = mul(b, 2, 1, y1);
        let t3 = mul(b, 3, 2, y3);
        let out =
            [y0.clone() + t2.clone(), y0 - t2 + up.clone(), y2.clone() + t3.clone(), y2 - t3 + up];
        for (i, y) in out.into_iter().enumerate() {
            recv(b, bus, vec![addr[i].clone(), v[i].clone()], act.clone());
            // Two layers further on.
            send(b, bus, vec![addr[i].clone() + k::<AB>(512), y], act.clone());
        }
    }
}

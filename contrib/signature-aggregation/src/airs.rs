//! Constraint system for a batch of ML-DSA-65 verifications.
//!
//! Each signature `(c_tilde, z, h)` is replaced in public by the commitment
//! `w1`. The verifier recomputes `c_tilde = H(mu || w1)` and the challenge `c`
//! itself, so no hash function is needed inside the proof. What is proven, for
//! public `A`, `t1`, `c` and `w1`, is knowledge of a short `z` and a hint `h`
//! of weight at most 55 with `UseHint(h, A z - c t1 2^d) = w1`.
//!
//! Tables:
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

use crate::mldsa::{self, ALPHA, K, L, Claim, OMEGA, Q, Z_BOUND};

/// Transforms per signature: `z`, then `w`.
pub const POLYS: usize = L + K;
/// Groups per row of the transform table. A group takes four values through two
/// layers, which is four butterflies.
pub const G: usize = 4;
pub const NTT_ROWS: usize = 4 * 64 / G;
/// Offset that keeps the pointwise quotient non-negative.
pub const KAPPA_OFF: u64 = 1 << 28;
pub const DIGEST_LEN: usize = 8;

/// Address of layer `layer`, index `idx` of polynomial `poly` of signature `sig`.
pub fn ntt_addr(sig: usize, poly: usize, layer: usize, idx: usize) -> u64 {
    ((sig * POLYS + poly) * 4096 + layer * 256 + idx) as u64
}

/// Column layout of the `Sig` table.
pub mod sig {
    use super::{K, L};
    /// per z: lo, 4 bits, lo', 4 bits
    pub const ZW: usize = 10;
    pub const Z: usize = 0;
    /// per w: s_lo, 2 bits, chk_lo, 2 bits, pos, r1 bits, e1, e, h, hd
    pub const WW: usize = 15;
    pub const W: usize = Z + L * ZW;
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
    pub const ZH: usize = W + K * WW;
    pub const WH: usize = ZH + L;
    pub const KAP: usize = WH + K;
    pub const HC: usize = KAP + 2 * K;
    pub const WIDTH: usize = HC + 1;
    pub mod pre {
        pub const FIRST: usize = 0;
        pub const LAST: usize = 1;
        pub const NTT: usize = 2;
        pub const ACT: usize = 3;
        pub const WIDTH: usize = 4;
    }
    /// Public columns: `A`, then `c t1 2^d`, both transformed, then `w1`.
    pub mod public {
        use super::{K, L};
        pub const A: usize = 0;
        pub const U: usize = K * L;
        pub const W1: usize = U + K;
        pub const WIDTH: usize = W1 + K;
    }
}

/// Column layout of the `Ntt` table.
pub mod nt {
    use super::G;
    /// per group: 4 inputs, then per butterfly t_lo, t_hi, k_lo, k_hi
    pub const GW: usize = 20;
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
    Sig { n: usize, periodic: Vec<Vec<F>> },
    Ntt { n: usize },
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
    /// All tables for the given claims. There must be at least one.
    pub fn all(claims: &[Claim]) -> Vec<Self> {
        let n = claims.len();
        assert!(n > 0);
        let height = (256 * n).next_power_of_two();
        let col = |f: &dyn Fn(&Claim) -> &mldsa::Poly| -> Vec<F> {
            let mut v: Vec<F> =
                claims.iter().flat_map(|c| f(c).iter().map(|&x| F::from_u64(x))).collect();
            v.resize(height, F::ZERO);
            v
        };
        let mut p = Vec::with_capacity(sig::public::WIDTH);
        for r in 0..K {
            for l in 0..L {
                p.push(col(&|c| &c.st.a_hat[r][l]));
            }
        }
        p.extend((0..K).map(|r| col(&|c| &c.u_hat[r])));
        p.extend((0..K).map(|r| col(&|c| &c.w1[r])));
        vec![Self::Sig { n, periodic: p }, Self::Ntt { n }, Self::Range(12), Self::Range(16)]
    }

    pub fn height(&self) -> usize {
        match self {
            Self::Sig { n, .. } => (n * 256).next_power_of_two(),
            Self::Ntt { n } => (n * POLYS * NTT_ROWS).next_power_of_two(),
            Self::Range(b) => 1 << b,
        }
    }

    pub fn name(&self) -> String {
        match self {
            Self::Sig { .. } => "sig".into(),
            Self::Ntt { .. } => "ntt".into(),
            Self::Range(b) => format!("range{b}"),
        }
    }
}

impl<F: Field> BaseAir<F> for QAir<F> {
    fn width(&self) -> usize {
        match self {
            Self::Sig { .. } => sig::WIDTH,
            Self::Ntt { .. } => nt::WIDTH,
            Self::Range(_) => 1,
        }
    }

    fn preprocessed_width(&self) -> usize {
        match self {
            Self::Sig { .. } => sig::pre::WIDTH,
            Self::Ntt { .. } => nt::pre::WIDTH,
            Self::Range(_) => 1,
        }
    }

    fn preprocessed_next_row_columns(&self) -> Vec<usize> {
        vec![]
    }

    fn main_next_row_columns(&self) -> Vec<usize> {
        match self {
            Self::Sig { .. } => (0..sig::WIDTH).collect(),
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
            Self::Sig { .. } => DIGEST_LEN,
            _ => 0,
        }
    }

    fn preprocessed_trace(&self) -> Option<RowMajorMatrix<F>> {
        let w = BaseAir::<F>::preprocessed_width(self);
        let mut v = F::zero_vec(w * self.height());
        let f = F::from_u64;
        match self {
            Self::Sig { n, .. } => {
                use sig::pre::*;
                for (r, row) in v.chunks_exact_mut(w).take(n * 256).enumerate() {
                    let (s, j) = (r / 256, r % 256);
                    row[FIRST] = F::from_bool(j == 0);
                    row[LAST] = F::from_bool(j == 255);
                    row[ACT] = F::ONE;
                    row[NTT] = f(ntt_addr(s, 0, 0, j));
                }
            }
            Self::Ntt { n } => {
                use nt::pre::*;
                let z = mldsa::zetas();
                for (r, row) in v.chunks_exact_mut(w).take(n * POLYS * NTT_ROWS).enumerate() {
                    let p = r / NTT_ROWS;
                    let g = r % NTT_ROWS * G;
                    let pair = g / 64;
                    row[ACT] = F::ONE;
                    for i in 0..G {
                        let (at, step, tw) = group(pair, g % 64 + i);
                        row[STEP] = f(step as u64);
                        row[ADDR + i] = f(ntt_addr(0, p, 2 * pair, at));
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
            Self::Sig { .. } => eval_sig(b),
            Self::Ntt { .. } => eval_ntt(b),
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

fn eval_sig<AB: InteractionBuilder>(b: &mut AB) {
    use sig::*;
    let (c, n, p) = (cur(b), nxt(b), pre(b));
    let per: Vec<AB::Expr> = b.periodic_values().iter().map(|&x| x.into()).collect();
    let one = AB::Expr::ONE;
    // Rows past the last signature are unused and unconstrained.
    let act = p[pre::ACT].clone();
    let two16 = k::<AB>(1 << 16);
    let ntt_in = |poly: usize| p[pre::NTT].clone() + k::<AB>(4096 * poly as u64);
    let ntt_out = |poly: usize| p[pre::NTT].clone() + k::<AB>(4096 * poly as u64 + 2048);

    // |z| <= gamma1 - beta - 1, stored as z + bound.
    for i in 0..L {
        let v = &c[Z + i * ZW..][..ZW];
        for x in v[1..5].iter().chain(&v[6..10]) {
            b.assert_bool(x.clone());
        }
        range(b, 16, v[0].clone(), act.clone());
        range(b, 16, v[5].clone(), act.clone());
        let z = v[0].clone() + two16.clone() * compose::<AB>(&v[1..5], 1);
        let slack = (1 << 20) - 1 - 2 * Z_BOUND as u64;
        b.when(act.clone()).assert_eq(
            z.clone() + k::<AB>(slack),
            v[5].clone() + two16.clone() * compose::<AB>(&v[6..10], 1),
        );
        let val = z + k::<AB>(Q - Z_BOUND as u64);
        send(b, "ntt", vec![ntt_in(i), val], act.clone());
        recv(b, "ntt", vec![ntt_out(i), c[ZH + i].clone()], act.clone());
    }

    let mut hsum = AB::Expr::ZERO;
    let mut hsum_next = AB::Expr::ZERO;
    for i in 0..K {
        let v = &c[W + i * WW..][..WW];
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
        send(b, "ntt", vec![ntt_in(L + i), w + k::<AB>(Q)], act.clone());
        recv(b, "ntt", vec![ntt_out(L + i), c[WH + i].clone()], act.clone());
        // UseHint. The public value is a nibble, so it is the reduced result.
        b.when(act.clone()).assert_eq(v[W_HD].clone(), v[W_H].clone() * (pos.double() - one.clone()));
        let x = r1 + v[W_HD].clone() - per[public::W1 + i].clone();
        b.when(act.clone()).assert_zero(x.clone() * (x.clone() - k::<AB>(16)) * (x + k::<AB>(16)));
        hsum += v[W_H].clone();
        hsum_next += n[W + i * WW + W_H].clone();

        // Pointwise product in the transform domain.
        let mut acc = -per[public::U + i].clone() - c[WH + i].clone();
        for l in 0..L {
            acc += per[public::A + i * L + l].clone() * c[ZH + l].clone();
        }
        let (lo, hi) = (c[KAP + 2 * i].clone(), c[KAP + 2 * i + 1].clone());
        range(b, 16, lo.clone(), act.clone());
        range(b, 16, hi.clone(), act.clone());
        b.when(act.clone()).assert_eq(acc, (lo + two16.clone() * hi - k::<AB>(KAPPA_OFF)) * k::<AB>(Q));
    }

    // At most OMEGA hints.
    b.when(p[pre::FIRST].clone()).assert_eq(c[HC].clone(), hsum);
    b.when(act - p[pre::LAST].clone())
        .assert_eq(n[HC].clone(), c[HC].clone() + hsum_next);
    range(b, 12, k::<AB>(OMEGA as u64) - c[HC].clone(), p[pre::LAST].clone());
}

fn eval_ntt<AB: InteractionBuilder>(b: &mut AB) {
    use nt::*;
    let (c, p) = (cur(b), pre(b));
    let act = p[pre::ACT].clone();
    let step = p[pre::STEP].clone();
    for g in 0..G {
        let v = &c[g * GW..][..GW];
        let addr: [AB::Expr; 4] =
            core::array::from_fn(|i| p[pre::ADDR + g].clone() + step.clone() * k::<AB>(i as u64));
        // t = twiddle * x mod Q, with t < 2^24 and a 28-bit quotient.
        let mul = |b: &mut AB, m: usize, tw: usize, x: AB::Expr| {
            let l = &v[4 + 4 * m..][..4];
            for i in 0..3 {
                range(b, 12, l[i].clone(), act.clone());
            }
            range(b, 16, l[3].clone(), act.clone());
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
            recv(b, "ntt", vec![addr[i].clone(), v[i].clone()], act.clone());
            // Two layers further on.
            send(b, "ntt", vec![addr[i].clone() + k::<AB>(512), y], act.clone());
        }
    }
}

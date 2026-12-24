//! Constraint system for a batch of ML-DSA-65 verifications.
//!
//! The witness of each signature is `(c_tilde, z, h)`. The public statement is
//! the matrix `A`, the key part `t1` (both in transform order) and `mu`.
//!
//! Tables:
//! * `Sig`: 256 rows per signature. Ranges of `z`, decomposition of
//!   `w = Az - c t1 2^d`, hints, the pointwise product and the hint count.
//! * `Ntt`: forward transforms of the 5 `z`, 1 `c` and 6 `w` polynomials.
//! * `Ball`: 128 rows per signature. Rejection sampling and shuffling of `c`.
//! * `Xor`: 128 rows per signature. Sponge absorption of `mu || w1`.
//! * `Keccak`: 8 permutations per signature.
//! * `Range(8|12|16)` and `XorTable`: fixed lookup tables.
//!
//! All arithmetic modulo `Q` is written as an identity over the integers whose
//! two sides are bounded well below the field size, so equality in the field
//! implies equality over the integers.

use std::borrow::{Borrow, Cow};

use p3_air::{Air, AirBuilder, BaseAir, WindowAccess};
use p3_field::{Field, PrimeCharacteristicRing};
use p3_keccak_air::{KeccakAir, KeccakCols, NUM_KECCAK_COLS};
use p3_lookup::{Count, InteractionBuilder};
use p3_matrix::dense::RowMajorMatrix;

use crate::mldsa::{self, ALPHA, K, L, OMEGA, Q, Statement, Z_BOUND};

pub const POLYS: usize = 12;
pub const PERMS: usize = 8;
/// Butterflies per row of the transform table.
pub const BF: usize = 4;
pub const NTT_ROWS: usize = 8 * 128 / BF;
pub const BALL_ROWS: usize = 128;
pub const XOR_ROWS: usize = 128;
pub const RATE_LANES: usize = 17;
/// Offset that keeps the pointwise quotient non-negative.
pub const KAPPA_OFF: u64 = 1 << 28;
pub const DIGEST_LEN: usize = 8;

/// Address of layer `layer`, index `idx` of polynomial `poly` of signature `sig`.
pub fn ntt_addr(sig: usize, poly: usize, layer: usize, idx: usize) -> u64 {
    ((sig * POLYS + poly) * 4096 + layer * 256 + idx) as u64
}
/// Address of lane `lane` of the state after permutation `perm`.
pub fn out_addr(sig: usize, perm: usize, lane: usize) -> u64 {
    ((sig * PERMS + perm) * 64 + lane) as u64
}
/// Address of lane `lane` of the absorbed input of permutation `perm`.
pub fn in_addr(sig: usize, perm: usize, lane: usize) -> u64 {
    out_addr(sig, perm, lane) + 32
}

/// Column layout of the `Sig` table.
pub mod sig {
    use super::{K, L};
    /// per z: lo, 4 bits, lo', 4 bits
    pub const ZW: usize = 10;
    pub const Z: usize = 0;
    /// per w: s_lo, 2 bits, chk_lo, 2 bits, pos, r1 bits, e1, e, h, hd, out bits
    pub const WW: usize = 19;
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
    pub const W_O: usize = 15;
    pub const C: usize = W + K * WW;
    pub const C_TS: usize = C + 1;
    pub const ZH: usize = C + 2;
    pub const CH: usize = ZH + L;
    pub const WH: usize = CH + 1;
    pub const KAP: usize = WH + K;
    pub const HC: usize = KAP + 2 * K;
    pub const WIDTH: usize = HC + 1;
    pub mod pre {
        pub const FIRST: usize = 0;
        pub const LAST: usize = 1;
        pub const NTT: usize = 2;
        pub const W1: usize = 3;
        pub const MEM: usize = 4;
        pub const WIDTH: usize = 5;
    }
}

/// Column layout of the `Ntt` table.
pub mod nt {
    use super::BF;
    /// per butterfly: a, b, t_lo, t_hi, k_lo, k_hi
    pub const BW: usize = 6;
    pub const WIDTH: usize = BF * BW;
    pub mod pre {
        use super::BF;
        pub const ACT: usize = 0;
        pub const LEN: usize = 1;
        pub const ADDR: usize = 2;
        pub const TW: usize = ADDR + BF;
        pub const WIDTH: usize = TW + BF;
    }
}

/// Column layout of the `Ball` table.
pub mod ball {
    pub const B: usize = 0;
    pub const BYTE: usize = 8;
    pub const I: usize = 9;
    pub const A: usize = 10;
    pub const D: usize = 11;
    pub const EQ: usize = 12;
    pub const S: usize = 13;
    pub const V: usize = 14;
    pub const TS: usize = 15;
    pub const SB: usize = 16;
    pub const SL: usize = 17;
    pub const ACC: usize = 21;
    pub const WIDTH: usize = 22;
    pub mod pre {
        pub const FIRST: usize = 0;
        pub const LAST: usize = 1;
        pub const SEL: usize = 2;
        pub const LANE: usize = 10;
        pub const LANE0: usize = 11;
        pub const POW: usize = 12;
        pub const LSEL: usize = 13;
        pub const SEND: usize = 17;
        pub const SIGN: usize = 18;
        pub const SIGN_BASE: usize = 19;
        pub const MEM_BASE: usize = 20;
        pub const LIMB_FIRST: usize = 21;
        pub const WIDTH: usize = 22;
    }
}

/// Column layout of the `Xor` table.
pub mod xr {
    pub const PREV: usize = 0;
    pub const MSG: usize = 16;
    pub const OUT: usize = 32;
    pub const WIDTH: usize = 48;
    pub mod pre {
        pub const ACT: usize = 0;
        pub const HAS_PREV: usize = 1;
        pub const PREV_ADDR: usize = 2;
        pub const OUT_ADDR: usize = 3;
        pub const IS_W1: usize = 4;
        pub const W1_BASE: usize = 5;
        pub const WIDTH: usize = 6;
    }
}

/// Preprocessed layout of the `Keccak` table.
pub mod kk {
    pub mod pre {
        /// Last round of a permutation that belongs to a signature.
        pub const ACT: usize = 0;
        pub const OUT_BASE: usize = 1;
        pub const OUT_RATE: usize = 2;
        pub const OUT_CAP: usize = 3;
        pub const IN_BASE: usize = 4;
        pub const IN_RATE: usize = 5;
        pub const IN_CAP: usize = 6;
        /// First permutation (hash of `c_tilde`).
        pub const P0: usize = 7;
        /// Permutation starting from an all-zero capacity.
        pub const FRESH: usize = 8;
        pub const WIDTH: usize = 9;
    }
}

#[derive(Clone)]
pub enum QAir<F> {
    Sig { n: usize, periodic: Vec<Vec<F>> },
    Ntt { n: usize },
    Ball { n: usize },
    Xor { n: usize, periodic: Vec<Vec<F>> },
    Keccak { n: usize },
    Range(usize),
    XorTable,
}

/// Bus tag of the range table with `bits` bits.
fn range_bus(bits: usize) -> &'static str {
    match bits {
        8 => "r8",
        12 => "r12",
        16 => "r16",
        _ => unreachable!(),
    }
}

impl<F: Field> QAir<F> {
    /// All tables for the given statements. The number must be a power of two.
    pub fn all(sts: &[Statement]) -> Vec<Self> {
        let n = sts.len();
        assert!(n.is_power_of_two());
        let mut p = Vec::new();
        let col = |f: &dyn Fn(&Statement) -> &mldsa::Poly| -> Vec<F> {
            sts.iter().flat_map(|s| f(s).iter().map(|&x| F::from_u64(x))).collect()
        };
        for r in 0..K {
            for c in 0..L {
                p.push(col(&|s| &s.a_hat[r][c]));
            }
        }
        for r in 0..K {
            p.push(col(&|s| &s.t_hat[r]));
        }
        let mut m = vec![vec![F::ZERO; n * XOR_ROWS]; 4];
        for (i, s) in sts.iter().enumerate() {
            for lane in 0..PERMS * RATE_LANES - RATE_LANES {
                let v = fixed_lane(&s.mu, lane);
                for (t, c) in m.iter_mut().enumerate() {
                    c[i * XOR_ROWS + lane] = F::from_u64((v >> (16 * t)) & 0xffff);
                }
            }
        }
        vec![
            Self::Sig { n, periodic: p },
            Self::Ntt { n },
            Self::Ball { n },
            Self::Xor { n, periodic: m },
            Self::Keccak { n },
            Self::Range(8),
            Self::Range(12),
            Self::Range(16),
            Self::XorTable,
        ]
    }

    pub fn height(&self) -> usize {
        match self {
            Self::Sig { n, .. } => n * 256,
            Self::Ntt { n } => (n * POLYS * NTT_ROWS).next_power_of_two(),
            Self::Ball { n } => n * BALL_ROWS,
            Self::Xor { n, .. } => n * XOR_ROWS,
            Self::Keccak { n } => (n * PERMS * 24).next_power_of_two(),
            Self::Range(b) => 1 << b,
            Self::XorTable => 256,
        }
    }

    pub fn name(&self) -> String {
        match self {
            Self::Sig { .. } => "sig".into(),
            Self::Ntt { .. } => "ntt".into(),
            Self::Ball { .. } => "ball".into(),
            Self::Xor { .. } => "xor".into(),
            Self::Keccak { .. } => "keccak".into(),
            Self::Range(b) => format!("range{b}"),
            Self::XorTable => "xortable".into(),
        }
    }
}

/// First and last message lanes that carry `w1`.
pub const W1_LANES: std::ops::Range<usize> = 8..104;

/// Message lanes of the second hash that do not come from `w1`: `mu`, padding.
pub fn fixed_lane(mu: &[u8; 64], lane: usize) -> u64 {
    match lane {
        0..8 => u64::from_le_bytes(mu[8 * lane..8 * lane + 8].try_into().unwrap()),
        104 => 0x1f,
        118 => 0x80 << 56,
        _ => 0,
    }
}

impl<F: Field> BaseAir<F> for QAir<F> {
    fn width(&self) -> usize {
        match self {
            Self::Sig { .. } => sig::WIDTH,
            Self::Ntt { .. } => nt::WIDTH,
            Self::Ball { .. } => ball::WIDTH,
            Self::Xor { .. } => xr::WIDTH,
            Self::Keccak { .. } => NUM_KECCAK_COLS,
            Self::Range(_) | Self::XorTable => 1,
        }
    }

    fn preprocessed_width(&self) -> usize {
        match self {
            Self::Sig { .. } => sig::pre::WIDTH,
            Self::Ntt { .. } => nt::pre::WIDTH,
            Self::Ball { .. } => ball::pre::WIDTH,
            Self::Xor { .. } => xr::pre::WIDTH,
            Self::Keccak { .. } => kk::pre::WIDTH,
            Self::Range(_) => 1,
            Self::XorTable => 3,
        }
    }

    fn preprocessed_next_row_columns(&self) -> Vec<usize> {
        vec![]
    }

    fn main_next_row_columns(&self) -> Vec<usize> {
        match self {
            Self::Sig { .. } | Self::Ball { .. } | Self::Keccak { .. } => {
                (0..BaseAir::<F>::width(self)).collect()
            }
            _ => vec![],
        }
    }

    fn num_periodic_columns(&self) -> usize {
        match self {
            Self::Sig { periodic, .. } | Self::Xor { periodic, .. } => periodic.len(),
            _ => 0,
        }
    }

    fn periodic_columns(&self) -> Cow<'_, [Vec<F>]> {
        match self {
            Self::Sig { periodic, .. } | Self::Xor { periodic, .. } => Cow::Borrowed(periodic),
            _ => Cow::Borrowed(&[]),
        }
    }

    fn num_public_values(&self) -> usize {
        match self {
            // Digest of every statement: binds the periodic columns to the transcript.
            Self::Sig { .. } => DIGEST_LEN,
            _ => 0,
        }
    }

    fn preprocessed_trace(&self) -> Option<RowMajorMatrix<F>> {
        let w = BaseAir::<F>::preprocessed_width(self);
        let mut v = F::zero_vec(w * self.height());
        let f = F::from_u64;
        match self {
            Self::Sig { .. } => {
                use sig::pre::*;
                for (r, row) in v.chunks_exact_mut(w).enumerate() {
                    let (s, j) = (r / 256, r % 256);
                    row[FIRST] = F::from_bool(j == 0);
                    row[LAST] = F::from_bool(j == 255);
                    row[NTT] = f(ntt_addr(s, 0, 0, j));
                    row[W1] = f((s * K * 256 + j) as u64);
                    row[MEM] = f((s * 256 + j) as u64);
                }
            }
            Self::Ntt { n } => {
                use nt::pre::*;
                let z = mldsa::zetas();
                for (r, row) in v.chunks_exact_mut(w).take(n * POLYS * NTT_ROWS).enumerate() {
                    let p = r / NTT_ROWS;
                    let bf = r % NTT_ROWS * BF;
                    let layer = bf / 128;
                    let len = 128 >> layer;
                    row[ACT] = F::ONE;
                    row[LEN] = f(len as u64);
                    for i in 0..BF {
                        let q = bf % 128 + i;
                        let (block, off) = (q / len, q % len);
                        row[ADDR + i] = f(ntt_addr(0, p, layer, 2 * len * block + off));
                        row[TW + i] = f(z[(1 << layer) + block]);
                    }
                }
            }
            Self::Ball { .. } => {
                use ball::pre::*;
                for (r, row) in v.chunks_exact_mut(w).enumerate() {
                    let (s, j) = (r / BALL_ROWS, r % BALL_ROWS);
                    row[FIRST] = F::from_bool(j == 0);
                    row[LAST] = F::from_bool(j == BALL_ROWS - 1);
                    row[SEL + j % 8] = F::ONE;
                    row[LANE] = f(out_addr(s, 0, 1 + j / 8));
                    row[LANE0] = f(out_addr(s, 0, 0));
                    if j < 64 {
                        row[POW] = f(1 << (j % 16));
                        row[LIMB_FIRST] = F::from_bool(j % 16 == 0);
                        if j % 16 == 15 {
                            row[LSEL + j / 16] = F::ONE;
                        }
                    }
                    row[SEND] = F::from_bool(j < mldsa::TAU);
                    row[SIGN] = f((s * 64 + j) as u64);
                    row[SIGN_BASE] = f((s * 64) as u64);
                    row[MEM_BASE] = f((s * 256) as u64);
                }
            }
            Self::Xor { .. } => {
                use xr::pre::*;
                for (r, row) in v.chunks_exact_mut(w).enumerate() {
                    let (s, j) = (r / XOR_ROWS, r % XOR_ROWS);
                    if j >= (PERMS - 1) * RATE_LANES {
                        continue;
                    }
                    let (p, lane) = (j / RATE_LANES + 1, j % RATE_LANES);
                    row[ACT] = F::ONE;
                    row[OUT_ADDR] = f(in_addr(s, p, lane));
                    if p > 1 {
                        row[HAS_PREV] = F::ONE;
                        row[PREV_ADDR] = f(out_addr(s, p - 1, lane));
                    }
                    if W1_LANES.contains(&j) {
                        row[IS_W1] = F::ONE;
                        row[W1_BASE] = f((s * K * 256 + (j - W1_LANES.start) * 16) as u64);
                    }
                }
            }
            Self::Keccak { n } => {
                use kk::pre::*;
                for g in 0..n * PERMS {
                    let row = &mut v[(g * 24 + 23) * w..][..w];
                    let (s, p) = (g / PERMS, g % PERMS);
                    row[ACT] = F::ONE;
                    row[OUT_BASE] = f(out_addr(s, p, 0));
                    row[OUT_RATE] = F::from_bool(p < PERMS - 1);
                    row[OUT_CAP] = F::from_bool((1..PERMS - 1).contains(&p));
                    // The final digest feeds back as the input of the first hash.
                    row[IN_BASE] =
                        f(if p == 0 { out_addr(s, PERMS - 1, 0) } else { in_addr(s, p, 0) });
                    row[IN_RATE] = F::from_bool(p > 0);
                    row[IN_CAP] = F::from_bool(p > 1);
                    row[P0] = F::from_bool(p == 0);
                    row[FRESH] = F::from_bool(p < 2);
                }
            }
            Self::Range(_) => {
                for (r, c) in v.iter_mut().enumerate() {
                    *c = f(r as u64);
                }
            }
            Self::XorTable => {
                for (r, row) in v.chunks_exact_mut(3).enumerate() {
                    row[0] = f(r as u64 >> 4);
                    row[1] = f(r as u64 & 15);
                    row[2] = f((r as u64 >> 4) ^ (r as u64 & 15));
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
            Self::Ball { .. } => eval_ball(b),
            Self::Xor { .. } => eval_xor(b),
            Self::Keccak { .. } => eval_keccak(b),
            Self::Range(bits) => {
                let m: AB::Expr = b.main().current_slice()[0].into();
                let v: AB::Expr = b.preprocessed().current_slice()[0].into();
                b.push_interaction(range_bus(*bits), [v], Count::provided(-m));
            }
            Self::XorTable => {
                let m: AB::Expr = b.main().current_slice()[0].into();
                let p = pre::<AB>(b);
                b.push_interaction("xor", p, Count::provided(-m));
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
    let two16 = k::<AB>(1 << 16);
    let ntt_in = |poly: usize| p[pre::NTT].clone() + k::<AB>(4096 * poly as u64);
    let ntt_out = |poly: usize| p[pre::NTT].clone() + k::<AB>(4096 * poly as u64 + 2048);

    // |z| <= gamma1 - beta - 1, stored as z + bound.
    for i in 0..L {
        let v = &c[Z + i * ZW..][..ZW];
        for x in v[1..5].iter().chain(&v[6..10]) {
            b.assert_bool(x.clone());
        }
        range(b, 16, v[0].clone(), one.clone());
        range(b, 16, v[5].clone(), one.clone());
        let z = v[0].clone() + two16.clone() * compose::<AB>(&v[1..5], 1);
        let slack = (1 << 20) - 1 - 2 * Z_BOUND as u64;
        b.assert_eq(
            z.clone() + k::<AB>(slack),
            v[5].clone() + two16.clone() * compose::<AB>(&v[6..10], 1),
        );
        let val = z + k::<AB>(Q - Z_BOUND as u64);
        send(b, "ntt", vec![ntt_in(i), val], one.clone());
        recv(b, "ntt", vec![ntt_out(i), c[ZH + i].clone()], one.clone());
    }

    // Final contents of the challenge polynomial.
    let mem = p[pre::MEM].clone();
    let zero = AB::Expr::ZERO;
    send(b, "mem", vec![mem.clone(), zero.clone(), zero], one.clone());
    recv(b, "mem", vec![mem, c[C].clone(), c[C_TS].clone()], one.clone());
    send(b, "ntt", vec![ntt_in(L), c[C].clone() + k::<AB>(Q)], one.clone());
    recv(b, "ntt", vec![ntt_out(L), c[CH].clone()], one.clone());

    let mut hsum = AB::Expr::ZERO;
    let mut hsum_next = AB::Expr::ZERO;
    for i in 0..K {
        let v = &c[W + i * WW..][..WW];
        for x in v[W_SB..W_CLO]
            .iter()
            .chain(&v[W_CB..W_E1])
            .chain([&v[W_H]])
            .chain(&v[W_O..])
        {
            b.assert_bool(x.clone());
        }
        // w = r1 * alpha + r0 with r0 = s + 1 (pos) or r0 = -s.
        let s = v[W_SLO].clone() + two16.clone() * compose::<AB>(&v[W_SB..W_CLO], 1);
        let pos = v[W_POS].clone();
        let e = v[W_E].clone();
        let r = &v[W_R..W_E1];
        let not = |x: &AB::Expr| AB::Expr::ONE - x.clone();
        b.assert_eq(v[W_E1].clone(), not(&r[0]) * not(&r[1]));
        b.assert_eq(e.clone(), v[W_E1].clone() * not(&r[2]) * not(&r[3]));
        range(b, 16, v[W_SLO].clone(), one.clone());
        range(b, 16, v[W_CLO].clone(), one.clone());
        // s <= gamma2 - 1, or s <= gamma2 when r1 = 0 and r0 <= 0.
        b.assert_eq(
            s.clone() + k::<AB>(256) - e * not(&pos),
            v[W_CLO].clone() + two16.clone() * compose::<AB>(&v[W_CB..W_POS], 1),
        );
        let r1 = compose::<AB>(r, 1);
        let w = r1.clone() * k::<AB>(ALPHA as u64) + pos.clone() * (s.double() + one.clone()) - s;
        send(b, "ntt", vec![ntt_in(L + 1 + i), w + k::<AB>(Q)], one.clone());
        recv(b, "ntt", vec![ntt_out(L + 1 + i), c[WH + i].clone()], one.clone());
        // UseHint.
        b.assert_eq(v[W_HD].clone(), v[W_H].clone() * (pos.double() - one.clone()));
        let o = compose::<AB>(&v[W_O..W_O + 4], 1);
        let x = r1 + v[W_HD].clone() - o.clone();
        b.assert_zero(x.clone() * (x.clone() - k::<AB>(16)) * (x + k::<AB>(16)));
        send(b, "w1", vec![p[pre::W1].clone() + k::<AB>(256 * i as u64), o], one.clone());
        hsum += v[W_H].clone();
        hsum_next += n[W + i * WW + W_H].clone();

        // Pointwise product in the transform domain.
        let mut acc = -(c[CH].clone() * per[K * L + i].clone()) - c[WH + i].clone();
        for l in 0..L {
            acc += per[i * L + l].clone() * c[ZH + l].clone();
        }
        let (lo, hi) = (c[KAP + 2 * i].clone(), c[KAP + 2 * i + 1].clone());
        range(b, 16, lo.clone(), one.clone());
        range(b, 16, hi.clone(), one.clone());
        b.assert_eq(acc, (lo + two16.clone() * hi - k::<AB>(KAPPA_OFF)) * k::<AB>(Q));
    }

    // At most OMEGA hints.
    b.when(p[pre::FIRST].clone()).assert_eq(c[HC].clone(), hsum);
    b.when(one - p[pre::LAST].clone())
        .assert_eq(n[HC].clone(), c[HC].clone() + hsum_next);
    range(b, 8, k::<AB>(OMEGA as u64) - c[HC].clone(), p[pre::LAST].clone());
}

fn eval_ntt<AB: InteractionBuilder>(b: &mut AB) {
    use nt::*;
    let (c, p) = (cur(b), pre(b));
    let act = p[pre::ACT].clone();
    for i in 0..BF {
        let v = &c[i * BW..][..BW];
        let addr = p[pre::ADDR + i].clone();
        let addr2 = addr.clone() + p[pre::LEN].clone();
        let t = v[2].clone() + k::<AB>(4096) * v[3].clone();
        let q = v[4].clone() + k::<AB>(4096) * v[5].clone();
        range(b, 12, v[2].clone(), act.clone());
        range(b, 12, v[3].clone(), act.clone());
        range(b, 12, v[4].clone(), act.clone());
        range(b, 16, v[5].clone(), act.clone());
        b.assert_eq(p[pre::TW + i].clone() * v[1].clone(), q * k::<AB>(Q) + t.clone());
        recv(b, "ntt", vec![addr.clone(), v[0].clone()], act.clone());
        recv(b, "ntt", vec![addr2.clone(), v[1].clone()], act.clone());
        let next = k::<AB>(256);
        send(b, "ntt", vec![addr + next.clone(), v[0].clone() + t.clone()], act.clone());
        send(b, "ntt", vec![addr2 + next, v[0].clone() - t + k::<AB>(3 * Q)], act.clone());
    }
}

fn eval_ball<AB: InteractionBuilder>(b: &mut AB) {
    use ball::*;
    let (c, n, p) = (cur(b), nxt(b), pre(b));
    let one = AB::Expr::ONE;
    let start = k::<AB>((mldsa::N - mldsa::TAU) as u64);
    let end = k::<AB>(mldsa::N as u64);

    // Bytes 8..136 of the squeezed block, eight to a lane.
    let mut byte = AB::Expr::ZERO;
    for t in 0..8 {
        byte += p[pre::SEL + t].clone() * c[B + t].clone();
        b.when(one.clone() - p[pre::SEL + 7].clone())
            .assert_eq(n[B + t].clone(), c[B + t].clone());
    }
    b.assert_eq(c[BYTE].clone(), byte);
    range(b, 8, c[BYTE].clone(), one.clone());
    let mut lane = vec![p[pre::LANE].clone()];
    for t in 0..4 {
        lane.push(c[B + 2 * t].clone() + k::<AB>(256) * c[B + 2 * t + 1].clone());
    }
    recv(b, "lane", lane, p[pre::SEL].clone());

    // Rejection sampling: accept a byte that is at most the current index.
    let (i, a, d) = (c[I].clone(), c[A].clone(), c[D].clone());
    let j = c[BYTE].clone();
    b.assert_bool(a.clone());
    b.assert_bool(d.clone());
    b.assert_zero(a.clone() * (one.clone() - d.clone()));
    b.assert_zero((one.clone() - d.clone()) * (i.clone() - end.clone()));
    b.when(p[pre::FIRST].clone()).assert_eq(i.clone(), start.clone());
    b.when(one.clone() - p[pre::LAST].clone()).assert_eq(n[I].clone(), i.clone() + a.clone());
    b.when(p[pre::LAST].clone()).assert_eq(i.clone() + a.clone(), end);
    let gap = a.clone() * (i.clone() - j.clone())
        + (d - a.clone()) * (j.clone() - i.clone() - one.clone());
    range(b, 8, gap, one.clone());

    // Step number T = i - (N - TAU) + 1: c[i] = c[j], c[j] = +-1.
    let (eq, s, v, ts) = (c[EQ].clone(), c[S].clone(), c[V].clone(), c[TS].clone());
    b.assert_bool(eq.clone());
    b.assert_zero(eq.clone() * (one.clone() - a.clone()));
    b.assert_zero(eq.clone() * (j.clone() - i.clone()));
    let step = i.clone() - start;
    let now = step.clone() + one.clone();
    let sv = one.clone() - s.double();
    let base = p[pre::MEM_BASE].clone();
    let other = a.clone() - eq.clone();
    recv(b, "mem", vec![base.clone() + j.clone(), v.clone(), ts.clone()], other.clone());
    range(b, 8, other.clone() * (step.clone() - ts), other.clone());
    recv(b, "mem", vec![base.clone() + i.clone(), AB::Expr::ZERO, AB::Expr::ZERO], a.clone());
    let fresh = v.clone() + eq * (sv.clone() - v);
    send(b, "mem", vec![base.clone() + i, fresh, now.clone()], a.clone());
    send(b, "mem", vec![base + j, sv, now], other);
    recv(b, "sign", vec![p[pre::SIGN_BASE].clone() + step, s], a);

    // Sign bits: decomposition of the first squeezed lane.
    let bit = c[SB].clone();
    b.assert_bool(bit.clone());
    let mut lane0 = vec![p[pre::LANE0].clone()];
    for t in 0..4 {
        lane0.push(c[SL + t].clone());
        b.when(one.clone() - p[pre::LAST].clone())
            .assert_eq(n[SL + t].clone(), c[SL + t].clone());
        b.when(p[pre::LSEL + t].clone()).assert_eq(c[ACC].clone(), c[SL + t].clone());
    }
    recv(b, "lane", lane0, p[pre::FIRST].clone());
    b.when(p[pre::LIMB_FIRST].clone()).assert_eq(c[ACC].clone(), bit.clone());
    // Next row adds its bit times its weight; the weight doubles inside a limb.
    let done: AB::Expr = (0..4).map(|t| p[pre::LSEL + t].clone()).sum();
    let pw = p[pre::POW].clone();
    b.assert_zero(
        (pw.clone() - done * k::<AB>(1 << 15))
            * (n[ACC].clone() - c[ACC].clone() - pw.double() * n[SB].clone()),
    );
    send(b, "sign", vec![p[pre::SIGN].clone(), bit], p[pre::SEND].clone());
}

fn eval_xor<AB: InteractionBuilder>(b: &mut AB) {
    use xr::*;
    let (c, p) = (cur(b), pre(b));
    let fixed: Vec<AB::Expr> = b.periodic_values().iter().map(|&x| x.into()).collect();
    let act = p[pre::ACT].clone();
    let has_prev = p[pre::HAS_PREV].clone();
    let is_w1 = p[pre::IS_W1].clone();
    for t in 0..16 {
        let (x, m, o) = (c[PREV + t].clone(), c[MSG + t].clone(), c[OUT + t].clone());
        b.assert_zero((act.clone() - has_prev.clone()) * x.clone());
        recv(b, "w1", vec![p[pre::W1_BASE].clone() + k::<AB>(t as u64), m.clone()], is_w1.clone());
        send(b, "xor", vec![x, m, o], act.clone());
    }
    let lane = |at: usize| -> Vec<AB::Expr> {
        (0..4).map(|l| compose::<AB>(&c[at + 4 * l..at + 4 * l + 4], 4)).collect()
    };
    for (m, f) in lane(MSG).into_iter().zip(fixed) {
        b.assert_zero((act.clone() - is_w1.clone()) * (m - f));
    }
    let mut v = vec![p[pre::PREV_ADDR].clone()];
    v.extend(lane(PREV));
    recv(b, "lane", v, has_prev);
    let mut v = vec![p[pre::OUT_ADDR].clone()];
    v.extend(lane(OUT));
    send(b, "lane", v, act);
}

fn eval_keccak<AB: InteractionBuilder>(b: &mut AB) {
    use kk::pre::*;
    KeccakAir {}.eval(b);
    let p = pre(b);
    let (outs, ins) = {
        let m = b.main();
        let c: &KeccakCols<AB::Var> = m.current_slice().borrow();
        let o: Vec<[AB::Expr; 4]> = (0..25)
            .map(|l| core::array::from_fn(|t| c.a_prime_prime_prime(l / 5, l % 5, t).into()))
            .collect();
        let i: Vec<[AB::Expr; 4]> = (0..25)
            .map(|l| core::array::from_fn(|t| c.preimage[l / 5][l % 5][t].into()))
            .collect();
        (o, i)
    };
    let digest_lanes = mldsa::CTILDE / 8;
    for l in 0..25 {
        let at = |base: usize| p[base].clone() + k::<AB>(l as u64);
        let (mo, mi) = if l < digest_lanes {
            (ACT, ACT)
        } else if l < RATE_LANES {
            (OUT_RATE, IN_RATE)
        } else {
            (OUT_CAP, IN_CAP)
        };
        let mut v = vec![at(OUT_BASE)];
        v.extend(outs[l].iter().cloned());
        send(b, "lane", v, p[mo].clone());
        // Capacity lanes continue from the previous permutation's output.
        let addr =
            if l < RATE_LANES { at(IN_BASE) } else { at(OUT_BASE) - k::<AB>(64) };
        let mut v = vec![addr];
        v.extend(ins[l].iter().cloned());
        recv(b, "lane", v, p[mi].clone());
        // Constant parts of the inputs.
        for t in 0..4 {
            let x = ins[l][t].clone();
            if l >= RATE_LANES {
                b.assert_zero(p[FRESH].clone() * x);
            } else if l >= digest_lanes {
                let pad = match (l, t) {
                    (6, 0) => 0x1f,
                    (16, 3) => 0x8000,
                    _ => 0,
                };
                b.assert_zero(p[P0].clone() * (x - k::<AB>(pad)));
            }
        }
    }
}

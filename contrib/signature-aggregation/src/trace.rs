//! Witness generation. Never panics on an invalid signature: it fills in the
//! best attempt, so tests can check that the verifier is what rejects it.

use p3_field::PrimeCharacteristicRing;
use p3_goldilocks::Goldilocks as F;
use p3_keccak_air::generate_trace_rows;
use p3_matrix::dense::RowMajorMatrix;

use crate::airs::*;
use crate::mldsa::*;

struct Counts {
    r8: Vec<u64>,
    r12: Vec<u64>,
    r16: Vec<u64>,
    xor: Vec<u64>,
}

fn bump(t: &mut [u64], v: i64) {
    if let Some(c) = usize::try_from(v).ok().and_then(|i| t.get_mut(i)) {
        *c += 1;
    }
}

fn u(x: i64) -> F {
    if x < 0 { -F::from_u64(-x as u64) } else { F::from_u64(x as u64) }
}

fn keccak(mut s: [u64; 25]) -> [u64; 25] {
    use p3_symmetric::Permutation;
    p3_keccak::KeccakF.permute_mut(&mut s);
    s
}

/// Bits of `v` starting at `at`.
fn put_bits(row: &mut [F], v: i64, at: u32) {
    for (i, c) in row.iter_mut().enumerate() {
        *c = F::from_u64((v >> (at + i as u32)) as u64 & 1);
    }
}

pub fn generate(sts: &[Statement], wits: &[Witness]) -> Vec<RowMajorMatrix<F>> {
    let n = sts.len();
    assert_eq!(n, wits.len());
    let zt = zetas();
    let mut ct = Counts {
        r8: vec![0; 256],
        r12: vec![0; 4096],
        r16: vec![0; 65536],
        xor: vec![0; 256],
    };
    let ntt_h = (n * POLYS * NTT_ROWS).next_power_of_two();
    let mut sigt = F::zero_vec(n * 256 * sig::WIDTH);
    let mut nttt = F::zero_vec(ntt_h * nt::WIDTH);
    let mut ballt = F::zero_vec(n * BALL_ROWS * ball::WIDTH);
    let mut xort = F::zero_vec(n * XOR_ROWS * xr::WIDTH);
    let mut perms = Vec::with_capacity(n * PERMS);

    for (s, (st, w)) in sts.iter().zip(wits).enumerate() {
        // First hash and the shuffle.
        let mut p0 = [0u64; 25];
        for (l, b) in w.c_tilde.chunks_exact(8).enumerate() {
            p0[l] = u64::from_le_bytes(b.try_into().unwrap());
        }
        p0[6] = 0x1f;
        p0[16] = 0x80 << 56;
        perms.push(p0);
        let o0 = keccak(p0);
        let (c, c_ts) =
            fill_ball(&mut ballt[s * BALL_ROWS * ball::WIDTH..][..BALL_ROWS * ball::WIDTH], &o0, &mut ct);

        let wv = compute_w(st, w, &c);

        // Transform inputs, as the constraint system represents them.
        let mut inputs: Vec<Poly> = Vec::with_capacity(POLYS);
        for p in &w.z {
            inputs.push(p.map(|x| (x + Q as i64) as u64));
        }
        inputs.push(c.map(|x| (x + Q as i64) as u64));
        for p in &wv {
            inputs.push(p.map(|x| {
                let (r1, r0) = decompose(x);
                (r1 * ALPHA + r0 + Q as i64) as u64
            }));
        }
        let mut outs = Vec::with_capacity(POLYS);
        for (pi, p) in inputs.iter().enumerate() {
            let at = (s * POLYS + pi) * NTT_ROWS * nt::WIDTH;
            outs.push(fill_ntt(&mut nttt[at..][..NTT_ROWS * nt::WIDTH], p, &zt, &mut ct));
        }

        let mut w1 = [[0u8; N]; K];
        let mut hc = 0u64;
        for j in 0..N {
            use sig::*;
            let row = &mut sigt[(s * 256 + j) * WIDTH..][..WIDTH];
            for i in 0..L {
                let v = &mut row[Z + i * ZW..][..ZW];
                let z = w.z[i][j] + Z_BOUND;
                let z2 = z + (1 << 20) - 1 - 2 * Z_BOUND;
                v[0] = u(z & 0xffff);
                put_bits(&mut v[1..5], z, 16);
                v[5] = u(z2 & 0xffff);
                put_bits(&mut v[6..10], z2, 16);
                bump(&mut ct.r16, z & 0xffff);
                bump(&mut ct.r16, z2 & 0xffff);
                row[ZH + i] = F::from_u64(outs[i][j]);
            }
            row[C] = u(c[j]);
            row[C_TS] = F::from_u64(c_ts[j]);
            row[CH] = F::from_u64(outs[L][j]);
            for i in 0..K {
                let v = &mut row[W + i * WW..][..WW];
                let (r1, r0) = decompose(wv[i][j]);
                let pos = (r0 > 0) as i64;
                let sv = if pos == 1 { r0 - 1 } else { -r0 };
                let e = (r1 == 0) as i64;
                let chk = sv + 256 - e * (1 - pos);
                let h = w.h[i][j] as i64;
                let o = use_hint(w.h[i][j], wv[i][j]);
                w1[i][j] = o as u8;
                hc += h as u64;
                v[W_SLO] = u(sv & 0xffff);
                put_bits(&mut v[W_SB..W_SB + 2], sv, 16);
                v[W_CLO] = u(chk & 0xffff);
                put_bits(&mut v[W_CB..W_CB + 2], chk, 16);
                bump(&mut ct.r16, sv & 0xffff);
                bump(&mut ct.r16, chk & 0xffff);
                v[W_POS] = u(pos);
                put_bits(&mut v[W_R..W_R + 4], r1, 0);
                v[W_E1] = u((r1 & 3 == 0) as i64);
                v[W_E] = u(e);
                v[W_H] = u(h);
                v[W_HD] = u(h * (2 * pos - 1));
                put_bits(&mut v[W_O..W_O + 4], o, 0);
                row[WH + i] = F::from_u64(outs[L + 1 + i][j]);

                let mut acc = -((outs[L][j] * st.t_hat[i][j]) as i64) - outs[L + 1 + i][j] as i64;
                for l in 0..L {
                    acc += (st.a_hat[i][l][j] * outs[l][j]) as i64;
                }
                let kap = acc.div_euclid(Q as i64) + KAPPA_OFF as i64;
                row[KAP + 2 * i] = u(kap & 0xffff);
                row[KAP + 2 * i + 1] = u(kap >> 16);
                bump(&mut ct.r16, kap & 0xffff);
                bump(&mut ct.r16, kap >> 16);
            }
            row[HC] = F::from_u64(hc);
        }
        bump(&mut ct.r8, OMEGA as i64 - hc as i64);

        // Second hash.
        let enc = encode_w1(&w1);
        let mut state = [0u64; 25];
        for p in 1..PERMS {
            let prev = state;
            for lane in 0..RATE_LANES {
                let m = (p - 1) * RATE_LANES + lane;
                let msg = if W1_LANES.contains(&m) {
                    let at = (m - W1_LANES.start) * 8;
                    u64::from_le_bytes(enc[at..at + 8].try_into().unwrap())
                } else {
                    fixed_lane(&st.mu, m)
                };
                let row = &mut xort[(s * XOR_ROWS + m) * xr::WIDTH..][..xr::WIDTH];
                for t in 0..16 {
                    let (a, b) = ((prev[lane] >> (4 * t)) & 15, (msg >> (4 * t)) & 15);
                    row[xr::PREV + t] = F::from_u64(a);
                    row[xr::MSG + t] = F::from_u64(b);
                    row[xr::OUT + t] = F::from_u64(a ^ b);
                    ct.xor[(a * 16 + b) as usize] += 1;
                }
                state[lane] ^= msg;
            }
            perms.push(state);
            state = keccak(state);
        }
    }

    let col = |v: &[u64]| RowMajorMatrix::new(v.iter().map(|&x| F::from_u64(x)).collect(), 1);
    vec![
        RowMajorMatrix::new(sigt, sig::WIDTH),
        RowMajorMatrix::new(nttt, nt::WIDTH),
        RowMajorMatrix::new(ballt, ball::WIDTH),
        RowMajorMatrix::new(xort, xr::WIDTH),
        generate_trace_rows(perms, 0),
        col(&ct.r8),
        col(&ct.r12),
        col(&ct.r16),
        col(&ct.xor),
    ]
}

/// Fills one transform and returns its (unreduced) outputs.
fn fill_ntt(t: &mut [F], input: &Poly, zt: &Poly, ct: &mut Counts) -> Poly {
    let mut a = *input;
    for layer in 0..8 {
        let len = 128 >> layer;
        for q in 0..128 {
            let (block, off) = (q / len, q % len);
            let (x, y) = (2 * len * block + off, 2 * len * block + off + len);
            let prod = zt[(1 << layer) + block] as u128 * a[y] as u128;
            let (r, k) = ((prod % Q as u128) as u64, (prod / Q as u128) as u64);
            let at = (layer * 128 + q) * nt::BW;
            t[at] = F::from_u64(a[x]);
            t[at + 1] = F::from_u64(a[y]);
            t[at + 2] = F::from_u64(r & 0xfff);
            t[at + 3] = F::from_u64(r >> 12);
            t[at + 4] = F::from_u64(k & 0xfff);
            t[at + 5] = F::from_u64(k >> 12);
            bump(&mut ct.r12, (r & 0xfff) as i64);
            bump(&mut ct.r12, (r >> 12) as i64);
            bump(&mut ct.r12, (k & 0xfff) as i64);
            bump(&mut ct.r16, (k >> 12) as i64);
            let u = a[x];
            a[x] = u + r;
            a[y] = u + 3 * Q - r;
        }
    }
    a
}

/// Fills the sampling table and returns the challenge and last write times.
fn fill_ball(t: &mut [F], out: &[u64; 25], ct: &mut Counts) -> ([i64; N], [u64; N]) {
    use ball::*;
    let mut c = [0i64; N];
    let mut ts = [0u64; N];
    let mut i = N - TAU;
    let mut acc = 0u64;
    for r in 0..BALL_ROWS {
        let row = &mut t[r * WIDTH..][..WIDTH];
        let lane = out[1 + r / 8].to_le_bytes();
        for (b, x) in lane.iter().enumerate() {
            row[B + b] = F::from_u8(*x);
        }
        let byte = lane[r % 8];
        let j = byte as usize;
        row[BYTE] = F::from_u8(byte);
        row[I] = F::from_usize(i);
        bump(&mut ct.r8, byte as i64);
        let (mut gap, mut a) = (0i64, false);
        if i < N {
            row[D] = F::ONE;
            a = j <= i;
            gap = if a { (i - j) as i64 } else { (j - i - 1) as i64 };
        }
        bump(&mut ct.r8, gap);
        if a {
            let step = i + TAU - N;
            let s = (out[0] >> step) & 1;
            row[A] = F::ONE;
            row[S] = F::from_u64(s);
            let now = step as u64 + 1;
            if i == j {
                row[EQ] = F::ONE;
            } else {
                row[V] = u(c[j]);
                row[TS] = F::from_u64(ts[j]);
                bump(&mut ct.r8, step as i64 - ts[j] as i64);
            }
            c[i] = c[j];
            c[j] = 1 - 2 * s as i64;
            ts[i] = now;
            ts[j] = now;
            i += 1;
        }
        if r < 64 {
            let bit = (out[0] >> r) & 1;
            row[SB] = F::from_u64(bit);
            acc = if r % 16 == 0 { bit } else { acc + (bit << (r % 16)) };
            row[ACC] = F::from_u64(acc);
        }
        for l in 0..4 {
            row[SL + l] = F::from_u64((out[0] >> (16 * l)) & 0xffff);
        }
    }
    (c, ts)
}

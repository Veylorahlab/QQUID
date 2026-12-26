//! Witness generation. Never panics on an invalid signature: it fills in the
//! best attempt, so tests can check that the verifier is what rejects it.

use p3_field::PrimeCharacteristicRing;
use p3_goldilocks::Goldilocks as F;
use p3_matrix::dense::RowMajorMatrix;

use crate::airs::*;
use crate::mldsa::*;

struct Counts {
    r12: Vec<u64>,
    r16: Vec<u64>,
}

fn bump(t: &mut [u64], v: i64) {
    if let Some(c) = usize::try_from(v).ok().and_then(|i| t.get_mut(i)) {
        *c += 1;
    }
}

fn u(x: i64) -> F {
    if x < 0 { -F::from_u64(-x as u64) } else { F::from_u64(x as u64) }
}

/// Bits of `v` starting at `at`.
fn put_bits(row: &mut [F], v: i64, at: u32) {
    for (i, c) in row.iter_mut().enumerate() {
        *c = F::from_u64((v >> (at + i as u32)) as u64 & 1);
    }
}

/// Traces in the order of `QAir::all`.
pub fn generate(claims: &[Claim], wits: &[Witness]) -> Vec<RowMajorMatrix<F>> {
    assert_eq!(claims.len(), wits.len());
    let mut ct = Counts {
        r12: vec![0; 4096],
        r16: vec![0; 65536],
    };
    let mut out = Vec::new();
    for s in SCHEMES {
        let (cl, ws): (Vec<&Claim>, Vec<&Witness>) =
            claims.iter().zip(wits).filter(|(c, _)| c.st.s == s).unzip();
        if !cl.is_empty() {
            let (a, b) = generate_scheme(&s, &cl, &ws, &mut ct);
            out.push(a);
            out.push(b);
        }
    }
    let col = |v: &[u64]| RowMajorMatrix::new(v.iter().map(|&x| F::from_u64(x)).collect(), 1);
    out.push(col(&ct.r12));
    out.push(col(&ct.r16));
    out
}

fn generate_scheme(
    sc: &Scheme,
    claims: &[&Claim],
    wits: &[&Witness],
    ct: &mut Counts,
) -> (RowMajorMatrix<F>, RowMajorMatrix<F>) {
    let n = claims.len();
    let zt = zetas();
    let lay = SigLayout::new(sc);
    let width = lay.width();
    let polys = polys(sc);
    let zb = sc.z_bound();
    let ntt_h = (n * polys * NTT_ROWS).next_power_of_two();
    let mut sigt = F::zero_vec((n * 256).next_power_of_two() * width);
    let mut nttt = F::zero_vec(ntt_h * nt::WIDTH);

    for (s, (cl, w)) in claims.iter().zip(wits).enumerate() {
        let wv = compute_w(&cl.st, w, &cl.c);

        // Transform inputs, as the constraint system represents them.
        let mut inputs: Vec<Poly> = Vec::with_capacity(polys);
        for p in &w.z {
            inputs.push(p.map(|x| (x + Q as i64) as u64));
        }
        for p in &wv {
            inputs.push(p.map(|x| {
                let (r1, r0) = decompose(x);
                (r1 * ALPHA + r0 + Q as i64) as u64
            }));
        }
        let mut outs = Vec::with_capacity(polys);
        for (pi, p) in inputs.iter().enumerate() {
            let at = (s * polys + pi) * NTT_ROWS * nt::WIDTH;
            outs.push(fill_ntt(&mut nttt[at..][..NTT_ROWS * nt::WIDTH], p, &zt, ct));
        }

        let mut hc = 0u64;
        for j in 0..N {
            let row = &mut sigt[(s * 256 + j) * width..][..width];
            for i in 0..sc.l {
                let v = &mut row[lay.z(i)..][..ZW];
                let z = w.z[i][j] + zb;
                let z2 = z + (1 << 20) - 1 - 2 * zb;
                v[0] = u(z & 0xffff);
                put_bits(&mut v[1..5], z, 16);
                v[5] = u(z2 & 0xffff);
                put_bits(&mut v[6..10], z2, 16);
                bump(&mut ct.r16, z & 0xffff);
                bump(&mut ct.r16, z2 & 0xffff);
                row[lay.zh(i)] = F::from_u64(outs[i][j]);
            }
            for i in 0..sc.k {
                let v = &mut row[lay.w(i)..][..WW];
                let (r1, r0) = decompose(wv[i][j]);
                let pos = (r0 > 0) as i64;
                let sv = if pos == 1 { r0 - 1 } else { -r0 };
                let e = (r1 == 0) as i64;
                let chk = sv + 256 - e * (1 - pos);
                let h = w.h[i][j] as i64;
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
                row[lay.wh(i)] = F::from_u64(outs[sc.l + i][j]);

                let mut acc = -(cl.u_hat[i][j] as i64) - outs[sc.l + i][j] as i64;
                for l in 0..sc.l {
                    acc += (cl.st.a_hat[i][l][j] * outs[l][j]) as i64;
                }
                let kap = acc.div_euclid(Q as i64) + KAPPA_OFF as i64;
                row[lay.kap(i)] = u(kap & 0xffff);
                row[lay.kap(i) + 1] = u(kap >> 16);
                bump(&mut ct.r16, kap & 0xffff);
                bump(&mut ct.r16, kap >> 16);
            }
            row[lay.hc()] = F::from_u64(hc);
        }
        bump(&mut ct.r12, sc.omega as i64 - hc as i64);
    }

    (RowMajorMatrix::new(sigt, width), RowMajorMatrix::new(nttt, nt::WIDTH))
}

/// Fills one transform and returns its (unreduced) outputs.
fn fill_ntt(t: &mut [F], input: &Poly, zt: &Poly, ct: &mut Counts) -> Poly {
    let mut a = *input;
    for pair in 0..4 {
        for g in 0..64 {
            let (at, step, tw) = group(pair, g);
            let row = &mut t[(pair * 64 + g) * nt::GW..][..nt::GW];
            for i in 0..4 {
                row[i] = F::from_u64(a[at + i * step]);
            }
            let pairs = [(0, 2, tw), (1, 3, tw), (0, 1, 2 * tw), (2, 3, 2 * tw + 1)];
            for (m, (x, y, tw)) in pairs.into_iter().enumerate() {
                let (x, y) = (at + x * step, at + y * step);
                let prod = zt[tw] * a[y];
                let (r, k) = (prod % Q, prod / Q);
                let cols = &mut row[4 + nt::MW * m..][..nt::MW];
                for (i, limb) in [r & 0xfff, r >> 12, k & 0xfff, k >> 12].into_iter().enumerate() {
                    cols[i] = F::from_u64(limb);
                    bump(if i < 3 { &mut ct.r12 } else { &mut ct.r16 }, limb as i64);
                }
                // The remainder is below Q: see `eval_ntt`.
                let zero = (r & 0xfff == 0) as i64;
                cols[nt::M_ZERO] = u(zero);
                bump(&mut ct.r12, 4096 * (1 - zero) - (r & 0xfff) as i64);
                bump(&mut ct.r12, T_HI_MAX as i64 - 1 + zero - (r >> 12) as i64);
                let u = a[x];
                a[x] = u + r;
                a[y] = u + 3 * Q - r;
            }
        }
    }
    a
}

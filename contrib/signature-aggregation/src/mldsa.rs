//! Plain (non-proving) ML-DSA arithmetic needed to build statements and
//! witnesses. Everything here follows FIPS 204; the verifier only relies on
//! `Statement::new`, the prover on the rest.

use sha3::digest::{ExtendableOutput, Update, XofReader};
use sha3::{Shake128, Shake256};

pub const Q: u64 = 8380417;
pub const N: usize = 256;
pub const D: u32 = 13;
/// Both parameter sets share `q`, `d`, `gamma1` and `gamma2`, so the range
/// and decomposition rules are the same; only the sizes and bounds differ.
pub const GAMMA1: i64 = 1 << 19;
pub const GAMMA2: i64 = (Q as i64 - 1) / 32;
pub const ALPHA: i64 = 2 * GAMMA2;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Scheme {
    pub name: &'static str,
    pub k: usize,
    pub l: usize,
    pub tau: usize,
    pub beta: i64,
    pub omega: usize,
    pub ctilde: usize,
}

pub const MLDSA65: Scheme =
    Scheme { name: "65", k: 6, l: 5, tau: 49, beta: 196, omega: 55, ctilde: 48 };
pub const MLDSA87: Scheme =
    Scheme { name: "87", k: 8, l: 7, tau: 60, beta: 120, omega: 75, ctilde: 64 };
pub const SCHEMES: [Scheme; 2] = [MLDSA65, MLDSA87];

impl Scheme {
    pub const fn pk_bytes(&self) -> usize {
        32 + 320 * self.k
    }
    pub const fn sig_bytes(&self) -> usize {
        self.ctilde + 640 * self.l + self.omega + self.k
    }
    pub const fn w1_bytes(&self) -> usize {
        self.k * N / 2
    }
    /// Largest allowed `|z|`.
    pub const fn z_bound(&self) -> i64 {
        GAMMA1 - self.beta - 1
    }
    pub fn from_pk_len(len: usize) -> Option<Self> {
        SCHEMES.into_iter().find(|s| s.pk_bytes() == len)
    }
}

pub type Poly = [u64; N];

pub fn shake256(parts: &[&[u8]], out: &mut [u8]) {
    let mut h = Shake256::default();
    for p in parts {
        h.update(p);
    }
    h.finalize_xof().read(out);
}

fn pow_mod(mut b: u64, mut e: u64) -> u64 {
    let mut r = 1;
    while e > 0 {
        if e & 1 == 1 {
            r = r * b % Q;
        }
        b = b * b % Q;
        e >>= 1;
    }
    r
}

/// Twiddles in the order used by the FIPS 204 forward transform.
pub fn zetas() -> Poly {
    core::array::from_fn(|i| pow_mod(1753, (i as u8).reverse_bits() as u64))
}

pub fn ntt(p: &Poly, z: &Poly) -> Poly {
    let mut a = *p;
    let mut k = 0;
    let mut len = 128;
    while len > 0 {
        let mut start = 0;
        while start < N {
            k += 1;
            for j in start..start + len {
                let t = z[k] * a[j + len] % Q;
                a[j + len] = (a[j] + Q - t) % Q;
                a[j] = (a[j] + t) % Q;
            }
            start += 2 * len;
        }
        len >>= 1;
    }
    a
}

pub fn inv_ntt(p: &Poly, z: &Poly) -> Poly {
    let mut a = *p;
    let mut k = 256;
    let mut len = 1;
    while len < N {
        let mut start = 0;
        while start < N {
            k -= 1;
            let zeta = Q - z[k];
            for j in start..start + len {
                let t = a[j];
                a[j] = (t + a[j + len]) % Q;
                a[j + len] = zeta * ((t + Q - a[j + len]) % Q) % Q;
            }
            start += 2 * len;
        }
        len <<= 1;
    }
    let f = pow_mod(256, Q - 2);
    a.map(|x| x * f % Q)
}

/// What the verifier knows about one signature: the public key and the message
/// representative `mu`, expanded into the values the constraints use.
#[derive(Clone)]
pub struct Statement {
    pub s: Scheme,
    /// `a_hat[row][col]` in transform order.
    pub a_hat: Vec<Vec<Poly>>,
    /// `NTT(t1 * 2^13)`.
    pub t_hat: Vec<Poly>,
    pub mu: [u8; 64],
    pub pk: Vec<u8>,
}

impl Statement {
    /// Statement for the pure ML-DSA variant with an empty context, which is
    /// what the wallet and script interpreter use.
    pub fn new(pk: &[u8], msg: &[u8]) -> Option<Self> {
        let s = Scheme::from_pk_len(pk.len())?;
        let mut tr = [0u8; 64];
        shake256(&[pk], &mut tr);
        let mut mu = [0u8; 64];
        shake256(&[&tr, &[0, 0], msg], &mut mu);
        let z = zetas();
        let mut a_hat = vec![vec![[0u64; N]; s.l]; s.k];
        for (r, row) in a_hat.iter_mut().enumerate() {
            for (c, p) in row.iter_mut().enumerate() {
                let mut h = Shake128::default();
                h.update(&pk[..32]);
                h.update(&[c as u8, r as u8]);
                let mut rd = h.finalize_xof();
                let mut i = 0;
                let mut buf = [0u8; 168];
                while i < N {
                    rd.read(&mut buf);
                    for b in buf.chunks_exact(3) {
                        let v = (b[0] as u64 | (b[1] as u64) << 8 | (b[2] as u64) << 16) & 0x7fffff;
                        if v < Q && i < N {
                            p[i] = v;
                            i += 1;
                        }
                    }
                }
            }
        }
        let t_hat = (0..s.k).map(|r| {
            let bytes = &pk[32 + 320 * r..32 + 320 * (r + 1)];
            let t: Poly = core::array::from_fn(|i| get_bits(bytes, i * 10, 10) << D);
            ntt(&t.map(|x| x % Q), &z)
        }).collect();
        Some(Self { s, a_hat, t_hat, mu, pk: pk.to_vec() })
    }
}

fn get_bits(b: &[u8], pos: usize, n: usize) -> u64 {
    (0..n).fold(0, |a, i| a | (((b[(pos + i) / 8] >> ((pos + i) % 8)) & 1) as u64) << i)
}

/// A statement together with the public commitment that stands in for the
/// signature, and everything the verifier derives from the two.
#[derive(Clone)]
pub struct Claim {
    pub st: Statement,
    pub w1: Vec<Poly>,
    pub c: [i64; N],
    /// `NTT(c) * NTT(t1 * 2^13)`.
    pub u_hat: Vec<Poly>,
}

impl Claim {
    /// `w1` is what goes into the block next to the key: 128 bytes per row.
    pub fn new(st: Statement, w1: &[u8]) -> Option<Self> {
        let s = st.s;
        if w1.len() != s.w1_bytes() {
            return None;
        }
        let mut c_tilde = vec![0u8; s.ctilde];
        shake256(&[&st.mu, w1], &mut c_tilde);
        let c = sample_in_ball(&c_tilde, s.tau);
        let ch = ntt(&c.map(modq), &zetas());
        let u_hat = (0..s.k)
            .map(|r| core::array::from_fn(|j| ch[j] * st.t_hat[r][j] % Q))
            .collect();
        let w1 = (0..s.k)
            .map(|r| core::array::from_fn(|j| (w1[(r * N + j) / 2] >> (4 * (j % 2))) as u64 & 15))
            .collect();
        Some(Self { st, w1, c, u_hat })
    }

    pub fn w1_bytes(&self) -> Vec<u8> {
        self.w1.iter().flat_map(|p| p.chunks_exact(2).map(|c| (c[0] | c[1] << 4) as u8)).collect()
    }
}

/// The commitment a signature leads to, whether or not the signature is valid.
pub fn commitment(st: &Statement, w: &Witness) -> Vec<u8> {
    let wv = compute_w(st, w, &sample_in_ball(&w.c_tilde, st.s.tau));
    let w1: Vec<[u8; N]> = (0..st.s.k)
        .map(|r| core::array::from_fn(|j| use_hint(w.h[r][j], wv[r][j]) as u8))
        .collect();
    encode_w1(&w1)
}

/// A decoded signature. Fields are public so tests can corrupt them.
#[derive(Clone)]
pub struct Witness {
    pub c_tilde: Vec<u8>,
    pub z: Vec<[i64; N]>,
    pub h: Vec<[u8; N]>,
}

impl Witness {
    /// Strict FIPS 204 signature decoding.
    pub fn decode(s: &Scheme, sig: &[u8]) -> Option<Self> {
        if sig.len() != s.sig_bytes() {
            return None;
        }
        let ct = s.ctilde;
        let c_tilde = sig[..ct].to_vec();
        let z = (0..s.l)
            .map(|p| {
                let b = &sig[ct + 640 * p..ct + 640 * (p + 1)];
                core::array::from_fn(|i| GAMMA1 - get_bits(b, 20 * i, 20) as i64)
            })
            .collect();
        let hb = &sig[ct + 640 * s.l..];
        let mut h = vec![[0u8; N]; s.k];
        let mut idx = 0usize;
        for (p, row) in h.iter_mut().enumerate() {
            let end = hb[s.omega + p] as usize;
            if end < idx || end > s.omega {
                return None;
            }
            for j in idx..end {
                if j > idx && hb[j] <= hb[j - 1] {
                    return None;
                }
                row[hb[j] as usize] = 1;
            }
            idx = end;
        }
        if hb[idx..s.omega].iter().any(|&x| x != 0) {
            return None;
        }
        Some(Self { c_tilde, z, h })
    }
}

/// `r = r1 * ALPHA + r0` as signed integers congruent to `r` modulo `Q`.
pub fn decompose(r: u64) -> (i64, i64) {
    let r = r as i64;
    if r >= Q as i64 - GAMMA2 {
        return (0, r - Q as i64);
    }
    let mut r0 = r % ALPHA;
    if r0 > GAMMA2 {
        r0 -= ALPHA;
    }
    ((r - r0) / ALPHA, r0)
}

pub fn use_hint(h: u8, r: u64) -> i64 {
    let (r1, r0) = decompose(r);
    match (h, r0 > 0) {
        (0, _) => r1,
        (_, true) => (r1 + 1) % 16,
        (_, false) => (r1 + 15) % 16,
    }
}

/// Challenge polynomial with coefficients in {-1, 0, 1}.
pub fn sample_in_ball(c_tilde: &[u8], tau: usize) -> [i64; N] {
    let mut h = Shake256::default();
    h.update(c_tilde);
    let mut rd = h.finalize_xof();
    let mut s = [0u8; 8];
    rd.read(&mut s);
    let signs = u64::from_le_bytes(s);
    let mut c = [0i64; N];
    for i in N - tau..N {
        let j = loop {
            let mut b = [0u8];
            rd.read(&mut b);
            if b[0] as usize <= i {
                break b[0] as usize;
            }
        };
        c[i] = c[j];
        c[j] = 1 - 2 * ((signs >> (i + tau - N)) & 1) as i64;
    }
    c
}

pub fn modq(x: i64) -> u64 {
    x.rem_euclid(Q as i64) as u64
}

/// `w = A z - c t1 2^d mod q`.
pub fn compute_w(st: &Statement, w: &Witness, c: &[i64; N]) -> Vec<Poly> {
    let zt = zetas();
    let zh: Vec<Poly> = w.z.iter().map(|p| ntt(&p.map(modq), &zt)).collect();
    let ch = ntt(&c.map(modq), &zt);
    (0..st.s.k).map(|r| {
        let v: Poly = core::array::from_fn(|j| {
            let s: u64 = (0..st.s.l).map(|l| st.a_hat[r][l][j] * zh[l][j] % Q).sum();
            (s + Q - ch[j] * st.t_hat[r][j] % Q) % Q
        });
        inv_ntt(&v, &zt)
    }).collect()
}

pub fn encode_w1(w1: &[[u8; N]]) -> Vec<u8> {
    w1.iter().flat_map(|p| p.chunks_exact(2).map(|c| c[0] | c[1] << 4)).collect()
}

/// Reference verification, used to cross-check the constraint system.
pub fn verify(st: &Statement, w: &Witness) -> bool {
    let s = &st.s;
    if w.z.len() != s.l || w.h.len() != s.k || w.c_tilde.len() != s.ctilde {
        return false;
    }
    if w.z.iter().flatten().any(|x| x.abs() > s.z_bound()) {
        return false;
    }
    if w.h.iter().flatten().map(|&x| x as usize).sum::<usize>() > s.omega {
        return false;
    }
    let mut out = vec![0u8; s.ctilde];
    shake256(&[&st.mu, &commitment(st, w)], &mut out);
    out == w.c_tilde
}

//! Prototype: one STARK proof that a batch of ML-DSA signatures verifies.
//!
//! Research code. It has not been reviewed and must not guard anything.

pub mod airs;
pub mod ffi;
pub mod mldsa;
pub mod trace;

use p3_batch_stark::proof::BatchProof;
use p3_batch_stark::{CommonData, ProverData, StarkInstance, prove_batch, verify_batch};
use p3_challenger::{HashChallenger, SerializingChallenger64};
use p3_commit::ExtensionMmcs;
use p3_dft::Radix2DitParallel;
use p3_field::extension::CubicTrinomialExtensionField;
use p3_field::PrimeCharacteristicRing;
use p3_fri::{FriParameters, TwoAdicFriPcs};
use p3_goldilocks::Goldilocks;
use p3_keccak::{Keccak256Hash, KeccakF};
use p3_matrix::dense::RowMajorMatrix;
use p3_merkle_tree::MerkleTreeMmcs;
use p3_symmetric::{CompressionFunctionFromHasher, PaddingFreeSponge, SerializingHasher};
use p3_uni_stark::StarkConfig;

use airs::{DIGEST_LEN, QAir};
use mldsa::{Claim, Witness};

pub type Val = Goldilocks;
pub type Challenge = CubicTrinomialExtensionField<Val>;
type U64Hash = PaddingFreeSponge<KeccakF, 25, 17, 4>;
type FieldHash = SerializingHasher<U64Hash>;
type Compress = CompressionFunctionFromHasher<U64Hash, 2, 4>;
type ValMmcs = MerkleTreeMmcs<
    [Val; p3_keccak::VECTOR_LEN],
    [u64; p3_keccak::VECTOR_LEN],
    FieldHash,
    Compress,
    2,
    4,
>;
type ChallengeMmcs = ExtensionMmcs<Val, Challenge, ValMmcs>;
type Pcs = TwoAdicFriPcs<Val, Radix2DitParallel<Val>, ValMmcs, ChallengeMmcs>;
type Challenger = SerializingChallenger64<Val, HashChallenger<u8, Keccak256Hash, 32>>;
pub type Config = StarkConfig<Pcs, Challenge, Challenger>;
pub type Proof = BatchProof<Config>;

#[derive(Clone, Copy, Debug)]
pub struct Params {
    pub log_blowup: usize,
    pub queries: usize,
    pub query_pow: usize,
    pub log_arity: usize,
    pub log_final: usize,
}

impl Params {
    pub fn fri<M>(&self, mmcs: M) -> FriParameters<M> {
        FriParameters {
            log_blowup: self.log_blowup,
            log_final_poly_len: self.log_final,
            max_log_arity: self.log_arity,
            num_queries: self.queries,
            batch_proof_of_work_bits: 0,
            commit_proof_of_work_bits: 0,
            query_proof_of_work_bits: self.query_pow,
            mmcs,
        }
    }

    pub fn config(&self) -> Config {
        let hash = U64Hash::new(KeccakF {});
        let mmcs = ValMmcs::new(FieldHash::new(hash), Compress::new(hash), 0);
        let fri = self.fri(ChallengeMmcs::new(mmcs.clone()));
        let pcs = Pcs::new(Radix2DitParallel::default(), mmcs, fri);
        StarkConfig::new(pcs, Challenger::from_hasher(b"quidpay-sigagg-proto-2".to_vec(), Keccak256Hash {}))
    }
}

/// Digest of all claims. It is a public value, so it enters the transcript
/// before any challenge is drawn.
pub fn claims_digest(claims: &[Claim]) -> Vec<Val> {
    let count = (claims.len() as u64).to_le_bytes();
    let mut parts: Vec<&[u8]> = vec![b"quidpay-sigagg-claims", &count];
    let w1: Vec<_> = claims.iter().map(Claim::w1_bytes).collect();
    let tags: Vec<[u8; 1]> = claims.iter().map(|c| [c.st.s.k as u8]).collect();
    for ((c, w1), tag) in claims.iter().zip(&w1).zip(&tags) {
        parts.push(tag);
        parts.push(&c.st.pk);
        parts.push(&c.st.mu);
        parts.push(w1);
    }
    let mut d = [0u8; 4 * DIGEST_LEN];
    mldsa::shake256(&parts, &mut d);
    d.chunks_exact(4).map(|c| Val::from_u32(u32::from_le_bytes(c.try_into().unwrap()))).collect()
}

fn public_values(claims: &[Claim], tables: usize) -> Vec<Vec<Val>> {
    let mut v = vec![vec![]; tables];
    v[0] = claims_digest(claims);
    v
}

/// Data that depends only on the number of signatures, not on their content.
pub fn setup(p: &Params, config: &Config, claims: &[Claim]) -> ProverData<Config> {
    let airs = QAir::<Val>::all(claims);
    let degs: Vec<usize> = airs.iter().map(|a| a.height().trailing_zeros() as usize).collect();
    // Pack bus messages up to the degree the blowup allows: fewer columns.
    let budget = vec![(1 << p.log_blowup) + 1; airs.len()];
    ProverData::from_airs_and_degrees_with_lookup_budgets(config, &airs, &degs, &budget, p.log_blowup)
        .expect("setup")
}

pub fn prove_traces(
    config: &Config,
    data: &ProverData<Config>,
    claims: &[Claim],
    traces: &[RowMajorMatrix<Val>],
) -> Proof {
    let airs = QAir::<Val>::all(claims);
    let refs: Vec<_> = traces.iter().collect();
    let pv = public_values(claims, airs.len());
    let inst = StarkInstance::new_multiple(&airs, &refs, &pv);
    prove_batch(config, &inst, data).expect("prove")
}

pub fn prove(
    config: &Config,
    data: &ProverData<Config>,
    claims: &[Claim],
    wits: &[Witness],
) -> Proof {
    prove_traces(config, data, claims, &trace::generate(claims, wits))
}

pub fn verify(
    config: &Config,
    common: &CommonData<Config>,
    claims: &[Claim],
    proof: &Proof,
) -> Result<(), String> {
    let airs = QAir::<Val>::all(claims);
    let pv = public_values(claims, airs.len());
    verify_batch(config, &airs, proof, &pv, common).map_err(|e| format!("{e:?}"))
}

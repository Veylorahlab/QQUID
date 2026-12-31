/* Copyright (c) 2026 The Quidpay developers
 * Distributed under the MIT software license, see the accompanying
 * file COPYING or https://opensource.org/license/mit/.
 *
 * The node's own ML-DSA-65 and ML-DSA-87 code (src/pq), as block validation
 * calls it, behind a small command line. Part of the soundness kit: the
 * proof library's verdict on every test signature is compared with this.
 *
 *   mldsa_ref gen <out> <count>   make valid signatures with fresh keys,
 *                                 alternating parameter set and 32/64-byte
 *                                 messages
 *   mldsa_ref verify <cases>      print "<index> <0|1>" per case
 *
 * Case format, repeated: scheme byte (65 or 87); then key, message and
 * signature, each as a 4-byte little-endian length followed by the bytes.
 *
 * Build (run-all.sh does this):
 *   cc -O2 -I src/pq -I src contrib/soundness/mldsa_ref.c \
 *      src/pq/ml-dsa-65/[a-z]*.c src/pq/ml-dsa-87/[a-z]*.c src/pq/fips202.c
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ml-dsa-65/api.h"
#include "ml-dsa-87/api.h"

/* Fixed sequence: the test signatures are the same on every run. */
static uint32_t rng_state = 20261226;
int randombytes(uint8_t *out, size_t n)
{
    while (n--) {
        rng_state = rng_state * 1103515245u + 12345u;
        *out++ = (uint8_t)(rng_state >> 16);
    }
    return 0;
}

static void put(FILE *f, const uint8_t *p, uint32_t n)
{
    uint8_t l[4] = {(uint8_t)n, (uint8_t)(n >> 8), (uint8_t)(n >> 16), (uint8_t)(n >> 24)};
    fwrite(l, 1, 4, f);
    fwrite(p, 1, n, f);
}

static int gen(const char *path, int count)
{
    static uint8_t pk[PQCLEAN_MLDSA87_CLEAN_CRYPTO_PUBLICKEYBYTES];
    static uint8_t sk[PQCLEAN_MLDSA87_CLEAN_CRYPTO_SECRETKEYBYTES];
    static uint8_t sig[PQCLEAN_MLDSA87_CLEAN_CRYPTO_BYTES];
    uint8_t msg[64];
    FILE *f = fopen(path, "wb");
    if (!f) return 1;
    for (int i = 0; i < count; i++) {
        size_t mlen = (i / 2) % 2 ? 64 : 32, slen = 0;
        randombytes(msg, mlen);
        if (i % 2 == 0) {
            PQCLEAN_MLDSA65_CLEAN_crypto_sign_keypair(pk, sk);
            PQCLEAN_MLDSA65_CLEAN_crypto_sign_signature(sig, &slen, msg, mlen, sk);
            if (PQCLEAN_MLDSA65_CLEAN_crypto_sign_verify(sig, slen, msg, mlen, pk) != 0) return 1;
            fputc(65, f);
            put(f, pk, PQCLEAN_MLDSA65_CLEAN_CRYPTO_PUBLICKEYBYTES);
        } else {
            PQCLEAN_MLDSA87_CLEAN_crypto_sign_keypair(pk, sk);
            PQCLEAN_MLDSA87_CLEAN_crypto_sign_signature(sig, &slen, msg, mlen, sk);
            if (PQCLEAN_MLDSA87_CLEAN_crypto_sign_verify(sig, slen, msg, mlen, pk) != 0) return 1;
            fputc(87, f);
            put(f, pk, PQCLEAN_MLDSA87_CLEAN_CRYPTO_PUBLICKEYBYTES);
        }
        put(f, msg, (uint32_t)mlen);
        put(f, sig, (uint32_t)slen);
    }
    return fclose(f) != 0;
}

/* Reads one length-prefixed field. Returns NULL at a malformed file. */
static const uint8_t *take(const uint8_t **p, const uint8_t *end, size_t *len)
{
    if (end - *p < 4) return NULL;
    *len = (size_t)(*p)[0] | (size_t)(*p)[1] << 8 | (size_t)(*p)[2] << 16 | (size_t)(*p)[3] << 24;
    *p += 4;
    if ((size_t)(end - *p) < *len) return NULL;
    const uint8_t *r = *p;
    *p += *len;
    return r;
}

static int verify(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return 1;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *buf = malloc((size_t)size + 1);
    if (!buf || fread(buf, 1, (size_t)size, f) != (size_t)size) return 1;
    fclose(f);
    const uint8_t *p = buf, *end = buf + size;
    for (int i = 0; p < end; i++) {
        int scheme = *p++;
        size_t pkl, ml, sl;
        const uint8_t *pk = take(&p, end, &pkl);
        const uint8_t *m = pk ? take(&p, end, &ml) : NULL;
        const uint8_t *s = m ? take(&p, end, &sl) : NULL;
        if (!s) {
            fprintf(stderr, "malformed case file at case %d\n", i);
            return 1;
        }
        int ok = 0;
        /* Script validation only reaches the verifier with a key of the
         * right size for its scheme; the signature size is the verifier's
         * own check. */
        if (scheme == 65 && pkl == PQCLEAN_MLDSA65_CLEAN_CRYPTO_PUBLICKEYBYTES) {
            ok = PQCLEAN_MLDSA65_CLEAN_crypto_sign_verify(s, sl, m, ml, pk) == 0;
        } else if (scheme == 87 && pkl == PQCLEAN_MLDSA87_CLEAN_CRYPTO_PUBLICKEYBYTES) {
            ok = PQCLEAN_MLDSA87_CLEAN_crypto_sign_verify(s, sl, m, ml, pk) == 0;
        }
        printf("%d %d\n", i, ok);
    }
    free(buf);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 4 && !strcmp(argv[1], "gen")) return gen(argv[2], atoi(argv[3]));
    if (argc == 3 && !strcmp(argv[1], "verify")) return verify(argv[2]);
    fprintf(stderr, "usage: %s gen <out> <count> | verify <cases>\n", argv[0]);
    return 2;
}

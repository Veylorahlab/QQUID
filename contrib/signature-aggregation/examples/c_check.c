/* Calls the checker through its C interface, as the node would. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int qsagg_verify(const uint8_t *proof, size_t proof_len, const uint8_t *claims, size_t claims_len);

static uint8_t *slurp(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) exit(2);
    fseek(f, 0, SEEK_END);
    *len = (size_t)ftell(f);
    rewind(f);
    uint8_t *b = malloc(*len);
    if (fread(b, 1, *len, f) != *len) exit(2);
    fclose(f);
    return b;
}

int main(void)
{
    size_t pl, cl;
    uint8_t *p = slurp("fixture.proof", &pl), *c = slurp("fixture.claims", &cl);
    int ok = qsagg_verify(p, pl, c, cl);
    c[cl - 1] ^= 1; /* last byte of the last commitment */
    int bad_claim = qsagg_verify(p, pl, c, cl);
    c[cl - 1] ^= 1;
    p[pl / 2] ^= 1;
    int bad_proof = qsagg_verify(p, pl, c, cl);
    int empty = qsagg_verify(NULL, 0, NULL, 0);
    int short_claims = qsagg_verify(p, pl, c, cl - 1);
    printf("valid %d, changed commitment %d, changed proof %d, empty %d, truncated claims %d\n",
           ok, bad_claim, bad_proof, empty, short_claims);
    return !(ok == 1 && bad_claim == 0 && bad_proof == 0 && empty == 0 && short_claims == 0);
}

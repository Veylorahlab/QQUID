/* Test vectors for the prototype. Build against src/pq of the node:
 *   gcc -O2 -I../../src/pq -I../../src gen_vectors.c ../../src/pq/ml-dsa-65/[a-z]*.c ../../src/pq/fips202.c
 * For ML-DSA-87 replace 65 by 87 and use the sizes in ml-dsa-87/api.h. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include "ml-dsa-65/api.h"
static uint32_t rs=12345;
int randombytes(uint8_t*o,size_t n){while(n--){rs=rs*1103515245+12345;*o++=rs>>16;}return 0;}
int main(int c,char**v){int n=64;FILE*f=fopen("vectors.bin","wb");static uint8_t pk[1952],sk[4032],sig[3309],m[32];size_t sl;double t=0;
for(int i=0;i<n;i++){PQCLEAN_MLDSA65_CLEAN_crypto_sign_keypair(pk,sk);randombytes(m,32);
PQCLEAN_MLDSA65_CLEAN_crypto_sign_signature(sig,&sl,m,32,sk);
struct timespec a,b;clock_gettime(CLOCK_MONOTONIC,&a);int r=0;for(int k=0;k<50;k++)r|=PQCLEAN_MLDSA65_CLEAN_crypto_sign_verify(sig,sl,m,32,pk);clock_gettime(CLOCK_MONOTONIC,&b);
t+=(b.tv_sec-a.tv_sec)*1e6+(b.tv_nsec-a.tv_nsec)/1e3;
if(r||sl!=3309){puts("bad");return 1;}fwrite(pk,1,1952,f);fwrite(m,1,32,f);fwrite(sig,1,3309,f);}
fclose(f);printf("ok native verify %.1f us\n",t/n/50);}

/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Crypto operations used by the randomized concurrent soak test.
 * Every operation executes one complete, self-checking test instance
 * (golden KAT or encrypt/decrypt round trip) using thread-private contexts.
 */

#ifndef CONC_OPS_H
#define CONC_OPS_H

#include <stdint.h>

struct cc_err {
	int detail;
	const char *stage;
};

enum cc_hash_alg {
	CC_HASH_SHA224 = 0,
	CC_HASH_SHA256,
	CC_HASH_SHA384,
	CC_HASH_SHA512,
	CC_HASH_SM3,
	CC_HASH_COUNT,
};

enum cc_aes_alg {
	CC_AES_CBC = 0,
	CC_AES_CTR,
	CC_AES_GCM,
	CC_AES_ECB,
	CC_AES_XTS,
	CC_AES_COUNT,
};

enum cc_sm4_alg {
	CC_SM4_ECB = 0,
	CC_SM4_CTR,
	CC_SM4_GCM,
	CC_SM4_COUNT,
};

enum cc_curve {
	CC_CURVE_P256 = 0,
	CC_CURVE_P384,
	CC_CURVE_SM2,
	CC_CURVE_COUNT,
};

enum cc_pointops_op {
	CC_PO_BASE = 0,
	CC_PO_SCALAR,
	CC_PO_ADD,
	CC_PO_COUNT,
};

int cc_hash_vec_count(int alg);
int cc_aes_vec_count(int alg);
int cc_sm4_vec_count(int alg);
int cc_scheme_count(void);

/* Hash */
int cc_hash_kat(int alg, int vec_idx, uint32_t *rng, struct cc_err *e);
int cc_hash_random(int alg, uint32_t *rng, struct cc_err *e);

/* Symmetric cipher */
int cc_aes_kat(int alg, int vec_idx, struct cc_err *e);
int cc_aes_random(int alg, uint32_t *rng, struct cc_err *e);
int cc_aes_xts_steal(struct cc_err *e);
int cc_sm4_kat(int alg, int vec_idx, struct cc_err *e);
int cc_sm4_random(int alg, uint32_t *rng, struct cc_err *e);

/* ECC / OTBN */
int cc_ecdsa_kat(int curve, struct cc_err *e);
int cc_ec_keygen(int curve, struct cc_err *e);
int cc_pointops(int op, int curve, struct cc_err *e);
int cc_scheme_kat(int idx, struct cc_err *e);

/* RSA (modexp only, no key generation) */
int cc_rsa_kat(int bits, int which, uint32_t *rng, struct cc_err *e);
int cc_rsa_roundtrip(int bits, uint32_t *rng, struct cc_err *e);

/* One sequence mixing hash, AES, SM4, ECDSA, pointops, RSA */
int cc_mixed_once(uint32_t *rng, struct cc_err *e);

#endif /* CONC_OPS_H */

/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 0915 throughput matrix: AES and SM4 cipher one-shot rates.
 *
 * Only compiled for PERF_MATRIX_HW (OTBN has no cipher backend).  Every mode
 * runs over a fixed 256 KB payload, CIPHER_RUNS times, in place; the report
 * keeps one PERF line per mode.  All paths go through the mbedtls API, whose
 * AES/SM4 ALTs are the hardware engines.
 */
#include <zephyr/kernel.h>
#include <zephyr/ztest.h>
#include <string.h>

#include "mbedtls/aes.h"
#include "mbedtls/sm4_alt.h"

#include "perf_common.h"
#include "perf_buf.h"

#define TOTAL PERF_MATRIX_BUF_SIZE
#define CIPHER_RUNS 5

static const uint8_t aes_key128[16];
static const uint8_t aes_key256[32];
static const uint8_t sm4_key[16];
static const uint8_t zero_iv[16];
static const uint8_t sm4_gcm_iv[12];
static const uint8_t sm4_gcm_aad[20];

static void report(const char *name, uint64_t sum)
{
	perf_bytes("crypto", name, TOTAL,
		   k_cyc_to_us_floor64(sum / CIPHER_RUNS));
}

static void run_aes_ecb(const char *name, const uint8_t *key, unsigned keybits,
			int mode)
{
	mbedtls_aes_context c;

	memset(perf_matrix_buf, 0x5A, TOTAL);
	mbedtls_aes_init(&c);
	zassert_equal(mbedtls_aes_setkey_enc(&c, key, keybits), 0,
		      "%s setkey", name);

	uint64_t sum = 0;
	for (int r = 0; r < CIPHER_RUNS; r++) {
		uint64_t t0 = k_cycle_get_64();
		for (size_t off = 0; off < TOTAL; off += 16) {
			zassert_equal(mbedtls_aes_crypt_ecb(&c, mode,
							    perf_matrix_buf + off,
							    perf_matrix_buf + off),
				      0, "%s block %u", name, (unsigned)off);
		}
		sum += k_cycle_get_64() - t0;
	}
	mbedtls_aes_free(&c);
	report(name, sum);
}

static void run_aes_cbc(const char *name, const uint8_t *key, unsigned keybits,
			int mode)
{
	mbedtls_aes_context c;

	memset(perf_matrix_buf, 0x5A, TOTAL);
	mbedtls_aes_init(&c);
	zassert_equal(mbedtls_aes_setkey_enc(&c, key, keybits), 0,
		      "%s setkey", name);

	uint64_t sum = 0;
	for (int r = 0; r < CIPHER_RUNS; r++) {
		uint8_t iv[16];

		memcpy(iv, zero_iv, sizeof(iv));
		uint64_t t0 = k_cycle_get_64();
		zassert_equal(mbedtls_aes_crypt_cbc(&c, mode, TOTAL, iv,
						    perf_matrix_buf,
						    perf_matrix_buf),
			      0, "%s run", name);
		sum += k_cycle_get_64() - t0;
	}
	mbedtls_aes_free(&c);
	report(name, sum);
}

static void run_aes_ctr(const char *name, const uint8_t *key, unsigned keybits)
{
	mbedtls_aes_context c;

	memset(perf_matrix_buf, 0x5A, TOTAL);
	mbedtls_aes_init(&c);
	zassert_equal(mbedtls_aes_setkey_enc(&c, key, keybits), 0,
		      "%s setkey", name);

	uint64_t sum = 0;
	for (int r = 0; r < CIPHER_RUNS; r++) {
		uint8_t nonce[16], stream[16];
		size_t nc_off = 0;

		memcpy(nonce, zero_iv, sizeof(nonce));
		memset(stream, 0, sizeof(stream));
		uint64_t t0 = k_cycle_get_64();
		zassert_equal(mbedtls_aes_crypt_ctr(&c, TOTAL, &nc_off, nonce,
						    stream, perf_matrix_buf,
						    perf_matrix_buf),
			      0, "%s run", name);
		sum += k_cycle_get_64() - t0;
	}
	mbedtls_aes_free(&c);
	report(name, sum);
}

static void run_aes_cfb128(const char *name, const uint8_t *key,
			   unsigned keybits, int mode)
{
	mbedtls_aes_context c;

	memset(perf_matrix_buf, 0x5A, TOTAL);
	mbedtls_aes_init(&c);
	zassert_equal(mbedtls_aes_setkey_enc(&c, key, keybits), 0,
		      "%s setkey", name);

	uint64_t sum = 0;
	for (int r = 0; r < CIPHER_RUNS; r++) {
		uint8_t iv[16];
		size_t off = 0;

		memcpy(iv, zero_iv, sizeof(iv));
		uint64_t t0 = k_cycle_get_64();
		zassert_equal(mbedtls_aes_crypt_cfb128(&c, mode, TOTAL, &off, iv,
						       perf_matrix_buf,
						       perf_matrix_buf),
			      0, "%s run", name);
		sum += k_cycle_get_64() - t0;
	}
	mbedtls_aes_free(&c);
	report(name, sum);
}

static void run_aes_cfb8(const char *name, const uint8_t *key,
			 unsigned keybits, int mode)
{
	mbedtls_aes_context c;

	memset(perf_matrix_buf, 0x5A, TOTAL);
	mbedtls_aes_init(&c);
	zassert_equal(mbedtls_aes_setkey_enc(&c, key, keybits), 0,
		      "%s setkey", name);

	uint64_t sum = 0;
	for (int r = 0; r < CIPHER_RUNS; r++) {
		uint8_t iv[16];

		memcpy(iv, zero_iv, sizeof(iv));
		uint64_t t0 = k_cycle_get_64();
		zassert_equal(mbedtls_aes_crypt_cfb8(&c, mode, TOTAL, iv,
						     perf_matrix_buf,
						     perf_matrix_buf),
			      0, "%s run", name);
		sum += k_cycle_get_64() - t0;
	}
	mbedtls_aes_free(&c);
	report(name, sum);
}

static void run_aes_ofb(const char *name, const uint8_t *key,
			unsigned keybits)
{
	mbedtls_aes_context c;

	memset(perf_matrix_buf, 0x5A, TOTAL);
	mbedtls_aes_init(&c);
	zassert_equal(mbedtls_aes_setkey_enc(&c, key, keybits), 0,
		      "%s setkey", name);

	uint64_t sum = 0;
	for (int r = 0; r < CIPHER_RUNS; r++) {
		uint8_t iv[16];
		size_t off = 0;

		memcpy(iv, zero_iv, sizeof(iv));
		uint64_t t0 = k_cycle_get_64();
		zassert_equal(mbedtls_aes_crypt_ofb(&c, TOTAL, &off, iv,
						    perf_matrix_buf,
						    perf_matrix_buf),
			      0, "%s run", name);
		sum += k_cycle_get_64() - t0;
	}
	mbedtls_aes_free(&c);
	report(name, sum);
}

static void run_aes_xts(const char *name, const uint8_t *key,
			unsigned keybits, int mode)
{
	mbedtls_aes_xts_context c;
	uint8_t data_unit[16];

	memset(perf_matrix_buf, 0x5A, TOTAL);
	memset(data_unit, 0, sizeof(data_unit));
	mbedtls_aes_xts_init(&c);
	if (mode == MBEDTLS_AES_ENCRYPT) {
		zassert_equal(mbedtls_aes_xts_setkey_enc(&c, key, keybits), 0,
			      "%s setkey", name);
	} else {
		zassert_equal(mbedtls_aes_xts_setkey_dec(&c, key, keybits), 0,
			      "%s setkey", name);
	}

	uint64_t sum = 0;
	for (int r = 0; r < CIPHER_RUNS; r++) {
		uint64_t t0 = k_cycle_get_64();
		zassert_equal(mbedtls_aes_crypt_xts(&c, mode, TOTAL, data_unit,
						    perf_matrix_buf,
						    perf_matrix_buf),
			      0, "%s run", name);
		sum += k_cycle_get_64() - t0;
	}
	mbedtls_aes_xts_free(&c);
	report(name, sum);
}

static void run_sm4_ecb(const char *name, int mode)
{
	mbedtls_sm4_context c;

	memset(perf_matrix_buf, 0x5A, TOTAL);
	mbedtls_sm4_init(&c);
	zassert_equal(mbedtls_sm4_setkey_enc(&c, sm4_key), 0, "%s setkey", name);

	uint64_t sum = 0;
	for (int r = 0; r < CIPHER_RUNS; r++) {
		uint64_t t0 = k_cycle_get_64();
		zassert_equal(mbedtls_sm4_crypt_ecb(&c, mode, TOTAL,
						    perf_matrix_buf,
						    perf_matrix_buf),
			      0, "%s run", name);
		sum += k_cycle_get_64() - t0;
	}
	mbedtls_sm4_free(&c);
	report(name, sum);
}

static void run_sm4_ctr(const char *name)
{
	mbedtls_sm4_context c;

	memset(perf_matrix_buf, 0x5A, TOTAL);
	mbedtls_sm4_init(&c);
	zassert_equal(mbedtls_sm4_setkey_enc(&c, sm4_key), 0, "%s setkey", name);

	uint64_t sum = 0;
	for (int r = 0; r < CIPHER_RUNS; r++) {
		uint8_t nonce[16], stream[16];
		size_t nc_off = 0;

		memcpy(nonce, zero_iv, sizeof(nonce));
		memset(stream, 0, sizeof(stream));
		uint64_t t0 = k_cycle_get_64();
		zassert_equal(mbedtls_sm4_crypt_ctr(&c, TOTAL, &nc_off, nonce,
						    stream, perf_matrix_buf,
						    perf_matrix_buf),
			      0, "%s run", name);
		sum += k_cycle_get_64() - t0;
	}
	mbedtls_sm4_free(&c);
	report(name, sum);
}

static void run_sm4_gcm(const char *name, int mode)
{
	mbedtls_sm4_gcm_context c;
	uint8_t tag[16];

	memset(perf_matrix_buf, 0x5A, TOTAL);
	mbedtls_sm4_gcm_init(&c);
	zassert_equal(mbedtls_sm4_gcm_setkey(&c, sm4_key), 0, "%s setkey", name);

	uint64_t sum = 0;
	for (int r = 0; r < CIPHER_RUNS; r++) {
		uint64_t t0 = k_cycle_get_64();
		zassert_equal(mbedtls_sm4_gcm_crypt_and_tag(
				      &c, mode, TOTAL,
				      sm4_gcm_iv, sizeof(sm4_gcm_iv),
				      sm4_gcm_aad, sizeof(sm4_gcm_aad),
				      perf_matrix_buf, perf_matrix_buf,
				      sizeof(tag), tag),
			      0, "%s run", name);
		sum += k_cycle_get_64() - t0;
	}
	mbedtls_sm4_gcm_free(&c);
	report(name, sum);
}

/* XTS key sizes: AES-128-XTS = 2 x 128 bit, AES-256-XTS = 2 x 256 bit. */
static const uint8_t aes_xts128_key[32];
static const uint8_t aes_xts256_key[64];

/* ZTEST names match the PERF op names exactly so the report can attach the
 * measured rate to the test row. */
ZTEST(perf_matrix_cipher, aes128_ecb)
{
	run_aes_ecb("aes128_ecb", aes_key128, 128, MBEDTLS_AES_ENCRYPT);
}

ZTEST(perf_matrix_cipher, aes128_ecb_dec)
{
	run_aes_ecb("aes128_ecb_dec", aes_key128, 128, MBEDTLS_AES_DECRYPT);
}

ZTEST(perf_matrix_cipher, aes128_cbc)
{
	run_aes_cbc("aes128_cbc", aes_key128, 128, MBEDTLS_AES_ENCRYPT);
}

ZTEST(perf_matrix_cipher, aes128_cbc_dec)
{
	run_aes_cbc("aes128_cbc_dec", aes_key128, 128, MBEDTLS_AES_DECRYPT);
}

ZTEST(perf_matrix_cipher, aes128_ctr)
{
	run_aes_ctr("aes128_ctr", aes_key128, 128);
}

ZTEST(perf_matrix_cipher, aes128_cfb128)
{
	run_aes_cfb128("aes128_cfb128", aes_key128, 128, MBEDTLS_AES_ENCRYPT);
}

ZTEST(perf_matrix_cipher, aes128_cfb128_dec)
{
	run_aes_cfb128("aes128_cfb128_dec", aes_key128, 128,
		       MBEDTLS_AES_DECRYPT);
}

ZTEST(perf_matrix_cipher, aes128_cfb8)
{
	run_aes_cfb8("aes128_cfb8", aes_key128, 128, MBEDTLS_AES_ENCRYPT);
}

ZTEST(perf_matrix_cipher, aes128_cfb8_dec)
{
	run_aes_cfb8("aes128_cfb8_dec", aes_key128, 128, MBEDTLS_AES_DECRYPT);
}

ZTEST(perf_matrix_cipher, aes128_ofb)
{
	run_aes_ofb("aes128_ofb", aes_key128, 128);
}

ZTEST(perf_matrix_cipher, aes128_xts)
{
	run_aes_xts("aes128_xts", aes_xts128_key, 256, MBEDTLS_AES_ENCRYPT);
}

ZTEST(perf_matrix_cipher, aes128_xts_dec)
{
	run_aes_xts("aes128_xts_dec", aes_xts128_key, 256, MBEDTLS_AES_DECRYPT);
}

ZTEST(perf_matrix_cipher, aes256_ecb)
{
	run_aes_ecb("aes256_ecb", aes_key256, 256, MBEDTLS_AES_ENCRYPT);
}

ZTEST(perf_matrix_cipher, aes256_ecb_dec)
{
	run_aes_ecb("aes256_ecb_dec", aes_key256, 256, MBEDTLS_AES_DECRYPT);
}

ZTEST(perf_matrix_cipher, aes256_cbc)
{
	run_aes_cbc("aes256_cbc", aes_key256, 256, MBEDTLS_AES_ENCRYPT);
}

ZTEST(perf_matrix_cipher, aes256_cbc_dec)
{
	run_aes_cbc("aes256_cbc_dec", aes_key256, 256, MBEDTLS_AES_DECRYPT);
}

ZTEST(perf_matrix_cipher, aes256_ctr)
{
	run_aes_ctr("aes256_ctr", aes_key256, 256);
}

ZTEST(perf_matrix_cipher, aes256_cfb128)
{
	run_aes_cfb128("aes256_cfb128", aes_key256, 256, MBEDTLS_AES_ENCRYPT);
}

ZTEST(perf_matrix_cipher, aes256_cfb128_dec)
{
	run_aes_cfb128("aes256_cfb128_dec", aes_key256, 256,
		       MBEDTLS_AES_DECRYPT);
}

ZTEST(perf_matrix_cipher, aes256_cfb8)
{
	run_aes_cfb8("aes256_cfb8", aes_key256, 256, MBEDTLS_AES_ENCRYPT);
}

ZTEST(perf_matrix_cipher, aes256_cfb8_dec)
{
	run_aes_cfb8("aes256_cfb8_dec", aes_key256, 256, MBEDTLS_AES_DECRYPT);
}

ZTEST(perf_matrix_cipher, aes256_ofb)
{
	run_aes_ofb("aes256_ofb", aes_key256, 256);
}

ZTEST(perf_matrix_cipher, aes256_xts)
{
	run_aes_xts("aes256_xts", aes_xts256_key, 512, MBEDTLS_AES_ENCRYPT);
}

ZTEST(perf_matrix_cipher, aes256_xts_dec)
{
	run_aes_xts("aes256_xts_dec", aes_xts256_key, 512, MBEDTLS_AES_DECRYPT);
}

ZTEST(perf_matrix_cipher, sm4_ecb)
{
	run_sm4_ecb("sm4_ecb", MBEDTLS_SM4_ENCRYPT);
}

ZTEST(perf_matrix_cipher, sm4_ecb_dec)
{
	run_sm4_ecb("sm4_ecb_dec", MBEDTLS_SM4_DECRYPT);
}

ZTEST(perf_matrix_cipher, sm4_ctr)
{
	run_sm4_ctr("sm4_ctr");
}

ZTEST(perf_matrix_cipher, sm4_ctr_dec)
{
	run_sm4_ctr("sm4_ctr_dec");
}

ZTEST(perf_matrix_cipher, sm4_gcm_enc)
{
	run_sm4_gcm("sm4_gcm_enc", MBEDTLS_SM4_GCM_ENCRYPT);
}

ZTEST(perf_matrix_cipher, sm4_gcm_dec)
{
	run_sm4_gcm("sm4_gcm_dec", MBEDTLS_SM4_GCM_DECRYPT);
}

ZTEST_SUITE(perf_matrix_cipher, NULL, NULL, NULL, NULL, NULL);

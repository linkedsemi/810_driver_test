/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Crypto concurrency test protocol header (tests/include/).
 * Pure ztest project: the protocol is the two ZTEST item names:
 *   otbn_session_concurrent          (cpu1 only; cpu2 structural SKIP)
 *   same_engine_conflict_concurrent  (cpu1: AES/SM4/OTBN; cpu2: hardware SHA/SM3)
 * Expected vectors live in tests/expected/.
 */

#ifndef CRYPTO_CONCURRENCY_TEST_PROTOCOL_H
#define CRYPTO_CONCURRENCY_TEST_PROTOCOL_H

#define CRYPTO_CONC_THREADS 3
#define CRYPTO_CONC_ITEM_MS 15000 /* per item; two items = 30 s per case */

#endif /* CRYPTO_CONCURRENCY_TEST_PROTOCOL_H */

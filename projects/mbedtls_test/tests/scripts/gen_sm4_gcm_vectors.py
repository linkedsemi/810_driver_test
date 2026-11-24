#!/usr/bin/env python3
"""Generate SM4-GCM vectors for the new sm4_alt.c API (2026-11-23).

Output: tests/expected/cipher_vectors_sm4_gcm.h

Reference implementation is pure Python and independent of the driver:
  * SM4 block cipher per GB/T 32907-2016, self-checked against the published
    ECB vector already used by the suite (draft-ribose-cfrg-sm4 A.2.1.1).
  * GCM per NIST SP800-38D with SM4 as the block cipher, self-checked against
    RFC 8998 Appendix A.1 (SM4-GCM known-answer test used by Linux testmgr).

Vectors:
  RFC  full RFC 8998 A.1: 64-byte PT, 20-byte AAD, 12-byte IV, 16-byte tag
  V1   empty AAD, 32-byte PT
  V2   empty PT, 20-byte AAD
  V3   15-byte PT (partial block), 8-byte tag (partial tag)
  V4   60-byte PT (non-block multiple), empty AAD, 12-byte tag
"""
from pathlib import Path

OUT = Path(__file__).resolve().parent.parent / "expected" / "cipher_vectors_sm4_gcm.h"

SBOX = [
    0xd6, 0x90, 0xe9, 0xfe, 0xcc, 0xe1, 0x3d, 0xb7, 0x16, 0xb6, 0x14, 0xc2, 0x28, 0xfb, 0x2c, 0x05,
    0x2b, 0x67, 0x9a, 0x76, 0x2a, 0xbe, 0x04, 0xc3, 0xaa, 0x44, 0x13, 0x26, 0x49, 0x86, 0x06, 0x99,
    0x9c, 0x42, 0x50, 0xf4, 0x91, 0xef, 0x98, 0x7a, 0x33, 0x54, 0x0b, 0x43, 0xed, 0xcf, 0xac, 0x62,
    0xe4, 0xb3, 0x1c, 0xa9, 0xc9, 0x08, 0xe8, 0x95, 0x80, 0xdf, 0x94, 0xfa, 0x75, 0x8f, 0x3f, 0xa6,
    0x47, 0x07, 0xa7, 0xfc, 0xf3, 0x73, 0x17, 0xba, 0x83, 0x59, 0x3c, 0x19, 0xe6, 0x85, 0x4f, 0xa8,
    0x68, 0x6b, 0x81, 0xb2, 0x71, 0x64, 0xda, 0x8b, 0xf8, 0xeb, 0x0f, 0x4b, 0x70, 0x56, 0x9d, 0x35,
    0x1e, 0x24, 0x0e, 0x5e, 0x63, 0x58, 0xd1, 0xa2, 0x25, 0x22, 0x7c, 0x3b, 0x01, 0x21, 0x78, 0x87,
    0xd4, 0x00, 0x46, 0x57, 0x9f, 0xd3, 0x27, 0x52, 0x4c, 0x36, 0x02, 0xe7, 0xa0, 0xc4, 0xc8, 0x9e,
    0xea, 0xbf, 0x8a, 0xd2, 0x40, 0xc7, 0x38, 0xb5, 0xa3, 0xf7, 0xf2, 0xce, 0xf9, 0x61, 0x15, 0xa1,
    0xe0, 0xae, 0x5d, 0xa4, 0x9b, 0x34, 0x1a, 0x55, 0xad, 0x93, 0x32, 0x30, 0xf5, 0x8c, 0xb1, 0xe3,
    0x1d, 0xf6, 0xe2, 0x2e, 0x82, 0x66, 0xca, 0x60, 0xc0, 0x29, 0x23, 0xab, 0x0d, 0x53, 0x4e, 0x6f,
    0xd5, 0xdb, 0x37, 0x45, 0xde, 0xfd, 0x8e, 0x2f, 0x03, 0xff, 0x6a, 0x72, 0x6d, 0x6c, 0x5b, 0x51,
    0x8d, 0x1b, 0xaf, 0x92, 0xbb, 0xdd, 0xbc, 0x7f, 0x11, 0xd9, 0x5c, 0x41, 0x1f, 0x10, 0x5a, 0xd8,
    0x0a, 0xc1, 0x31, 0x88, 0xa5, 0xcd, 0x7b, 0xbd, 0x2d, 0x74, 0xd0, 0x12, 0xb8, 0xe5, 0xb4, 0xb0,
    0x89, 0x69, 0x97, 0x4a, 0x0c, 0x96, 0x77, 0x7e, 0x65, 0xb9, 0xf1, 0x09, 0xc5, 0x6e, 0xc6, 0x84,
    0x18, 0xf0, 0x7d, 0xec, 0x3a, 0xdc, 0x4d, 0x20, 0x79, 0xee, 0x5f, 0x3e, 0xd7, 0xcb, 0x39, 0x48,
]

FK = [0xA3B1BAC6, 0x56AA3350, 0x677D9197, 0xB27022DC]
CK = [int.from_bytes(bytes([((4 * i + j) * 7) & 0xFF for j in range(4)]), "big")
      for i in range(32)]


def rotl(x, n):
    n &= 31
    return ((x << n) | (x >> (32 - n))) & 0xFFFFFFFF


def tau(x):
    return int.from_bytes(bytes(SBOX[b] for b in x.to_bytes(4, "big")), "big")


def t_transform(x):
    b = tau(x)
    return b ^ rotl(b, 2) ^ rotl(b, 10) ^ rotl(b, 18) ^ rotl(b, 24)


def t_key_transform(x):
    b = tau(x)
    return b ^ rotl(b, 13) ^ rotl(b, 23)


def sm4_key_schedule(key):
    assert len(key) == 16
    k = [int.from_bytes(key[i:i + 4], "big") ^ FK[i // 4] for i in range(0, 16, 4)]
    rk = []
    for i in range(32):
        k.append(k[i] ^ t_key_transform(k[i + 1] ^ k[i + 2] ^ k[i + 3] ^ CK[i]))
        rk.append(k[i + 4])
    return rk


def sm4_encrypt_block(rk, block):
    x = [int.from_bytes(block[i:i + 4], "big") for i in range(0, 16, 4)]
    for i in range(32):
        x.append(x[i] ^ t_transform(x[i + 1] ^ x[i + 2] ^ x[i + 3] ^ rk[i]))
    return b"".join(w.to_bytes(4, "big") for w in (x[35], x[34], x[33], x[32]))


def sm4_ecb(key, data, decrypt=False):
    rk = sm4_key_schedule(key)
    if decrypt:
        rk = rk[::-1]
    assert len(data) % 16 == 0
    return b"".join(sm4_encrypt_block(rk, data[i:i + 16])
                    for i in range(0, len(data), 16))


def gmul(x, y):
    """GF(2^128) multiply, GCM bit order (MSB first, R = 0xe1 << 120)."""
    z = 0
    v = y
    for i in range(128):
        if (x >> (127 - i)) & 1:
            z ^= v
        if v & 1:
            v = (v >> 1) ^ (0xE1 << 120)
        else:
            v >>= 1
    return z


def ghash(h, aad, ct):
    y = 0
    for data in (aad, ct):
        for off in range(0, len(data), 16):
            block = data[off:off + 16].ljust(16, b"\0")
            y = gmul(y ^ int.from_bytes(block, "big"), h)
    lengths = (len(aad) * 8).to_bytes(8, "big") + (len(ct) * 8).to_bytes(8, "big")
    y = gmul(y ^ int.from_bytes(lengths, "big"), h)
    return y.to_bytes(16, "big")


def inc32(block):
    n = int.from_bytes(block, "big")
    low = (n & 0xFFFFFFFF) + 1
    return ((n & ~0xFFFFFFFF) | (low & 0xFFFFFFFF)).to_bytes(16, "big")


def gctr(key, icb, data):
    rk = sm4_key_schedule(key)
    out = bytearray()
    cb = icb
    for off in range(0, len(data), 16):
        ks = sm4_encrypt_block(rk, cb)
        chunk = data[off:off + 16]
        out += bytes(a ^ b for a, b in zip(chunk, ks))
        cb = inc32(cb)
    return bytes(out)


def xor16(a, b):
    return bytes(x ^ y for x, y in zip(a, b))


def sm4_gcm_encrypt(key, iv, aad, pt, tag_len):
    assert len(iv) == 12
    h = int.from_bytes(sm4_ecb(key, b"\0" * 16), "big")
    j0 = iv + b"\0\0\0\1"
    ct = gctr(key, inc32(j0), pt)
    s = ghash(h, aad, ct)
    tag = xor16(sm4_ecb(key, j0), s)[:tag_len]
    return ct, tag


def hexstr(data):
    return data.hex().upper()


def self_check():
    key = bytes.fromhex("0123456789ABCDEFFEDCBA9876543210")
    pt = bytes.fromhex("AAAAAAAABBBBBBBBCCCCCCCCDDDDDDDD"
                       "EEEEEEEEFFFFFFFFAAAAAAAABBBBBBBB")
    want = "5EC8143DE509CFF7B5179F8F474B86192F1D305A7FB17DF985F81C8482192304"
    assert hexstr(sm4_ecb(key, pt)) == want, "SM4 block KAT mismatch"
    assert sm4_ecb(key, sm4_ecb(key, pt), decrypt=True) == pt

    """RFC 8998 A.1 (SM4-GCM)."""
    rfc_key = key
    rfc_iv = bytes.fromhex("00001234567800000000ABCD")
    rfc_aad = bytes.fromhex("FEEDFACEDEADBEEFFEEDFACEDEADBEEFABADDAD2")
    rfc_pt = bytes.fromhex("AAAAAAAAAAAAAAAABBBBBBBBBBBBBBBB"
                           "CCCCCCCCCCCCCCCCDDDDDDDDDDDDDDDD"
                           "EEEEEEEEEEEEEEEEFFFFFFFFFFFFFFFF"
                           "EEEEEEEEEEEEEEEEAAAAAAAAAAAAAAAA")
    rfc_ct = bytes.fromhex(
        "17F399F08C67D5EE19D0DC9969C4BB7D5FD46FD3756489069157B282BB200735"
        "D82710CA5C22F0CCFA7CBF93D496AC15A56834CBCF98C397B4024A2691233B8D")
    rfc_tag = bytes.fromhex("83DE3541E4C2B58177E065A9BF7B62EC")
    ct, tag = sm4_gcm_encrypt(rfc_key, rfc_iv, rfc_aad, rfc_pt, 16)
    assert ct == rfc_ct, "RFC 8998 A.1 ciphertext mismatch"
    assert tag == rfc_tag, "RFC 8998 A.1 tag mismatch"
    return (rfc_key, rfc_iv, rfc_aad, rfc_pt, rfc_ct, rfc_tag)


def main():
    key = bytes.fromhex("0123456789ABCDEFFEDCBA9876543210")
    iv = bytes.fromhex("000102030405060708090A0B")
    aad = bytes.fromhex("FEEDFACEDEADBEEFFEEDFACEDEADBEEFABADDAD2")
    sm4_pt = bytes.fromhex("AAAAAAAABBBBBBBBCCCCCCCCDDDDDDDD"
                           "EEEEEEEEFFFFFFFFAAAAAAAABBBBBBBB")
    pt60 = bytes((0x10 + i) & 0xFF for i in range(60))
    rfc = self_check()

    cases = [
        # name, iv, aad, pt, tag_len
        ("V1", iv, b"", sm4_pt, 16),
        ("V2", iv, aad, b"", 16),
        ("V3", iv, aad, sm4_pt[:15], 8),
        ("V4", iv, b"", pt60, 12),
    ]

    L = []
    L.append("/*")
    L.append(" * SPDX-License-Identifier: Apache-2.0")
    L.append(" *")
    L.append(" * SM4-GCM vectors for the new sm4_alt.c API (2026-11-23).")
    L.append(" * Auto-generated by tests/scripts/gen_sm4_gcm_vectors.py.")
    L.append(" * Do not edit by hand.  Reference is a pure-Python SM4")
    L.append(" * (GB/T 32907) + GCM (SP800-38D), self-checked against the")
    L.append(" * published ECB KAT and RFC 8998 Appendix A.1.")
    L.append(" */")
    L.append("#ifndef CIPHER_VECTORS_SM4_GCM_H_")
    L.append("#define CIPHER_VECTORS_SM4_GCM_H_")
    L.append("")
    L.append("/* RFC 8998 A.1 SM4-GCM KAT (Linux testmgr sm4_gcm_tv_template). */")
    for n, v in zip(("KEY", "IV", "AAD", "PT", "CT", "TAG"), rfc):
        L.append(f'#define MT_SM4GCM_RFC_{n:<3s} "{hexstr(v)}"')
    L.append(f'#define MT_SM4GCM_RFC_TAGLEN {16}')
    L.append("")
    for name, c_iv, c_aad, c_pt, tag_len in cases:
        ct, tag = sm4_gcm_encrypt(key, c_iv, c_aad, c_pt, tag_len)
        L.append(f"/* {name}: aad={len(c_aad)}B pt={len(c_pt)}B tag={tag_len}B */")
        for n, v in (("KEY", key), ("IV", c_iv), ("AAD", c_aad), ("PT", c_pt),
                     ("CT", ct), ("TAG", tag)):
            L.append(f'#define MT_SM4GCM_{name}_{n:<3s} "{hexstr(v)}"')
        L.append(f'#define MT_SM4GCM_{name}_PTLEN {len(c_pt)}')
        L.append(f'#define MT_SM4GCM_{name}_AADLEN {len(c_aad)}')
        L.append(f'#define MT_SM4GCM_{name}_TAGLEN {tag_len}')
        L.append("")
    L.append("#endif /* CIPHER_VECTORS_SM4_GCM_H_ */")
    L.append("")

    text = "\n".join(L)
    OUT.write_text(text, encoding="utf-8", newline="\n")
    print(f"wrote {OUT} ({len(text)} bytes)")
    for name, c_iv, c_aad, c_pt, tag_len in cases:
        ct, tag = sm4_gcm_encrypt(key, c_iv, c_aad, c_pt, tag_len)
        print(f"  {name}: pt={len(c_pt)} aad={len(c_aad)} tag={tag_len} "
              f"ct={hexstr(ct)[:32]}... tag={hexstr(tag)}")


if __name__ == "__main__":
    main()

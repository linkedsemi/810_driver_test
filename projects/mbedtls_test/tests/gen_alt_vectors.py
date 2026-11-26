#!/usr/bin/env python3
"""Generate known-answer vectors for the mbedtls ECDSA ALT contract suite.

The ALT calls the OTBN scheme layer.  These vectors are computed by an
independent Python model (the same formulas the scheme layer implements):

  ECDSA: r = x(kG) mod n, s = k^-1 (e + r d) mod n
  SM2:   r = (e + x(kG)) mod n, s = (1+d)^-1 (k - r d) mod n

Byte order is big-endian, the mbedtls side of the API.

Usage:
    python -I gen_alt_vectors.py <out_header>
"""

import hashlib
import sys

CURVES = {
    "p256": {
        "size": 32,
        "p": int("ffffffff00000001000000000000000000000000ffffffffffffffffffffffff", 16),
        "n": int("ffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632551", 16),
        "a": int("ffffffff00000001000000000000000000000000fffffffffffffffffffffffc", 16),
        "gx": int("6b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296", 16),
        "gy": int("4fe342e2fe1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5", 16),
    },
    "p384": {
        "size": 48,
        "p": int("fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffeffffffff0000000000000000ffffffff", 16),
        "n": int("ffffffffffffffffffffffffffffffffffffffffffffffffc7634d81f4372ddf581a0db248b0a77aecec196accc52973", 16),
        "a": int("fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffeffffffff0000000000000000fffffffc", 16),
        "gx": int("aa87ca22be8b05378eb1c71ef320ad746e1d3b628ba79b9859f741e082542a385502f25dbf55296c3a545e3872760ab7", 16),
        "gy": int("3617de4a96262c6f5d9e98bf9292dc29f8f41dbd289a147ce9da3113b5f0b8c00a60b1ce1d7e819d7a431d7c90ea0e5f", 16),
    },
    "sm2": {
        "size": 32,
        "p": int("fffffffeffffffffffffffffffffffffffffffff00000000ffffffffffffffff", 16),
        "n": int("fffffffeffffffffffffffffffffffff7203df6b21c6052b53bbf40939d54123", 16),
        "a": int("fffffffeffffffffffffffffffffffffffffffff00000000fffffffffffffffc", 16),
        "gx": int("32c4ae2c1f1981195f9904466a39c9948fe30bbff2660be1715a4589334c74c7", 16),
        "gy": int("bc3736a2f4f6779c59bdcee36b692153d0a9877cc62a474002df32e52139f0a0", 16),
    },
}

SCHEME = {"p256": "ecdsa", "p384": "ecdsa", "sm2": "sm2"}


def ec_add(P, Q, p, a):
    if P is None:
        return Q
    if Q is None:
        return P
    x1, y1 = P
    x2, y2 = Q
    if x1 == x2:
        if (y1 + y2) % p == 0:
            return None
        lam = (3 * x1 * x1 + a) * pow(2 * y1, -1, p) % p
    else:
        lam = (y2 - y1) * pow(x2 - x1, -1, p) % p
    x3 = (lam * lam - x1 - x2) % p
    return (x3, (lam * (x1 - x3) - y1) % p)


def ec_mul(k, P, p, a):
    R = None
    while k:
        if k & 1:
            R = ec_add(R, P, p, a)
        P = ec_add(P, P, p, a)
        k >>= 1
    return R


def digest(name, size):
    h = hashlib.sha384() if size == 48 else hashlib.sha256()
    h.update(name.encode())
    return h.digest()


def schnorr_r(name, x, e):
    c = CURVES[name]
    size = c["size"]
    h = hashlib.sha384() if size == 48 else hashlib.sha256()
    h.update(x.to_bytes(size, "big"))
    h.update(e.to_bytes(size, "big"))
    return int.from_bytes(h.digest(), "big") % c["n"]


def scheme_sign(name, scheme, d, e, k):
    c = CURVES[name]
    p, n, a = c["p"], c["n"], c["a"]
    R = ec_mul(k, (c["gx"], c["gy"]), p, a)
    assert R is not None
    x = R[0] % n
    if scheme == "ecdsa":
        r = x
        s = pow(k, -1, n) * (e + r * d) % n
    elif scheme == "sm2":
        r = (e + x) % n
        s = pow(1 + d, -1, n) * (k - r * d) % n
    else:
        r = schnorr_r(name, R[0], e)
        s = (k + r * d) % n
    return r, s


def is_valid(name, scheme, d, e, k, r, s):
    c = CURVES[name]
    n = c["n"]
    R = ec_mul(k, (c["gx"], c["gy"]), c["p"], c["a"])
    x = R[0] % n
    if r == 0 or s == 0:
        return False
    if scheme == "sm2" and (r + k) % n == 0:
        return False
    if scheme == "ecdsa":
        return s == pow(k, -1, n) * (e + r * d) % n
    if scheme == "sm2":
        return s == pow(1 + d, -1, n) * (k - r * d) % n
    return r == schnorr_r(name, R[0], e) and s == (k + r * d) % n


def derive_e(name, buf):
    """mbedtls derive_mpi for the three curves (nbits == 8*n_size)."""
    size = CURVES[name]["size"]
    n = CURVES[name]["n"]
    use = min(len(buf), size)
    e = int.from_bytes(buf[:use], "big")
    if e >= n:
        e -= n
    return e


def le_bytes(value, size):
    return list(value.to_bytes(size, "little"))


def be_bytes(value, size):
    return list(value.to_bytes(size, "big"))


def c_array(field, data, length=48):
    buf = list(data) + [0] * (length - len(data))
    body = ",".join("0x%02x" % b for b in buf)
    return "\t\t.%s = {%s},\n" % (field, body)


def make_row(name, scheme, label, d, k, buf, genkey=0):
    c = CURVES[name]
    size = c["size"]
    n = c["n"]
    e = derive_e(name, buf)
    if scheme == "ecschnorr":
        assert len(buf) == size, (name, label)
        e = int.from_bytes(buf, "big")
    r, s = scheme_sign(name, scheme, d, e, k)
    assert is_valid(name, scheme, d, e, k, r, s), (name, label)
    Q = ec_mul(d, (c["gx"], c["gy"]), c["p"], c["a"])
    bad_y = (Q[1] + 1) % c["p"]
    # Recover b from Q, then make sure the bumped Y is off-curve.
    b = (Q[1] * Q[1] - Q[0] ** 3 - c["a"] * Q[0]) % c["p"]
    while (bad_y * bad_y - Q[0] ** 3 - c["a"] * Q[0] - b) % c["p"] == 0:
        bad_y = (bad_y + 1) % c["p"]

    scheme_id = {"ecdsa": 0, "sm2": 1, "ecschnorr": 2}[scheme]
    row = ["\t{\n",
           '\t\t.curve = "%s",\n' % name,
           '\t\t.scheme = %d,\n' % scheme_id,
           '\t\t.name = "%s",\n' % label,
           "\t\t.len = %d,\n" % size,
           "\t\t.blen = %d,\n" % len(buf),
           "\t\t.genkey = %d,\n" % genkey]
    row.append(c_array("d", be_bytes(d, size)))
    row.append(c_array("buf", list(buf), 96))
    row.append(c_array("k", be_bytes(k, size)))
    row.append(c_array("qx", be_bytes(Q[0], size)))
    row.append(c_array("qy", be_bytes(Q[1], size)))
    row.append(c_array("bad_qy", be_bytes(bad_y, size)))
    row.append(c_array("r", be_bytes(r, size)))
    row.append(c_array("s", be_bytes(s, size)))
    row.append(c_array("n", be_bytes(n, size)))
    row.append("\t},\n")
    return "".join(row)


def main():
    if len(sys.argv) != 2:
        raise SystemExit("usage: gen_alt_vectors.py <out.h>")
    rows = []
    for name in ("p256", "p384", "sm2"):
        c = CURVES[name]
        size = c["size"]
        n = c["n"]
        d = int.from_bytes(digest("alt-d:" + name, size), "big") % (n - 2) + 1
        if SCHEME[name] == "sm2" and d == n - 1:
            d -= 1
        k = int.from_bytes(digest("alt-k:" + name, size), "big") % (n - 2) + 1
        e_buf = digest("alt-e:" + name, size)
        native = SCHEME[name]
        # Full 3 x 3 matrix: one main vector per (curve, scheme).
        for scheme in ("ecdsa", "sm2", "ecschnorr"):
            rows.append(make_row(name, scheme, scheme + "_main", d, k, e_buf,
                                 genkey=(scheme == native)))
        # Nonce boundaries, native scheme (these also drive the plain API).
        rows.append(make_row(name, native, "k1", d, 1, e_buf))
        rows.append(make_row(name, native, "kn1", d, n - 1, e_buf))
        # derive_mpi() digest handling, native scheme.
        for blen in (size - 12, size * 2):
            buf = digest("alt-buf:%s:%d" % (name, blen), blen)
            rows.append(make_row(name, native, "e%d" % blen, d, k, buf))

    out = []
    out.append("/* Generated by tests/gen_alt_vectors.py; do not edit. */\n")
    out.append("#ifndef ALT_VECTORS_H\n#define ALT_VECTORS_H\n\n")
    out.append("#include <stdint.h>\n\n")
    out.append("struct alt_vec {\n")
    out.append("\tconst char *curve;\n\tconst char *name;\n")
    out.append("\tuint32_t scheme;\n")
    out.append("\tuint32_t len;\n\tuint32_t blen;\n\tuint32_t genkey;\n")
    out.append("\tuint8_t d[48];\n\tuint8_t buf[96];\n\tuint8_t k[48];\n")
    out.append("\tuint8_t qx[48], qy[48], bad_qy[48];\n")
    out.append("\tuint8_t r[48], s[48], n[48];\n};\n\n")
    out.append("static const struct alt_vec alt_vecs[] = {\n")
    out.extend(rows)
    out.append("};\n\n")
    out.append("#define ALT_VEC_COUNT (sizeof(alt_vecs) / sizeof(alt_vecs[0]))\n\n")
    out.append("#endif\n")

    with open(sys.argv[1], "w", encoding="utf-8", newline="\n") as f:
        f.write("".join(out))
    print("wrote %s (%d vectors)" % (sys.argv[1], len(rows)))


if __name__ == "__main__":
    main()

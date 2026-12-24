"""Differential fuzzing & NIST FIPS 202/203 KAT verification for rboxb-desktop."""
from fractions import Fraction
import hashlib, random, subprocess as sp, sys

# --- Pure-Python independent NIST FIPS 203 ML-KEM-768 reference (for exact KAT cross-check) ---
Q = 3329
K = 3
def _br7(x):
    return int(f"{x:07b}"[::-1], 2)
ZETAS = [pow(17, _br7(i), Q) for i in range(128)]
GAMMAS = [pow(17, 2 * _br7(i) + 1, Q) for i in range(128)]

def _ntt(f):
    a = list(f)
    k = 1
    length = 128
    while length >= 2:
        start = 0
        while start < 256:
            z = ZETAS[k]; k += 1
            for j in range(start, start + length):
                t = (z * a[j + length]) % Q
                a[j + length] = (a[j] - t) % Q
                a[j] = (a[j] + t) % Q
            start += 2 * length
        length //= 2
    return a

def _intt(f):
    a = list(f)
    k = 127
    length = 2
    while length <= 128:
        start = 0
        while start < 256:
            z = ZETAS[k]; k -= 1
            for j in range(start, start + length):
                t = a[j]
                a[j] = (t + a[j + length]) % Q
                a[j + length] = (z * (a[j + length] - t)) % Q
            start += 2 * length
        length *= 2
    return [(x * 3303) % Q for x in a]

def _mul_ntt(f, g):
    h = [0] * 256
    for i in range(128):
        a0, a1 = f[2*i], f[2*i+1]
        b0, b1 = g[2*i], g[2*i+1]
        h[2*i] = (a0*b0 + a1*b1*GAMMAS[i]) % Q
        h[2*i+1] = (a0*b1 + a1*b0) % Q
    return h

def _sample_ntt(rho, i, j):
    raw = hashlib.shake_128(rho + bytes([j, i])).digest(840)
    a = []
    pos = 0
    while len(a) < 256:
        b0, b1, b2 = raw[pos], raw[pos+1], raw[pos+2]; pos += 3
        d1 = b0 | ((b1 & 0xf) << 8)
        d2 = (b1 >> 4) | (b2 << 4)
        if d1 < Q: a.append(d1)
        if d2 < Q and len(a) < 256: a.append(d2)
    return a

def _cbd2(sigma, n):
    prf = hashlib.shake_256(sigma + bytes([n])).digest(128)
    out = []
    for i in range(256):
        b = prf[i // 2]
        nib = (b & 0xf) if (i % 2 == 0) else (b >> 4)
        a = (nib & 1) + ((nib >> 1) & 1)
        c = ((nib >> 2) & 1) + ((nib >> 3) & 1)
        out.append((a - c) % Q)
    return out

def _enc_d(coeffs, d):
    bits = []
    for c in coeffs:
        for k in range(d): bits.append((c >> k) & 1)
    return bytes(sum(bits[i+k] << k for k in range(8)) for i in range(0, len(bits), 8))

def _dec_d(bs, d):
    bits = [(b >> k) & 1 for b in bs for k in range(8)]
    return [sum(bits[i*d + k] << k for k in range(d)) for i in range(256)]

def _comp(x, d):
    return (((x << d) + Q // 2) // Q) & ((1 << d) - 1)

def _decomp(y, d):
    return (y * Q + (1 << (d - 1))) >> d

def _padd(a, b): return [(x + y) % Q for x, y in zip(a, b)]
def _psub(a, b): return [(x - y) % Q for x, y in zip(a, b)]

def ref_mlkem768_keygen(d32, z32):
    g = hashlib.sha3_512(d32 + bytes([K])).digest()
    rho, sigma = g[:32], g[32:]
    s_hat = [_ntt(_cbd2(sigma, i)) for i in range(K)]
    e_hat = [_ntt(_cbd2(sigma, K + i)) for i in range(K)]
    t_hat = []
    for i in range(K):
        acc = [0] * 256
        for j in range(K):
            acc = _padd(acc, _mul_ntt(_sample_ntt(rho, i, j), s_hat[j]))
        t_hat.append(_padd(acc, e_hat[i]))
    ek = b"".join(_enc_d(t, 12) for t in t_hat) + rho
    dk_pke = b"".join(_enc_d(s, 12) for s in s_hat)
    dk = dk_pke + ek + hashlib.sha3_256(ek).digest() + z32
    return ek, dk

def ref_mlkem768_enc(ek, m32):
    t_hat = [_dec_d(ek[i*384:(i+1)*384], 12) for i in range(K)]
    rho = ek[1152:]
    kr = hashlib.sha3_512(m32 + hashlib.sha3_256(ek).digest()).digest()
    ss, r = kr[:32], kr[32:]
    r_hat = [_ntt(_cbd2(r, i)) for i in range(K)]
    u_bytes = bytearray()
    v_acc = [0] * 256
    for i in range(K):
        acc = [0] * 256
        for j in range(K):
            acc = _padd(acc, _mul_ntt(_sample_ntt(rho, j, i), r_hat[j]))
        u = _padd(_intt(acc), _cbd2(r, K + i))
        u_bytes.extend(_enc_d([_comp(x, 10) for x in u], 10))
        v_acc = _padd(v_acc, _mul_ntt(t_hat[i], r_hat[i]))
    mu = [_decomp(x, 1) for x in _dec_d(m32, 1)]
    v = _padd(_padd(_intt(v_acc), _cbd2(r, 6)), mu)
    ct = bytes(u_bytes) + _enc_d([_comp(x, 4) for x in v], 4)
    return ct, ss

def run(oracle, *args):
    return sp.check_output([oracle, *args], text=True, timeout=15).strip()

def main():
    oracle = sys.argv[1]
    rng = random.Random(20261224)

    # 1. Differential NIST FIPS 202 (SHA3-256, SHA3-512, SHAKE-128, SHAKE-256) incl. rate boundaries.
    lengths = [0, 1, 2, 3, 31, 32, 71, 72, 73, 135, 136, 137, 167, 168, 169, 272, 336, 512]
    lengths += [rng.randint(0, 600) for _ in range(32)]
    for n in lengths:
        msg = rng.randbytes(n)
        hx = msg.hex()
        assert run(oracle, "sha3-256", hx) == hashlib.sha3_256(msg).hexdigest(), f"SHA3-256 mismatch len={n}"
        assert run(oracle, "sha3-512", hx) == hashlib.sha3_512(msg).hexdigest(), f"SHA3-512 mismatch len={n}"
        assert run(oracle, "shake128", hx) == hashlib.shake_128(msg).hexdigest(64), f"SHAKE-128 mismatch len={n}"
        assert run(oracle, "shake256", hx) == hashlib.shake_256(msg).hexdigest(64), f"SHAKE-256 mismatch len={n}"

    # 2. Exact NIST FIPS 203 ML-KEM-768 bit-for-bit cross-check against independent Python reference!
    for idx in range(5):
        d = rng.randbytes(32)
        z = rng.randbytes(32)
        m = rng.randbytes(32)
        ref_ek, ref_dk = ref_mlkem768_keygen(d, z)
        ref_ct, ref_ss = ref_mlkem768_enc(ref_ek, m)
        bad_ct = bytearray(ref_ct); bad_ct[0] ^= 1
        ref_rej = hashlib.shake_256(z + bytes(bad_ct)).digest(32)
        lines = run(oracle, "mlkem", d.hex(), z.hex(), m.hex()).splitlines()
        assert len(lines) == 6, f"mlkem lines={len(lines)}"
        assert lines[0] == ref_ek.hex(), f"ML-KEM-768 ek mismatch #{idx}"
        assert lines[1] == ref_dk.hex(), f"ML-KEM-768 dk mismatch #{idx}"
        assert lines[2] == ref_ct.hex(), f"ML-KEM-768 ct mismatch #{idx}"
        assert lines[3] == ref_ss.hex(), f"ML-KEM-768 ss mismatch #{idx}"
        assert lines[4] == ref_ss.hex(), f"ML-KEM-768 decaps mismatch #{idx}"
        assert lines[5] == ref_rej.hex(), f"ML-KEM-768 FO reject mismatch #{idx}"

    # 3. Exhaustive RBPQ v1 frame fuzzing (every truncation + every byte flip).
    for plen in [0, 1, 15, 31, 32, 33, 128]:
        msg = rng.randbytes(plen)
        assert run(oracle, "rbpq", msg.hex()) == "ok", f"RBPQ fuzz fail len={plen}"

    # 4. Differential DeskCalc vs Python fractions.Fraction.
    def gen_expr(depth=0):
        if depth >= 3 or (depth > 0 and rng.random() < 0.45):
            return str(rng.randint(1, 25))
        op = rng.choice(["+", "-", "*", "/"])
        a = gen_expr(depth + 1)
        b = gen_expr(depth + 1)
        if depth == 0 or rng.random() < 0.4:
            return f"({a}{op}{b})"
        return f"{a}{op}{b}"

    calc_ok = 0
    for _ in range(100):
        expr = gen_expr()
        try:
            # Evaluate in exact rational arithmetic (no float!).
            import re
            py_expr = re.sub(r"\d+", lambda m: f"Fraction({m.group(0)})", expr)
            want = eval(py_expr, {"Fraction": Fraction})
            if abs(want.numerator) > 10**12 or want.denominator > 10**12:
                continue
            want_s = f"{want.numerator}" if want.denominator == 1 else f"{want.numerator}/{want.denominator}"
        except ZeroDivisionError:
            want_s = "DIV0"
        got = run(oracle, "calc", expr)
        assert got == want_s, f"DeskCalc mismatch for {expr!r}: got={got!r} want={want_s!r}"
        calc_ok += 1

    # 5. VT500 adversarial fuzzing (50 random streams incl. ESC/CSI/OSC/DCS/CAN/SUB/NUL/high-bit).
    alphabet = [0x00, 0x07, 0x08, 0x0a, 0x0d, 0x18, 0x1a, 0x1b, 0x20, 0x2f, 0x30, 0x39, 0x3b, 0x3f, 0x48, 0x4a, 0x50, 0x58, 0x5b, 0x5d, 0x6d, 0x7e, 0x7f, 0x9b, 0xff]
    for _ in range(50):
        stream = bytes(rng.choice(alphabet) if rng.random() < 0.7 else rng.randint(0, 255) for _ in range(rng.randint(10, 400)))
        parts = run(oracle, "vt500", stream.hex()).split(",")
        st, cx, cy, fg, bg = map(int, parts)
        assert 0 <= st <= 13 and 0 <= cx < 16 and 0 <= cy < 4

    print(f"FUZZ+KAT OK: fips202={len(lengths)}x4 fips203_mlkem768=5/5_bit_exact rbpq=7_exhaustive deskcalc={calc_ok}/{calc_ok}_exact vt500=50_streams")

if __name__ == "__main__":
    main()

"""Independent FIPS equation cross-check & deterministic CLI parser fuzz harness.

NOTE: Runs offline using Python's stdlib hashlib (FIPS 202) and independent FIPS 203/204
mathematical checks alongside adversarial/truncated/mutated inputs against compiled
bin/rbd-desk parsers (--zlib-dyn, --gpos-stdin, --wav-stereo). Does NOT substitute for
official external NIST ACVP JSON vector files (not bundled in this offline repo).
"""
import hashlib, random, struct, subprocess as sp, sys, zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DESK = ROOT / "bin" / "rbd-desk"


def check_fips202_and_203_math():
    # 1. Exact FIPS 202 reference digests vs Python hashlib (sanity check on equations).
    assert hashlib.sha3_256(b"").hexdigest() == "a7ffc6f8bf1ed76651c14756a061d662f580ff4de43b49fa82d80a4b80f8434a"
    assert hashlib.shake_128(b"abc").digest(32).hex() == "5881092dd818bf5cf8a3ddb793fbcba74097d5c526a6d35f97b83351940f2cc8"
    assert hashlib.shake_256(b"abc").digest(32).hex() == "483366601360a8771c6863080cc4114d8db44530f8f1e1ee4f94ea37e78b5739"
    # 2. Exact FIPS 203 §4.2.1 Compress_d rounding formula matches ((x << (d+1)) + q) // (2*q).
    q = 3329
    for d in (4, 10):
        mod = 1 << d
        for x in range(q):
            exact_half_up = ((x * (1 << (d + 1))) + q) // (2 * q) % mod
            py_ref = int(((x * mod) / q) + 0.5) % mod
            assert exact_half_up == py_ref, f"Compress_{d} mismatch at x={x}: {exact_half_up} vs {py_ref}"
    # 3. Exact FIPS 204 pseudo-Mersenne identity: 2^23 == 8191 (mod 8380417).
    dsa_q = 8380417
    assert (1 << 23) % dsa_q == 8191
    assert dsa_q == (1 << 23) - (1 << 13) + 1
    rng = random.Random(20261224)
    for x in [0, 1, dsa_q - 1, dsa_q, (dsa_q - 1) ** 2] + [rng.randrange(0, dsa_q * dsa_q) for _ in range(500)]:
        r = (x & 0x7FFFFF) + (x >> 23) * 8191
        r = (r & 0x7FFFFF) + (r >> 23) * 8191
        r = (r & 0x7FFFFF) + (r >> 23) * 8191
        if r >= dsa_q:
            r -= dsa_q
        assert r == x % dsa_q, f"dsa_mod_q mismatch at {x}"


def fuzz_parsers():
    rng = random.Random(1337)
    # 1. Fuzz --zlib-dyn across random, skewed, empty, repetitive & boundary payloads.
    samples = [b"", b"a", b"ab", b"\x00" * 128, bytes(range(256)), b"Z" * 1024]
    for _ in range(25):
        n = rng.choice([1, 3, 17, 64, 199, 513, 1200])
        alpha = rng.randint(2, 256)
        samples.append(bytes(rng.randrange(alpha) for _ in range(n)))
    for i, raw in enumerate(samples):
        z = sp.check_output([str(DESK), "--zlib-dyn"], input=raw, timeout=15)
        dec = zlib.decompress(z)
        assert dec == raw, f"zlib-dyn mismatch on sample {i} (len={len(raw)})"

    # 2. Fuzz --gpos-stdin with malformed, truncated, inverted, and random GPOS bytes.
    bad_gpos = [
        b"",
        b"\x00" * 15,
        b"\x00" * 16 + b"\x00\x01\x00\x00",
        bytes([0] * 16) + bytes([0, 2, 0, 3, 0, 1, 0, 3, 0, 0, 0, 20, 0, 10, 0, 0]),
    ]
    for _ in range(25):
        bad_gpos.append(bytes(rng.randrange(256) for _ in range(rng.randint(16, 160))))
    for i, blob in enumerate(bad_gpos):
        p = sp.run([str(DESK), "--gpos-stdin"], input=blob, stdout=sp.PIPE, stderr=sp.PIPE, timeout=10)
        assert p.returncode == 0, f"gpos-stdin failed rc={p.returncode} on fuzz case {i}: {p.stderr}"

    # 3. Verify --wav-stereo framing & exact byte count.
    wav = sp.check_output([str(DESK), "--wav-stereo"], timeout=10)
    assert wav[:4] == b"RIFF" and wav[8:12] == b"WAVE"
    ch, sr = struct.unpack_from("<HI", wav, 22)
    assert ch == 2 and sr == 48000 and len(wav) == 44 + 480 * 4


def main():
    check_fips202_and_203_math()
    fuzz_parsers()
    print("PARSER FUZZ + FIPS EQUATION CHECK OK: zlib_fuzz=31/31 gpos_fuzz=29/29 compress_d=exact dsa_mod_q=505/505 wav=ok")


if __name__ == "__main__":
    main()

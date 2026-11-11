"""Ground-truth tests for the KDX crypto model.

Every vector here was captured from the original KDX server 1.620 by hooking its
own Twofish/SHA-1 routines during a real guest login (see docs/protocol.md).
The `twofish` backend is optional; cipher tests skip cleanly without it.
"""
import hashlib
import pytest

from kdxproto import obfuscation, handshake
from kdxproto.twofish_kdx import (
    KAT_KEY, KAT_PLAINTEXT, KAT_CIPHERTEXT, lcg_next, LCG_MULT, LCG_ADD,
)

# Guest (empty-password) session key recovered from twofish_setkey in the trace.
KEY = bytes.fromhex("da39a3eecaaebe6e5e6b4b0dba8e29ba3255bfef18a2b5c495601890afd80709")

# Nonce triples from the two directions (session+0x68 vs session+0x74).
NONCES_IN = ["aa9803a3", "fd247a1e", "61099903"]
NONCES_OUT = ["008803a3", "fd247891", "c03ae76b"]


def _w(hexstr):
    return bytes.fromhex(hexstr)


def _twofish():
    try:
        from kdxproto.backend import load
        return load()
    except Exception as e:  # noqa: BLE001
        pytest.skip(f"no Twofish backend: {e}")


# --- key / hash model (no cipher needed) -----------------------------------

def test_guest_key_contains_sha1_empty():
    # SHA1("") words sit at key positions 0,2,4,6,7.
    sha1_empty = hashlib.sha1(b"").digest()
    kw = [KEY[i:i + 4] for i in range(0, 32, 4)]
    hw = [sha1_empty[i:i + 4] for i in range(0, 20, 4)]
    assert [kw[0], kw[2], kw[4], kw[6], kw[7]] == hw


def test_confirm_digest_incoming():
    d = handshake.confirm_digest(KEY, [_w(x) for x in NONCES_IN])
    assert d.hex() == "00f15a09f378c578766530ea2a7fc7c195406331"


def test_confirm_digest_outgoing():
    d = handshake.confirm_digest(KEY, [_w(x) for x in NONCES_OUT])
    assert d.hex() == "26ab20d9affd6d3dc489e58afc4890b7a64ef18b"


# --- obfuscation PRNG -------------------------------------------------------

def test_prng_recurrence_matches_live_message():
    """Recover the keystream from the real 44-byte confirm message and check it
    follows x <- 2*x + 0x4878 in the byte-swapped domain, word 0 untouched."""
    tf = _twofish()
    digest16 = _w("26ab20d9affd6d3dc489e58afc4890b7")
    enc = tf(KEY).encrypt(digest16)
    sent = _w("d592e7f67f1810624acee847229ca1f8")  # first 16 bytes on the wire
    ew = [int.from_bytes(enc[i:i + 4], "little") for i in range(0, 16, 4)]
    sw = [int.from_bytes(sent[i:i + 4], "little") for i in range(0, 16, 4)]
    ks = [ew[i] ^ sw[i] for i in range(4)]
    assert ks[0] == 0  # word 0 carries the cipher output unmodified
    for i in (1, 2):
        lhs = obfuscation.bswap32(ks[i + 1])
        rhs = (2 * obfuscation.bswap32(ks[i]) + obfuscation.STEP_ADD) & obfuscation.MASK
        assert lhs == rhs


def test_prng_apply_is_involution():
    words = [0x11111111, 0x22222222, 0x33333333, 0x44444444]
    seed = 0xdeadbeef
    once = obfuscation.apply(list(words), seed)
    twice = obfuscation.apply(list(once), seed)
    assert words[0] == once[0]  # word 0 never changes
    assert twice == words       # XOR stream is its own inverse


# --- cipher KAT and live record vectors ------------------------------------

def test_twofish_kat():
    tf = _twofish()
    assert tf(KAT_KEY).encrypt(KAT_PLAINTEXT).hex() == KAT_CIPHERTEXT.hex()


@pytest.mark.parametrize("pt,ct", [
    ("00f15a09f378c578766530ea2a7fc7c1", "c1cccac2f74a4435d7b10e8c753342c9"),
    ("da39a3eecaaebe6e5e6b4b0dba8e29ba", "17e195b0213c8822528cdb6cc2227bc6"),
])
def test_twofish_live_pairs(pt, ct):
    tf = _twofish()
    assert tf(KEY).encrypt(_w(pt)).hex() == ct


def test_twofish_decrypt_pair():
    tf = _twofish()
    assert tf(KEY).decrypt(_w("8cae70dfefe4088552a4cc91338b3ac8")).hex() == \
        "6e717d34e152da0482a501caa6992e60"


# --- LCG padding ------------------------------------------------------------

def test_lcg_constants_and_step():
    assert (LCG_MULT, LCG_ADD) == (0x41C64E6D, 0x3039)
    assert lcg_next(1) == (1 * 0x41C64E6D + 0x3039) & 0xFFFFFFFF

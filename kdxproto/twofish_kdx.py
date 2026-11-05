"""KDX record-layer crypto primitives.

The KDX record cipher is standard Twofish with a 256-bit key (confirmed against
the official Twofish known-answer vector using the original server binary as an
oracle). This module wraps a Twofish implementation and the KDX record framing.

Any vetted Twofish library can be substituted for `block_encrypt`/`block_decrypt`;
blocks are 16 bytes and words are loaded little-endian, exactly as the reference
Twofish specification defines.
"""

from __future__ import annotations

# LCG used to pad the final partial block of a record (ANSI C rand parameters).
LCG_MULT = 0x41C64E6D
LCG_ADD = 0x3039


def lcg_next(state: int) -> int:
    """Advance the padding LCG one step (32-bit)."""
    return (state * LCG_MULT + LCG_ADD) & 0xFFFFFFFF


# Placeholder hooks. Wire these to a Twofish implementation (e.g. a maintained
# pure-Python port, or a C extension). The KDX cipher is standard, so a correct
# Twofish-256 passes the project's known-answer test in tests/.
def block_encrypt(ctx, block16: bytes) -> bytes:  # pragma: no cover - interface
    raise NotImplementedError("attach a Twofish-256 ECB block encrypt")


def block_decrypt(ctx, block16: bytes) -> bytes:  # pragma: no cover - interface
    raise NotImplementedError("attach a Twofish-256 ECB block decrypt")


# Known-answer vector the attached Twofish must satisfy (official Twofish ECB,
# 256-bit all-zero key, all-zero plaintext). Verified equal to the original
# KDX server's own output.
KAT_KEY = bytes(32)
KAT_PLAINTEXT = bytes(16)
KAT_CIPHERTEXT = bytes.fromhex("57ff739d4dc92c1bd7fc01700cc8216f")

"""KDX handshake: key confirmation.

Both peers derive a 256-bit Twofish key (for a guest / empty password it is
SHA1("") spread over 32 bytes with three constant words; docs/protocol.md has the
rule for other passwords).  Neither side transmits the key.  Instead each proves it
by sending Twofish( SHA1( interleave(key, nonces) ) ), where the three 32-bit
nonces come from the preceding 36-byte hello messages (one direction uses the
nonce triple at session+0x68, the other the triple at session+0x74).

The interleave weaves the eight key words with the three nonce words as:

    k0 n0 k1 k2 n1 k3 k4 n2 k5 k6 k7      (11 words = 44 bytes)

SHA-1 of those 44 bytes gives a 20-byte digest; the first 16 bytes are one
Twofish block.  On send, that block becomes word 0 of the message and the
remaining words are then run through the obfuscation PRNG (see obfuscation.py).
"""
from __future__ import annotations
import hashlib

# word-interleave positions: True = next key word, False = next nonce word
_PATTERN = (True, False, True, True, False, True, True, False, True, True, True)


def interleave(key32: bytes, nonces) -> bytes:
    """Weave the 32-byte key with three 4-byte nonce words into 44 bytes."""
    assert len(key32) == 32 and len(nonces) == 3
    kw = [key32[i:i + 4] for i in range(0, 32, 4)]
    nw = [bytes(n) if not isinstance(n, int) else n.to_bytes(4, "little") for n in nonces]
    out, ki, ni = [], 0, 0
    for take_key in _PATTERN:
        if take_key:
            out.append(kw[ki]); ki += 1
        else:
            out.append(nw[ni]); ni += 1
    return b"".join(out)


def confirm_digest(key32: bytes, nonces) -> bytes:
    """The 20-byte SHA-1 key-confirmation digest."""
    return hashlib.sha1(interleave(key32, nonces)).digest()

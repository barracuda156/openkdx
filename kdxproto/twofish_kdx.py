"""KDX record-layer crypto primitives.

The KDX record cipher is standard Twofish with a 256-bit key, confirmed against
the official Twofish ECB known-answer vector using the original server binary as
an oracle.  Blocks are 16 bytes, words little-endian.  Any vetted Twofish works;
`kdxproto.backend.load()` returns one when the `twofish` package is installed.

What is proven about the record frame (server builder at 0x80863B4):
  * A record is a 16-byte header block encrypted first, then the body encrypted
    block-by-block in ECB.
  * The final partial body block is zero-extended and its tail filled from an
    ANSI-C LCG (`x = x*0x41C64E6D + 0x3039`) seeded from the record length,
    then that block is encrypted too.
  * The session object carries the sanity magic 0x2AA24AEC at offset 0.
  * Body fields are (id, length, bytes) tuples; e.g. the first server record
    carries id 2, length 10, "New Server" and the version 1620 (0x654).

Still open: the exact header-block field layout (it is additionally scrambled,
so a raw decrypt of the header does not read as plain type+length yet).
"""
from __future__ import annotations

# ANSI-C LCG used to pad the final partial block of a record.
LCG_MULT = 0x41C64E6D
LCG_ADD = 0x3039
MASK32 = 0xFFFFFFFF

# Session-object sanity magic (checked all over the server before use).
OBJ_MAGIC = 0x2AA24AEC

# Official Twofish ECB KAT (256-bit all-zero key, all-zero plaintext); equal to
# the original KDX server's own output, proving the cipher is unmodified.
KAT_KEY = bytes(32)
KAT_PLAINTEXT = bytes(16)
KAT_CIPHERTEXT = bytes.fromhex("57ff739d4dc92c1bd7fc01700cc8216f")


def lcg_next(state: int) -> int:
    """Advance the padding LCG one step (32-bit)."""
    return (state * LCG_MULT + LCG_ADD) & MASK32


def pad_final_block(partial: bytes, length_seed: int) -> bytes:
    """Zero-extend a short final body block and fill the tail from the LCG.

    The server computes one LCG word from the record length and writes it across
    the padding words of the final block before encrypting it.
    """
    assert 0 <= len(partial) < 16
    pad_word = lcg_next(length_seed)
    filler = pad_word.to_bytes(4, "little") * 4
    return (partial + filler)[:16]

"""KDX handshake message obfuscation.

The 36- and 44-byte handshake messages are scrambled by a tiny word PRNG before
being put on the wire (server builder at 0x808751c / parser at 0x8085a04).

Algorithm, recovered from the binary and verified against a live capture:

    seed = field78 ^ 0x201F7790          # a per-connection 32-bit value
    x = seed
    for each message word w[1], w[2], ... (word 0 is left untouched):
        x = (2 * x + 0x4878) & 0xFFFFFFFF
        w[i] ^= bswap32(x)

`bswap32` is a byte reversal: the PRNG state advances in big-endian order while
the message words are little-endian, so the stream word XORed in is the byte
reverse of the state.  Word 0 of the message is never touched (it carries, for a
key-confirmation message, the first Twofish-encrypted block unmodified).
"""
from __future__ import annotations

MIX_XOR = 0x201F7790   # folded into the seed
STEP_ADD = 0x4878      # x <- 2*x + STEP_ADD
MASK = 0xFFFFFFFF


def bswap32(x: int) -> int:
    return int.from_bytes((x & MASK).to_bytes(4, "big"), "little")


def keystream(seed: int, nwords: int):
    """Yield `nwords` little-endian stream words for message words 1..nwords."""
    x = seed & MASK
    for _ in range(nwords):
        x = (2 * x + STEP_ADD) & MASK
        yield bswap32(x)


def apply(words, seed: int):
    """XOR the PRNG stream into words[1:] in place; words[0] is untouched.

    `words` is a list of 32-bit little-endian integers.  The same routine both
    obfuscates (on send) and de-obfuscates (on receive) because it is a pure XOR.
    """
    for i, k in zip(range(1, len(words)), keystream(seed, len(words) - 1)):
        words[i] ^= k
    return words


def seed_from_field(field78: int) -> int:
    return (field78 ^ MIX_XOR) & MASK

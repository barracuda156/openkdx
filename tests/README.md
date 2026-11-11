# Tests

`test_vectors.py` checks the `kdxproto` crypto model against ground truth captured
from the original KDX server 1.620 during a real guest login (the server's own
Twofish/SHA-1 routines were hooked; see `docs/protocol.md`).

Run:

    python3 -m pytest tests/ -q

The Twofish cipher checks need a Twofish backend (`pip install twofish`); they
skip cleanly if none is present.  The key/hash/PRNG checks need nothing extra.

"""openkdx: clean-room reference for the Haxial KDX wire protocol.

Submodules:
  twofish_kdx  record-layer crypto primitives (Twofish-256, SHA-1, framing, LCG)
  obfuscation  the handshake message word-XOR PRNG
  handshake    key-confirmation construction (interleave + SHA-1 + Twofish)
  backend      optional Twofish backend loader (uses the `twofish` C binding)
"""

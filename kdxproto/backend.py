"""Optional Twofish backend.

The KDX record cipher is standard Twofish-256 (proven against the official ECB
known-answer vector using the original binary as an oracle), so any correct
Twofish works.  This loader uses the `twofish` C binding when present.  That
package still imports the `imp` module, which was removed in Python 3.12, so a
minimal shim is installed first.  If no backend is available, `load()` raises so
callers (and tests) can skip gracefully.
"""
from __future__ import annotations


def _install_imp_shim() -> None:
    import sys
    if "imp" in sys.modules:
        return
    import types
    import importlib.machinery

    imp = types.ModuleType("imp")

    def find_module(name, path=None):
        spec = importlib.machinery.PathFinder().find_spec(name, path)
        if not spec:
            raise ImportError(name)
        return (None, spec.origin, ("", "", 0))

    imp.find_module = find_module
    sys.modules["imp"] = imp


def load():
    """Return a callable `make(key32) -> cipher` with `.encrypt`/`.decrypt`."""
    _install_imp_shim()
    from twofish import Twofish  # type: ignore
    return Twofish

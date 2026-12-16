"""OS tools use the verified SDK release's signature implementation."""
from pinned_tools import released_module

_impl = released_module("sdk", "sdk/tools/ed25519.py")
public_key = _impl.public_key
sign = _impl.sign
verify = _impl.verify

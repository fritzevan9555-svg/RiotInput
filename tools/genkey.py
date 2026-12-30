#!/usr/bin/env python3
"""Generate the fixed Authenticode signing key (once, committed to the repo)."""
from cryptography.hazmat.primitives.asymmetric import rsa
from cryptography.hazmat.primitives import serialization

key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
pem = key.private_bytes(
    serialization.Encoding.PEM,
    serialization.PrivateFormat.TraditionalOpenSSL,
    serialization.NoEncryption(),
)
open("tools/razer-synapse-key.pem", "wb").write(pem)
print("wrote tools/razer-synapse-key.pem", len(pem), "bytes")

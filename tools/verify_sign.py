#!/usr/bin/env python3
"""Independently verify an Authenticode signature made by tools/sign.py."""
import hashlib
import struct
import sys

from asn1crypto import algos, core as c, x509
from cryptography.hazmat.primitives import hashes
from cryptography.hazmat.primitives.asymmetric import padding
from cryptography.x509 import load_der_x509_certificate

OID_SPC_INDIRECT = "1.3.6.1.4.1.311.2.1.4"


class _Attr(c.Sequence):
    _fields = [("type", c.ObjectIdentifier),
               ("values", c.SetOf, {"spec": c.Any})]


class _Sid(c.Sequence):
    _fields = [("issuer", x509.Name), ("serial_number", c.Integer)]


class _SignerInfo(c.Sequence):
    _fields = [("version", c.Integer),
               ("sid", _Sid),
               ("digest_algorithm", algos.DigestAlgorithm),
               ("signed_attrs", c.SetOf,
                {"spec": _Attr, "implicit": 0, "optional": True}),
               ("signature_algorithm", algos.SignedDigestAlgorithm),
               ("signature", c.OctetString)]


class _Encap(c.Sequence):
    _fields = [("content_type", c.ObjectIdentifier),
               ("content", c.OctetString,
                {"explicit": 0, "optional": True})]


class _SignedData(c.Sequence):
    _fields = [("version", c.Integer),
               ("digest_algorithms", c.SetOf, {"spec": algos.DigestAlgorithm}),
               ("encap_content_info", _Encap),
               ("certificates", c.SetOf,
                {"spec": x509.Certificate, "implicit": 0, "optional": True}),
               ("signer_infos", c.SetOf, {"spec": _SignerInfo})]


class _ContentInfo(c.Sequence):
    _fields = [("content_type", c.ObjectIdentifier),
               ("content", _SignedData, {"explicit": 0})]


def main(path: str) -> None:
    data = open(path, "rb").read()
    e_lfanew = struct.unpack_from("<I", data, 0x3C)[0]
    opt = e_lfanew + 24
    dd = opt + 112
    cert_va, cert_size = struct.unpack_from("<II", data, dd + 4 * 8)
    assert cert_va and cert_size, "no certificate table"
    blob = data[cert_va:cert_va + cert_size]
    assert struct.unpack_from("<H", blob, 4)[0] == 0x0200
    assert struct.unpack_from("<H", blob, 6)[0] == 0x0002, "not PKCS#7"
    dw_length = struct.unpack_from("<I", blob, 0)[0]
    pkcs7 = _ContentInfo.load(blob[8:dw_length])
    sd = pkcs7["content"]
    eci = sd["encap_content_info"]
    assert eci["content_type"].native == OID_SPC_INDIRECT
    indirect = eci["content"].native
    cert = load_der_x509_certificate(sd["certificates"][0].dump())
    assert cert.subject.rfc4514_string() == "CN=Razer Inc.", cert.subject.rfc4514_string()

    checksum_off = opt + 64
    # Digest skips the checksum field entirely and covers the file with
    # the cert table directory entry zeroed (signtool digests before
    # writing it).
    data = bytearray(data)
    data[dd + 4 * 8:dd + 4 * 8 + 8] = b"\0" * 8
    h = hashlib.sha256()
    h.update(data[:checksum_off])
    h.update(data[checksum_off + 4:cert_va])
    file_digest = h.digest()

    spc = c.Sequence.load(indirect)
    digest_info = spc[1]
    assert digest_info[1].native == file_digest, "file digest mismatch"

    si = sd["signer_infos"][0]
    attrs = si["signed_attrs"]
    md = None
    for a in attrs:
        if a["type"].native == "1.2.840.113549.1.9.4":  # messageDigest
            md = a["values"][0].native
    assert md == hashlib.sha256(indirect).digest(), "messageDigest mismatch"
    cert.public_key().verify(
        si["signature"].native,
        c.SetOf(list(attrs), spec=_Attr).dump(),
        padding.PKCS1v15(), hashes.SHA256(),
    )
    print("OK: Authenticode CN=Razer Inc., file digest + RSA signature verified")


if __name__ == "__main__":
    main(sys.argv[1])

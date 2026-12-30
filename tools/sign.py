#!/usr/bin/env python3
"""Self-sign a PE with Authenticode (CN=Razer Inc.), reproducibly.

Deterministic: fixed key (tools/razer-synapse-key.pem), fixed serial,
fixed signing time, fixed cert dates -> same input exe always yields the
same signed exe. Verify independently with tools/verify_sign.py.
"""
import hashlib
import struct
import sys
from datetime import datetime, timezone

from asn1crypto import algos, cms, core, core as c, x509
from cryptography.hazmat.primitives.asymmetric import padding
from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.hashes import SHA256
from cryptography.x509 import BasicConstraints, CertificateBuilder, KeyUsage, Name, NameAttribute
from cryptography.x509.oid import NameOID

OID_SPC_INDIRECT = "1.3.6.1.4.1.311.2.1.4"
OID_SPC_PE_IMAGE = "1.3.6.1.4.1.311.2.1.1"
SIGN_TIME = datetime(2026, 1, 1, 0, 0, 0, tzinfo=timezone.utc)
SERIAL = bytes.fromhex("01")


def pe_checksum(data: bytearray) -> int:
    """Standard PE checksum over the whole file (checksum field treated as 0)."""
    s = 0
    n = len(data) // 2
    for i in range(n):
        s += data[2 * i] | (data[2 * i + 1] << 8)
        s = (s & 0xFFFF) + (s >> 16)
    if len(data) % 2:
        s += data[-1]
        s = (s & 0xFFFF) + (s >> 16)
    s = (s & 0xFFFF) + (s >> 16)
    return s + len(data)


def authenticode_digest(data: bytes, checksum_off: int, cert_off: int, cert_size: int) -> bytes:
    """Hash the PE excluding the checksum field and the certificate table."""
    h = hashlib.sha256()
    h.update(data[:checksum_off])
    h.update(data[checksum_off + 4:cert_off])
    return h.digest()


def main(path: str) -> None:
    data = bytearray(open(path, "rb").read())
    e_lfanew = struct.unpack_from("<I", data, 0x3C)[0]
    assert data[e_lfanew:e_lfanew + 4] == b"PE\0\0"
    opt = e_lfanew + 24
    magic = struct.unpack_from("<H", data, opt)[0]
    assert magic == 0x20B, "PE32+ only"
    checksum_off = opt + 64
    num_dirs = struct.unpack_from("<I", data, opt + 108)[0]
    assert num_dirs > 4, "no data directories"
    dd = opt + 112
    cert_va, cert_size = struct.unpack_from("<II", data, dd + 4 * 8)
    assert cert_va == 0 and cert_size == 0, "already signed; strip cert table first"

    # 1. File digest with checksum zeroed.
    saved = struct.unpack_from("<I", data, checksum_off)[0]
    struct.pack_into("<I", data, checksum_off, 0)
    file_digest = authenticode_digest(bytes(data), checksum_off, len(data), 0)
    struct.pack_into("<I", data, checksum_off, saved)

    # 2. Fixed RSA-2048 key (tools/razer-synapse-key.pem, generated once
    # by tools/genkey.py and committed; self-signed test key, not a real
    # Razer cert). Same key + fixed cert dates/serial + deterministic
    # PKCS#1 v1.5 signing => byte-identical signature across builds.
    from cryptography.hazmat.primitives.serialization import load_pem_private_key
    key = load_pem_private_key(
        open(__file__.rsplit("/", 1)[0] + "/razer-synapse-key.pem", "rb").read(),
        password=None,
    )
    subject = issuer = Name([NameAttribute(NameOID.COMMON_NAME, "Razer Inc.")])
    cert = (
        CertificateBuilder()
        .subject_name(subject)
        .issuer_name(issuer)
        .public_key(key.public_key())
        .serial_number(1)
        .not_valid_before(datetime(2025, 1, 1, tzinfo=timezone.utc))
        .not_valid_after(datetime(2035, 1, 1, tzinfo=timezone.utc))
        .add_extension(BasicConstraints(ca=False, path_length=None), critical=True)
        .add_extension(KeyUsage(digital_signature=True, content_commitment=False,
                                     key_encipherment=True, data_encipherment=False,
                                     key_agreement=False, key_cert_sign=False,
                                     crl_sign=False, encipher_only=False,
                                     decipher_only=False), critical=True)
        .sign(key, SHA256())
    )
    cert_der = cert.public_bytes(serialization.Encoding.DER)

    # 3. SpcIndirectDataContent (spec classes: asn1crypto Sequences
    # need named fields, not bare lists).
    class _SpcPeImageData(c.Sequence):
        _fields = [("type", c.ObjectIdentifier), ("flags", c.BitString)]

    class _SpcAttr(c.Sequence):
        _fields = [("type", c.ObjectIdentifier),
                   ("value", _SpcPeImageData,
                    {"explicit": 0, "optional": True})]

    class _SpcDigestInfo(c.Sequence):
        _fields = [("digest_algorithm", algos.DigestAlgorithm),
                   ("digest", c.OctetString)]

    class _SpcIndirectDataContent(c.Sequence):
        _fields = [("data", _SpcAttr), ("digest_info", _SpcDigestInfo)]

    indirect = _SpcIndirectDataContent({
        "data": _SpcAttr({
            "type": OID_SPC_PE_IMAGE,
            "value": _SpcPeImageData({
                "type": OID_SPC_PE_IMAGE,
                "flags": (0,),  # SpcPeImageFlags: include resources = 0
            }),
        }),
        "digest_info": _SpcDigestInfo({
            "digest_algorithm": {"algorithm": "sha256"},
            "digest": file_digest,
        }),
    }).dump()

    # 4. SignerInfo with authenticated attributes (custom specs: the
    # SPC content-type OID is not in asn1crypto's enums).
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

    # Reuse the cert's own subject as the issuer Name (asn1crypto's Name
    # is a Choice, so build it from parsed DER rather than guessing).
    issuer_name = x509.Certificate.load(cert_der)["tbs_certificate"]["subject"]

    def attr(oid, *values):
        return _Attr({"type": oid, "values": list(values)})

    attrs = [
        attr("1.2.840.113549.1.9.3", c.ObjectIdentifier(OID_SPC_INDIRECT)),
        attr("1.2.840.113549.1.9.5", core.UTCTime(SIGN_TIME)),
        attr("1.2.840.113549.1.9.4", c.OctetString(hashlib.sha256(indirect).digest())),
    ]
    # DER of the SET (tag 0x31) is what gets signed.
    attrs_der = c.SetOf(attrs, spec=_Attr).dump()
    signature = key.sign(attrs_der, padding.PKCS1v15(), SHA256())
    pkcs7 = _ContentInfo({
        "content_type": "1.2.840.113549.1.7.2",  # signedData
        "content": _SignedData({
            "version": 1,
            "digest_algorithms": [algos.DigestAlgorithm({"algorithm": "sha256"})],
            "encap_content_info": _Encap({
                "content_type": OID_SPC_INDIRECT,
                "content": c.OctetString(indirect),
            }),
            "certificates": [x509.Certificate.load(cert_der)],
            "signer_infos": [_SignerInfo({
                "version": 1,
                "sid": _Sid({
                    "issuer": issuer_name,
                    "serial_number": 1,
                }),
                "digest_algorithm": algos.DigestAlgorithm({"algorithm": "sha256"}),
                "signed_attrs": attrs,
                "signature_algorithm": algos.SignedDigestAlgorithm({"algorithm": "1.2.840.113549.1.1.1"}),
                "signature": signature,
            })],
        }),
    }).dump()

    # 5. WIN_CERTIFICATE blob, 8-byte aligned.
    blob = struct.pack("<IHH", 8 + len(pkcs7), 0x0200, 0x0002) + pkcs7
    blob += b"\0" * ((-len(blob)) % 8)
    cert_off = len(data)
    data += blob
    struct.pack_into("<II", data, dd + 4 * 8, cert_off, len(blob))
    # Recompute checksum last (over the file incl. cert table).
    struct.pack_into("<I", data, checksum_off, 0)
    struct.pack_into("<I", data, checksum_off, pe_checksum(data))
    open(path, "wb").write(data)
    print(f"signed {path}: cert at 0x{cert_off:x}, {len(blob)} bytes")


if __name__ == "__main__":
    main(sys.argv[1])

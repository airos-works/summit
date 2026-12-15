"""Disposable keys for the Haiku VM's .test origins and its two test CT logs."""
from base64 import b64encode
from datetime import datetime, timedelta, timezone
from hashlib import sha256

from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec


def new_key():
    return ec.generate_private_key(ec.SECP256R1())


def public_key(key):
    return key.public_key().public_bytes(serialization.Encoding.DER,
                                         serialization.PublicFormat.SubjectPublicKeyInfo)


def vector(data, width=2):
    return len(data).to_bytes(width, 'big') + data


def signed_timestamps(root, leaf, now, directory):
    # RFC 6962 section 3.2. The precertificate entry omits the embedded list.
    stamp = (now * 1000).to_bytes(8, 'big')
    entry = b'\0\1' + sha256(public_key(root)).digest() + vector(leaf.tbs_certificate_bytes, 3)
    payload = b'\0\0' + stamp + entry + b'\0\0'
    logs = [f'summit_list_time = {now}', 'summit_operators = 2', 'enabled_logs = log0,log1']
    timestamps = b''
    for index in range(2):
        log = new_key()
        key = public_key(log)
        signature = log.sign(payload, ec.ECDSA(hashes.SHA256()))
        timestamps += vector(b'\0' + sha256(key).digest() + stamp + b'\0\0\4\3' + vector(signature))
        logs += [f'[log{index}]', f'description = disposable test log {index}',
                 f'key = {b64encode(key).decode()}', f'summit_operator = {index}',
                 'summit_state = usable', f'summit_state_time = {now}']
    (directory / 'logs.cnf').write_text('\n'.join(logs) + '\n')
    # Two ECDSA entries (about 240 bytes) need the one-byte long DER
    # length form in the OCTET STRING, outside the TLS vector.
    encoded = vector(timestamps)
    return x509.UnrecognizedExtension(x509.oid.ExtensionOID.PRECERT_SIGNED_CERTIFICATE_TIMESTAMPS,
                                      b'\x04\x81' + vector(encoded, 1))


def generate(directory, hosts):
    if not hosts or any(not host.endswith('.test') for host in hosts):
        raise ValueError('Only .test names are valid in the disposable snapshot')
    now = datetime.now(timezone.utc) - timedelta(minutes=5)

    def certificate(name, key, issuer):
        return (x509.CertificateBuilder().subject_name(name).issuer_name(issuer)
                .public_key(key.public_key()).serial_number(x509.random_serial_number())
                .not_valid_before(now).not_valid_after(now + timedelta(days=1)))

    pem = serialization.Encoding.PEM
    root = new_key()
    issuer = x509.Name([x509.NameAttribute(x509.NameOID.COMMON_NAME, 'Summit disposable test root')])
    ca = (certificate(issuer, root, issuer)
          .add_extension(x509.BasicConstraints(ca=True, path_length=0), critical=True)
          .add_extension(x509.NameConstraints([x509.DNSName('.test')], None), critical=True)
          .sign(root, hashes.SHA256()))
    key = new_key()
    name = x509.Name([x509.NameAttribute(x509.NameOID.COMMON_NAME, hosts[0])])
    leaf = (certificate(name, key, issuer)
            .add_extension(x509.SubjectAlternativeName([x509.DNSName(host) for host in hosts]), critical=False)
            .add_extension(x509.ExtendedKeyUsage([x509.oid.ExtendedKeyUsageOID.SERVER_AUTH]), critical=False))
    scts = signed_timestamps(root, leaf.sign(root, hashes.SHA256()), int(now.timestamp()), directory)
    cert = leaf.add_extension(scts, critical=False).sign(root, hashes.SHA256())
    (directory / 'ca.pem').write_bytes(ca.public_bytes(pem))
    (directory / 'sites.pem').write_bytes(cert.public_bytes(pem))
    (directory / 'sites.key').write_bytes(
        key.private_bytes(pem, serialization.PrivateFormat.PKCS8, serialization.NoEncryption()))

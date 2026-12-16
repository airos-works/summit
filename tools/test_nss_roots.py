"""Offline tests for the CA update job and the shipped trust bundle."""
import hashlib
import re
import ssl
import subprocess
import tempfile
import unittest
from pathlib import Path

import nss_roots


def field(name, data):
    return f'CKA_{name} MULTILINE_OCTAL\n' + ''.join(f'\\{byte:03o}' for byte in data) + '\nEND\n'


def records(der, policy='CKT_NSS_TRUSTED_DELEGATOR', cutoff=None):
    common = field('ISSUER', b'issuer') + field('SERIAL_NUMBER', der[:1])
    cert = 'CKA_CLASS CK_OBJECT_CLASS CKO_CERTIFICATE\n' + common + field('VALUE', der)
    cert += (field('NSS_SERVER_DISTRUST_AFTER', cutoff) if cutoff
             else 'CKA_NSS_SERVER_DISTRUST_AFTER CK_BBOOL CK_FALSE\n')
    trust = 'CKA_CLASS CK_OBJECT_CLASS CKO_NSS_TRUST\n' + common
    trust += field('CERT_SHA1_HASH', hashlib.sha1(der, usedforsecurity=False).digest())
    return cert, trust + f'CKA_TRUST_SERVER_AUTH CK_TRUST {policy}\n'


class Roots(unittest.TestCase):
    def test_engine_policy(self):
        repo = Path(__file__).resolve().parents[1]
        header = Path('Source/WebCore/platform/network/SummitCertificatePolicy.h')
        with tempfile.TemporaryDirectory() as temp:
            subprocess.run(['git', 'apply', '--include=' + header.as_posix(),
                            repo / 'engine/patches/0001-haiku-port.patch'], cwd=temp, check=True)
            test = Path(temp) / 'policy'
            subprocess.run(['c++', '-std=c++20', '-I', Path(temp) / header.parent,
                            repo / 'tests/CertificatePolicyTests.cpp', '-lcrypto', '-o', test], check=True)
            subprocess.run([test, repo / 'resources/ct/roots.pem'], check=True)

    def test_matching_trust_and_cutoffs(self):
        cert, trust = records(b'one', cutoff=b'260415235959Z')
        second, second_trust = records(b'two')
        mail, mail_trust = records(b'mail', 'CKT_NSS_MUST_VERIFY_TRUST')
        text = cert + second + mail + second_trust + mail_trust + trust
        self.assertEqual(nss_roots.anchors(text), [(b'one', '20260415235959Z'), (b'two', None)])

    def test_utc_pivot(self):
        for year, full in (('49', '2049'), ('50', '1950')):
            text = ''.join(records(b'one', cutoff=(year + '0101000000Z').encode()))
            self.assertEqual(nss_roots.anchors(text)[0][1], full + '0101000000Z')

    def test_invalid_dates(self):
        for value in (b'261312000000Z', b'230229000000Z', b'250301000000', b'0'):
            with self.assertRaises(ValueError):
                nss_roots.anchors(''.join(records(b'one', cutoff=value)))

    def test_truncation_duplicate_and_wrong_hash(self):
        cert, trust = records(b'one')
        for text in (cert, trust, cert + trust * 2, cert * 2 + trust,
                     cert + trust.replace(r'\151', r'\152', 1), cert + trust.split('CKA_TRUST_SERVER_AUTH')[0],
                     cert.replace(r'\157', r'\400') + trust, cert + records(b'other')[1]):
            with self.assertRaises(ValueError):
                nss_roots.anchors(text)

    def test_shipped_bundle_and_ct_membership(self):
        base = Path(__file__).resolve().parents[1] / 'resources' / 'ct'
        pem = (base / 'roots.pem').read_text()
        roots = {hashlib.sha256(cert).hexdigest() for cert, _ in nss_roots.pem_certificates(pem)}
        self.assertGreater(len(roots), 50)
        ct = (base / 'logs.cnf').read_text()
        self.assertEqual(roots, set(re.findall(r'^root\d+ = ([a-f0-9]{64})$', ct, re.M)))
        for line in pem.splitlines():
            if line.startswith('# Summit-Distrust-After'):
                self.assertRegex(line, r'^# Summit-Distrust-After [a-f0-9]{64} \d{14}Z$')
                self.assertIn(line.split()[2], roots)
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
        context.load_verify_locations(cadata=pem)
        self.assertEqual(context.cert_store_stats()['x509_ca'], len(roots))


if __name__ == '__main__':
    unittest.main()

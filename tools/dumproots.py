import struct, sys, warnings
from cryptography import x509
from cryptography.hazmat.primitives.serialization import Encoding
warnings.filterwarnings("ignore")
for c in x509.load_pem_x509_certificates(open("/etc/ssl/certs/ca-certificates.crt", "rb").read()):
    d = c.public_bytes(Encoding.DER)
    if c.signature_hash_algorithm.name != "sha1": sys.stdout.buffer.write(struct.pack("<i", len(d)) + d)

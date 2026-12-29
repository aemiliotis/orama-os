"""Runs src/net.c against a simulated router, DNS and web server that verifies every checksum."""
import ctypes as C, struct, random, socket, sys, ssl, datetime as dt, tempfile, os
from cryptography import x509
from cryptography.x509.oid import NameOID, ExtendedKeyUsageOID
from cryptography.hazmat.primitives import hashes, serialization as ser
from cryptography.hazmat.primitives.asymmetric import rsa, ec
lib = C.CDLL(sys.argv[1])
ticks = C.c_uint32.in_dll(lib, "ticks")
ME = bytes([0x52,0x54,0,0x12,0x34,0x56]); GW = bytes([0x52,0x55,10,0,2,2])
ip = lambda s: socket.inet_aton(s)
inbox, conn, DROP = [], {}, [0.0]
PAGE = b"<html><title>Hi</title><h1>Hello</h1>" + b"<p>line</p>" * 900 + b"END</html>"
def cks(d):
    if len(d) % 2: d += b"\0"
    s = sum(struct.unpack("!%dH" % (len(d)//2), d))
    while s >> 16: s = (s & 0xffff) + (s >> 16)
    return ~s & 0xffff
def reply(f):
    if random.random() >= DROP[0]: inbox.append(f)
def ipv4(src, dst, proto, data, mac=ME):
    h = struct.pack("!BBHHHBBH4s4s", 0x45, 0, 20+len(data), 1, 0, 64, proto, 0, src, dst)
    h = h[:10] + struct.pack("!H", cks(h)) + h[12:]
    reply((mac + GW + b"\x08\x00" + h + data).ljust(60, b"\0"))
def l4(src, dst, proto, seg, off):
    c = cks(src + dst + struct.pack("!BBH", 0, proto, len(seg)) + seg)
    return seg[:off] + struct.pack("!H", c) + seg[off+2:]
def udp(src, dst, sp, dp, data):
    ipv4(src, dst, 17, l4(src, dst, 17, struct.pack("!HHHH", sp, dp, 8+len(data), 0) + data, 6))
def tcp(dst, dport, seq, ack, flags, data=b""):
    src = ip("93.184.216.34")
    seg = struct.pack("!HHIIBBHHH", 80, dport, seq & 0xffffffff, ack, 0x50, flags, 8192, 0, 0) + data
    ipv4(src, dst, 6, l4(src, dst, 6, seg, 16))

@C.CFUNCTYPE(None, C.c_void_p, C.c_int)
def nic_send(p, n):
    f = C.string_at(p, n); t = f[12:14]; b = f[14:]
    if random.random() < DROP[0]: return
    if t == b"\x08\x06":
        if b[24:28] in (ip("10.0.2.2"), ip("10.0.2.3")):
            a = struct.pack("!HHBBH", 1, 0x800, 6, 4, 2) + GW + b[24:28] + ME + b[14:18]
            reply((ME + GW + t + a).ljust(60, b"\0"))
        return
    total = struct.unpack("!H", b[2:4])[0]; assert total == len(b), "IP length"
    assert cks(b[:20]) == 0, "IP checksum"
    src, dst, proto, d = b[12:16], b[16:20], b[9], b[20:total]
    if proto != 1: assert cks(src+dst+struct.pack("!BBH",0,proto,len(d))+d) == 0, "L4 checksum %d" % proto
    if proto == 17:
        sp, dp = struct.unpack("!HH", d[:4]); m = d[8:]
        if dp == 67:
            assert m[236:240] == bytes([99,130,83,99]), "DHCP cookie"
            r = bytearray(240); r[0] = 2; r[4:8] = m[4:8]; r[16:20] = ip("10.0.2.15"); r[28:34] = m[28:34]; r[236:240] = m[236:240]
            opt = bytes([53,1,2 if m[242] == 1 else 5,1,4,255,255,255,0,3,4,10,0,2,2,6,4,10,0,2,3,54,4,10,0,2,2,255])
            udp(ip("10.0.2.2"), ip("255.255.255.255"), 67, 68, bytes(r) + opt)
        elif dp == 53:
            q = m[12:]; rr = b"\xc0\x0c" + struct.pack("!HHIH", 1, 1, 60, 4) + ip("93.184.216.34")
            udp(dst, src, 53, sp, m[:2] + b"\x81\x80\0\1\0\1\0\0\0\0" + q + rr)
    elif proto == 1:
        assert cks(d) == 0, "ICMP checksum"
        r = b"\0" + d[1:2] + b"\0\0" + d[4:]; ipv4(dst, src, 1, r[:2] + struct.pack("!H", cks(r)) + r[4:])
    elif proto == 6:
        assert f[:6] == GW, "off-subnet traffic must go to the gateway"
        sp, dp, seq, ack, off, fl = struct.unpack("!HHIIBB", d[:14]); data = d[(off >> 4)*4:]
        if fl & 2:
            if conn.get("key") != (sp, seq): conn.clear(); conn.update(Conn(sp, dp, seq).__dict__)
            seg(0x12, S0, b""); return
        if not conn or conn["sp"] != sp or fl & 4: return
        acked = (ack - S0 - 1) & 0xffffffff
        if acked <= len(conn["out"]) + 1: conn["acked"] = max(conn["acked"], min(acked, len(conn["out"])))
        if data:
            if seq == conn["next"]:
                conn["next"] += len(data); feed(data)
            seg(0x10, S0 + 1 + conn["acked"], b"")
        pump()

S0 = 5000
class Conn:
    def __init__(self, sp, dp, isn):
        self.key, self.sp, self.dp, self.next = (sp, isn), sp, dp, isn + 1
        self.out, self.acked, self.req, self.done, self.idle, self.tls = b"", 0, b"", False, 0, None
        if dp == 443:
            self.bin, self.bout = ssl.MemoryBIO(), ssl.MemoryBIO()
            self.tls = SERVER[0].wrap_bio(self.bin, self.bout, server_side=True)
def seg(flags, seq, data):
    src = ip("93.184.216.34")
    s = struct.pack("!HHIIBBHHH", conn["dp"], conn["sp"], seq & 0xffffffff, conn["next"] & 0xffffffff, 0x50, flags, 8192, 0, 0) + data
    ipv4(src, ip("10.0.2.15"), 6, l4(src, ip("10.0.2.15"), 6, s, 16))
def respond():
    conn["done"] = True
    return RESP[0]
def feed(data):
    t = conn["tls"]
    if not t:
        conn["req"] += data
        h, sep, body = conn["req"].partition(b"\r\n\r\n")
        need = int(h.split(b"Content-Length: ")[1].split(b"\r\n")[0]) if b"Content-Length: " in h else 0
        if sep and len(body) >= need and not conn["done"]: UPLOADED[0] = body; conn["out"] += respond()
        return
    conn["bin"].write(data)
    try:
        t.do_handshake()
        while not conn["done"]:
            conn["req"] += t.read(4096)
            if b"\r\n\r\n" in conn["req"]:
                r = respond()
                for i in range(0, len(r), 16000): t.write(r[i:i+16000])
                try: t.unwrap()
                except ssl.SSLError: pass
    except ssl.SSLWantReadError: pass
    except ssl.SSLError as e: conn["error"] = str(e); conn["done"] = True
    new = conn["bout"].read()
    if TAMPER[0] and conn["done"] and len(new) > 60:
        new = new[:40] + bytes([new[40] ^ 1]) + new[41:]
    conn["out"] += new
def pump(again=False):
    out, a = conn["out"], conn["acked"]
    if again: conn["sent"], conn["fin"] = a, False
    o = max(conn.get("sent", 0), a)
    while o < len(out) and o < a + 4380:
        seg(0x18, S0 + 1 + o, out[o:o+1460]); o += len(out[o:o+1460])
    conn["sent"] = o
    if conn["done"] and a == len(out) and not conn.get("fin"): conn["fin"] = True; seg(0x11, S0 + 1 + a, b"")
@C.CFUNCTYPE(C.c_int, C.c_void_p, C.c_int)
def nic_recv(p, cap):
    if not inbox: return 0
    f = inbox.pop(0); C.memmove(p, f, len(f)); return len(f)
@C.CFUNCTYPE(C.c_int, C.POINTER(C.c_ubyte))
def nic_init(m):
    for i in range(6): m[i] = ME[i]
    return 1
C.c_void_p.in_dll(lib, "h_send").value = C.cast(nic_send, C.c_void_p).value
C.c_void_p.in_dll(lib, "h_recv").value = C.cast(nic_recv, C.c_void_p).value
C.c_void_p.in_dll(lib, "h_init").value = C.cast(nic_init, C.c_void_p).value
RESP = [b"HTTP/1.0 200 OK\r\nContent-Type: text/html\r\n\r\n" + PAGE]
def run(cond, limit=3000):
    for _ in range(limit):
        lib.net_poll()
        if cond(): return True
        if conn and not inbox:
            conn["idle"] = conn.get("idle", 0) + 1
            if conn["idle"] % 60 == 0: pump(True)
        ticks.value += 1
    return False
def fetch(url):
    lib.http_get(url.encode()); st = C.c_int.in_dll(lib, "http_state")
    run(lambda: st.value >= 5, 4000)
    n = C.c_int.in_dll(lib, "http_len").value
    return st.value, C.string_at(C.addressof(C.c_char.in_dll(lib, "http_buf")), n), C.c_char_p.in_dll(lib, "http_error").value.decode()
DONE, ERROR = 5, 6
configured = lambda: C.c_int.from_address(C.addressof(C.c_char.in_dll(lib, "net")) + 4).value

# ---------- test certificate authority ----------
now = dt.datetime.now(dt.timezone.utc)
name = lambda s: x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, s)])
def key(kind):
    return rsa.generate_private_key(65537, int(kind[3:])) if kind.startswith("rsa") else ec.generate_private_key({"p256": ec.SECP256R1(), "p384": ec.SECP384R1()}[kind])
def cert(subject, pub, issuer, signer, ca, host=None, days=30, md=hashes.SHA256()):
    b = (x509.CertificateBuilder().subject_name(name(subject)).issuer_name(name(issuer)).public_key(pub)
         .serial_number(x509.random_serial_number()).not_valid_before(now - dt.timedelta(60)).not_valid_after(now + dt.timedelta(days))
         .add_extension(x509.BasicConstraints(ca, None), True))
    if host: b = b.add_extension(x509.SubjectAlternativeName([x509.DNSName(host)]), False).add_extension(x509.ExtendedKeyUsage([ExtendedKeyUsageOID.SERVER_AUTH]), False)
    return b.sign(signer, md)
PEM = ser.Encoding.PEM
class Root(C.Structure):
    _fields_ = [("s", C.c_char_p), ("sl", C.c_int), ("k", C.c_char_p), ("kl", C.c_int)]
keep = []
def server(leaf="p256", root="rsa4096", inter="rsa2048", host="example.com", days=30, trust=True, inter_ca=True,
           version=None, ciphers=None, curve=None, md=hashes.SHA256()):
    rk, ik, lk = key(root), key(inter), key(leaf)
    r = cert("Test Root", rk.public_key(), "Test Root", rk, True, md=md)
    i = cert("Test Inter", ik.public_key(), "Test Root", rk, inter_ca, md=md)
    l = cert("leaf", lk.public_key(), "Test Inter", ik, False, host, days, md=md)
    tr = Root.in_dll(lib, "test_root")
    subj = r.subject.public_bytes() if trust else name("Other").public_bytes()
    spki = r.public_key().public_bytes(ser.Encoding.DER, ser.PublicFormat.SubjectPublicKeyInfo)
    keep[:] = [subj, spki]
    tr.s, tr.sl, tr.k, tr.kl = subj, len(subj), spki, len(spki)
    f = tempfile.NamedTemporaryFile(delete=False)
    f.write(l.public_bytes(PEM) + i.public_bytes(PEM) + lk.private_bytes(PEM, ser.PrivateFormat.PKCS8, ser.NoEncryption())); f.close()
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); ctx.load_cert_chain(f.name); os.unlink(f.name)
    if version == 12: ctx.maximum_version = ssl.TLSVersion.TLSv1_2
    if ciphers: ctx.set_ciphers(ciphers)
    if curve: ctx.set_ecdh_curve(curve)
    SERVER[0] = ctx
SERVER, TAMPER, UPLOADED = [None], [False], [b""]
BODY = b"<h1>secret page</h1>" + bytes(range(65, 91)) * 2000
RESP = [b"HTTP/1.0 200 OK\r\nContent-Type: text/html\r\n\r\n" + BODY]
suite = C.c_int.in_dll(lib, "test_suite")

lib.net_start(); assert run(configured), "DHCP failed"
lib.net_ping(C.c_uint32(struct.unpack("<I", ip("8.8.8.8"))[0])); run(lambda: lib.net_ping_result() != -1)
assert lib.net_ping_result() >= 0, "ping"
st, got, err = fetch("http://example.com/"); assert st == DONE and got == RESP[0], (st, err, len(got))
print("ok  DHCP, ARP, ping, DNS, TCP, plain HTTP")

UP = bytes(i * 7 % 251 for i in range(480000))
upbuf = C.create_string_buffer(UP, len(UP))
for loss in (0.0, 0.05):
    random.seed(5); DROP[0] = loss
    lib.http_post(b"http://example.com/step", b"X-Pass: x\r\n", upbuf, len(UP))
    st = C.c_int.in_dll(lib, "http_state"); run(lambda: st.value >= 5, 30000)
    assert st.value == DONE and UPLOADED[0] == UP, (st.value, len(UPLOADED[0]), C.c_char_p.in_dll(lib, "http_error").value)
    DROP[0] = 0; print("ok  480 KB upload with %d%% packet loss" % (loss * 100))

def good(label, s=0, **kw):
    server(**kw); suite.value = s
    st, got, err = fetch("https://example.com/")
    assert st == DONE and got == RESP[0], (label, st, err, len(got), conn.get("error"))
    print("ok ", label)
def bad(label, expect, **kw):
    server(**kw); suite.value = 0
    st, got, err = fetch("https://example.com/")
    assert st == ERROR and expect in err and b"secret" not in got, (label, st, err)
    print("ok  rejected:", label, "->", err)

for s, n in ((0x1301, "AES-128-GCM"), (0x1302, "AES-256-GCM"), (0x1303, "ChaCha20")):
    good("TLS 1.3 " + n, s)
good("TLS 1.3, RSA-2048 leaf (PSS)", leaf="rsa2048")
good("TLS 1.3, P-384 chain, SHA-384", leaf="p384", root="p384", inter="p384", md=hashes.SHA384())
good("TLS 1.3, RSA-4096 leaf", leaf="rsa4096")
good("TLS 1.3, server insists on P-256", curve="prime256v1")
for s, leaf, c in ((0xc02b, "p256", "ECDHE-ECDSA-AES128-GCM-SHA256"), (0xc02c, "p256", "ECDHE-ECDSA-AES256-GCM-SHA384"),
                   (0xcca9, "p256", "ECDHE-ECDSA-CHACHA20-POLY1305"), (0xc02f, "rsa2048", "ECDHE-RSA-AES128-GCM-SHA256"),
                   (0xc030, "rsa2048", "ECDHE-RSA-AES256-GCM-SHA384"), (0xcca8, "rsa2048", "ECDHE-RSA-CHACHA20-POLY1305")):
    good("TLS 1.2 " + c, s, leaf=leaf, version=12, ciphers=c)
good("TLS 1.2 over P-256", leaf="rsa2048", version=12, curve="prime256v1")
RESP[0] = b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n6\r\n world\r\n0\r\n\r\n"
server(); st, got, err = fetch("https://example.com/"); assert st == DONE and got.endswith(b"hello world"), (st, err, got); print("ok  chunked reply")
RESP[0] = b"HTTP/1.0 200 OK\r\n\r\n" + BODY
for seed in (1, 2, 3):
    random.seed(seed); DROP[0] = 0.08; good("TLS with 8%% packet loss, run %d" % seed); DROP[0] = 0

bad("wrong host name", "different site", host="evil.com")
bad("expired certificate", "expired", days=-1)
bad("unknown authority", "trusted authority", trust=False)
bad("intermediate that is not a CA", "intermediate", inter_ca=False)
TAMPER[0] = True; bad("modified ciphertext", "tampered"); TAMPER[0] = False
server(trust=False); st, got, err = fetch("https://93.184.216.34/"); assert st == ERROR; print("ok  rejected: IP address not in certificate")
print("all network and TLS tests passed")

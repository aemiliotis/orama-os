"""A WPA2 access point written independently of the driver, using the cryptography package."""
import ctypes as C, hashlib, hmac, os, struct, sys
from cryptography.hazmat.primitives.ciphers.aead import AESCCM
from cryptography.hazmat.primitives.keywrap import aes_key_wrap
lib = C.CDLL(sys.argv[1])
ticks = C.c_uint32.in_dll(lib, "ticks")
AP = bytes([0xAA,0xBB,0xCC,0,0,1]); SSID = b"HomeNet"; PASS = b"correct horse"; CHAN = 6
BC = b"\xff"*6; STA = bytes([2,0x11,0x22,0x33,0x44,0x55])
air, S = [], {}
def reset():
    air.clear(); S.clear(); S.update(state=0, pn=0, last=0, replay=1, got=[], anonce=os.urandom(32), gtk=os.urandom(16), rekeyed=False)
def mgmt(sub, body, dst=STA):
    air.append(bytes([sub, 0, 0, 0]) + dst + AP + AP + b"\0\0" + body)
def beacon():
    rsn = bytes([1,0, 0,15,172,4, 1,0, 0,15,172,4, 1,0, 0,15,172,2, 0,0])
    mgmt(0x80, bytes(8) + b"\x64\0\x11\x04" + bytes([0,len(SSID)]) + SSID + bytes([3,1,CHAN, 48,len(rsn)]) + rsn, BC)
def pmk(p): return hashlib.pbkdf2_hmac("sha1", p, SSID, 4096, 32)
def prf(k, label, data):
    return b"".join(hmac.new(k, label + b"\0" + data + bytes([i]), hashlib.sha1).digest() for i in range(3))[:48]
def aad(f, qos):
    a = bytes([f[0] & 0x8f, (f[1] & 0xc7) | 0x40]) + f[4:22] + bytes([f[22] & 15, 0])
    return a + bytes([f[24] & 15, 0]) if qos else a
def send_data(payload, ethertype, key=None, dst=STA, src=AP, qos=False, pn=None):
    h = bytes([0x88 if qos else 0x08, 0x02 | (0x40 if key else 0), 0, 0]) + dst + AP + src + b"\x10\0" + (b"\0\0" if qos else b"")
    body = b"\xaa\xaa\x03\0\0\0" + struct.pack("!H", ethertype) + payload
    if key:
        if pn is None: S["pn"] += 1; pn = S["pn"]
        kid = 1 if dst == BC else 0
        p = pn.to_bytes(6, "little")
        iv = bytes([p[0], p[1], 0, 0x20 | kid << 6]) + p[2:]
        nonce = bytes([0]) + AP + pn.to_bytes(6, "big")
        body = iv + AESCCM(key, 8).encrypt(nonce, body, aad(h, qos))
    air.append(h + body)
def eapol(info, nonce=bytes(32), data=b"", mic=True, key=None):
    S["replay"] += 1
    body = bytes([2]) + struct.pack("!HHQ", info, 16, S["replay"]) + nonce + bytes(16+8+8) + bytes(16) + struct.pack("!H", len(data)) + data
    p = bytes([2,3]) + struct.pack("!H", len(body)) + body
    if mic:
        m = hmac.new(S["ptk"][:16], p, hashlib.sha1).digest()[:16]; p = p[:81] + m + p[97:]
    send_data(p, 0x888E, key)
def wrapped_gtk():
    kde = bytes([0xdd, 22, 0,15,172,1, 1, 0]) + S["gtk"]
    data = bytes([48,2,1,0]) + kde
    if len(data) % 8: data += b"\xdd" + bytes(7 - len(data) % 8)
    return aes_key_wrap(S["ptk"][16:32], data)
def check_mic(p):
    m = hmac.new(S["ptk"][:16], p[:81] + bytes(16) + p[97:], hashlib.sha1).digest()[:16]
    return m == p[81:97]
@C.CFUNCTYPE(None, C.c_void_p, C.c_int)
def tx(ptr, n):
    f = C.string_at(ptr, n); fc = f[0]; chan = C.c_int.in_dll(lib, "h_chan").value
    if chan != CHAN: return
    if fc == 0x40: beacon(); return
    if f[4:10] != AP: return
    assert f[10:16] == STA
    if fc == 0xB0: mgmt(0xB0, struct.pack("<HHH", 0, 2, 0))
    elif fc == 0x00:
        assert SSID in f and bytes([0,15,172,4]) in f, "association request"
        mgmt(0x10, struct.pack("<HHH", 0x0431, 0, 0xC001))
        eapol(0x008A, S["anonce"], mic=False); S["state"] = 1
    elif fc == 0x08:
        assert f[1] & 3 == 1, "to-DS"
        body = f[24:]
        if f[1] & 0x40:
            iv = body[:8]; pn = int.from_bytes(bytes([iv[0],iv[1],iv[4],iv[5],iv[6],iv[7]]), "little")
            assert pn > S["last"], "packet number must rise"; S["last"] = pn
            body = AESCCM(S["ptk"][32:], 8).decrypt(bytes([0]) + STA + pn.to_bytes(6,"big"), body[8:], aad(f, False))
        assert body[:6] == b"\xaa\xaa\x03\0\0\0"
        et, p = struct.unpack("!H", body[6:8])[0], body[8:]
        if et != 0x888E:
            S["got"].append((f[16:22], et, p, bool(f[1] & 0x40))); return
        info = struct.unpack("!H", p[5:7])[0]
        if info == 0x010A and S["state"] == 1:
            sn = p[17:49]
            data = min(AP,STA) + max(AP,STA) + min(S["anonce"],sn) + max(S["anonce"],sn)
            S["ptk"] = prf(pmk(PASS), b"Pairwise key expansion", data)
            if not check_mic(p): mgmt(0xC0, b"\x02\0"); return
            eapol(0x13CA, S["anonce"], wrapped_gtk()); S["state"] = 2
        elif info == 0x030A and S["state"] == 2:
            assert check_mic(p), "message 4 MIC"; S["state"] = 3
        elif info == 0x0302:
            assert check_mic(p) and f[1] & 0x40; S["rekeyed"] = True
@C.CFUNCTYPE(C.c_int, C.c_void_p, C.c_int)
def rx(ptr, cap):
    if not air: return 0
    f = air.pop(0); C.memmove(ptr, f, len(f)); return len(f)
C.c_void_p.in_dll(lib, "h_tx").value = C.cast(tx, C.c_void_p).value
C.c_void_p.in_dll(lib, "h_rx").value = C.cast(rx, C.c_void_p).value
state = C.c_int.in_dll(lib, "wifi_state"); msg = C.c_char_p.in_dll(lib, "wifi_msg")
SCAN, KEYS, UP, IDLE = 2, 5, 6, 1
def run(n=400):
    for _ in range(n): lib.wifi_poll(); ticks.value += 1
def recv():
    b = C.create_string_buffer(1600); n = lib.wifi_recv(b, 1600); return b.raw[:n]
def connect(pw):
    reset(); lib.wifi_scan(); run()
    assert state.value == IDLE and C.c_int.in_dll(lib, "wifi_count").value == 1, msg.value
    lib.wifi_connect(0, pw); run(2000)

reset(); connect(PASS)
assert state.value == UP and S["state"] == 3, (state.value, msg.value, S["state"])
print("ok  scan, authentication, association, WPA2 4-way handshake")
frame = BC + STA + b"\x08\x00" + b"dhcp discover" * 20
lib.wifi_send(frame, len(frame)); assert S["got"][-1] == (BC, 0x800, frame[14:], True); print("ok  encrypted transmit")
send_data(b"hello station" * 30, 0x800, S["ptk"][32:]); run(2); r = recv()
assert r == STA + AP + b"\x08\x00" + b"hello station" * 30; print("ok  encrypted receive")
send_data(b"qos data", 0x800, S["ptk"][32:], qos=True); run(2); assert recv()[14:] == b"qos data"
send_data(b"to everyone", 0x806, S["gtk"], dst=BC); run(2); assert recv()[14:] == b"to everyone"; print("ok  QoS frame and group-key broadcast")
send_data(b"replayed", 0x800, S["ptk"][32:], pn=1); run(2); assert recv() == b""
send_data(b"plaintext injection", 0x800); run(2); assert recv() == b""
send_data(b"bad key", 0x800, os.urandom(16)); run(2); assert recv() == b""
print("ok  replayed, unencrypted and forged frames are dropped")
S["gtk"] = os.urandom(16); eapol(0x1382, data=wrapped_gtk(), key=S["ptk"][32:]); run(5)
assert S["rekeyed"]; send_data(b"after rekey", 0x800, S["gtk"], dst=BC, pn=1); run(2); assert recv()[14:] == b"after rekey"; print("ok  group rekey")
mgmt(0xC0, b"\x03\0"); run(3); assert state.value == IDLE; print("ok  deauthentication")
connect(b"wrong password"); assert state.value != UP and b"password" in msg.value, msg.value; print("ok  wrong password ->", msg.value.decode())
reset(); lib.wifi_join(SSID, PASS); run(2000)          # connect by name: scan, find, authenticate
msg = C.c_char_p.in_dll(lib, "wifi_msg").value
assert msg != b"That network was not found" and C.c_int.in_dll(lib, "wifi_state").value >= 3, msg
reset(); lib.wifi_join(b"no-such-net", PASS); run(2000)
assert C.c_char_p.in_dll(lib, "wifi_msg").value == b"That network was not found"
print("ok  connect by name")
print("all Wi-Fi tests passed")

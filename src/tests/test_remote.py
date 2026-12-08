#!/usr/bin/env python3
"""Test de bout en bout de cardos-remoted sur PC (bibliotheque standard seule).

usage : test_remote.py <cardos-remoted-host> <dossier www>
Framebuffer simule (fichier), pas d'uinput : les touches sont journalisees.
"""
import base64, os, socket, struct, subprocess, sys, tempfile, time

W, H = 320, 170


def http(port, path, cookie=None):
    s = socket.create_connection(("127.0.0.1", port), timeout=3)
    req = f"GET {path} HTTP/1.1\r\nHost: x\r\n"
    if cookie:
        req += f"Cookie: cardos_s={cookie}\r\n"
    s.sendall((req + "\r\n").encode())
    data = b""
    while True:
        b = s.recv(65536)
        if not b:
            break
        data += b
    s.close()
    head, _, body = data.partition(b"\r\n\r\n")
    lines = head.decode().split("\r\n")
    status = int(lines[0].split()[1])
    hdrs = {l.split(":", 1)[0].lower(): l.split(":", 1)[1].strip() for l in lines[1:]}
    return status, hdrs, body


def ws_send(s, text):
    data = text.encode()
    mask = os.urandom(4)
    s.sendall(bytes([0x81, 0x80 | len(data)]) + mask + bytes(b ^ mask[i % 4] for i, b in enumerate(data)))


def recv_exact(s, n):
    b = b""
    while len(b) < n:
        c = s.recv(n - len(b))
        if not c:
            raise EOFError
        b += c
    return b


def ws_recv(s):
    h = recv_exact(s, 2)
    ln = h[1] & 0x7F
    if ln == 126:
        ln = struct.unpack(">H", recv_exact(s, 2))[0]
    elif ln == 127:
        ln = struct.unpack(">Q", recv_exact(s, 8))[0]
    return h[0] & 0x0F, recv_exact(s, ln)


def main():
    exe, www = sys.argv[1], sys.argv[2]
    tmp = tempfile.mkdtemp()
    fb = os.path.join(tmp, "fb")
    with open(fb, "wb") as f:
        f.write(struct.pack("<H", 0xF800) * (W * H))  # rouge
    state = os.path.join(tmp, "state")
    port = 18080 + os.getpid() % 1000
    env = dict(os.environ, CARDOS_REMOTE_FB=fb, CARDOS_REMOTE_FB_GEOM=f"{W}x{H}x16",
               CARDOS_REMOTE_NO_UINPUT="1")
    log = open(os.path.join(tmp, "log"), "w+")
    p = subprocess.Popen([exe, "-p", str(port), "-w", www, "-s", state], env=env, stderr=log)
    fails = 0

    def check(cond, what):
        nonlocal fails
        print(("ok    " if cond else "ECHEC ") + what)
        fails += not cond

    try:
        for _ in range(50):
            if os.path.exists(os.path.join(state, "state")):
                break
            time.sleep(0.1)
        tok = dict(l.strip().split("=", 1) for l in open(os.path.join(state, "state")))["token"]
        check(len(tok) == 16, "code a 16 chiffres hexa")

        st, _, _ = http(port, "/")
        check(st == 403, "sans code ni session : refuse")
        st, _, _ = http(port, "/?t=0000000000000000")
        check(st == 403, "mauvais code : refuse")

        st, hd, body = http(port, f"/?t={tok}")
        check(st == 200 and b"<canvas" in body, "bon code : page servie")
        cookie = hd.get("set-cookie", "").split(";")[0].split("=", 1)[-1]
        check(len(cookie) == 32, "cookie de session pose")
        st, _, _ = http(port, f"/?t={tok}")
        check(st == 403, "code deja utilise : refuse")
        tok2 = dict(l.strip().split("=", 1) for l in open(os.path.join(state, "state")))["token"]
        check(tok2 != tok, "nouveau code genere")
        st, _, _ = http(port, "/", cookie)
        check(st == 200, "rechargement avec le cookie : OK")
        check(http(port, "/ping", cookie)[0] == 200 and http(port, "/ping")[0] == 403, "/ping")

        # WebSocket
        s = socket.create_connection(("127.0.0.1", port), timeout=3)
        key = base64.b64encode(os.urandom(16)).decode()
        s.sendall((f"GET /ws HTTP/1.1\r\nHost: x\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                   f"Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n"
                   f"Cookie: cardos_s={cookie}\r\n\r\n").encode())
        resp = b""
        while b"\r\n\r\n" not in resp:
            resp += s.recv(1)
        check(resp.startswith(b"HTTP/1.1 101"), "poignee de main WebSocket")
        op, msg = ws_recv(s)
        hdr = struct.unpack("<BBHHHHHH", msg[:14])
        check(op == 2 and hdr[0] == 1 and hdr[2:] == (W, H, 0, 0, W, H) and len(msg) == 14 + W * H * 2,
              "premiere image complete")
        check(msg[14:16] == struct.pack("<H", 0xF800), "pixels transmis")

        # Un seul pixel change -> rectangle 1x1 apres l'accuse
        with open(fb, "r+b") as f:
            f.seek((10 * W + 20) * 2)
            f.write(struct.pack("<H", 0x001F))
        ws_send(s, "a")
        op, msg = ws_recv(s)
        hdr = struct.unpack("<BBHHHHHH", msg[:14])
        check(hdr[4:] == (20, 10, 1, 1) and msg[14:] == struct.pack("<H", 0x001F), "image partielle (1 pixel)")

        # Pas d'accuse -> pas d'image ; touches
        with open(fb, "r+b") as f:
            f.write(struct.pack("<H", 0x07E0))
        s.settimeout(0.4)
        try:
            ws_recv(s)
            check(False, "pas d'envoi sans accuse")
        except socket.timeout:
            check(True, "pas d'envoi sans accuse")
        s.settimeout(3)
        ws_send(s, "p 30 1")
        ws_send(s, "p 116 0")  # refuse
        ws_send(s, "a")
        op, msg = ws_recv(s)
        check(struct.unpack("<HHHH", msg[6:14]) == (0, 0, 1, 1), "image suivante apres l'accuse")
        time.sleep(0.2)
        log.seek(0)
        txt = log.read()
        check("touche 30 mods 1" in txt and "touche 116" not in txt, "touches filtrees et injectees")
        st_now = dict(l.strip().split("=", 1) for l in open(os.path.join(state, "state")))
        check(st_now["clients"] == "1", "nombre de telephones connectes")

        # Nouveau code a la demande (SIGUSR1)
        p.send_signal(10)
        time.sleep(0.3)
        tok3 = dict(l.strip().split("=", 1) for l in open(os.path.join(state, "state")))["token"]
        check(tok3 != tok2, "nouveau code sur SIGUSR1")
        s.close()
    finally:
        p.terminate()
        p.wait(timeout=3)
    check(not os.path.exists(os.path.join(state, "pid")), "pid supprime a l'arret")
    print(f"{'ECHEC' if fails else 'OK'} : {fails} echec(s)")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())

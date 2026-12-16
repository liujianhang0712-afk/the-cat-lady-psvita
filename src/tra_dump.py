import struct, sys

PWD = b"Avis Durgan"

def decrypt(data):
    out = bytearray(data)
    for i in range(len(out)):
        out[i] = (out[i] - PWD[i % len(PWD)]) & 0xFF
    return bytes(out)

def read_i32(b, p):
    v = struct.unpack_from("<i", b, p)[0]
    return v, p + 4

def read_str(b, p):
    n, p = read_i32(b, p)
    raw = b[p:p+n]
    p += n
    return decrypt(raw).split(b"\0", 1)[0], p

def main(path):
    b = open(path, "rb").read()
    print("len", len(b), "sig", b[:16])
    p = 15
    blocks = []
    while True:
        bid, p = read_i32(b, p)
        if bid == -1:
            print("EOF at", p - 4)
            break
        if bid > 0:
            blen, p = read_i32(b, p)
            start = p
            print(f"block {bid} len={blen} at {p}")
            if bid == 1:
                pairs = 0
                while True:
                    k, p = read_str(b, p)
                    v, p = read_str(b, p)
                    if not k and not v:
                        break
                    pairs += 1
                print("  dict pairs", pairs, "end", p, "expected", start + blen)
                p = start + blen
            elif bid == 2:
                uid, p = read_i32(b, p)
                name, p = read_str(b, p)
                print("  gameuid", uid, "name", name.decode("utf-8", "replace"))
                p = start + blen
            elif bid == 3:
                nf, p = read_i32(b, p)
                sf, p = read_i32(b, p)
                rtl, p = read_i32(b, p)
                print("  normal", nf, "speech", sf, "rtl", rtl)
                p = start + blen
            else:
                print("  raw", b[p:p+blen][:64])
                p = start + blen
        else:
            ext = b[p:p+16].split(b"\0", 1)[0].decode("ascii", "replace")
            p += 16
            blen = struct.unpack_from("<q", b, p)[0]
            p += 8
            start = p
            print(f"ext '{ext}' len={blen} at {p}")
            if ext == "ext_sopts":
                n, p = read_i32(b, p)
                for _ in range(n):
                    k, p = read_str(b, p)
                    v, p = read_str(b, p)
                    print("   ", k.decode("utf-8", "replace"), "=", v.decode("utf-8", "replace"))
            elif ext == "ext_fonts":
                cnt, p = read_i32(b, p)
                ver, p = read_i32(b, p)
                print("  overrides", cnt, "ver", ver)
                for i in range(cnt):
                    idx, p = read_i32(b, p)
                    fid, p = read_i32(b, p)
                    fields, p = read_i32(b, p)
                    r1, p = read_i32(b, p)
                    flags, p = read_i32(b, p)
                    size, p = read_i32(b, p)
                    outline, p = read_i32(b, p)
                    yoff, p = read_i32(b, p)
                    lsp, p = read_i32(b, p)
                    aot, p = read_i32(b, p)
                    aos, p = read_i32(b, p)
                    cs, p = read_i32(b, p)
                    ch, p = read_i32(b, p)
                    r2, p = read_i32(b, p)
                    r3, p = read_i32(b, p)
                    fn, p = read_str(b, p)
                    print(f"  font{idx}->id{fid} fields=0x{fields:x} flags=0x{flags:x} size={size} outline={outline} yoff={yoff} line={lsp} fn={fn!r}")
            p = start + blen

if __name__ == "__main__":
    main(sys.argv[1])

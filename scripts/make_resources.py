#!/usr/bin/env python3
"""Generate crisp multi-resolution Legion Mouse Control .ico and Win32 .res files (stdlib only)."""
import math
import os
import struct
import zlib


def clamp(v, lo=0.0, hi=1.0):
    return lo if v < lo else (hi if v > hi else v)


def smoothstep(edge0, edge1, x):
    t = clamp((x - edge0) / (edge1 - edge0))
    return t * t * (3.0 - 2.0 * t)


def sd_rounded_box(px, py, bx, by, r):
    dx = abs(px) - bx + r
    dy = abs(py) - by + r
    outside = math.hypot(max(dx, 0.0), max(dy, 0.0))
    inside = min(max(dx, dy), 0.0)
    return outside + inside - r


def sd_capsule(px, py, y0, y1, r):
    cy = clamp(py, y0, y1)
    return math.hypot(px, py - cy) - r


def lerp(a, b, t):
    return a + (b - a) * t


def blend_over(dst, src):
    """Alpha-composite RGBA float tuples (0..1)."""
    sa = src[3]
    da = dst[3]
    oa = sa + da * (1.0 - sa)
    if oa <= 1e-6:
        return (0.0, 0.0, 0.0, 0.0)
    r = (src[0] * sa + dst[0] * da * (1.0 - sa)) / oa
    g = (src[1] * sa + dst[1] * da * (1.0 - sa)) / oa
    b = (src[2] * sa + dst[2] * da * (1.0 - sa)) / oa
    return (r, g, b, oa)


def sample_pixel(u, v, px_size):
    """u, v in [-1, 1]; crisp crimson Legion badge + minimalist white gaming mouse."""
    aa = max(px_size * 1.1, 0.008)

    # Outer badge (slightly rounded square, filling most of icon canvas)
    d_badge = sd_rounded_box(u, v, 0.90, 0.90, 0.16)
    a_badge = 1.0 - smoothstep(-aa, aa, d_badge)
    if a_badge <= 0.001:
        return (0.0, 0.0, 0.0, 0.0)

    # Crimson gradient (#EB1D3C top-left -> #9E0A22 bottom-right)
    grad_t = clamp(0.5 * (v + 1.0) * 0.78 + 0.5 * (u + 1.0) * 0.22)
    br = lerp(0.92, 0.60, grad_t)
    bg = lerp(0.12, 0.04, grad_t)
    bb = lerp(0.24, 0.13, grad_t)

    # Subtle top-edge specular sheen
    sheen = (1.0 - smoothstep(-0.90, -0.35, v)) * 0.12
    br = clamp(br + sheen)
    bg = clamp(bg + sheen * 0.65)
    bb = clamp(bb + sheen * 0.65)

    # Inner hairline highlight ring for premium depth
    ring_band = 1.0 - smoothstep(0.0, 0.055, abs(d_badge + 0.055))
    br = lerp(br, 1.0, ring_band * 0.12)
    bg = lerp(bg, 1.0, ring_band * 0.10)
    bb = lerp(bb, 1.0, ring_band * 0.12)

    col = (br, bg, bb, a_badge)

    # Soft drop shadow under mouse silhouette
    d_shadow = sd_rounded_box(u - 0.02, v - 0.06, 0.36, 0.56, 0.31)
    a_shadow = (1.0 - smoothstep(-0.08, 0.12, d_shadow)) * 0.28 * a_badge
    col = blend_over(col, (0.06, 0.01, 0.02, a_shadow))

    # Crisp white gaming mouse body (slightly wider upper deck, tapered bottom)
    taper = 1.0 - 0.10 * clamp((v + 0.2) / 0.8)
    d_mouse = sd_rounded_box(u / taper, v - 0.01, 0.35, 0.56, 0.30) * taper
    a_mouse = 1.0 - smoothstep(-aa, aa, d_mouse)
    if a_mouse > 0.001:
        # Subtle warm-white top-to-bottom shading
        mt = clamp((v + 0.55) / 1.15)
        mr = lerp(1.00, 0.90, mt)
        mg = lerp(1.00, 0.91, mt)
        mb = lerp(1.00, 0.93, mt)
        col = blend_over(col, (mr, mg, mb, a_mouse))

        # Cutouts inside the mouse silhouette (drawn in dark crimson / charcoal)
        # Button split line (vertical center from top edge down to mid-body)
        d_split = sd_capsule(u, v, -0.56, -0.02, 0.026)
        # Horizontal deck separator arc (subtle geometric Legion chevron-ish curve)
        curve_y = -0.04 + 0.16 * (u * u) / (0.35 * 0.35)
        d_arc = abs(v - curve_y) - 0.024
        d_cut = min(d_split, max(d_arc, abs(u) - 0.36))
        a_cut = (1.0 - smoothstep(-aa, aa, d_cut)) * a_mouse
        if a_cut > 0.001:
            col = blend_over(col, (0.68, 0.07, 0.16, a_cut * 0.92))

        # Scroll wheel pill (sharp dark slot with bright crimson core)
        d_wheel_slot = sd_capsule(u, v, -0.37, -0.18, 0.068)
        a_wheel_slot = (1.0 - smoothstep(-aa, aa, d_wheel_slot)) * a_mouse
        if a_wheel_slot > 0.001:
            col = blend_over(col, (0.14, 0.06, 0.08, a_wheel_slot))

        d_wheel_glow = sd_capsule(u, v, -0.34, -0.21, 0.030)
        a_wheel_glow = (1.0 - smoothstep(-aa, aa, d_wheel_glow)) * a_mouse
        if a_wheel_glow > 0.001:
            col = blend_over(col, (0.98, 0.22, 0.33, a_wheel_glow))

        # Subtle bottom Legion chevron glow bar
        d_bar = sd_rounded_box(u, v - 0.37, 0.13, 0.028, 0.026)
        a_bar = (1.0 - smoothstep(-aa, aa, d_bar)) * a_mouse
        if a_bar > 0.001:
            col = blend_over(col, (0.88, 0.11, 0.22, a_bar * 0.90))

    return col


def render_rgba(size):
    """Render size x size RGBA bytes (top-to-bottom)."""
    ss = 4 if size <= 64 else 2
    out = bytearray(size * size * 4)
    px_size = 2.0 / size
    idx = 0
    for y in range(size):
        for x in range(size):
            r = g = b = a = 0.0
            for sy in range(ss):
                for sx in range(ss):
                    u = ((x + (sx + 0.5) / ss) / size) * 2.0 - 1.0
                    v = ((y + (sy + 0.5) / ss) / size) * 2.0 - 1.0
                    cr, cg, cb, ca = sample_pixel(u, v, px_size)
                    # Premultiplied accumulate for clean alpha edges
                    r += cr * ca
                    g += cg * ca
                    b += cb * ca
                    a += ca
            inv = 1.0 / (ss * ss)
            a *= inv
            if a > 1e-6:
                r = clamp((r * inv) / a)
                g = clamp((g * inv) / a)
                b = clamp((b * inv) / a)
            else:
                r = g = b = 0.0
            out[idx] = int(round(r * 255))
            out[idx + 1] = int(round(g * 255))
            out[idx + 2] = int(round(b * 255))
            out[idx + 3] = int(round(a * 255))
            idx += 4
    return bytes(out)


def encode_png(size, rgba):
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    ihdr = struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0)
    raw = bytearray()
    stride = size * 4
    for y in range(size):
        raw.append(0)  # filter type None
        raw.extend(rgba[y * stride:(y + 1) * stride])
    idat = zlib.compress(bytes(raw), 9)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", idat) + chunk(b"IEND", b"")


def encode_dib_icon(size, rgba):
    """32-bit BGRA bottom-up DIB + 1-bit AND mask for maximum Win32 compatibility."""
    xor_rows = bytearray()
    and_stride = ((size + 31) // 32) * 4
    and_rows = bytearray(and_stride * size)
    for y in range(size - 1, -1, -1):
        row_out_y = size - 1 - y
        for x in range(size):
            i = (y * size + x) * 4
            r, g, b, a = rgba[i], rgba[i + 1], rgba[i + 2], rgba[i + 3]
            xor_rows.extend((b, g, r, a))
            if a < 16:
                byte_i = row_out_y * and_stride + (x >> 3)
                and_rows[byte_i] |= (0x80 >> (x & 7))
    bih = struct.pack(
        "<IIIHHIIIIII",
        40,           # biSize
        size,         # biWidth
        size * 2,     # biHeight (XOR + AND)
        1,            # biPlanes
        32,           # biBitCount
        0,            # biCompression (BI_RGB)
        len(xor_rows) + len(and_rows),
        0, 0, 0, 0
    )
    return bih + bytes(xor_rows) + bytes(and_rows)


def pad4(data):
    rem = len(data) & 3
    return data + (b"\x00" * (4 - rem) if rem else b"")


def res_entry(res_type, res_id, data, mem_flags=0x1010, lang=0x0409):
    header = struct.pack("<II", len(data), 32)
    header += struct.pack("<HH", 0xFFFF, res_type)
    header += struct.pack("<HH", 0xFFFF, res_id)
    header += struct.pack("<IHHI", 0, mem_flags, lang, 0)
    header += struct.pack("<I", 0)
    assert len(header) == 32
    return header + pad4(data)


def ver_block(key, value_bytes, w_type, children=b""):
    """Build a Win32 VERSIONINFO node (16-bit/32-bit aligned)."""
    key_u16 = (key + "\x00").encode("utf-16le")
    head = bytearray(struct.pack("<HHH", 0, 0, w_type) + key_u16)
    while len(head) & 3:
        head.append(0)
    if w_type == 1:
        # wValueLength is in WCHARs for string values
        val_len = len(value_bytes) // 2
    else:
        val_len = len(value_bytes)
    head.extend(value_bytes)
    if children:
        while len(head) & 3:
            head.append(0)
        head.extend(children)
    struct.pack_into("<HH", head, 0, len(head), val_len)
    return bytes(head)


def build_version_info():
    v_major, v_minor, v_patch, v_build = 1, 2, 0, 0
    ffi = struct.pack(
        "<13I",
        0xFEEF04BD,                     # dwSignature
        0x00010000,                     # dwStrucVersion
        (v_major << 16) | v_minor,      # dwFileVersionMS
        (v_patch << 16) | v_build,      # dwFileVersionLS
        (v_major << 16) | v_minor,      # dwProductVersionMS
        (v_patch << 16) | v_build,      # dwProductVersionLS
        0x3F,                           # dwFileFlagsMask
        0x0,                            # dwFileFlags
        0x00040004,                     # VOS_NT_WINDOWS32
        0x00000001,                     # VFT_APP
        0x0,                            # dwFileSubtype
        0, 0
    )
    strings = [
        ("CompanyName", "Legion Mouse Control"),
        ("FileDescription", "Legion Mouse Control - Lenovo Legion M410 Utility"),
        ("FileVersion", f"{v_major}.{v_minor}.{v_patch}.{v_build}"),
        ("InternalName", "LegionMouseControl"),
        ("LegalCopyright", "MIT License"),
        ("OriginalFilename", "LegionMouseControl.exe"),
        ("ProductName", "Legion Mouse Control"),
        ("ProductVersion", f"{v_major}.{v_minor}.{v_patch}"),
    ]
    st_children = b""
    for k, v in strings:
        blk = ver_block(k, (v + "\x00").encode("utf-16le"), 1)
        st_children = pad4(st_children) + blk if st_children else blk
    string_table = ver_block("040904B0", b"", 1, st_children)
    sfi = ver_block("StringFileInfo", b"", 1, string_table)
    trans = ver_block("Translation", struct.pack("<HH", 0x0409, 0x04B0), 0)
    vfi = ver_block("VarFileInfo", b"", 1, trans)
    return ver_block("VS_VERSION_INFO", ffi, 0, pad4(sfi) + vfi)


def main():
    repo = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    assets_dir = os.path.join(repo, "assets")
    os.makedirs(assets_dir, exist_ok=True)

    sizes = [16, 24, 32, 48, 64, 256]
    entries = []
    for sz in sizes:
        rgba = render_rgba(sz)
        blob = encode_png(sz, rgba) if sz >= 256 else encode_dib_icon(sz, rgba)
        entries.append((sz, blob))

    # Write .ico
    ico_header = struct.pack("<HHH", 0, 1, len(entries))
    ico_dir = bytearray()
    offset = 6 + 16 * len(entries)
    ico_blobs = bytearray()
    for sz, blob in entries:
        w = 0 if sz >= 256 else sz
        h = 0 if sz >= 256 else sz
        ico_dir.extend(struct.pack("<BBBBHHII", w, h, 0, 0, 1, 32, len(blob), offset))
        ico_blobs.extend(blob)
        offset += len(blob)

    ico_path = os.path.join(assets_dir, "app.ico")
    with open(ico_path, "wb") as f:
        f.write(ico_header + bytes(ico_dir) + bytes(ico_blobs))

    # Write .res (RT_ICON=3, RT_GROUP_ICON=14, RT_VERSION=16)
    res = bytearray()
    res.extend(struct.pack("<II", 0, 32))
    res.extend(struct.pack("<HH", 0xFFFF, 0))
    res.extend(struct.pack("<HH", 0xFFFF, 0))
    res.extend(b"\x00" * 16)

    grp = bytearray(struct.pack("<HHH", 0, 1, len(entries)))
    for icon_id, (sz, blob) in enumerate(entries, start=1):
        res.extend(res_entry(3, icon_id, blob, mem_flags=0x1010))
        w = 0 if sz >= 256 else sz
        h = 0 if sz >= 256 else sz
        grp.extend(struct.pack("<BBBBHHIH", w, h, 0, 0, 1, 32, len(blob), icon_id))

    res.extend(res_entry(14, 1, bytes(grp), mem_flags=0x1030))
    res.extend(res_entry(16, 1, build_version_info(), mem_flags=0x0030))

    res_path = os.path.join(assets_dir, "app.res")
    with open(res_path, "wb") as f:
        f.write(res)

    print(f"Wrote {ico_path} ({os.path.getsize(ico_path):,} bytes)")
    print(f"Wrote {res_path} ({os.path.getsize(res_path):,} bytes)")


if __name__ == "__main__":
    main()

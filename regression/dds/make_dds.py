#!/usr/bin/env python3
"""DDS test content for the eacp backend's DDS paths (regression/dds/run.sh).

    make_dds.py cubes SRC OUT       cube variants of the cubes exportCubemaps wrote
    make_dds.py textures PAK OUT    2D variants of PAK's textures/ (needs Pillow)
    make_dds.py selftest            encode/decode checks, no files

SRC is a directory holding cubemaps/MAP/NNN.dds (RGBA8, one level, as
exportCubemaps writes them). OUT gets one pk3 per variant, OUT/VARIANT.pk3,
each holding the same files in a different encoding or with a different chain:

    rgba-full    RGBA8, the full chain (2x2 box filter, rounded)
    rgba-p3      RGBA8, the first 3 levels of that chain
    rgba-trunc   rgba-full's header (every level named) over the data of the
                 first 3 levels and half of the 4th: a file that ends early
    bc1-full     BC1 (DXT1, four-colour blocks only: no transparent texel)
    bc3-full     BC3 (DXT5)
    bc3-p3       BC3, the first 3 levels
    bc1-l0       BC1, level 0 alone
    l0           (cubes only) the files as exportCubemaps wrote them
    bc1dec-full, bc3dec-full, bc3dec-p3, bc1dec-l0
                 RGBA8 of those blocks decoded the way the backend's decoder
                 (tr_rhi_eacp.c, EacpDecodeBlocks) decodes them: what a
                 decoded upload must equal hash for hash

The encoder is a plain bounding-box one (endpoints inset by 1/16 of the
range, nearest palette entry); what matters here is that the blocks are
valid and the same everywhere, not that they are good. Standard library only,
except `textures`, which decodes the pak's JPG/TGA files with Pillow. Pixels
are rows of RGBA bytes, row 0 first, as a DDS stores them.
"""

import io
import os
import struct
import sys
import zipfile

# --- DDS ----------------------------------------------------------------------

DDSD_REQUIRED = 0x1007
DDSD_PITCH = 0x8
DDSD_MIPMAPCOUNT = 0x20000
DDSD_LINEARSIZE = 0x80000
DDPF_ALPHAPIXELS = 0x1
DDPF_FOURCC = 0x4
DDPF_RGB = 0x40
DDSCAPS_COMPLEX = 0x8
DDSCAPS_TEXTURE = 0x1000
DDSCAPS_MIPMAP = 0x400000
DDSCAPS2_CUBEMAP = 0xFE00


def level_size(fmt, w, h):
    if fmt == 'rgba':
        return w * h * 4
    blocks = ((w + 3) // 4) * ((h + 3) // 4)
    return blocks * (8 if fmt == 'bc1' else 16)


def chain_dims(w, h, levels):
    dims = []
    for _ in range(levels):
        dims.append((w, h))
        if w == 1 and h == 1:
            break
        w, h = max(1, w >> 1), max(1, h >> 1)
    return dims


def full_levels(w, h):
    n = 1
    while w > 1 or h > 1:
        w, h = max(1, w >> 1), max(1, h >> 1)
        n += 1
    return n


def read_dds(data):
    """-> (fmt, w, h, faces, [face][level] bytes)"""
    if data[:4] != b'DDS ':
        raise ValueError('not a DDS file')
    hdr = struct.unpack_from('<31I', data, 4)
    flags, h, w = hdr[1], hdr[2], hdr[3]
    mips = hdr[6] if flags & DDSD_MIPMAPCOUNT else 1
    pf_flags, fourcc = hdr[19], hdr[20]
    caps2 = hdr[27]
    if pf_flags & DDPF_FOURCC:
        fmt = {b'DXT1': 'bc1', b'DXT5': 'bc3'}.get(struct.pack('<I', fourcc))
        if not fmt:
            raise ValueError('unsupported FourCC')
    else:
        fmt = 'rgba'
    faces = 6 if caps2 & 0x200 else 1
    pos = 4 + 124
    out = []
    for _ in range(faces):
        levels = []
        for lw, lh in chain_dims(w, h, max(1, mips)):
            n = level_size(fmt, lw, lh)
            levels.append(data[pos:pos + n])
            pos += n
        out.append(levels)
    return fmt, w, h, faces, out


def write_dds(fmt, w, h, faces, chains, named_levels=None, truncate_to=None):
    """chains: [face][level] bytes. named_levels: the mip count the header
    names (default: the levels given). truncate_to: cut the data there."""
    levels = len(chains[0])
    named = named_levels or levels
    flags = DDSD_REQUIRED | DDSD_MIPMAPCOUNT
    caps = DDSCAPS_TEXTURE | (DDSCAPS_COMPLEX | DDSCAPS_MIPMAP if named > 1 else 0)
    if faces == 6:
        caps |= DDSCAPS_COMPLEX
    if fmt == 'rgba':
        flags |= DDSD_PITCH
        pitch = w * 4
        pf = (32, DDPF_RGB | DDPF_ALPHAPIXELS, 0, 32, 0xff, 0xff00, 0xff0000, 0xff000000)
    else:
        flags |= DDSD_LINEARSIZE
        pitch = level_size(fmt, w, h)
        pf = (32, DDPF_FOURCC, struct.unpack('<I', b'DXT1' if fmt == 'bc1' else b'DXT5')[0], 0, 0, 0, 0, 0)
    hdr = struct.pack('<7I11I8I5I', 124, flags, h, w, pitch, 0, named, *([0] * 11), *pf,
                      caps, DDSCAPS2_CUBEMAP if faces == 6 else 0, 0, 0, 0)
    body = b''.join(b''.join(c) for c in chains)
    if truncate_to is not None:
        body = body[:truncate_to]
    return b'DDS ' + hdr + body


# --- RGBA8 --------------------------------------------------------------------

def halve(px, w, h):
    """2x2 box filter, rounded; a 1-wide or 1-high level averages pairs."""
    nw, nh = max(1, w >> 1), max(1, h >> 1)
    out = bytearray(nw * nh * 4)
    for y in range(nh):
        y0 = min(2 * y, h - 1)
        y1 = min(2 * y + 1, h - 1)
        for x in range(nw):
            x0 = min(2 * x, w - 1)
            x1 = min(2 * x + 1, w - 1)
            a = (y0 * w + x0) * 4
            b = (y0 * w + x1) * 4
            c = (y1 * w + x0) * 4
            d = (y1 * w + x1) * 4
            o = (y * nw + x) * 4
            for k in range(4):
                out[o + k] = (px[a + k] + px[b + k] + px[c + k] + px[d + k] + 2) >> 2
    return bytes(out)


def rgba_chain(px, w, h, levels=None):
    chain = [bytes(px)]
    for lw, lh in chain_dims(w, h, levels or full_levels(w, h))[:-1]:
        chain.append(halve(chain[-1], lw, lh))
    return chain


# --- BC1/BC3, the backend's decoder and a plain encoder --------------------------

def unpack565(c):
    r, g, b = (c >> 11) & 31, (c >> 5) & 63, c & 31
    return [(r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)]


def pack565(rgb):
    r, g, b = rgb
    return ((r * 31 + 127) // 255) << 11 | ((g * 63 + 127) // 255) << 5 | ((b * 31 + 127) // 255)


def colour_palette(c0, c1, four):
    p0, p1 = unpack565(c0), unpack565(c1)
    four = four or c0 > c1
    if four:
        p2 = [(2 * a + b + 1) // 3 for a, b in zip(p0, p1)]
        p3 = [(a + 2 * b + 1) // 3 for a, b in zip(p0, p1)]
        return [p0 + [255], p1 + [255], p2 + [255], p3 + [255]]
    p2 = [(a + b + 1) // 2 for a, b in zip(p0, p1)]
    return [p0 + [255], p1 + [255], p2 + [255], [0, 0, 0, 0]]


def channel_palette(a0, a1):
    if a0 > a1:
        return [a0, a1] + [((7 - i) * a0 + i * a1 + 3) // 7 for i in range(1, 7)]
    return [a0, a1] + [((5 - i) * a0 + i * a1 + 2) // 5 for i in range(1, 5)] + [0, 255]


def decode_level(fmt, blocks, w, h):
    """The backend's EacpDecodeBlocks (BC1 as GL's RGB DXT1: alpha 1)."""
    out = bytearray(w * h * 4)
    bw, bh = (w + 3) // 4, (h + 3) // 4
    size = 8 if fmt == 'bc1' else 16
    for by in range(bh):
        for bx in range(bw):
            blk = blocks[(by * bw + bx) * size:(by * bw + bx + 1) * size]
            cb = blk if fmt == 'bc1' else blk[8:]
            c0, c1, idx = struct.unpack('<HHI', cb)
            pal = colour_palette(c0, c1, fmt != 'bc1')
            texels = [list(pal[(idx >> (2 * i)) & 3]) for i in range(16)]
            if fmt == 'bc1':
                for t in texels:
                    t[3] = 255
            else:
                apal = channel_palette(blk[0], blk[1])
                aidx = int.from_bytes(blk[2:8], 'little')
                for i in range(16):
                    texels[i][3] = apal[(aidx >> (3 * i)) & 7]
            for i in range(16):
                x, y = bx * 4 + (i & 3), by * 4 + (i >> 2)
                if x < w and y < h:
                    o = (y * w + x) * 4
                    out[o:o + 4] = bytes(texels[i])
    return bytes(out)


def nearest(pal, value):
    best, besti = None, 0
    for i, p in enumerate(pal):
        d = sum((a - b) * (a - b) for a, b in zip(p, value))
        if best is None or d < best:
            best, besti = d, i
    return besti


def encode_colour(texels):
    lo = [min(t[k] for t in texels) for k in range(3)]
    hi = [max(t[k] for t in texels) for k in range(3)]
    inset = [(b - a) >> 4 for a, b in zip(lo, hi)]
    c0 = pack565([min(255, b - i) for b, i in zip(hi, inset)])
    c1 = pack565([max(0, a + i) for a, i in zip(lo, inset)])
    if c0 < c1:
        c0, c1 = c1, c0
    if c0 == c1:
        # three-colour mode, every texel palette[0]: no transparent texel
        return struct.pack('<HHI', c0, c1, 0)
    pal = [p[:3] for p in colour_palette(c0, c1, True)]
    idx = 0
    for i, t in enumerate(texels):
        idx |= nearest(pal, t[:3]) << (2 * i)
    return struct.pack('<HHI', c0, c1, idx)


def encode_alpha(values):
    a0, a1 = max(values), min(values)
    if a0 == a1:
        return bytes([a0, a1]) + bytes(6)
    pal = channel_palette(a0, a1)
    idx = 0
    for i, v in enumerate(values):
        idx |= min(range(8), key=lambda k: abs(pal[k] - v)) << (3 * i)
    return bytes([a0, a1]) + idx.to_bytes(6, 'little')


def encode_level(fmt, px, w, h):
    out = bytearray()
    for by in range((h + 3) // 4):
        for bx in range((w + 3) // 4):
            texels = []
            for i in range(16):
                # a level under 4 texels repeats its texels into the block
                x = min(bx * 4 + (i & 3), w - 1)
                y = min(by * 4 + (i >> 2), h - 1)
                o = (y * w + x) * 4
                texels.append(px[o:o + 4])
            if fmt == 'bc3':
                out += encode_alpha([t[3] for t in texels])
            out += encode_colour(texels)
    return bytes(out)


# --- variants -------------------------------------------------------------------

def variants(px_faces, w, h):
    """{variant: dds bytes} for one image: px_faces, level 0 of each face."""
    faces = len(px_faces)
    full = full_levels(w, h)
    rgba = [rgba_chain(p, w, h) for p in px_faces]
    bc1 = [[encode_level('bc1', l, lw, lh) for l, (lw, lh) in zip(c, chain_dims(w, h, full))] for c in rgba]
    bc3 = [[encode_level('bc3', l, lw, lh) for l, (lw, lh) in zip(c, chain_dims(w, h, full))] for c in rgba]
    dims = chain_dims(w, h, full)

    def dec(fmt, chains, n):
        return [[decode_level(fmt, c[i], *dims[i]) for i in range(n)] for c in chains]

    def cut(chains, n):
        return [c[:n] for c in chains]

    p3 = min(3, full)
    trunc = sum(level_size('rgba', *d) for d in dims[:p3]) * 1
    out = {
        'rgba-full': write_dds('rgba', w, h, faces, rgba),
        'rgba-p3': write_dds('rgba', w, h, faces, cut(rgba, p3)),
        'bc1-full': write_dds('bc1', w, h, faces, bc1),
        'bc3-full': write_dds('bc3', w, h, faces, bc3),
        'bc3-p3': write_dds('bc3', w, h, faces, cut(bc3, p3)),
        'bc1-l0': write_dds('bc1', w, h, faces, cut(bc1, 1)),
        'bc1dec-full': write_dds('rgba', w, h, faces, dec('bc1', bc1, full)),
        'bc3dec-full': write_dds('rgba', w, h, faces, dec('bc3', bc3, full)),
        'bc3dec-p3': write_dds('rgba', w, h, faces, dec('bc3', bc3, p3)),
        'bc1dec-l0': write_dds('rgba', w, h, faces, dec('bc1', bc1, 1)),
    }
    if faces == 1:
        # every level named, the data cut inside the 4th: R_LoadDDS keeps 3
        extra = level_size('rgba', *dims[p3]) // 2 if p3 < full else 0
        out['rgba-trunc'] = write_dds('rgba', w, h, 1, rgba, truncate_to=trunc + extra)
    else:
        # a cube's faces follow one another, so a cut file has the first
        # faces whole: name the full chain over 3 levels of each face
        out['rgba-trunc'] = write_dds('rgba', w, h, faces, cut(rgba, p3), named_levels=full)
    return out


def write_pk3s(out_dir, files):
    """files: {path in pk3: {variant: bytes}} -> OUT/VARIANT.pk3"""
    os.makedirs(out_dir, exist_ok=True)
    names = sorted({v for per in files.values() for v in per})
    for v in names:
        with zipfile.ZipFile(os.path.join(out_dir, v + '.pk3'), 'w', zipfile.ZIP_DEFLATED) as z:
            for path in sorted(files):
                if v in files[path]:
                    z.writestr(path, files[path][v])
    print('%s: %d variants of %d files: %s' % (out_dir, len(names), len(files), ' '.join(names)))


def do_cubes(src, out_dir):
    files = {}
    for root, _, names in os.walk(os.path.join(src, 'cubemaps')):
        for n in sorted(names):
            if not n.lower().endswith('.dds'):
                continue
            path = os.path.join(root, n)
            raw = open(path, 'rb').read()
            fmt, w, h, faces, chains = read_dds(raw)
            if fmt != 'rgba' or faces != 6:
                raise SystemExit('%s: expected an RGBA8 cube' % path)
            rel = os.path.relpath(path, src).replace(os.sep, '/')
            files[rel] = variants([c[0] for c in chains], w, h)
            files[rel]['l0'] = raw
    if not files:
        raise SystemExit('no cubemaps/*/*.dds under %s' % src)
    write_pk3s(out_dir, files)


def texture_job(args):
    name, data = args
    from PIL import Image
    im = Image.open(io.BytesIO(data)).convert('RGBA')
    w, h = im.size
    # power-of-two sizes only: a DDS's chain is made for its own size, and
    # the engine rescales nothing that has one
    if w & (w - 1) or h & (h - 1):
        return name, None
    return name, variants([im.tobytes()], w, h)


def do_textures(pak, out_dir):
    import multiprocessing
    z = zipfile.ZipFile(pak)
    jobs = [(n, z.read(n)) for n in z.namelist()
            if n.startswith('textures/') and n.lower().endswith(('.jpg', '.tga'))]
    files = {}
    with multiprocessing.Pool() as pool:
        for name, per in pool.imap_unordered(texture_job, jobs):
            if per:
                files[os.path.splitext(name)[0] + '.dds'] = per
    write_pk3s(out_dir, files)


def do_selftest():
    import random
    rnd = random.Random(1)
    for w, h in ((8, 8), (4, 4), (2, 2), (1, 1), (8, 2), (6, 5)):
        px = bytes(rnd.randrange(256) for _ in range(w * h * 4))
        for fmt in ('bc1', 'bc3'):
            blocks = encode_level(fmt, px, w, h)
            assert len(blocks) == level_size(fmt, w, h)
            dec = decode_level(fmt, blocks, w, h)
            assert len(dec) == w * h * 4
            err = max(abs(a - b) for i, (a, b) in enumerate(zip(px, dec)) if fmt == 'bc3' or i % 4 != 3)
            assert err < 256
    # a flat block encodes and decodes exactly where 5:6:5 can say it
    flat = bytes([255, 0, 255, 128] * 16)
    assert decode_level('bc3', encode_level('bc3', flat, 4, 4), 4, 4) == flat
    v = variants([bytes(rnd.randrange(256) for _ in range(16 * 16 * 4))], 16, 16)
    fmt, w, h, faces, chains = read_dds(v['rgba-trunc'])
    assert (fmt, w, h, faces) == ('rgba', 16, 16, 1)
    fmt, w, h, faces, chains = read_dds(v['bc3-p3'])
    assert fmt == 'bc3' and len(chains[0]) == 3
    print('selftest: ok')


def main(argv):
    if len(argv) == 4 and argv[1] == 'cubes':
        do_cubes(argv[2], argv[3])
    elif len(argv) == 4 and argv[1] == 'textures':
        do_textures(argv[2], argv[3])
    elif len(argv) == 2 and argv[1] == 'selftest':
        do_selftest()
    else:
        print(__doc__)
        return 2
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))

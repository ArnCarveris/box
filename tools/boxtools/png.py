"""8 bit, non interlaced PNG files without an image library: gray, gray alpha, RGB and RGBA."""
import struct
import zlib

SIGNATURE = b"\x89PNG\r\n\x1a\n"
CHANNELS = {0: 1, 4: 2, 2: 3, 6: 4}
COLOR = {channels: color for color, channels in CHANNELS.items()}


def chunk(kind, body):
    """A chunk with its length and CRC."""
    return (struct.pack(">I", len(body)) + kind + body +
            struct.pack(">I", zlib.crc32(kind + body) & 0xffffffff))


def write(path, width, height, rows, channels=3, level=9, sub=False):
    """Write rows of width * channels bytes, unfiltered or with the Sub filter."""
    raw = bytearray()
    for row in rows:
        row = bytes(row)
        if sub:
            raw.append(1)
            raw += bytes((row[i] - (row[i - channels] if i >= channels else 0)) & 255
                         for i in range(len(row)))
        else:
            raw.append(0)
            raw += row
    with open(path, "wb") as f:
        f.write(SIGNATURE)
        f.write(chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, COLOR[channels], 0, 0,
                                           0)))
        f.write(chunk(b"IDAT", zlib.compress(bytes(raw), level)))
        f.write(chunk(b"IEND", b""))


def data(png):
    """The IHDR and the inflated, still filtered IDAT of the bytes of a PNG."""
    pos = len(SIGNATURE)
    header = None
    idat = []
    while pos + 8 <= len(png):
        length, kind = struct.unpack(">I4s", png[pos:pos + 8])
        if kind == b"IHDR":
            header = png[pos + 8:pos + 8 + length]
        elif kind == b"IDAT":
            idat.append(png[pos + 8:pos + 8 + length])
        elif kind == b"IEND":
            break
        pos += 12 + length
    return header, zlib.decompress(b"".join(idat))


def unfilter_add(a, b):
    n = len(a)
    high = int.from_bytes(b"\x80" * n, "big")
    low = int.from_bytes(b"\x7f" * n, "big")
    x = int.from_bytes(a, "big")
    y = int.from_bytes(b, "big")
    return bytearray((((x & low) + (y & low)) ^ ((x ^ y) & high)).to_bytes(n, "big"))


def unfilter_row(kind, line, prev, bpp):
    n = len(line)
    if kind == 1:
        for x in range(bpp, n):
            line[x] = (line[x] + line[x - bpp]) & 255
    elif kind == 2:
        line = unfilter_add(line, prev)
    elif kind == 3:
        for x in range(n):
            left = line[x - bpp] if x >= bpp else 0
            line[x] = (line[x] + ((left + prev[x]) >> 1)) & 255
    elif kind == 4:
        for x in range(n):
            a = line[x - bpp] if x >= bpp else 0
            b = prev[x]
            c = prev[x - bpp] if x >= bpp else 0
            pa = abs(b - c)
            pb = abs(a - c)
            pc = abs(a + b - c - c)
            if pa <= pb and pa <= pc:
                pred = a
            elif pb <= pc:
                pred = b
            else:
                pred = c
            line[x] = (line[x] + pred) & 255
    elif kind != 0:
        raise ValueError("unknown PNG filter %d" % kind)
    return line


def read(path):
    """The width, height, channels and rows of bytes of a PNG file."""
    with open(path, "rb") as f:
        png = f.read()
    if not png.startswith(SIGNATURE):
        raise ValueError("%s is not a PNG" % path)
    header, raw = data(png)
    width, height, depth, color, _, _, interlace = struct.unpack(">IIBBBBB", header)
    if depth != 8 or color not in CHANNELS or interlace:
        raise ValueError("%s: only 8 bit, non interlaced gray or RGB(A) PNGs" % path)
    channels = CHANNELS[color]
    stride = width * channels
    prev = bytearray(stride)
    rows = []
    for y in range(height):
        offset = y * (stride + 1)
        line = unfilter_row(raw[offset], bytearray(raw[offset + 1:offset + 1 + stride]), prev,
                            channels)
        rows.append(bytes(line))
        prev = line
    return width, height, channels, rows


def to_rgb(line, channels):
    if channels == 3:
        return bytes(line)
    out = bytearray(len(line) // channels * 3)
    if channels == 4:
        out[0::3] = line[0::4]
        out[1::3] = line[1::4]
        out[2::3] = line[2::4]
    else:
        gray = line[0::channels]
        out[0::3] = gray
        out[1::3] = gray
        out[2::3] = gray
    return bytes(out)


def read_rgb(path):
    """The width, height and RGB rows of a PNG file."""
    width, height, channels, rows = read(path)
    return width, height, [to_rgb(row, channels) for row in rows]

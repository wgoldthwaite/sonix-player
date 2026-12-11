"""Read Rockbox RB12 .fnt bitmap fonts."""
import struct

class Font:
    def __init__(self, path):
        d = open(path, "rb").read()
        assert d[:4] == b"RB12"
        (self.maxw, self.height, self.ascent, self.depth, self.first, self.default,
         self.n, nbits, noff, nwid) = struct.unpack("<HHHHIIIIII", d[4:36])
        p = 36
        self.bits = d[p:p + nbits]; p += nbits
        wide = nbits >= 0xFFDB
        align = 4 if wide else 2
        if noff:
            p = (p + align - 1) // align * align
            fmt = "<%d%s" % (noff, "I" if wide else "H")
            self.offsets = struct.unpack(fmt, d[p:p + noff * (4 if wide else 2)])
            p += noff * (4 if wide else 2)
        else:
            self.offsets = None
        self.widths = d[p:p + nwid] if nwid else None

    def glyph(self, code):
        """(width, rows) for a codepoint, rows as lists of 0/1, or None when
        the font has no glyph of its own for it."""
        i = code - self.first
        if i < 0 or i >= self.n:
            return None
        w = self.widths[i] if self.widths else self.maxw
        off = self.offsets[i] if self.offsets else i * self.maxw * ((self.height + 7) // 8)
        if self.offsets and i != self.default - self.first and off == self.offsets[self.default - self.first] and code != self.default:
            return None
        rows = [[0] * w for _ in range(self.height)]
        if self.depth:
            # Anti-aliased: 4 bits a pixel, row after row, high nibble first.
            for y in range(self.height):
                for x in range(w):
                    k = y * w + x
                    b = self.bits[off + k // 2]
                    v = (b >> 4) if k % 2 == 0 else (b & 15)
                    rows[y][x] = 15 - v  # stored as coverage of the background
            return w, rows
        strips = (self.height + 7) // 8
        for s in range(strips):
            for x in range(w):
                b = self.bits[off + s * w + x]
                for k in range(8):
                    y = s * 8 + k
                    if y < self.height and (b >> k) & 1:
                        rows[y][x] = 1
        return w, rows

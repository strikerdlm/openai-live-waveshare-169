"""Bake Pocket Live's two glass control surfaces into RGB565 flash spans."""
import itertools
import math
from pathlib import Path
import sys

WIDTH, HEIGHT = 240, 280
SPLIT = 204  # Everything above this row is shared by both layouts.
BASE = (9, 16, 25)
HEADER = (11, 6, 229, 38, 16)
FOOTER = (11, 242, 229, 274, 16)
READY = (11, 214, 229, 274, 19)


def unit(x):
    return min(1.0, max(0.0, x))


def smooth(x):
    x = unit(x)
    return x * x * (3 - 2 * x)


def bell(x):
    return math.exp(-x * x)


def mix(a, b, t):
    return tuple(x + (y - x) * t for x, y in zip(a, b))


def field(x, y):
    """Two broad sweeps of light crossing the glass, fading into a dark reading area."""
    if y < 86:
        fade = smooth((86 - y) / 51)
        curve = 45 - .43 * x + .0008 * (x - 70) ** 2
        sweep = bell((y - curve) / 13) * bell((x - 45) / 122)
        thread = bell((y - curve + 11) / 2.6) * bell((x - 31) / 89)
        wash = bell((x - 183) / 94) * bell((y + 6) / 41)
        return (BASE[0] + fade * (7*sweep + 10*thread + 25*wash),
                BASE[1] + fade * (44*sweep + 35*thread + 18*wash),
                BASE[2] + fade * (49*sweep + 33*thread + 54*wash))
    if y > 183:
        fade = smooth((y - 183) / 64)
        curve = 289 - .36 * x + .00065 * (x - 125) ** 2
        sweep = bell((y - curve) / 15) * bell((x - 148) / 118)
        thread = bell((y - curve - 13) / 2.8) * bell((x - 173) / 91)
        wash = bell((x - 3) / 81) * bell((y - 270) / 36)
        return (BASE[0] + fade * (36*sweep + 26*thread + 3*wash),
                BASE[1] + fade * (26*sweep + 31*thread + 35*wash),
                BASE[2] + fade * (65*sweep + 48*thread + 37*wash))
    return BASE


def edge(x, y, box):
    """Signed distance and outward unit normal, including the rounded corners."""
    left, top, right, bottom, radius = box
    dx = x - min(right - radius, max(left + radius, x))
    dy = y - min(bottom - radius, max(top + radius, y))
    length = math.hypot(dx, dy)
    if length:
        return length - radius, dx / length, dy / length
    # No bevel direction is needed deeper inside the face.
    return -min(x - left, right - x, y - top, bottom - y), 0.0, 0.0


def glass(x, y, box):
    backdrop = field(x, y)
    left, top, right, bottom, _ = box
    if x < left - 6 or x > right + 6 or y < top - 6 or y > bottom + 10:
        return backdrop, 0
    distance, nx, ny = edge(x, y, box)
    shadow_distance = max(0, edge(x, y - 3, box)[0])
    shadow = mix(backdrop, (3, 8, 16), .50 * bell(shadow_distance / 3))
    coverage = unit(.5 - distance)
    if not coverage:
        return shadow, 0

    depth = max(0.0, -distance)
    bend = 9 * unit(1 - depth / 6) ** 2
    u, v = x - bend * nx, y - bend * ny
    # Sample the original light field through the bevel. A soft interior tint
    # keeps the labels readable as the brighter ribbons cross the surface.
    scatter = mix(field(u - 2, v - 1), field(u + 2, v + 1), .5)
    face = mix(scatter, (40, 52, 70), .46)
    face = mix(face, (113, 157, 179), .14 * math.exp(-depth / 4))
    face = mix(face, (6, 14, 25), .17 * bell((depth - 2.9) / 1.1))
    key = max(0, -.62 * nx - .78 * ny) ** 3
    counter = max(0, .76 * nx + .65 * ny) ** 4
    rim = bell((depth - .65) / .9)
    strength = .08 + .72 * key * (.48 + .52 * bell((x - 53) / 73)) + .42 * counter
    face = mix(face, (192, 237, 245), rim * strength)

    # The right shoulder reflects the current action colour. Quantize the mask
    # to the same four-bit alpha used by the device's existing glyph renderer.
    glint = round(12 * coverage * counter * smooth((y - bottom + 16) / 9) * bell((x - (right - 13)) / 24)
                  * bell((depth - 1.2) / 1.25))
    return mix(shadow, face, coverage), glint


def rgb565(color, x, y):
    # A fixed 2 × 2 ordered dither softens low-light gradients on the 5/6-bit
    # channels. Fade it out completely over the flat reading area and corners.
    delta = max(abs(c - base) for c, base in zip(color, BASE))
    phase = ((-3, 1), (3, -1))[y & 1][x & 1] / 8
    offset = phase * .65 * min(1.0, delta / 12)
    r, g, b = (max(0, min(255, round(c + step * offset))) for c, step in zip(color, (8, 4, 8)))
    return (r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)


def band(start, stop, box):
    pixels, glints = [], []
    for y in range(start, stop):
        for x in range(WIDTH):
            # The firmware's 35 px conservative optical mask is tested pixel by pixel.
            dx = max(0, 34 - min(x, WIDTH - 1 - x))
            dy = max(0, 34 - min(y, HEIGHT - 1 - y))
            color, alpha = (BASE, 0) if dx*dx + dy*dy > 35*35 else glass(x + .5, y + .5, box)
            pixels.append(rgb565(color, x, y))
            if alpha and box != HEADER:
                glints.append((len(pixels) - 1, alpha))
    return pixels, glints


def spans(pixels):
    """Encode pixel pairs as flat fills, alternating dither colours, or literal pairs."""
    words, literal = [], []
    limit = 0x3fff

    def flush():
        if literal:
            words.append(0x8000 | (len(literal) // 2))
            words.extend(literal)
            literal.clear()

    pairs = zip(pixels[::2], pixels[1::2], strict=True)
    for (even, odd), group in itertools.groupby(pairs):
        length = sum(1 for _ in group)
        if length == 1:
            literal.extend((even, odd))
            if len(literal) == 2 * limit:
                flush()
        else:
            flush()
            while length:
                count = min(length, limit)
                if even == odd:
                    words.extend((count, even))
                else:
                    words.extend((0x4000 | count, even, odd))
                length -= count
    flush()
    return words


def array(name, words):
    lines = [", ".join(f"0x{v:04x}" for v in words[i:i+12]) for i in range(0, len(words), 12)]
    return f"constexpr uint16_t {name}[] = {{\n" + ",\n".join(lines) + "\n};\n"


def generate(path):
    parts = [f"static_assert(width == {WIDTH} && height == {HEIGHT});\n",
             f"constexpr int glass_split = {SPLIT};\n"]
    for name, start, stop, box in (("top", 0, SPLIT, HEADER), ("foot", SPLIT, HEIGHT, FOOTER),
                                   ("ready_foot", SPLIT, HEIGHT, READY)):
        pixels, glints = band(start, stop, box)
        parts.append(array(name, spans(pixels)))
        if glints:
            # One 16-bit word per tinted pixel: 12-bit offset from the first
            # glint, four-bit alpha. Both shoulders fit in the same small band.
            origin = glints[0][0]
            if glints[-1][0] - origin >= 4096:
                raise ValueError("Glass reflection exceeds the packed offset range")
            parts.append(f"constexpr int {name}_origin = {origin};\n")
            parts.append(array(name + "_glint", [(i - origin) << 4 | a for i, a in glints]))
    path.write_text("\n".join(parts), encoding="ascii")


if __name__ == "__main__":
    generate(Path(sys.argv[1]))

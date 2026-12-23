# draws the logic signs the text fonts lack, as strokes with round ends
import math, sys
from shapely.geometry import LineString, MultiLineString, Polygon
from shapely.ops import unary_union
from fontTools.fontBuilder import FontBuilder
from fontTools.pens.ttGlyphPen import TTGlyphPen

def arc(cx, cy, rx, ry, a, b, n=40):
    return [(cx + rx*math.cos(math.radians(a+(b-a)*i/n)), cy + ry*math.sin(math.radians(a+(b-a)*i/n))) for i in range(n+1)]

def signs(w, ax, cap, s, m):
    """w advance, ax maths axis, cap cap height, s stroke, m side margin"""
    L, R = m + s/2, w - m - s/2
    mid = w/2
    g = {}
    hh = (R-L)*0.26 if w > cap else (R-L)*0.32
    g[0x2192] = [[(L, ax), (R, ax)], [(R-hh, ax+hh), (R, ax), (R-hh, ax-hh)]]                 # →
    d = hh*0.62 if hh*0.62 > s*0.95 else s*0.95
    H = d + s*0.95
    g[0x21D2] = [[(L, ax+d), (R-d*1.0, ax+d)], [(L, ax-d), (R-d*1.0, ax-d)], [(R-H, ax+H), (R, ax), (R-H, ax-H)]]  # ⇒
    lo, hi = s/2, cap - s/2
    q = (hi-lo)*0.42
    g[0x2227] = [[(L, ax-q), (mid, ax+q), (R, ax-q)]]                                          # ∧
    g[0x2228] = [[(L, ax+q), (mid, ax-q), (R, ax+q)]]                                          # ∨
    g[0x2200] = [[(L, hi), (mid, lo), (R, hi)], [(L+(mid-L)*0.36, hi-(hi-lo)*0.36), (R-(R-mid)*0.36, hi-(hi-lo)*0.36)]]  # ∀
    g[0x2203] = [[(L, hi), (R, hi), (R, lo), (L, lo)], [(L+s*0.4, cap/2), (R, cap/2)]]         # ∃
    r = (R-L)*0.5
    ry = min(q, r)
    g[0x2208] = [[(R, ax+ry)] + arc(L+ry, ax, ry, ry, 90, 270) + [(R, ax-ry)], [(L, ax), (R-s*0.3, ax)]]                # ∈
    k = q*0.72
    g[0x2264] = [[(R, ax+q), (L, ax+q-k), (R, ax+q-2*k)], [(L, ax-q-s*0.15), (R, ax-q-s*0.15)]]                         # ≤
    g[0x2265] = [[(L, ax+q), (R, ax+q-k), (L, ax+q-2*k)], [(L, ax-q-s*0.15), (R, ax-q-s*0.15)]]                         # ≥
    e = max(s*0.95, q*0.38)
    g[0x2260] = [[(L, ax+e), (R, ax+e)], [(L, ax-e), (R, ax-e)], [(mid-q*0.5, ax-q*1.05), (mid+q*0.5, ax+q*1.05)]]      # ≠
    # ♡
    c = (R-L)/4
    top = ax + c*0.75
    lob = arc(mid+c, top, c, c, 180, -20)
    pts = lob + [(mid, ax-c*2.0)]
    g[0x2661] = [pts + [(2*mid-x, y) for x, y in reversed(pts)]]
    g[0x2261] = [[(L, ax+q*0.75), (R, ax+q*0.75)], [(L, ax), (R, ax)], [(L, ax-q*0.75), (R, ax-q*0.75)]]                # ≡
    return g

def build(name, style, upm, asc, desc, w, ax, cap, s, m, out, bold=False):
    names = ['.notdef']; cmap = {}
    glyphs = {'.notdef': TTGlyphPen(None).glyph()}
    for cp, strokes in signs(w, ax, cap, s, m).items():
        shape = unary_union([LineString(p).buffer(s/2, quad_segs=10) for p in strokes]).simplify(upm/2000)
        pen = TTGlyphPen(None)
        for poly in (shape.geoms if hasattr(shape, 'geoms') else [shape]):
            for ring, cw in [(poly.exterior, True)] + [(h, False) for h in poly.interiors]:
                pts = list(ring.coords)[:-1]
                if ring.is_ccw == cw: pts.reverse()
                pen.moveTo(tuple(map(round, pts[0])))
                for p in pts[1:]: pen.lineTo(tuple(map(round, p)))
                pen.closePath()
        n = 'uni%04X' % cp; names.append(n); cmap[cp] = n; glyphs[n] = pen.glyph()
    fb = FontBuilder(upm, isTTF=True)
    fb.setupGlyphOrder(names); fb.setupCharacterMap(cmap); fb.setupGlyf(glyphs)
    gl = fb.font['glyf']
    fb.setupHorizontalMetrics({n: (w, getattr(gl[n], 'xMin', 0) or 0) for n in names})
    fb.setupHorizontalHeader(ascent=asc, descent=desc)
    fb.setupNameTable({'familyName': name, 'styleName': style, 'copyright': 'Copyright (c) 2026 vanishingcrystals. MIT licence.'})
    fb.setupOS2(sTypoAscender=asc, sTypoDescender=desc, usWinAscent=asc, usWinDescent=-desc, usWeightClass=700 if bold else 400)
    fb.setupPost(); fb.font.flavor = 'woff2'; fb.save(out)

O = sys.argv[1]
build('Kalkul Signs', 'Regular', 1024, 1277, -380, 860, 368, 736, 96, 40, O+'/kalkul-signs.woff2')
build('Kalkul Signs Mono', 'Regular', 2048, 1600, -700, 1228, 582, 1187, 136, 100, O+'/kalkul-signs-mono.woff2')
build('Kalkul Signs Mono', 'Bold', 2048, 1600, -700, 1228, 582, 1187, 215, 70, O+'/kalkul-signs-mono-bold.woff2', True)

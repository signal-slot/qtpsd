#!/usr/bin/env python3
# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only
"""Measures, from Photoshop's own pixels, the numbers QPsdTextItem draws text with.

Reads the PSD/PSB files of tests/auto/3rdparty/psd-zoo with the reader of
scripts/measure_text_decorations.py (no third-party PSD reader, nothing a
reader produced): the alpha channel of a text layer's own pixel data, which is
the glyph coverage as Photoshop wrote it, and the merged Image Data. The only
other input is a font file for the two measurements that need the font's
advances (--font).

  shear     the slope of the vertical stems of faux italic text (FauxItalicShear)
  stroke    the stems of Strong text against the same stems of Smooth text
            (StrongAntiAliasStroke)
  gamma     the exponent that turns the layer's coverage into the Image Data
            value of black text on white and white text on black (TextBlendGamma)
  fauxbold  the stems and the glyph pitch of faux bold text against the same
            glyphs without it (FauxBoldStrokeFactor, FauxBoldAdvanceFactor)
  grid      the sub-pixel phases of the glyphs that occur several times in one
            layer, per font size (glyphPositionGrid())
  emoji     the width and pitch of the colour emoji of text/emoji (colorBitmapEmScale())
  all       every one of them on the files the numbers were taken from

Usage: measure_text_glyphs.py [--zoo DIR] [--font FILE] {shear|stroke|gamma|fauxbold|grid|emoji|all}
"""

import argparse
import importlib.util
import math
import os
import re
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
_spec = importlib.util.spec_from_file_location('measure_text_decorations',
                                               os.path.join(HERE, 'measure_text_decorations.py'))
reader = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(reader)

DEFAULT_ZOO = os.path.join(HERE, '..', 'tests', 'auto', '3rdparty', 'psd-zoo')


def load(zoo, name):
    return reader.read_psd(os.path.join(zoo, name))


def text_layers(psd):
    return [l for l in psd['layers'] if b'TySh' in l['extra'] and -1 in l['pixels']]


def styles(layer):
    """The style sheets of the layer's runs: size, faux bold, faux italic, underline."""
    e = layer['extra']
    i = e.find(b'/RunArray [', e.find(b'/StyleRun'))
    j = e.find(b'/RunLengthArray', i)
    body = e[i:j].decode('latin-1')
    out = []
    for block in body.split('/StyleSheetData')[1:]:
        d = {}
        m = re.search(r'/FontSize ([\d.]+)', block)
        d['size'] = float(m.group(1)) if m else None
        for key in ('FauxBold', 'FauxItalic', 'Underline', 'Strikethrough'):
            m = re.search(r'/' + key + r' (true|false)', block)
            d[key] = bool(m) and m.group(1) == 'true'
        out.append(d)
    return out


AA_NAMES = {'Anno': 'None', 'AnCr': 'Crisp', 'AnSt': 'Strong', 'AnSm': 'Smooth', 'AnSh': 'Sharp',
            'AnStrong': 'Strong', 'None': 'None', 'Sharp': 'Sharp',
            'Crisp': 'Crisp', 'Strong': 'Strong', 'Smooth': 'Smooth'}


def antialias(layer):
    """The anti-aliasing method of a text layer, from the TySh descriptor's
    `enum` item: type 'enum', then a length-prefixed type ID (length 0: four
    bytes; here 'Annt'), then a length-prefixed enum value (length 0: four
    bytes: 'Anno' None, 'AnSh' Sharp, 'AnCr' Crisp, 'AnSt' Strong, 'AnSm'
    Smooth).  Returns the readable name, or None without such an item."""
    e = layer['extra']
    for m in re.finditer(b'enum', e):
        i = m.end()
        try:
            n, = struct.unpack_from('>I', e, i)
            i += 4
            tid = e[i:i + (n or 4)]
            i += n or 4
            if tid != b'Annt':
                continue
            n, = struct.unpack_from('>I', e, i)
            i += 4
            val = e[i:i + (n or 4)].decode('latin-1')
        except Exception:
            continue
        if val.startswith('antiAlias'):  # the string-ID forms: antiAliasSharp, antiAliasNone, ...
            val = val[9:]
        return AA_NAMES.get(val, val)
    return None


def components(layer):
    """8-connected components of the layer's alpha: dicts with the integer
    box, the ink (sum of coverage) and the coverage-weighted centre, all in
    document pixels (a pixel x covers x .. x+1)."""
    left, top, right, bottom = layer['rect']
    alpha = layer['pixels'][-1]
    h, w = len(alpha), right - left
    seen = [[False] * w for _ in range(h)]
    out = []
    for y0 in range(h):
        for x0 in range(w):
            if alpha[y0][x0] == 0 or seen[y0][x0]:
                continue
            stack = [(x0, y0)]
            seen[y0][x0] = True
            px = []
            while stack:
                x, y = stack.pop()
                px.append((x, y))
                for dy in (-1, 0, 1):
                    for dx in (-1, 0, 1):
                        nx, ny = x + dx, y + dy
                        if 0 <= nx < w and 0 <= ny < h and not seen[ny][nx] and alpha[ny][nx]:
                            seen[ny][nx] = True
                            stack.append((nx, ny))
            ink = sum(alpha[y][x] for x, y in px) / 255.0
            cx = sum((x + 0.5) * alpha[y][x] for x, y in px) / 255.0 / ink + left
            cy = sum((y + 0.5) * alpha[y][x] for x, y in px) / 255.0 / ink + top
            xs = [x for x, _ in px]
            ys = [y for _, y in px]
            out.append({'x0': min(xs) + left, 'x1': max(xs) + left + 1, 'y0': min(ys) + top,
                        'y1': max(ys) + top + 1, 'ink': ink, 'cx': cx, 'cy': cy})
    out.sort(key=lambda c: (c['x0'], c['y0']))
    return out


def row_sum(layer, y, x0, x1):
    """Coverage (in pixels of full ink) of document row y over document columns x0..x1."""
    left, top, right, bottom = layer['rect']
    row = layer['pixels'][-1][y - top]
    return sum(row[x - left] for x in range(max(x0, left), min(x1, right))) / 255.0


def linfit(xs, ys):
    n = len(xs)
    mx, my = sum(xs) / n, sum(ys) / n
    sxx = sum((x - mx) ** 2 for x in xs)
    sxy = sum((x - mx) * (y - my) for x, y in zip(xs, ys))
    slope = sxy / sxx
    icpt = my - slope * mx
    res = math.sqrt(sum((y - icpt - slope * x) ** 2 for x, y in zip(xs, ys)) / n)
    return slope, icpt, res


# ---------------------------------------------------------------- shear

def stem_centres(layer, comp, rows):
    """x centre of the ink of `comp` on each of `rows` (document rows)."""
    left, top, right, bottom = layer['rect']
    alpha = layer['pixels'][-1]
    pts = []
    for y in rows:
        row = alpha[y - top]
        xs = range(comp['x0'], comp['x1'])
        s = sum(row[x - left] for x in xs)
        if s:
            pts.append((y + 0.5, sum((x + 0.5) * row[x - left] for x in xs) / s))
    return pts


def measure_shear(zoo):
    """Faux italic: the capital I is a plain rectangle in Roboto, so its centre
    runs along the shear; the slope of the centre against the height above the
    baseline is the tangent of the angle."""
    print('# shear: slope of the vertical bar of the capital I, centre x against height above the baseline')
    for name, glyph_index in (('text/italic.psd', 0), ('text/faux_italic.psd', 4)):
        psd = load(zoo, name)
        for layer in text_layers(psd):
            oy = reader.text_origin(layer['extra'])[1]
            comps = components(layer)
            comp = comps[glyph_index]
            # the bar is the whole glyph, rows within the cap height only
            rows = range(comp['y0'], comp['y1'])
            pts = stem_centres(layer, comp, rows)
            pts = pts[1:-1]  # the first and last row are partly covered
            slope, icpt, res = linfit([oy - y for y, _ in pts], [x for _, x in pts])
            print(f'{name} ({styles(layer)[0]["size"]:g} px): glyph {glyph_index} box x {comp["x0"]}..{comp["x1"]},'
                  f' y {comp["y0"]}..{comp["y1"]}; {len(pts)} rows; slope {slope:.5f}'
                  f' = tan({math.degrees(math.atan(slope)):.2f} deg), residual {res:.3f} px')


# ---------------------------------------------------------------- stroke

def measure_stroke(zoo):
    """Strong against Smooth, the same 36 px Roboto Regular, Image Data not used:
    the layer coverage of a row across the straight left stem of the r and n of
    "Strong" and of the m and h of "Smooth", 8 px above the baseline (half way up
    the x-height, no crossbar or arch there)."""
    print('# stroke: width of a vertical stem (coverage of a row across it), Strong against Smooth')
    pairs = {}
    for name, picks in (('text/anti_alias_strong.psd', {'r': 2, 'n': 4}),
                        ('text/anti_alias_smooth.psd', {'m': 1, 'h': 5}),
                        ('text/anti_alias_crisp.psd', {'C': 0}),
                        ('text/anti_alias_sharp.psd', {'S': 0})):
        psd = load(zoo, name)
        layer = text_layers(psd)[0]
        comps = components(layer)
        oy = reader.text_origin(layer['extra'])[1]
        y = int(oy) - 8
        for ch, idx in picks.items():
            c = comps[idx]
            w = row_sum(layer, y, c['x0'], c['x0'] + 6)
            pairs[(name, ch)] = w
            print(f'{name}: glyph {idx} ({ch}), left stem at row {y - oy:+.0f}: {w:.3f} px')
    strong = [pairs[('text/anti_alias_strong.psd', c)] for c in 'rn']
    smooth = [pairs[('text/anti_alias_smooth.psd', c)] for c in 'mh']
    print(f'Strong stems {strong[0]:.3f}, {strong[1]:.3f}; Smooth stems {smooth[0]:.3f}, {smooth[1]:.3f};'
          f' Strong - Smooth = {strong[0] - smooth[0]:+.3f}, {strong[1] - smooth[1]:+.3f}'
          f' (mean {(sum(strong) - sum(smooth)) / 2:+.3f} px)')


# ---------------------------------------------------------------- gamma

def srgb_to_linear(v):
    s = v / 255.0
    return s / 12.92 if s <= 0.04045 else ((s + 0.055) / 1.055) ** 2.4


def measure_gamma(zoo):
    print('# gamma: Image Data of text over a flat background against the layer coverage;'
          ' black on white: linear light = (1 - c) ** g, white on black: c ** g')
    cases = (('text/with_color.psd', None), ('text/long_content.psd', 'white_bg_black_text'),
             ('text/anti_alias_smooth.psd', 'white_bg_black_text'),
             ('text/white_on_black.psd', 'black_bg_white_text'))
    for name, kind in cases:
        psd = load(zoo, name)
        layer = text_layers(psd)[0]
        left, top, right, bottom = layer['rect']
        alpha = layer['pixels'][-1]
        planes = psd['image']
        W = psd['width']
        if kind is None:
            # coloured text: the red channel (text colour 1.0, 0.0, 0.0)
            kind = 'red'
        pts = []
        values = []
        for y in range(bottom - top):
            for x in range(right - left):
                a = alpha[y][x]
                if 0 < a < 255:
                    if kind == 'red':
                        # R stays 255 on white and on red text; the green channel
                        # carries the coverage of a red text over white
                        v = planes[1][top + y][left + x]
                        values.append(v)
                        pts.append((a / 255.0, srgb_to_linear(v), 'gw'))
                    elif kind == 'white_bg_black_text':
                        values.append(planes[0][top + y][left + x])
                        pts.append((a / 255.0, srgb_to_linear(planes[0][top + y][left + x]), 'bw'))
                    else:
                        values.append(planes[0][top + y][left + x])
                        pts.append((a / 255.0, srgb_to_linear(planes[0][top + y][left + x]), 'wb'))
        if not pts:
            print(f'{name}: no partly covered pixel')
            continue

        def error(g):
            s = 0.0
            for c, lin, mode in pts:
                pred = c ** g if mode == 'wb' else (1 - c) ** g
                s += (pred - lin) ** 2
            return math.sqrt(s / len(pts))
        def levels(g, plain=False):
            """RMS difference, in 8-bit levels, of the predicted Image Data value from the actual one."""
            s2 = 0.0
            n = 0
            for (c, lin, mode), v in zip(pts, values):
                if plain:  # QPainter's blend: the value itself is blended by the coverage
                    pred = (c if mode == 'wb' else 1 - c) * 255
                else:
                    t = c ** g if mode == 'wb' else (1 - c) ** g
                    pred = 255 * (t * 12.92 if t <= 0.0031308 else 1.055 * t ** (1 / 2.4) - 0.055)
                s2 += (pred - v) ** 2
                n += 1
            return math.sqrt(s2 / n)
        best = min((g / 1000.0 for g in range(1000, 3001)), key=error)
        print(f'{name}: {len(pts)} partly covered pixels; best exponent {best:.3f}'
              f' (RMS {error(best):.4f} in linear light); at 1.45 RMS {error(1.45):.4f},'
              f' at 1.0 {error(1.0):.4f}, at 2.2 {error(2.2):.4f};'
              f' RMS in 8-bit levels: {levels(best):.2f} at {best:.3f}, {levels(1.45):.2f} at 1.45,'
              f' {levels(0, True):.2f} blending the values (plain sRGB)')


# ---------------------------------------------------------------- faux bold

def measure_fauxbold(zoo, font):
    """Faux bold (text/faux_bold, "Faux Bold") against the same 30 px Roboto Regular
    without it (text/faux_italic, "Faux Italic", sheared by the measured shear)."""
    print('# fauxbold: the stem of the l and the glyph pitch of "Faux", faux bold against faux italic (30 px)')
    b = text_layers(load(zoo, 'text/faux_bold.psd'))[0]
    i = text_layers(load(zoo, 'text/faux_italic.psd'))[0]
    bc, ic = components(b), components(i)
    oy = reader.text_origin(b['extra'])[1]
    shear = math.tan(math.radians(10))
    lb, li = bc[6], ic[7]
    wb = [row_sum(b, int(oy) - dy, lb['x0'], lb['x1']) for dy in range(4, 18)]
    wi = [row_sum(i, int(oy) - dy, li['x0'], li['x1']) for dy in range(4, 18)]
    mb, mi = sum(wb) / len(wb), sum(wi) / len(wi)
    print(f'stem of the l, rows 4..17 above the baseline: faux bold {mb:.3f} px ({min(wb):.3f}..{max(wb):.3f}),'
          f' plain {mi:.3f} px ({min(wi):.3f}..{max(wi):.3f}); growth {mb - mi:.3f} px'
          f' = {(mb - mi) / 30:.5f} em = 1/{30 / (mb - mi):.1f} em')
    # The l is a rectangle: its height is its ink over its stem width
    hb, hi = lb['ink'] / mb, li['ink'] / mi
    print(f'height of the l (ink / stem width): faux bold {hb:.3f} px, plain {hi:.3f} px; growth {hb - hi:.3f} px'
          f' (the stems grew {mb - mi:.3f} px: {(mb - mi) / (hb - hi):.1f} times as much sideways as up)')
    ink_b = sum(c['ink'] for c in bc[:4])
    ink_i = sum(c['ink'] for c in ic[:4])
    print(f'ink of the four glyphs F a u x: faux bold {ink_b:.1f}, plain {ink_i:.1f} ({ink_b / ink_i:.3f} times)')
    ds = []
    for k in range(4):
        cb, ci = bc[k], ic[k]
        plain_cx = ci['cx'] - shear * (oy - ci['cy'])
        ds.append(cb['cx'] - plain_cx)
        print(f'glyph {k} ("Faux"[{k}]): centre x faux bold {cb["cx"]:.3f}, plain (unsheared) {plain_cx:.3f},'
              f' difference {ds[-1]:+.3f}')
    slope, icpt, res = linfit(list(range(4)), ds)
    print(f'difference per glyph: {slope:.3f} px (intercept {icpt:+.3f}, residual {res:.3f}) = {slope / 30:.4f} em')
    # the same on the second word's glyphs against the plain ones is not possible: "Bold" and
    # "Italic" share no glyph


# ---------------------------------------------------------------- grid

def find_texts(zoo):
    for root, _, files in os.walk(zoo):
        for f in sorted(files):
            if f.endswith(('.psd', '.psb')):
                yield os.path.join(root, f)


def circular_distance_to_grid(d, g):
    r = (d / g) - round(d / g)
    return abs(r) * g


def measure_grid(zoo, only=None):
    print('# grid: glyphs that occur several times in a layer (same height, same ink within 3 %,'
          ' same width within a pixel, same height of the centre within 0.15 px) have the same shape; their sub-pixel phase')
    print('# (coverage-weighted centre x mod 1) is the same on a whole pixel grid, two values 0.5 apart')
    print('# on a half pixel grid, four 0.25 apart on a quarter pixel one, anything without a grid.')
    print('# Only glyphs of one line are grouped (the lines of a paragraph start alike, which would hide the grid).')
    print('# Per layer: size, anti-aliasing, groups, and for each grid step the share of groups whose')
    print('# members all lie within 0.06 px of a common grid lattice (best phase offset).')
    rows = []
    for path in find_texts(zoo):
        rel = os.path.relpath(path, zoo)
        if only and rel not in only:
            continue
        data = open(path, 'rb').read()
        if b'TySh' not in data or len(data) > 6_000_000:
            continue
        try:
            psd = reader.read_psd(path)
        except Exception as ex:  # unreadable corner of the corpus: not this tool's business
            print(f'# {rel}: skipped ({ex})')
            continue
        for layer in text_layers(psd):
            st = styles(layer)
            if not st:
                continue
            sizes = {s['size'] for s in st}
            if len(sizes) != 1 or any(s['FauxBold'] or s['Underline'] or s['Strikethrough']
                                       for s in st):
                continue
            tysh = layer['extra'].find(b'TySh')
            xx, xy, yx, yy = struct.unpack_from('>4d', layer['extra'], tysh + 4 + 4 + 2)
            if abs(xx - 1) > 1e-6 or abs(yy - 1) > 1e-6 or abs(xy) > 1e-6 or abs(yx) > 1e-6:
                continue
            if 'Roboto'.encode('utf-16-be') not in layer['extra']:
                continue
            comps = [c for c in components(layer) if c['ink'] > 3.0]
            groups = []
            for c in comps:
                d = c['cx'] - c['x0']
                for g in groups:
                    r = g[0]
                    if (r['y1'] - r['y0'] == c['y1'] - c['y0'] and abs(r['ink'] - c['ink']) <= 0.03 * r['ink']
                            and abs(r['x1'] - r['x0'] - (c['x1'] - c['x0'])) <= 1
                            and abs((r['cx'] - r['x0']) - d) <= 1.1  # the box edge moves by a pixel with the phase
                            and abs(r['cy'] - c['cy']) <= 0.15):  # the same line, the same glyph
                        g.append(c)
                        break
                else:
                    groups.append([c])
            groups = [g for g in groups if len(g) >= 2]
            if not groups:
                continue
            fits = {}
            counts = {}
            for step in (1.0, 0.5, 0.25):
                ok = 0
                for g in groups:
                    ph = [c['cx'] % 1.0 for c in g]
                    # best common offset: try each member's phase as the lattice origin
                    best = min(max(circular_distance_to_grid(p - o, step) for p in ph) for o in ph)
                    ok += best <= 0.06
                fits[step] = ok / len(groups)
                counts[step] = ok
            rows.append((sizes.pop(), antialias(layer), rel, layer['name'], len(groups),
                         sum(len(g) for g in groups), fits, counts))
    rows.sort(key=lambda r: (-r[0], r[2]))
    total = {}
    for size, aa, rel, name, ng, nm, fits, counts in rows:
        print(f'{size:6g} px {aa!s:7} {rel:44} {ng:3d} groups {nm:4d} glyphs  fit 1 px {fits[1.0]:.2f}'
              f'  0.5 px {fits[0.5]:.2f}  0.25 px {fits[0.25]:.2f}')
        for key in (size, (size, aa)):
            t = total.setdefault(key, [0, 0, 0, 0])
            t[0] += ng
            for k, step in enumerate((1.0, 0.5, 0.25)):
                t[1 + k] += counts[step]
    print('# Per size, over every file (a group is one glyph that occurs on one line more than once):')
    for size in sorted((k for k in total if not isinstance(k, tuple)), reverse=True):
        n, a, b, c = total[size]
        print(f'{size:6g} px: {n:3d} groups; within 0.06 px of a lattice of 1 px: {a:3d}, of 0.5 px: {b:3d},'
              f' of 0.25 px: {c:3d}  (chance for a pair: 12 %, 24 %, 48 %)')
    print('# Per size and anti-aliasing method:')
    for key in sorted((k for k in total if isinstance(k, tuple)), key=lambda k: (-k[0], str(k[1]))):
        n, a, b, c = total[key]
        print(f'{key[0]:6g} px {key[1]!s:7}: {n:3d} groups; within 0.06 px of a lattice of 1 px: {a:3d}, of 0.5 px: {b:3d},'
              f' of 0.25 px: {c:3d}')


# ---------------------------------------------------------------- emoji

def sfnt_tables(data):
    n = struct.unpack_from('>H', data, 4)[0]
    out = {}
    for k in range(n):
        tag, _, off, ln = struct.unpack_from('>4sIII', data, 12 + 16 * k)
        out[tag.decode('latin-1')] = (off, ln)
    return out


def cmap_lookup(data, tables, cp):
    off, _ = tables['cmap']
    n = struct.unpack_from('>H', data, off + 2)[0]
    for k in range(n):
        pid, eid, so = struct.unpack_from('>HHI', data, off + 4 + 8 * k)
        sub = off + so
        fmt = struct.unpack_from('>H', data, sub)[0]
        if fmt == 12:
            (ng,) = struct.unpack_from('>I', data, sub + 12)
            for g in range(ng):
                s, e, gid = struct.unpack_from('>III', data, sub + 16 + 12 * g)
                if s <= cp <= e:
                    return gid + cp - s
        elif fmt == 4 and cp < 0x10000:
            segx2 = struct.unpack_from('>H', data, sub + 6)[0]
            seg = segx2 // 2
            ends = struct.unpack_from(f'>{seg}H', data, sub + 14)
            starts = struct.unpack_from(f'>{seg}H', data, sub + 16 + segx2)
            deltas = struct.unpack_from(f'>{seg}h', data, sub + 16 + 2 * segx2)
            ro_at = sub + 16 + 3 * segx2
            ros = struct.unpack_from(f'>{seg}H', data, ro_at)
            for s in range(seg):
                if starts[s] <= cp <= ends[s]:
                    if ros[s] == 0:
                        return (cp + deltas[s]) & 0xffff
                    g = struct.unpack_from('>H', data, ro_at + 2 * s + ros[s] + 2 * (cp - starts[s]))[0]
                    return (g + deltas[s]) & 0xffff if g else 0
    return 0


def hmtx_advance(data, tables, gid):
    hhea = tables['hhea'][0]
    nh = struct.unpack_from('>H', data, hhea + 34)[0]
    off = tables['hmtx'][0]
    return struct.unpack_from('>H', data, off + 4 * min(gid, nh - 1))[0]


def measure_emoji(zoo, font, args_roboto):
    print('# emoji: colour emoji of text/emoji.psd (36 px), layer alpha components')
    psd = load(zoo, 'text/emoji.psd')
    layer = text_layers(psd)[0]
    print(f'styles {styles(layer)}')
    comps = [c for c in components(layer) if c['ink'] > 50]
    ox = reader.text_origin(layer['extra'])[0]
    for c in comps:
        print(f'  ink box x {c["x0"]}..{c["x1"]} ({c["x1"] - c["x0"]} px wide, {c["x0"] - ox:+.1f} from the origin),'
              f' y {c["y0"]}..{c["y1"]} ({c["y1"] - c["y0"]} px tall)')
    pitches = [b['cx'] - a['cx'] for a, b in zip(comps, comps[1:])]
    print(f'  pitch of the ink centres: {", ".join(f"{p:.2f}" for p in pitches)} px')
    if font and os.path.exists(font):
        data = open(font, 'rb').read()
        t = sfnt_tables(data)
        upem = struct.unpack_from('>H', data, t['head'][0] + 18)[0]
        print(f'  {os.path.basename(font)}: unitsPerEm {upem}')
        for cp in (0x1F600, 0x1F680, 0x20, 0x1F31F):
            gid = cmap_lookup(data, t, cp)
            adv = hmtx_advance(data, t, gid)
            print(f'  U+{cp:04X}: glyph {gid}, hmtx advance {adv}/{upem} em = {adv * 36 / upem:.2f} px at 36 px')
        a = hmtx_advance(data, t, cmap_lookup(data, t, 0x1F600))
        s = hmtx_advance(data, t, cmap_lookup(data, t, 0x20))
        print(f'  pitch emoji + the emoji font\'s own space at 36 px (em = font size): {(a + s) * 36 / upem:.2f} px')
        rob = args_roboto
        if rob and os.path.exists(rob):
            rd = open(rob, 'rb').read()
            rt = sfnt_tables(rd)
            rup = struct.unpack_from('>H', rd, rt['head'][0] + 18)[0]
            sp = hmtx_advance(rd, rt, cmap_lookup(rd, rt, 0x20)) * 36 / rup
            mean = sum(pitches) / len(pitches)
            print(f'  {os.path.basename(rob)} space at 36 px: {sp:.2f} px; so the emoji advance in the Image Data'
                  f' is {mean:.2f} - {sp:.2f} = {mean - sp:.2f} px = {(mean - sp) / 36:.4f} em'
                  f' (font: {a}/{upem} = {a / upem:.4f} em; Qt without the fix: {a / upem * 109 / 128:.4f} em)')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('what', choices=['shear', 'stroke', 'gamma', 'fauxbold', 'grid', 'emoji', 'all'])
    ap.add_argument('--zoo', default=DEFAULT_ZOO)
    ap.add_argument('--font', default='/usr/share/fonts/truetype/noto/NotoColorEmoji.ttf',
                    help='the font file whose advances the emoji measurement compares with')
    ap.add_argument('--roboto', default='/usr/share/fonts/truetype/roboto/unhinted/RobotoTTF/Roboto-Regular.ttf',
                    help='the font of the text around the emoji (the width of its space)')
    ap.add_argument('--only', action='append', help='grid: restrict to this psd-zoo path (repeatable)')
    args = ap.parse_args()
    w = args.what
    if w in ('shear', 'all'):
        measure_shear(args.zoo)
    if w in ('stroke', 'all'):
        measure_stroke(args.zoo)
    if w in ('gamma', 'all'):
        measure_gamma(args.zoo)
    if w in ('fauxbold', 'all'):
        measure_fauxbold(args.zoo, args.font)
    if w in ('grid', 'all'):
        measure_grid(args.zoo, args.only)
    if w in ('emoji', 'all'):
        measure_emoji(args.zoo, args.font, args.roboto)
    return 0


if __name__ == '__main__':
    sys.exit(main())

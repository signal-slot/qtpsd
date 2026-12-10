#!/usr/bin/env python3
# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only
"""Measures the underline and strike-out bars Photoshop drew in a PSD/PSB.

Reads Photoshop's own pixels only, straight from the file: the alpha channel
of each text layer's pixel data (the glyph coverage as Photoshop wrote it)
and the merged Image Data, whose coverage is recovered from the text-gamma
blend over white (black text: value = sRGB((1 - c) ** 1.45 in linear light),
QPsdTextItem's TextBlendGamma). No third-party PSD reader is used.

For every text layer whose engine data has an underline or a strike-out it
prints, per row of the layer, the summed coverage of the row over the given
column range (default: the whole layer), in pixels of full ink, and the
coverage of one column inside the bar.

With --summary it prints the bars instead: the coverage of each row they
cover, their top, bottom, thickness and horizontal extent, relative to the
text origin (the TySh translation: the first baseline's anchor).

Usage: measure_text_decorations.py FILE [--summary] [--columns X0:X1] [--rows Y0:Y1]
"""

import argparse
import struct
import sys
import zlib


def read_psd(path):
    with open(path, 'rb') as f:
        data = f.read()
    sig, version = struct.unpack_from('>4sH', data, 0)
    if sig != b'8BPS' or version not in (1, 2):
        raise SystemExit(f'{path}: not a PSD/PSB')
    psb = version == 2
    channels, height, width, depth, mode = struct.unpack_from('>HIIHH', data, 12)
    if depth != 8:
        raise SystemExit(f'{path}: depth {depth} is not handled')
    pos = 26
    (n,) = struct.unpack_from('>I', data, pos)
    pos += 4 + n  # colour mode data
    (n,) = struct.unpack_from('>I', data, pos)
    pos += 4 + n  # image resources
    if psb:
        (n,) = struct.unpack_from('>Q', data, pos)
        pos += 8
    else:
        (n,) = struct.unpack_from('>I', data, pos)
        pos += 4
    layer_and_mask_end = pos + n
    layers = read_layers(data, pos, psb) if n else []
    image = read_image_data(data, layer_and_mask_end, width, height, channels, psb)
    return {'width': width, 'height': height, 'mode': mode, 'layers': layers,
            'image': image, 'channels': channels}


def unpack_rle_rows(data, pos, rows, width, psb):
    counts = []
    fmt = '>I' if psb else '>H'
    step = 4 if psb else 2
    for i in range(rows):
        counts.append(struct.unpack_from(fmt, data, pos + i * step)[0])
    pos += rows * step
    out = []
    for c in counts:
        row = bytearray()
        end = pos + c
        while pos < end:
            h = data[pos]
            pos += 1
            if h < 128:
                row += data[pos:pos + h + 1]
                pos += h + 1
            elif h > 128:
                row += bytes([data[pos]]) * (257 - h)
                pos += 1
        out.append(bytes(row[:width]))
    return out, pos


def decode_channel(data, pos, length, width, height, psb):
    (compression,) = struct.unpack_from('>H', data, pos)
    body = pos + 2
    if compression == 0:
        return [data[body + y * width:body + (y + 1) * width] for y in range(height)]
    if compression == 1:
        return unpack_rle_rows(data, body, height, width, psb)[0]
    if compression in (2, 3):
        raw = zlib.decompress(data[body:pos + length])
        if compression == 3:  # prediction: deltas per row
            raw = bytearray(raw)
            for y in range(height):
                for x in range(1, width):
                    raw[y * width + x] = (raw[y * width + x] + raw[y * width + x - 1]) & 0xff
            raw = bytes(raw)
        return [raw[y * width:(y + 1) * width] for y in range(height)]
    raise SystemExit(f'compression {compression} is not handled')


def read_layers(data, pos, psb):
    if psb:
        (n,) = struct.unpack_from('>Q', data, pos)
        pos += 8
    else:
        (n,) = struct.unpack_from('>I', data, pos)
        pos += 4
    if n == 0:
        return []
    (count,) = struct.unpack_from('>h', data, pos)
    pos += 2
    count = abs(count)
    layers = []
    for _ in range(count):
        top, left, bottom, right, nch = struct.unpack_from('>iiiiH', data, pos)
        pos += 18
        chans = []
        for _ in range(nch):
            if psb:
                cid, clen = struct.unpack_from('>hQ', data, pos)
                pos += 10
            else:
                cid, clen = struct.unpack_from('>hI', data, pos)
                pos += 6
            chans.append((cid, clen))
        pos += 12  # blend signature, key, opacity, clipping, flags, filler
        (extra,) = struct.unpack_from('>I', data, pos)
        pos += 4
        extra_end = pos + extra
        (mlen,) = struct.unpack_from('>I', data, pos)
        pos += 4 + mlen
        (blen,) = struct.unpack_from('>I', data, pos)
        pos += 4 + blen
        nlen = data[pos]
        name = data[pos + 1:pos + 1 + nlen].decode('latin-1')
        layers.append({'rect': (left, top, right, bottom), 'channels': chans, 'name': name,
                       'extra': data[pos:extra_end]})
        pos = extra_end
    for layer in layers:
        left, top, right, bottom = layer['rect']
        w, h = right - left, bottom - top
        layer['pixels'] = {}
        for cid, clen in layer['channels']:
            if w > 0 and h > 0 and cid >= -1:
                layer['pixels'][cid] = decode_channel(data, pos, clen, w, h, psb)
            pos += clen
    return layers


def read_image_data(data, pos, width, height, channels, psb):
    (compression,) = struct.unpack_from('>H', data, pos)
    pos += 2
    planes = []
    if compression == 0:
        for c in range(channels):
            base = pos + c * width * height
            planes.append([data[base + y * width:base + (y + 1) * width] for y in range(height)])
    elif compression == 1:
        step = 4 if psb else 2
        fmt = '>I' if psb else '>H'
        counts = [struct.unpack_from(fmt, data, pos + i * step)[0] for i in range(channels * height)]
        pos += channels * height * step
        for c in range(channels):
            rows = []
            for y in range(height):
                n = counts[c * height + y]
                rows.append(unpack_rle_rows_body(data, pos, n, width))
                pos += n
            planes.append(rows)
    else:
        raise SystemExit(f'Image Data compression {compression} is not handled')
    return planes


def unpack_rle_rows_body(data, pos, n, width):
    row = bytearray()
    end = pos + n
    while pos < end:
        h = data[pos]
        pos += 1
        if h < 128:
            row += data[pos:pos + h + 1]
            pos += h + 1
        elif h > 128:
            row += bytes([data[pos]]) * (257 - h)
            pos += 1
    return bytes(row[:width])


GAMMA = 1.45


def coverage_from_value(v):
    """Black text over white through the text-gamma blend: v -> coverage."""
    s = v / 255.0
    linear = s / 12.92 if s <= 0.04045 else ((s + 0.055) / 1.055) ** 2.4
    return 1.0 - linear ** (1.0 / GAMMA)


def text_origin(extra):
    """The translation of the TySh transform: the first baseline's anchor."""
    at = extra.find(b'TySh')
    if at < 0:
        return None
    # signature, key, length, version (2), then xx xy yx yy tx ty
    values = struct.unpack_from('>6d', extra, at + 4 + 4 + 2)
    return values[4], values[5]


def bars(layer):
    """The bars of a text layer, from its own alpha: rows whose ink runs
    without a gap from one end to the other. Inside a bar every column is
    covered at least as much as the bar covers the row (a glyph over it
    only adds, as 1 - (1 - bar) (1 - glyph)), so the bar's coverage of a
    row is the least coverage between its two end columns, and an end
    column covers the share of a pixel the bar reaches into it."""
    left, top, right, bottom = layer['rect']
    alpha = layer['pixels'].get(-1)
    if not alpha:
        return []
    rows = []
    for y, row in enumerate(alpha):
        xs = [x for x, a in enumerate(row) if a]
        # A bar runs under (or through) the whole run, not one glyph
        if len(xs) < 8 or xs[-1] - xs[0] + 1 < len(row) / 2:
            continue
        x0, x1 = xs[0], xs[-1]
        inner = row[x0 + 1:x1]
        cov = min(inner) if inner else 0
        if cov == 0:
            continue
        rows.append({'y': top + y, 'coverage': cov / 255.0,
                     'left': left + x0 + 1 - min(1.0, row[x0] / cov),
                     'right': left + x1 + min(1.0, row[x1] / cov)})
    # Contiguous rows form one bar
    out = []
    for r in rows:
        if out and out[-1][-1]['y'] == r['y'] - 1:
            out[-1].append(r)
        else:
            out.append([r])
    return out


def glyph_ink(layer, skip_rows):
    """First and last column of the layer with ink outside `skip_rows`."""
    left, top, right, bottom = layer['rect']
    alpha = layer['pixels'].get(-1)
    first = last = None
    for y, row in enumerate(alpha):
        if top + y in skip_rows:
            continue
        for x, a in enumerate(row):
            if a:
                first = left + x if first is None else min(first, left + x)
                last = left + x if last is None else max(last, left + x)
    return first, last


def summary(path, psd):
    for layer in psd['layers']:
        extra = layer['extra']
        if b'TySh' not in extra:
            continue
        kinds = [k for k, key in (('underline', b'/Underline true'), ('strike-out', b'/Strikethrough true'))
                 if key in extra]
        if not kinds:
            continue
        ox, oy = text_origin(extra)
        found = bars(layer)
        skip = {r['y'] for bar in found for r in bar}
        g0, g1 = glyph_ink(layer, skip)
        print(f'{path}: layer "{layer["name"]}" ({", ".join(kinds)}), text origin ({ox:g}, {oy:g}),'
              f' glyph ink columns {g0}..{g1} (outside the bar rows)')
        for bar in found:
            cov = ', '.join(f'row {r["y"]} {r["coverage"]:.3f}' for r in bar)
            top_edge = bar[0]['y'] + 1 - bar[0]['coverage']
            bottom_edge = bar[-1]['y'] + bar[-1]['coverage']
            l = min(r['left'] for r in bar)
            rgt = max(r['right'] for r in bar)
            print(f'  bar: {cov}; top {top_edge:.3f} ({oy - top_edge:+.3f} above the baseline),'
                  f' bottom {bottom_edge:.3f} ({oy - bottom_edge:+.3f}), thickness {bottom_edge - top_edge:.3f};'
                  f' x {l:.3f}..{rgt:.3f} ({l - ox:+.3f}..{rgt - ox:+.3f} from the origin, {rgt - l:.3f} long)')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('file')
    ap.add_argument('--columns', help='X0:X1 document columns to sum over (inclusive)')
    ap.add_argument('--rows', help='Y0:Y1 document rows to print (inclusive)')
    ap.add_argument('--summary', action='store_true', help='print the bars only')
    args = ap.parse_args()
    psd = read_psd(args.file)
    if args.summary:
        summary(args.file, psd)
        return 0
    W, H = psd['width'], psd['height']
    for layer in psd['layers']:
        if b'TySh' not in layer['extra'] or b'/Underline true' not in layer['extra'] \
                and b'/Strikethrough true' not in layer['extra']:
            continue
        left, top, right, bottom = layer['rect']
        alpha = layer['pixels'].get(-1)
        print(f'# layer "{layer["name"]}" rect x {left}..{right - 1}, y {top}..{bottom - 1}')
        x0, x1 = left, right - 1
        if args.columns:
            x0, x1 = (int(v) for v in args.columns.split(':'))
        y0, y1 = top, bottom - 1
        if args.rows:
            y0, y1 = (int(v) for v in args.rows.split(':'))
        gray = psd['image'][0]
        print('# row  layer-alpha-sum  imagedata-coverage-sum  (over columns %d..%d, %d px);'
              ' first/last column with layer alpha >= 0.5' % (x0, x1, x1 - x0 + 1))
        for y in range(y0, y1 + 1):
            a_sum = 0.0
            first = last = None
            if alpha and top <= y < bottom:
                row = alpha[y - top]
                for x in range(max(x0, left), min(x1, right - 1) + 1):
                    a = row[x - left] / 255.0
                    a_sum += a
                    if a >= 0.5:
                        first = x if first is None else first
                        last = x
            c_sum = 0.0
            if 0 <= y < H:
                for x in range(max(0, x0), min(W - 1, x1) + 1):
                    c_sum += coverage_from_value(gray[y][x])
            print(f'{y:5d}  {a_sum:9.3f}  {c_sum:9.3f}  {first} {last}')


if __name__ == '__main__':
    sys.exit(main())

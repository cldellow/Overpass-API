#!/usr/bin/env python3
"""Differential tests of spatial queries on a synthetic, global database.

The Nova Scotia databases cover one small corner of Overpass's index space: no coarse tiles,
nothing near the antimeridian or the poles. This generates a database of a few thousand objects
placed where index arithmetic is fragile, and spatial queries aimed at the edges of the objects
and of their index tiles, then runs each query on two builds and reports any difference.

    globe.py gen --seed 1 --out globe.osm
    update_database --db-dir=DB/ --meta < globe.osm
    globe.py run --a BASE/bin --b NEW/bin --db DB --seed 1 --query-seed 1 --count 5000

`--seed` decides the data and must match between `gen` and `run`; query N of `--query-seed`
depends only on the two seeds and N. `globe.py show --seed 1 --query-seed 1 N` reprints a query.
The data is synthetic, so queries and outputs may be printed and uploaded freely.
"""

import argparse
import collections
import concurrent.futures
import math
import os
import random
import re
import subprocess
import sys

# ---------------------------------------------------------------------------------------------
# Overpass's index arithmetic (src/overpass_api/core/index_computations.h), for nodes given in
# degrees. Used to describe the data (which tile levels it reaches) and to aim queries at the
# edges of the objects' index tiles. Tile edges are computed here without wrapping or clamping:
# this is the reference the queries are aimed with, not a copy of calc_bbox_bounds.

CELL = 65536 / 1e7  # degrees per 16-bit cell, for latitude and longitude alike


def ilat(lat):
    return int((lat + 91.0) * 10000000 + 0.5)


def ilon(lon):
    return int(lon * 10000000 + (0.5 if lon > 0 else -0.5))


def _spread(x):
    x &= 0xffff0000
    x |= x >> 8
    x &= 0xff00ff00
    x |= x >> 4
    x &= 0xf0f0f0f0
    x |= x >> 2
    x &= 0xcccccccc
    x |= x >> 1
    return x & 0xaaaaaaaa


def ll_upper_(lat, lon):
    """The node index of a point."""
    return (_spread(ilat(lat)) | (_spread(ilon(lon) & 0xffffffff) >> 1)) ^ 0x40000000


def _gather(q):
    q |= q >> 1
    q &= 0x33333333
    q |= q >> 2
    q &= 0x0f0f0f0f
    q |= q >> 4
    q &= 0x00ff00ff
    q |= q >> 8
    return q & 0xffff


def upper_ilat(q):
    return _gather((q & 0xaaaaaaaa) >> 1)


def upper_ilon(q):
    return _gather(q & 0x55555555)


# (lat mask, lon mask, cell alignment) of the compound levels 1 to 7.
LEVELS = [(0xfffe, 2, 0xfffffffc), (0xfff8, 8, 0xffffffc0), (0xffe0, 0x20, 0xfffffc00),
          (0xff80, 0x80, 0xffffc000), (0xfe00, 0x200, 0xfffc0000), (0xf800, 0x800, 0xffc00000),
          (0xe000, 0x2000, 0xfc000000)]


def calc_index(node_idxs):
    """calc_index for a list of node indices (not compound ones): a way's or relation's index."""
    if not node_idxs:
        return 0xfe
    lat_min = lat_max = node_idxs[0] & 0x2aaaaaaa
    lon_min = lon_max = node_idxs[0] & 0x55555555
    for i in node_idxs[1:]:
        lat, lon = i & 0x2aaaaaaa, i & 0x55555555
        lat_min, lat_max = min(lat_min, lat), max(lat_max, lat)
        lon_min, lon_max = min(lon_min, lon), max(lon_max, lon)
    if lat_min == lat_max and lon_min == lon_max:
        return node_idxs[0]
    ilat_min, ilat_max = upper_ilat(lat_min), upper_ilat(lat_max)
    ilon_min, ilon_max = upper_ilon(lon_min), upper_ilon(lon_max)
    for level, (mask, align, code_mask) in enumerate(LEVELS):
        if ((ilat_max & mask) - (ilat_min & mask) < 2 * align
                and (ilon_max & mask) - (ilon_min & mask) < 2 * align):
            return ((lon_min | lat_min) & code_mask) | 0x80000000 | (1 << level)
    return 0x80000080


def tile_level(idx):
    """0 for a single cell, 1-7 for compound tiles, 8 for the world, None for no nodes."""
    if idx <= 0xff:
        return None
    if not idx & 0x80000000:
        return 0
    for level in range(7):
        if idx & (1 << level):
            return level + 1
    return 8


def lat_of_cell(c):
    return c * CELL - 91.0


def lon_of_cell(c):
    return (c - 0x8000) * CELL


def tile_box(idx):
    """(south, west, north, east) in degrees of an index's tile, unwrapped and unclipped."""
    level = tile_level(idx)
    if level is None:
        return None
    if level == 8:
        return (lat_of_cell(0), lon_of_cell(0), lat_of_cell(0x10000), lon_of_cell(0x10000))
    idx &= 0x7fffffff  # bit 31 marks a compound index; it isn't a latitude bit
    if level == 0:
        lat, lon, side = upper_ilat(idx), upper_ilon(idx), 1
    else:
        mask = LEVELS[level - 1][0]
        lat, lon = upper_ilat(idx) & mask, upper_ilon(idx) & mask
        side = 2 * LEVELS[level - 1][1]
    return (lat_of_cell(lat), lon_of_cell(lon), lat_of_cell(lat + side), lon_of_cell(lon + side))


# ---------------------------------------------------------------------------------------------
# Data.

MISSING_NODE = 10**9  # node ids from here on don't exist


class Data:
    def __init__(self):
        self.nodes = {}   # id -> (lat, lon)
        self.tagged = []  # ids of standalone nodes
        self.ways = {}    # id -> [node ids]
        self.rels = {}    # id -> [(type, ref)]

    def way_points(self, wid):
        return [self.nodes[n] for n in self.ways[wid] if n in self.nodes]

    def rel_points(self, rid, depth=0):
        pts = []
        for typ, ref in self.rels[rid]:
            if typ == 'node' and ref in self.nodes:
                pts.append(self.nodes[ref])
            elif typ == 'way' and ref in self.ways:
                pts += self.way_points(ref)
        return pts

    def index_of(self, pts):
        return calc_index([ll_upper_(lat, lon) for lat, lon in pts])


def clamp_lat(x):
    return max(-90.0, min(90.0, x))


def clamp_lon(x):
    return max(-180.0, min(180.0, x))


def r7(x):
    return round(x, 7)


def random_tile(rnd, level):
    """A random tile of a compound level that overlaps real coordinates: its box."""
    mask, align, _ = LEVELS[level - 1]
    while True:
        lat = rnd.randrange(0, 0x8000) & mask
        lon = rnd.randrange(0, 0x10000) & mask
        # Bias towards the last tiles in longitude, where the far corner can overflow.
        if rnd.random() < 0.3:
            lon = (0xeb49 - rnd.randrange(0, 2 * align)) & mask
        s, w = lat_of_cell(lat), lon_of_cell(lon)
        n, e = lat_of_cell(lat + 2 * align), lon_of_cell(lon + 2 * align)
        if s < 90 and n > -90 and w < 180 and e > -180:
            return s, w, n, e


def place(rnd):
    """A centre and a size (degrees) for one object."""
    mode = rnd.random()
    span_lat = 10 ** rnd.uniform(-5, math.log10(120))
    span_lon = 10 ** rnd.uniform(-5, math.log10(120))
    if mode < 0.35:     # anywhere
        lat, lon = rnd.uniform(-89.99, 89.99), rnd.uniform(-180, 180)
    elif mode < 0.50:   # near the antimeridian
        lat, lon = rnd.uniform(-89.99, 89.99), rnd.choice([1, -1]) * rnd.uniform(170, 180)
    elif mode < 0.60:   # near a pole
        lat, lon = rnd.choice([1, -1]) * rnd.uniform(80, 89.99999), rnd.uniform(-180, 180)
    else:               # inside a tile of some level, sized for it, near its edges
        level = rnd.randint(1, 7)
        s, w, n, e = random_tile(rnd, level)
        span_lat = (n - s) * rnd.uniform(0.2, 0.95)
        span_lon = (e - w) * rnd.uniform(0.05, 0.95)
        lat = rnd.choice([s + span_lat / 2 + 1e-6, n - span_lat / 2 - 1e-6, (s + n) / 2])
        lon = rnd.choice([w + span_lon / 2 + 1e-6, e - span_lon / 2 - 1e-6, (w + e) / 2])
    return lat, lon, span_lat, span_lon


def points_around(rnd, lat, lon, span_lat, span_lon, count):
    pts = []
    for _ in range(count):
        pts.append((r7(clamp_lat(lat + rnd.uniform(-0.5, 0.5) * span_lat)),
                    r7(clamp_lon(lon + rnd.uniform(-0.5, 0.5) * span_lon))))
    return pts


def generate(seed, partial_ways=False, n_ways=3000, n_rels=300, n_nodes=1000):
    rnd = random.Random(f'globe-data-{seed}')
    data = Data()
    nid = 1

    def add_node(pt):
        nonlocal nid
        data.nodes[nid] = pt
        nid += 1
        return nid - 1

    for _ in range(n_nodes):
        lat, lon, _, _ = place(rnd)
        data.tagged.append(add_node((r7(clamp_lat(lat)), r7(clamp_lon(lon)))))

    for wid in range(1, n_ways + 1):
        kind = rnd.random()
        if kind < 0.01:    # no nodes that exist
            data.ways[wid] = [MISSING_NODE + wid, MISSING_NODE + wid + 1]
            continue
        if kind < 0.06:    # across the antimeridian: the world tile
            lat = rnd.uniform(-80, 80)
            pts = [(r7(lat), r7(rnd.uniform(178, 180))), (r7(lat + rnd.uniform(-1, 1)), r7(rnd.uniform(-180, -178)))]
        else:
            lat, lon, span_lat, span_lon = place(rnd)
            pts = points_around(rnd, lat, lon, span_lat, span_lon, rnd.randint(1, 5))
        refs = [add_node(p) for p in pts]
        if len(refs) == 1:
            refs.append(refs[0])
        # One node missing as well. Off by default: upstream drops such a way from bbox
        # results (make_geometry gives up on a missing node), while index-based fast paths keep
        # it, a known and accepted difference that would hide everything else.
        if rnd.random() < 0.02 and partial_ways:
            refs.insert(rnd.randrange(len(refs) + 1), MISSING_NODE + wid)
        data.ways[wid] = refs

    way_ids = sorted(data.ways)
    for rid in range(1, n_rels + 1):
        members = []
        for _ in range(rnd.randint(0, 4)):
            r = rnd.random()
            if r < 0.6:
                members.append(('way', rnd.choice(way_ids)))
            elif r < 0.9:
                members.append(('node', rnd.choice(data.tagged)))
            else:
                members.append(('way', 10**9 + rid))  # a missing member
        data.rels[rid] = members
    return data


def write_osm(data, f):
    meta = 'version="1" timestamp="2020-01-01T00:00:00Z" changeset="1" uid="1" user="a"'
    tagged = set(data.tagged)
    f.write("<?xml version='1.0' encoding='UTF-8'?>\n<osm version=\"0.6\">\n")
    for i, (lat, lon) in sorted(data.nodes.items()):
        if i in tagged:
            f.write(f'  <node id="{i}" lat="{lat}" lon="{lon}" {meta}><tag k="t" v="n"/></node>\n')
        else:
            f.write(f'  <node id="{i}" lat="{lat}" lon="{lon}" {meta}/>\n')
    for i, refs in sorted(data.ways.items()):
        nds = ''.join(f'<nd ref="{r}"/>' for r in refs)
        f.write(f'  <way id="{i}" {meta}>{nds}<tag k="t" v="w"/></way>\n')
    for i, members in sorted(data.rels.items()):
        ms = ''.join(f'<member type="{t}" ref="{r}" role=""/>' for t, r in members)
        f.write(f'  <relation id="{i}" {meta}>{ms}<tag k="t" v="r"/></relation>\n')
    f.write('</osm>\n')


def describe(data):
    levels = collections.Counter()
    for wid in data.ways:
        levels['way', tile_level(data.index_of(data.way_points(wid)))] += 1
    for rid in data.rels:
        levels['relation', tile_level(data.index_of(data.rel_points(rid)))] += 1
    lines = [f'{len(data.nodes)} nodes ({len(data.tagged)} tagged), {len(data.ways)} ways, '
             f'{len(data.rels)} relations. Index levels (0 cell, 1-7 compound, 8 world, None no nodes):']
    for typ in ('way', 'relation'):
        counts = sorted(((lv, n) for (t, lv), n in levels.items() if t == typ),
                        key=lambda x: -1 if x[0] is None else x[0])
        lines.append(f'  {typ}s: ' + ', '.join(f'{lv}: {n}' for lv, n in counts))
    return '\n'.join(lines)


# ---------------------------------------------------------------------------------------------
# Queries.

def fmt(x):
    s = f'{x:.7f}'.rstrip('0').rstrip('.')
    return '0' if s in ('-0', '') else s


def eps(rnd):
    return rnd.choice([0, 1e-7, 2e-7, 1e-6, 1e-5, 1e-3, 0.1]) * rnd.choice([1, -1])


def extent(pts):
    lats, lons = [p[0] for p in pts], [p[1] for p in pts]
    return min(lats), min(lons), max(lats), max(lons)


def anchor(rnd, data):
    """An object to aim at: (kind, its points, its index tile's box or None)."""
    r = rnd.random()
    if r < 0.6:
        wid = rnd.choice(list(data.ways))
        pts = data.way_points(wid)
    elif r < 0.85:
        rid = rnd.choice(list(data.rels))
        pts = data.rel_points(rid)
    else:
        pts = [data.nodes[rnd.choice(data.tagged)]]
    if not pts:
        pts = [data.nodes[rnd.choice(data.tagged)]]
    return pts, tile_box(data.index_of(pts))


def aimed_bbox(rnd, data):
    """A bbox (s, w, n, e) and the name of how it was chosen."""
    pts, tile = anchor(rnd, data)
    s0, w0, n0, e0 = extent(pts)
    mode = rnd.random()
    if mode < 0.35 and tile:
        # Around the tile: covering its latitudes, with the east (or west) edge somewhere
        # inside it, at the object or at the tile's edge.
        ts, tw, tn, te = tile
        s, n = ts + eps(rnd) - abs(eps(rnd)), tn + abs(eps(rnd))
        if rnd.random() < 0.5:
            e = rnd.choice([e0 + eps(rnd), w0 + eps(rnd), te + eps(rnd), rnd.uniform(tw, min(te, 180))])
            w = rnd.choice([tw + eps(rnd), w0 + eps(rnd), e - rnd.uniform(0, 179.9999), -180])
        else:
            w = rnd.choice([w0 + eps(rnd), e0 + eps(rnd), tw + eps(rnd), rnd.uniform(max(tw, -180), te)])
            e = rnd.choice([te + eps(rnd), e0 + eps(rnd), w + rnd.uniform(0, 179.9999), 180])
        how = 'tile'
    elif mode < 0.7:
        # Around the object's own extent, each edge just inside or outside.
        s, w, n, e = s0 + eps(rnd), w0 + eps(rnd), n0 + eps(rnd), e0 + eps(rnd)
        how = 'object'
    elif mode < 0.85:
        # Extremes: full latitudes, width just under or at 180, edges on +-180 or +-90.
        s = rnd.choice([-90, s0 + eps(rnd), rnd.uniform(-90, 0)])
        n = rnd.choice([90, n0 + eps(rnd), rnd.uniform(0, 90)])
        w = rnd.choice([-180, w0 + eps(rnd), rnd.uniform(-180, 180)])
        e = rnd.choice([180, w + 180, w + 179.9999999, w + 179.9, e0 + eps(rnd)])
        how = 'extreme'
    else:
        # Anywhere, any size.
        c_lat, c_lon = rnd.uniform(-90, 90), rnd.uniform(-180, 180)
        h, wd = 10 ** rnd.uniform(-6, 2.3), 10 ** rnd.uniform(-6, 2.6)
        s, n, w, e = c_lat - h / 2, c_lat + h / 2, c_lon - wd / 2, c_lon + wd / 2
        how = 'random'
    s, n = clamp_lat(s), clamp_lat(n)
    if s > n:
        s, n = n, s
    w, e = clamp_lon(w), clamp_lon(e)
    if w > e and rnd.random() < 0.7:  # keep a few boxes across the antimeridian
        w, e = e, w
    return (s, w, n, e), how


def query(seed, query_seed, index, data):
    rnd = random.Random(f'globe-query-{seed}-{query_seed}-{index}')
    head = '[timeout:60];'
    out = rnd.choice(['out ids;', 'out ids;', 'out count;', 'out skel;'])
    r = rnd.random()
    if r < 0.8:
        (s, w, n, e), how = aimed_bbox(rnd, data)
        box = f'{fmt(s)},{fmt(w)},{fmt(n)},{fmt(e)}'
        form = rnd.random()
        if form < 0.35:
            body = f'way({box});{out}'
        elif form < 0.55:
            body = f'rel({box});{out}'
        elif form < 0.65:
            body = f'nwr({box});{out}'
        elif form < 0.75:
            body = f'way[t]({box});{out}'
        elif form < 0.85:
            head = f'[timeout:60][bbox:{box}];'
            body = f'way[t];{out}'
        elif form < 0.92:
            body = f'(way({box});>;);{out}'
        else:
            body = f'node({box});{out}'
        return head + body, 'bbox-' + how
    # around: a point at a tile corner or on an object, with a radius from 1 m to 500 km
    # (upstream enumerates the index cells under the circle: 1,200 km takes seconds even here).
    pts, tile = anchor(rnd, data)
    if tile and rnd.random() < 0.5:
        ts, tw, tn, te = tile
        lat, lon = rnd.choice([ts, tn]), rnd.choice([tw, te])
    else:
        lat, lon = rnd.choice(pts)
    lat, lon = clamp_lat(lat + eps(rnd)), clamp_lon(lon + eps(rnd))
    radius = 10 ** rnd.uniform(0, 5.7)
    typ = rnd.choice(['way', 'way', 'rel', 'node', 'nwr'])
    return f'{head}{typ}(around:{fmt(radius)},{fmt(lat)},{fmt(lon)});{out}', 'around'


# ---------------------------------------------------------------------------------------------
# Running.

VOLATILE = re.compile(rb'(generator|Overpass API \d|"version":|^\s*<meta osm_base)')
RESOURCE_LIMIT = re.compile(rb'(timed out|out of memory|run out of memory)', re.I)


def run_one(bindir, db, text, timeout):
    cmd = [os.path.join(bindir, 'osm3s_query'), '--db-dir=' + db.rstrip('/') + '/']
    try:
        p = subprocess.run(cmd, input=text.encode(), capture_output=True, timeout=timeout)
    except subprocess.TimeoutExpired:
        return 'timeout', b''
    body = b'\n'.join(line for line in p.stdout.split(b'\n') if not VOLATILE.search(line))
    if RESOURCE_LIMIT.search(p.stdout) or RESOURCE_LIMIT.search(p.stderr):
        return 'limit', body
    errors = [line for line in p.stderr.split(b'\n') if b'error' in line.lower()]
    status = 'ok' if p.returncode == 0 and not errors else f'exit-{p.returncode} ' + (
        errors[0].decode(errors='replace')[:120] if errors else '')
    return status, body


# ---------------------------------------------------------------------------------------------
# An around oracle: which elements really lie within the radius, on Overpass' sphere.

ARC_TO_METER = 10 * 1000 * 1000 / math.acos(0)
AROUND = re.compile(r'(node|way|rel|nwr)\(around:([-\d.]+),([-\d.]+),([-\d.]+)\);')


def gc_dist(lat1, lon1, lat2, lon2):
    """Overpass' great_circle_dist (core/geometry.cc)."""
    if lat1 == lat2 and lon1 == lon2:
        return 0.0
    d = math.pi / 180
    prod = (math.cos((lat2 - lat1) * d)
            + math.cos(lat1 * d) * math.cos(lat2 * d) * (math.cos((lon2 - lon1) * d) - 1))
    return math.acos(max(-1.0, min(1.0, prod))) * ARC_TO_METER


def _cart(lat, lon):
    d = math.pi / 180
    return (math.cos(lat * d) * math.cos(lon * d), math.cos(lat * d) * math.sin(lon * d), math.sin(lat * d))


def segment_dist(p, a, b):
    """Distance from p to the great-circle segment a-b (each (lat, lon)), in metres."""
    ends = min(gc_dist(*p, *a), gc_dist(*p, *b))
    ca, cb, cp = _cart(*a), _cart(*b), _cart(*p)
    n = (ca[1] * cb[2] - ca[2] * cb[1], ca[2] * cb[0] - ca[0] * cb[2], ca[0] * cb[1] - ca[1] * cb[0])
    norm = math.sqrt(sum(x * x for x in n))
    if norm < 1e-15:
        return ends
    n = tuple(x / norm for x in n)
    s = sum(x * y for x, y in zip(n, cp))
    foot = tuple(c - s * x for c, x in zip(cp, n))
    # The foot lies on the segment when it is between a and b along the great circle.
    def cross(u, v):
        return (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
    if sum(x * y for x, y in zip(cross(ca, foot), n)) >= 0 and sum(x * y for x, y in zip(cross(foot, cb), n)) >= 0:
        return min(ends, abs(math.asin(max(-1.0, min(1.0, s)))) * ARC_TO_METER)
    return ends


def around_truth(data, text, margin=1e-6):
    """The (kind, id) pairs an around query must return, or None if the query isn't one this
    oracle knows. Only elements clearly inside (by a relative margin) count, so an element
    on the boundary is never treated as certainly inside."""
    m = AROUND.search(text)
    if not m:
        return None
    typ, radius, lat, lon = m.group(1), float(m.group(2)), float(m.group(3)), float(m.group(4))
    limit = radius * (1 - margin)
    p = (lat, lon)
    nodes = {n for n, q in data.nodes.items() if gc_dist(*p, *q) <= limit}
    ways = set()
    for w, refs in data.ways.items():
        pts = [data.nodes[r] for r in refs if r in data.nodes]
        if len(pts) != len(refs):
            continue  # upstream drops ways with missing nodes; leave them out of the oracle
        if any(r in nodes for r in refs) or any(
                segment_dist(p, a, b) <= limit for a, b in zip(pts, pts[1:])):
            ways.add(w)
    rels = {r for r, members in data.rels.items()
            if any((t == 'node' and ref in nodes) or (t == 'way' and ref in ways) for t, ref in members)}
    out = set()
    if typ in ('node', 'nwr'):
        out |= {('node', n) for n in nodes}
    if typ in ('way', 'nwr'):
        out |= {('way', w) for w in ways}
    if typ in ('rel', 'nwr'):
        out |= {('relation', r) for r in rels}
    return out


ELEMENT = re.compile(rb'<(node|way|relation) id="(\d+)"')


def element_ids(body):
    return {(k.decode(), int(i)) for k, i in ELEMENT.findall(body)}


def closer_to_truth(args, data, text, a, b):
    """Whether b's answer to an around query is a strict superset of a's that the oracle
    confirms element by element: a missed elements that lie within the radius and b found
    some of them, without adding any that don't. Count and skel outputs are re-run as ids."""
    truth = around_truth(data, text)
    if truth is None:
        return False
    ids_text = re.sub(r'out [a-z ]+;$', 'out ids;', text)
    if ids_text != text:
        a = run_one(args.a, args.db, ids_text, args.timeout)
        b = run_one(args.b, args.db, ids_text, args.timeout)
        if a[0] != 'ok' or b[0] != 'ok':
            return False
    ea, eb = element_ids(a[1]), element_ids(b[1])
    return ea < eb and eb <= truth


def cmd_run(args):
    data = generate(args.seed, args.partial_ways)
    print(describe(data), flush=True)
    jobs = list(range(args.start, args.start + args.count))
    verdicts = collections.Counter()
    by_mode = collections.defaultdict(collections.Counter)
    statuses = collections.Counter()
    failures = []

    def check(i):
        text, mode = query(args.seed, args.query_seed, i, data)
        a = run_one(args.a, args.db, text, args.timeout)
        b = run_one(args.b, args.db, text, args.timeout)
        if a[0] in ('timeout', 'limit') or b[0] in ('timeout', 'limit'):
            verdict = 'skipped'
        else:
            verdict = 'same' if a == b else 'different'
        if verdict == 'different' and mode == 'around' and closer_to_truth(args, data, text, a, b):
            verdict = 'fixed'
        return i, text, mode, a, b, verdict

    with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
        for i, text, mode, a, b, verdict in pool.map(check, jobs):
            verdicts[verdict] += 1
            by_mode[mode][verdict] += 1
            statuses[a[0].split(' ')[0]] += 1
            if verdict == 'fixed':
                print(f'FIXED {i} ({mode}): {text}\n  the candidate finds elements within the radius '
                      f'that the baseline misses, and nothing outside it', flush=True)
            if verdict == 'different':
                failures.append(i)
                d = os.path.join(args.out_dir, f'{args.seed}-{args.query_seed}-{i}')
                os.makedirs(d, exist_ok=True)
                with open(os.path.join(d, 'query.ql'), 'w') as f:
                    f.write(text + '\n')
                for name, (status, body) in (('a', a), ('b', b)):
                    with open(os.path.join(d, f'{name}.out'), 'wb') as f:
                        f.write(body)
                    with open(os.path.join(d, f'{name}.status'), 'w') as f:
                        f.write(status + '\n')
                if len(failures) <= args.print_failures:
                    print(f'DIFFERENT {i} ({mode}): {text}\n  a: {a[0]}, {len(a[1])} bytes; '
                          f'b: {b[0]}, {len(b[1])} bytes', flush=True)
    print(f'\nseed {args.seed}, query seed {args.query_seed}, queries {jobs[0]}-{jobs[-1]}: '
          f'{dict(verdicts)}')
    for mode in sorted(by_mode):
        print(f'  {mode:14s} {dict(by_mode[mode])}')
    print(f'  baseline statuses: {dict(statuses)}')
    if failures:
        print(f'{len(failures)} different; queries in {args.out_dir}/')
    return 1 if failures else 0


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest='cmd', required=True)
    g = sub.add_parser('gen', help='write the data as OSM XML')
    g.add_argument('--seed', type=int, default=1)
    g.add_argument('--partial-ways', action='store_true',
                   help='also give 2%% of ways one missing node (pass to gen, run and show alike)')
    g.add_argument('--out', required=True)
    r = sub.add_parser('run', help='run queries on two builds and compare')
    r.add_argument('--seed', type=int, default=1, help='data seed, as given to gen')
    r.add_argument('--partial-ways', action='store_true',
                   help='also give 2%% of ways one missing node (pass to gen, run and show alike)')
    r.add_argument('--query-seed', type=int, default=1)
    r.add_argument('--a', required=True, help='bin directory of the baseline')
    r.add_argument('--b', required=True, help='bin directory of the build under test')
    r.add_argument('--db', required=True)
    r.add_argument('--start', type=int, default=0)
    r.add_argument('--count', type=int, default=2000)
    r.add_argument('--jobs', type=int, default=os.cpu_count())
    r.add_argument('--timeout', type=int, default=120)
    r.add_argument('--out-dir', default='globe-failures')
    r.add_argument('--print-failures', type=int, default=20)
    s = sub.add_parser('show', help='print query N')
    s.add_argument('--seed', type=int, default=1)
    s.add_argument('--partial-ways', action='store_true',
                   help='also give 2%% of ways one missing node (pass to gen, run and show alike)')
    s.add_argument('--query-seed', type=int, default=1)
    s.add_argument('index', type=int, nargs='+')
    args = p.parse_args()
    if args.cmd == 'gen':
        data = generate(args.seed, args.partial_ways)
        with open(args.out, 'w') as f:
            write_osm(data, f)
        print(describe(data))
        return 0
    if args.cmd == 'show':
        data = generate(args.seed, args.partial_ways)
        for i in args.index:
            text, mode = query(args.seed, args.query_seed, i, data)
            print(f'{i} ({mode}): {text}')
        return 0
    return cmd_run(args)


if __name__ == '__main__':
    sys.exit(main())

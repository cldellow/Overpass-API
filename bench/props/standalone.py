"""(if:1) checks for props.py: a filter alone must give the same result as with (if:1) added.

A statement with a single filter, such as way(bn.n) or node(bbox), runs as that filter's own
statement (Recurse_Statement, Bbox_Query_Statement, ...). Adding a second filter makes it a
query statement, which runs each filter as a constraint instead: separate code that must
agree with the statement. (if:1) is a filter that keeps every element and gives the query no
ranges or keys of its own, so t F; and t F(if:1); must return the same elements, and any
difference is a bug in F's constraint (or statement). A missing case in the constraint for
wr(bn), for instance, made wr(bn)(if:1) return nothing.

The filters and element types are those that parse as a standalone statement. newer works
alone only for relations, and changed not at all, so they are left out otherwise. Each check
is (name, query_a, query_b, 'equal'), run by props.run_pairs.
"""

import random

import props
from props import deg, bbox_str, poly_str

TYPES = ('node', 'way', 'rel', 'nwr', 'nw', 'wr', 'nr')


def _filters(rnd, coords, polygons, area_id, users, newer_ts):
    """(name, filter, prelude, element types) for every filter that has its own statement."""
    def box():
        ys = sorted(rnd.choice(coords)[0] + rnd.randint(-2, 2) for _ in range(2))
        xs = sorted(rnd.choice(coords)[1] + rnd.randint(-2, 2) for _ in range(2))
        return bbox_str(ys[0], xs[0], ys[1], xs[1])

    p = rnd.choice(coords)
    uid, user = rnd.choice(users)
    found = [
        ('bbox', f'({box()})', '', TYPES),
        ('around point', f'(around:{rnd.choice([0, 20, 150])},{deg(p[0])},{deg(p[1])})', '', TYPES),
        ('around set', f'(around.n:{rnd.choice([0, 30])})', '', TYPES),
        ('uid', f'(uid:{uid})', '', TYPES),
        ('user', f'(user:"{user}")', '', TYPES),
        ('relation members', '(r.r)', '', TYPES),
        ('relation members, role', f'(r.r:"{rnd.choice(["", "outer", "inner"])}")', '', TYPES),
        ('nodes\' parents', '(bn.n)', '', ('way', 'rel', 'wr')),
        ('nodes\' parents, role', '(bn.n:"")', '', ('way', 'rel')),
        ('ways\' relations', '(bw.w)', '', ('rel',)),
        ('relations\' parents', '(br.r)', '', ('rel',)),
        ('way nodes', '(w.w)', '', ('node',)),
        ('newer', f'(newer:"{newer_ts}")', '', ('rel',)),
    ]
    if polygons:
        found.append(('poly', f'(poly:"{poly_str(rnd.choice(polygons))}")', '', TYPES))
    if area_id:
        found.append(('area', '(area.a)', f'area({area_id})->.a; ', TYPES))
        found.append(('pivot', '(pivot.a)', f'area({area_id})->.a; ', TYPES))
    return found


def _checks(rnd, setting, coords, node_ids, way_ids, rel_ids, polygons, area_id, users, newer_ts):
    if not coords or not node_ids:
        return []
    n_ids = ','.join(map(str, rnd.sample(node_ids, min(8, len(node_ids)))))
    pre = f'{setting}node(id:{n_ids})->.n; '
    if way_ids:
        pre += f'way(id:{",".join(map(str, rnd.sample(way_ids, min(4, len(way_ids)))))})->.w; '
    if rel_ids:
        pre += f'relation(id:{",".join(map(str, rel_ids))})->.r; '
    ids = rnd.sample(node_ids + way_ids, min(3, len(node_ids + way_ids)))
    filters = [('id', f'(id:{",".join(map(str, ids))})', '', TYPES), ('single id', f'({ids[0]})', '', TYPES)]
    filters += _filters(rnd, coords, polygons, area_id, users, newer_ts)
    checks = []
    for name, f, fpre, types in filters:
        if ('.w' in f and not way_ids) or ('.r' in f and not rel_ids):
            continue
        # Every type for the filters that take few; a random three of the seven for the rest.
        for t in (types if len(types) < 4 else rnd.sample(types, 3)):
            checks.append((f'(if:1) {name}', f'{pre}{fpre}{t}{f};', f'{pre}{fpre}{t}{f}(if:1);', 'equal'))
    return checks


def gen_standalone_checks(data, seed):
    """The checks on a seed's current data. Own random stream, so the other checks are unchanged."""
    rnd = random.Random(seed * 6151 + 17)
    special = getattr(data, 'special', set())
    member_nodes = sorted({n for nds in data.ways.values() for n in nds}
                          | {ref for mems in data.rels.values() for t, ref, _ in mems if t == 'node'})
    coords = [data.nodes[i] for i in data.nodes if i not in special]
    area_id = props.AREA_ID_OFFSET + rnd.choice(sorted(data.areas)) if data.areas else None
    return _checks(rnd, '', coords, member_nodes, sorted(data.ways), sorted(data.rels), data.polygons,
                   area_id, props.USERS, rnd.choice(props.TIMESTAMPS[:2]))


def gen_history_standalone_checks(h, seed):
    """The same checks at past dates on a seed's history database (no areas there)."""
    import history
    rnd = random.Random(seed * 6151 + 23)
    checks = []
    for date in rnd.sample(history.DATES[1:], 3):
        nodes = h.alive('node', date)
        ways, rels = sorted(h.alive('way', date)), sorted(h.alive('relation', date))
        member_nodes = sorted({n for i in ways for n in h.at('way', i, date)['nds'] if n in nodes}
                              | {ref for i in rels for t, ref, _ in h.at('relation', i, date)['members']
                                 if t == 'node' and ref in nodes})
        coords = [v['pos'] for v in nodes.values()]
        checks += _checks(rnd, f'[date:"{date}"]; ', coords, member_nodes, ways, rels, h.polygons, None,
                          history.USERS, rnd.choice(history.EDITS))
    return checks

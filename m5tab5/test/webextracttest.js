// webextracttest.js -- web/index.html's extract, from the page's own code.
//
// Takes everything between "core" and "ui" out of the page and runs it
// under Node (18 or newer: Blob, Response and the compression streams are
// global) on:
//
//   - tile ids: the PMTiles numbering's known values, and back again;
//   - the cover of a box: its tiles and one ring round them;
//   - test/fixture.pmtiles cut to a box, every tile byte for byte, the
//     result read again by tools/fetch_worldtile.py, an independent
//     reader;
//   - a made-up archive with leaf directories, shared tiles and runs, cut
//     to a triangle as grid pieces (0075): each zoom-12 and zoom-14 tile in
//     the piece its zoom-8 tile names, and only there, zoom 13 in none,
//     every byte right.
//
// Usage: node webextracttest.js [web/index.html]
//
// SPDX-License-Identifier: MIT
'use strict';
const fs = require('fs');
const os = require('os');
const path = require('path');
const { execFileSync } = require('child_process');

const HERE = __dirname;
const html = fs.readFileSync(process.argv[2] || path.join(HERE, '..', '..', 'web', 'index.html'), 'utf8');
const core = html.slice(html.indexOf('/* ---------- core */'), html.indexOf('/* ---------- ui */'));
const X = new Function(`${core}; return { zxyToId, idToZxy, parseDir, serializeDir, buildDirs, parseHeader,
  writeHeader, gzip, gunzip, decompress, cover, countCover, wantedIds, openArchive, collectTiles, gridIds, gridCells, planPieces, pieceName, aroundCells, cellsBox,
  writeArchive, dataDate, retryAfterMs, RETRY_MAX_MS, HttpSource, boxPolygon, mainland, boundsOf, polygonsOf, lonToX, latToY, xToLon, yToLat, HEADER_LEN };`)();

let checks = 0, failures = 0;
const check = (ok, what) => { checks++; if (!ok) { failures++; if (failures <= 20) console.error('FAIL ' + what); } };
const same = (a, b) => a.length === b.length && Buffer.compare(Buffer.from(a), Buffer.from(b)) === 0;

class BytesSource {
  constructor(b) { this.b = b; this.url = 'memory'; }
  async read(off, len, allowShort) {
    const out = this.b.subarray(off, off + len);
    if (out.length !== len && !allowShort) throw new Error(`short read at ${off}`);
    return out;
  }
}
class MemSink {
  constructor() { this.parts = []; }
  async write(b) { this.parts.push(Buffer.from(b)); }
  async close() { this.bytes = new Uint8Array(Buffer.concat(this.parts)); }
}

// One tile by id, walking the directories: an archive reader of the
// test's own, so a mistake in collectTiles cannot hide itself.
async function getTile(src, arch, id) {
  let d = arch.root;
  for (let depth = 0; depth < 4; depth++) {
    let lo = 0, hi = d.ids.length - 1, at = -1;
    while (lo <= hi) { const m = (lo + hi) >> 1; if (d.ids[m] <= id) { at = m; lo = m + 1; } else hi = m - 1; }
    if (at < 0) return null;
    if (d.runs[at] > 0) {
      if (id >= d.ids[at] + d.runs[at]) return null;
      return src.read(arch.h.dataOff + d.offs[at], d.lens[at]);
    }
    d = X.parseDir(await X.decompress(await src.read(arch.h.leafOff + d.offs[at], d.lens[at]), arch.h.internal));
  }
  return null;
}

// mapset.c mapset_covers(), as the device decides which archive to ask.
function covers(h, z, x, y) {
  if (z < h.minZoom || z > h.maxZoom) return false;
  const n = Math.pow(2, z);
  const nLat = X.yToLat(y, n), wLon = X.xToLon(x, n), sLat = X.yToLat(y + 1, n), eLon = X.xToLon(x + 1, n);
  return eLon > h.minLon && wLon < h.maxLon && nLat > h.minLat && sLat < h.maxLat;
}

function ids() {
  const known = [[0, 0, 0, 0], [1, 0, 0, 1], [1, 0, 1, 2], [1, 1, 1, 3], [1, 1, 0, 4], [2, 0, 0, 5], [3, 0, 0, 21]];
  for (const [z, x, y, id] of known) {
    check(X.zxyToId(z, x, y) === id, `zxyToId(${z},${x},${y}) = ${X.zxyToId(z, x, y)}, not ${id}`);
    const [zz, xx, yy] = X.idToZxy(id);
    check(zz === z && xx === x && yy === y, `idToZxy(${id}) = ${zz}/${xx}/${yy}`);
  }
  let seed = 7;
  const rnd = n => { seed = (seed * 1103515245 + 12345) >>> 0; return (seed >>> 8) % n; };
  let bad = 0;
  for (let i = 0; i < 5000; i++) {
    const z = rnd(18), n = 1 << z, x = rnd(n), y = rnd(n), [zz, xx, yy] = X.idToZxy(X.zxyToId(z, x, y));
    if (zz !== z || xx !== x || yy !== y) bad++;
  }
  check(bad === 0, `${bad} of 5000 ids did not come back`);
  // ids at a zoom are a permutation of that zoom's range
  const z = 4, n = 16, seen = new Set();
  for (let x = 0; x < n; x++) for (let y = 0; y < n; y++) seen.add(X.zxyToId(z, x, y));
  const base = (Math.pow(4, z) - 1) / 3;
  check(seen.size === 256 && Math.min(...seen) === base && Math.max(...seen) === base + 255, 'zoom 4 fills its 256 ids');
}

function covering() {
  // a box on tile edges at z10: x 100..104, y 200..202, 5 x 3 tiles
  const n = 1024, w = X.xToLon(100.2, n), e = X.xToLon(104.8, n), north = X.yToLat(200.2, n), s = X.yToLat(202.8, n);
  const c = X.cover(X.boxPolygon(w, s, e, north), 10);
  check(X.countCover(c) === 7 * 5, `a 5 x 3 box covers 7 x 5 with its ring: ${X.countCover(c)}`);
  check(c[0].y === 199 && c[c.length - 1].y === 203 && c[0].spans[0][0] === 99 && c[0].spans[0][1] === 105,
    'the ring is one tile all round');
  // a thin diagonal: every row it crosses, nothing left out
  const tri = [[[[X.xToLon(10.5, n), X.yToLat(10.5, n)], [X.xToLon(30.5, n), X.yToLat(40.5, n)],
    [X.xToLon(10.6, n), X.yToLat(10.6, n)], [X.xToLon(10.5, n), X.yToLat(10.5, n)]]]];
  const ct = X.cover(tri, 10), rows = new Set(ct.map(r => r.y));
  let all = true; for (let y = 10; y <= 40; y++) if (!rows.has(y)) all = false;
  check(all, 'a sliver keeps every row it crosses');
  // a hole is left out, past its ring
  const outer = [[0, 0], [10, 0], [10, 10], [0, 10], [0, 0]], hole = [[2, 2], [8, 2], [8, 8], [2, 8], [2, 2]];
  const lonlat = r => r.map(([x, y]) => [X.xToLon(500 + x, n), X.yToLat(500 + y, n)]);
  const ch = X.cover([[lonlat(outer), lonlat(hole)]], 10);
  const row505 = ch.find(r => r.y === 505);
  check(row505 && row505.spans.length === 2, 'a hole splits the row: ' + JSON.stringify(row505 && row505.spans));
  const mp = X.mainland([X.boxPolygon(0, 0, 10, 10)[0], X.boxPolygon(11, 0, 12, 1)[0], X.boxPolygon(40, 0, 41, 1)[0]]);
  check(mp.length === 2, 'mainland keeps the near island, not the far one');
}

function dating() {
  check(X.dataDate({ 'planetiler:osm:osmosisreplicationtime': '2026-12-03T05:00:00Z' }, 'x') === '20261203',
    'the date from Protomaps metadata');
  check(X.dataDate({}, 'https://build.protomaps.com/20261130.pmtiles') === '20261130', 'the date from a daily build\'s name');
  check(X.dataDate({ 'planetiler:osm:osmosisreplicationtime': '2026-12-03T05:00:00Z' },
    'https://build.protomaps.com/20261130.pmtiles') === '20261203', 'the metadata wins over the name');
  check(X.dataDate({}, 'https://data.source.coop/protomaps/openstreetmap/v4.pmtiles') === '', 'no date: empty');
  check(X.dataDate(null, 'https://x/a20261130.pmtiles') === '', 'eight digits inside a name are not a date');
}

function retrying() {
  check(X.retryAfterMs(null, 0) === 1000 && X.retryAfterMs(null, 2) === 4000, 'without Retry-After: 1, 2, 4 s');
  check(X.retryAfterMs('30', 0) === 30000, 'Retry-After in seconds');
  check(X.retryAfterMs('0', 1) === 2000, 'never less than the backoff');
  const now = Date.parse('Sat, 05 Dec 2026 00:00:00 GMT');
  check(X.retryAfterMs('Sat, 05 Dec 2026 00:01:00 GMT', 0, now) === 60000, 'Retry-After as a date');
  check(X.retryAfterMs('9999', 0) === X.RETRY_MAX_MS, 'held to five minutes');
  check(X.retryAfterMs('soon', 1) === 2000, 'nonsense is the backoff');
}

// HttpSource against a stand-in fetch: a 429 with Retry-After is waited
// for and asked again, a 404 is not asked again.
async function politeness() {
  const realFetch = global.fetch, realTimeout = global.setTimeout;
  const waits = [];
  global.setTimeout = (f, ms) => { waits.push(ms); return realTimeout(f, 0); };
  try {
    let calls = 0;
    global.fetch = async () => {
      calls++;
      if (calls === 1) return new Response('', { status: 429, headers: { 'Retry-After': '7' } });
      return new Response(new Uint8Array(4), { status: 206 });
    };
    const b = await new X.HttpSource('http://x/').read(0, 4);
    check(b.length === 4 && calls === 2 && waits[0] === 7000, `429: waited ${waits[0]} ms, asked ${calls} times`);
    calls = 0;
    global.fetch = async () => { calls++; return new Response('', { status: 404 }); };
    let threw = false;
    try { await new X.HttpSource('http://x/').read(0, 4); } catch (e) { threw = /404/.test(e.message); }
    check(threw && calls === 1, `404: asked once, not ${calls} times`);
  } finally { global.fetch = realFetch; global.setTimeout = realTimeout; }
}

async function fixture(tmp) {
  const srcBytes = new Uint8Array(fs.readFileSync(path.join(HERE, 'fixture.pmtiles')));
  const src = new BytesSource(srcBytes), arch = await X.openArchive(src);
  check(arch.h.minZoom === 14 && arch.h.maxZoom === 14, 'the fixture is z14');
  const polys = X.boxPolygon(arch.h.minLon, arch.h.minLat, arch.h.maxLon, arch.h.maxLat);
  const want = X.gridIds(polys, false);
  check(want.length === 4352, `one piece's zoom 12 and 14: ${want.length}`);
  const t = await X.collectTiles(src, arch, want);
  check(t.ids.length === 9, `the fixture's 9 tiles found: ${t.ids.length}`);
  const files = X.planPieces(t, 'test', '20261203');
  check(files.length === 1 && files[0].tiles === 9 && files[0].name === '8-75-96_12-14_20261203.pmtiles' &&
        files[0].dir === '8/75', `one piece of 9: ${files[0] && files[0].dir}/${files[0] && files[0].name}`);
  const sink = new MemSink();
  const res = await X.writeArchive(src, arch, t, files[0], sink, { minZoom: 12, maxZoom: 14, meta: { 'errant:extract': { region: 'test' } } });
  check(res.bytes === sink.bytes.length, `the size written is the size said: ${res.bytes} vs ${sink.bytes.length}`);
  // the same file again, told it is already there: nothing read, nothing written
  let reads = 0;
  const counting = { read: (o, l, a) => { reads++; return src.read(o, l, a); } };
  const sink2 = new MemSink();
  const again = await X.writeArchive(counting, arch, t, files[0], sink2, { minZoom: 12, maxZoom: 14,
    meta: { 'errant:extract': { region: 'test' } }, skip: async total => total === sink.bytes.length });
  check(again.skipped && reads === 0 && sink2.parts.length === 0, `a file already saved is skipped: ${reads} reads`);
  const out = new BytesSource(sink.bytes), oa = await X.openArchive(out);
  check(oa.h.addressed === 9 && oa.h.contents === 9 && oa.h.minZoom === 12 && oa.h.maxZoom === 14, 'the header: 9 tiles, z12-14');
  check(oa.meta['errant:extract'] && oa.meta['errant:extract'].region === 'test', 'metadata carried and added to');
  check(oa.meta.name === arch.meta.name, 'the source metadata is kept: ' + oa.meta.name);
  let ok = 0;
  for (const id of t.ids) {
    const a = await getTile(src, arch, id), b = await getTile(out, oa, id);
    if (a && b && same(a, b)) ok++;
  }
  check(ok === 9, `every tile byte for byte: ${ok} of 9`);
  // fetch_worldtile.py, its own reader, on the result
  const file = path.join(tmp, 'cut.pmtiles'), tileOut = path.join(tmp, 'tile.bin');
  fs.writeFileSync(file, sink.bytes);
  try {
    execFileSync('python3', ['-I', path.join(HERE, '..', 'tools', 'fetch_worldtile.py'), tileOut, '--file', file, '--zxy', '14/4823/6160']);
    const want1 = await getTile(src, arch, X.zxyToId(14, 4823, 6160));
    check(same(fs.readFileSync(tileOut), want1), 'fetch_worldtile.py reads 14/4823/6160 back from the cut');
  } catch (e) { check(false, 'fetch_worldtile.py: ' + e.message); }
}

// A source of our own: z6 and z12..14 over a box across two zoom-8
// columns, with a shared "sea" tile in runs and leaf directories forced.
async function synthetic() {
  const box = [-0.6, 51.0, 0.6, 51.3], entries = [];
  for (const z of [6, 12, 13, 14]) {
    const n = 1 << z;
    const x0 = Math.floor(X.lonToX(box[0], n)), x1 = Math.floor(X.lonToX(box[2], n));
    const y0 = Math.floor(X.latToY(box[3], n)), y1 = Math.floor(X.latToY(box[1], n));
    for (let x = x0; x <= x1; x++) for (let y = y0; y <= y1; y++) entries.push([X.zxyToId(z, x, y), z, x, y]);
  }
  entries.sort((a, b) => a[0] - b[0]);
  const sea = new TextEncoder().encode('sea'.repeat(40));
  const datas = [], d = { ids: [], runs: [], lens: [], offs: [] };
  let off = 0, seaOff = -1;
  for (const [id, z, x, y] of entries) {
    const isSea = (x + y) % 3 === 0;
    let o, len;
    if (isSea) {
      if (seaOff < 0) { seaOff = off; datas.push(sea); off += sea.length; }
      o = seaOff; len = sea.length;
    } else {
      const b = new TextEncoder().encode(`tile ${z}/${x}/${y} `.repeat(1 + (x * 7 + y) % 9));
      o = off; len = b.length; datas.push(b); off += len;
    }
    const k = d.ids.length - 1;
    if (k >= 0 && d.offs[k] === o && d.ids[k] + d.runs[k] === id) d.runs[k]++;
    else { d.ids.push(id); d.runs.push(1); d.lens.push(len); d.offs.push(o); }
  }
  const dirs = await X.buildDirs(d, X.gzip, 64);
  const meta = await X.gzip(new TextEncoder().encode('{"name":"synthetic"}'));
  const h = {
    rootOff: X.HEADER_LEN, rootLen: dirs.root.length, metaOff: X.HEADER_LEN + dirs.root.length, metaLen: meta.length,
    leafOff: X.HEADER_LEN + dirs.root.length + meta.length, leafLen: dirs.leaves.length,
    dataLen: off, addressed: entries.length, entries: d.ids.length, contents: datas.length,
    clustered: 1, internal: 2, tileComp: 2, tileType: 1, minZoom: 6, maxZoom: 14,
    minLon: box[0], minLat: box[1], maxLon: box[2], maxLat: box[3], centerZoom: 12, centerLon: 0, centerLat: 51.1,
  };
  h.dataOff = h.leafOff + h.leafLen;
  const bytes = new Uint8Array(Buffer.concat([X.writeHeader(h), dirs.root, meta, dirs.leaves, ...datas].map(b => Buffer.from(b))));
  check(dirs.leaves.length > 0, 'the made-up source has leaf directories');
  return { bytes, entries };
}

async function splitting() {
  const { bytes } = await synthetic();
  const src = new BytesSource(bytes), arch = await X.openArchive(src);
  check(arch.h.leafLen > 0 && X.parseHeader(bytes).entries > 0, 'header written and read');
  const tri = [[[[-0.5, 51.05], [0.5, 51.05], [-0.5, 51.25], [-0.5, 51.05]]]];
  const cells = X.gridCells(tri);
  check(cells.length === 2 && cells[0] >> 8 === 127 && cells[1] >> 8 === 128, `two pieces, x 127 and 128: ${cells.map(c => (c >> 8) + '-' + (c & 255))}`);
  const want = X.gridIds(tri, true);
  const t = await X.collectTiles(src, arch, want);
  check(t.ids.length > 1000, `tiles found: ${t.ids.length}`);
  let sorted = true; for (let i = 1; i < t.ids.length; i++) if (t.ids[i] <= t.ids[i - 1]) sorted = false;
  check(sorted, 'collected in id order, each once');
  const files = X.planPieces(t, 'tri', '20261203');
  check(files.length === 3 && files[0].name === 'tri_6_20261203.pmtiles' && files[0].dir === '' &&
        files[1].dir === '8/127' && files[2].dir === '8/128', `the names file and two pieces: ${files.map(f => f.dir + '/' + f.name)}`);
  const outs = [];
  for (const f of files) {
    const sink = new MemSink();
    await X.writeArchive(src, arch, t, f, sink, { minZoom: f.minZoom, maxZoom: f.maxZoom, leafMin: 32 });
    const os_ = new BytesSource(sink.bytes);
    outs.push({ f, src: os_, arch: await X.openArchive(os_) });
  }
  check(outs.slice(1).every(o => o.arch.h.leafLen > 0), 'the pieces have leaf directories (leafMin)');
  let wrong = 0, misplaced = 0, z13 = 0;
  for (let i = 0; i < t.ids.length; i++) {
    const [z, x, y] = X.idToZxy(t.ids[i]), want1 = await getTile(src, arch, t.ids[i]);
    if (z === 13) { z13++; continue; }
    const home = z === 6 ? '' : '8/' + (x >> (z - 8));
    for (const o of outs) {
      const b = await getTile(o.src, o.arch, t.ids[i]);
      if ((o.f.dir === home) !== !!b) misplaced++;
      if (b && !same(b, want1)) wrong++;
    }
  }
  check(z13 === 0, `${z13} zoom-13 tiles collected`);
  check(wrong === 0, `${wrong} tiles with the wrong bytes`);
  check(misplaced === 0, `${misplaced} tiles in the wrong file or missing from theirs`);
  for (const o of outs.slice(1)) check(o.arch.h.contents < o.arch.h.addressed, 'shared tiles stored once');
  check(X.pieceName(41, 89, '20261203') === '8-41-89_12-14_20261203.pmtiles', 'a piece\'s name');
  // around a place: the fixture's tile 14/4823/6160 is at (0.36, 0.25) of
  // 8/75/96, so the block is 74-75 by 95-96, as the CardputerZero's
  const n14 = 16384, around = X.aroundCells(X.yToLat(6160.5, n14), X.xToLon(4823.5, n14));
  check(around.join() === [74 << 8 | 95, 74 << 8 | 96, 75 << 8 | 95, 75 << 8 | 96].join(), 'around: 74-75 x 95-96');
  const edge = X.aroundCells(0, 179.99);
  check(edge.length === 4 && edge[0] >> 8 === 0 && edge[3] >> 8 === 255, 'around, at the antimeridian');
  check(X.gridIds(X.cellsBox(around), false, around).length === 4 * 4352, 'four pieces\' ids, the cells given');
}

(async () => {
  const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'webextract-'));
  try {
    ids();
    covering();
    dating();
    retrying();
    await politeness();
    await fixture(tmp);
    await splitting();
  } catch (e) { check(false, 'threw: ' + (e.stack || e)); }
  finally { fs.rmSync(tmp, { recursive: true, force: true }); }
  console.log(`webextracttest: ${checks} checks, ${failures} failed`);
  process.exit(failures ? 1 : 0);
})();

// Map tab: sets of solved layouts standing on one grass field, drawn like the game's map, running in the game-exact
// sim. For comparing structures side by side (about ten at a time) without making blueprint codes.
// A set is solves/<file>.json: {"name", "note", "solves": [{"name", "grid": ["B1S1..", ...], "ins": [[x, y, d]], "outs":
// [[x, y, d]], "id"?, "same"?: [solves with "extra_gold"]}], "beaten_file"?}; solves/index.json lists them. A solve's
// "same" list holds the layouts with the same space (score.py like-solves) at a higher or equal price; beaten_file
// (loaded only when asked for) holds the layouts the space score removes, each with "beaten_by". Every balancer ratio of the catalogue is a set too (its
// smallest boxes only).

import { Factory, World, DV } from './gamesim.js';
import { rowsToBuildings, gridToRows, bpLinkBits, makeBlueprintButton } from './blueprint.js';
import { itemColor } from './view.js';

const $ = id => document.getElementById(id);
const PAGE = 10, STUB = 2, GAP = 3;
const BED = '#202424', RAIL = '#7c8a88', RAIL_DARK = '#5f6a6b', JOINT = '#696d7b', TEAL = '#0a6f74';
const GRASS = ['#4a7551', '#527a57', '#3f6e47', '#396440'], SAND = ['#8d7a62', '#857259'];

// ------------------------------------------------------------------ one layout on the map
// What each splitter and storage does (by its links, not by measured flow). Splitters: 3 or 2 ways, or only one way. A
// one-way piece guards against a spill when a neighbour pushes at it where a belt would take the items: a splitter in a
// curve is a corner splitter ('guard'), a straight one could be a storage ('swap'). Any other is only a costly belt.
export function classify(w) {
  const out = new Map();
  const at = (x, y) => w.belt.get(x + ',' + y);
  for (const n of w.belt.values()) {
    if (n.sub !== 1) continue;
    if (n.outputs.length > 1) { out.set(n, n.outputs.length === 3 ? 'three' : 'two'); continue; }
    if (!n.outputs.length) { out.set(n, 'idle'); continue; }
    const o = n.outputs[0], d = DV.findIndex(v => v[0] === o.x - n.x && v[1] === o.y - n.y);
    out.set(n, !spilledOn(at, n.x, n.y, d, n.dir) ? 'trivial' : d === n.dir ? 'swap' : 'guard');
  }
  for (const b of w.buildings) if (b.id === 3011) out.set(b, spilledOn(at, b.x, b.y, b.o, b.o) ? 'storage' : 'trivial');
  return out;
}
// does a piece next to (x, y) push into it from a side a belt leaving towards d would take, other than from behind the piece?
function spilledOn(at, x, y, d, back) {
  for (let c = 0; c < 4; c++) {                  // c: direction the items would travel in
    if (c === back || c === ((d + 2) & 3)) continue;
    const m = at(x - DV[c][0], y - DV[c][1]);
    if (m && (m.sub === 1 ? m.dir !== ((c + 2) & 3) : m.sub !== 2 && m.dir === c)) return true;
  }
  return false;
}

export class Build {
  constructor(solve, items) {
    this.solve = solve;
    const rows = solve.rows || gridToRows(solve.grid.join('\n'));
    this.rows = rows;
    this.W = solve.grid ? Math.max(...solve.grid.map(l => l.length / 2)) : Math.max(...rows.map(r => r[1])) + 1;
    this.H = solve.grid ? solve.grid.length : Math.max(...rows.map(r => r[2])) + 1;
    this.plain = new World(rowsToBuildings(rows));
    const bs = rowsToBuildings(rows), used = new Set(bs.map(b => b.x + ',' + b.y));
    const add = (x, y, o, tag) => {
      const k = x + ',' + y;
      if (used.has(k)) return false;
      used.add(k); bs.push({ id: 3000, x, y, o, tier: 1, recipe: 0, filter: 0, added: tag });
      return true;
    };
    const feeds = [];
    (solve.ins || []).forEach(([x, y, d], i) => {
      let far = null;
      for (let k = 1; k <= STUB; k++) { const p = [x - DV[d][0] * k, y - DV[d][1] * k]; if (!add(p[0], p[1], d, 'in')) break; far = p; }
      if (far) feeds.push({ at: far, kind: items === 'inputs' ? 'In' + (i + 1) : 'Copper Ore', perMin: 480 });
    });
    for (const [x, y, d] of solve.outs || []) {
      let last = true;
      for (let k = 1; k <= STUB && last; k++) last = add(x + DV[d][0] * k, y + DV[d][1] * k, d, k === STUB ? 'out' : 'way');
    }
    this.w = new Factory(bs, { feeds, hashOrder: true });
    this.kinds = classify(this.w);
    const xs = bs.map(b => b.x), ys = bs.map(b => b.y);
    this.box = [Math.min(...xs), Math.min(...ys), Math.max(...xs), Math.max(...ys)];
    this.x = 0; this.y = 0;                       // where the layout's (0, 0) tile stands on the map
  }

  stats() {
    const c = { three: 0, two: 0, guard: 0, storage: 0, swap: 0, trivial: 0, idle: 0 };
    for (const v of this.kinds.values()) c[v]++;
    c.tunnels = this.rows.filter(r => r[0] === 3002).length;
    c.pieces = this.rows.length;
    return c;
  }
}

// rows of builds filling a field of about the screen's shape
export function arrange(builds, aspect) {
  const size = b => [b.box[2] - b.box[0] + 1 + GAP, b.box[3] - b.box[1] + 1 + GAP + 1];
  let best = null;
  const widest = Math.max(...builds.map(b => size(b)[0]));
  const total = builds.reduce((s, b) => s + size(b)[0], 0);
  for (let lim = widest; lim <= total; lim += 1) {
    let x = 0, y = 0, h = 0, w = 0;
    const pos = [];
    for (const b of builds) {
      const [bw, bh] = size(b);
      if (x && x + bw > lim) { x = 0; y += h; h = 0; }
      pos.push([x, y]); x += bw; h = Math.max(h, bh); w = Math.max(w, x);
    }
    const H = y + h, score = Math.max(w / aspect, H);
    if (!best || score < best.score - 1e-9) best = { score, pos, w, h: H };
  }
  builds.forEach((b, i) => { b.x = best.pos[i][0] - b.box[0]; b.y = best.pos[i][1] - b.box[1] + 1; });
  return [0, 0, best.w - GAP, best.h - GAP];
}

// ------------------------------------------------------------------ ground
function hash(x, y, s = 0) {
  let h = Math.imul(x | 0, 374761393) ^ Math.imul(y | 0, 668265263) ^ Math.imul(s + 1, 1274126177);
  h = Math.imul(h ^ (h >>> 13), 1103515245);
  return ((h ^ (h >>> 16)) >>> 0) / 4294967296;
}
function noise(x, y, cell, s) {
  const gx = Math.floor(x / cell), gy = Math.floor(y / cell), fx = x / cell - gx, fy = y / cell - gy;
  const m = (a, b, t) => a + (b - a) * t * t * (3 - 2 * t);
  return m(m(hash(gx, gy, s), hash(gx + 1, gy, s), fx), m(hash(gx, gy + 1, s), hash(gx + 1, gy + 1, s), fx), fy);
}
const groundCache = new Map();
function ground(x, y) {
  const k = x + ',' + y;
  let c = groundCache.get(k);
  if (c === undefined) {
    if (noise(x, y, 11, 7) > 0.8) c = SAND[hash(x, y, 9) < 0.5 ? 0 : 1];
    else { const g = noise(x, y, 7, 1) + (hash(x, y, 2) - 0.5) * 0.12; c = GRASS[g > 0.62 ? 1 : g > 0.42 ? 0 : g > 0.28 ? 2 : 3]; }
    if (groundCache.size > 60000) groundCache.clear();
    groundCache.set(k, c);
  }
  return c;
}

// ------------------------------------------------------------------ the map view: three stacked canvases
// ground + belts and tunnel mouths (redrawn when the camera moves), items (every frame), tunnel hoods + labels
export class MapView {
  constructor(stage, onTap) {
    this.stage = stage; this.onTap = onTap;
    this.layers = ['ground', 'items', 'top'].map(n => { const c = document.createElement('canvas'); c.dataset.layer = n; stage.prepend(c); return c; });
    this.layers.forEach((c, i) => { c.style.zIndex = i; });
    this.ctx = this.layers.map(c => c.getContext('2d'));
    this.scale = 24; this.ox = 0; this.oy = 0; this.builds = []; this.bounds = [0, 0, 10, 10];
    this.marks = false; this.items = true; this.dirty = true; this.sel = null; this.sprites = new Map();
    this._input();
    new ResizeObserver(() => this.resize()).observe(stage);
  }

  resize() {
    const r = this.stage.getBoundingClientRect();
    if (!r.width || !r.height) return;
    const first = !this.cw;
    this.cw = r.width; this.ch = r.height; this.dpr = Math.min(window.devicePixelRatio || 1, 2);   // 3x phones: 2x is enough
    for (const c of this.layers) { c.width = Math.round(this.cw * this.dpr); c.height = Math.round(this.ch * this.dpr); }
    if (first) this.fit();
    this.dirty = true; this.draw();
  }

  fit(b = null) {
    if (!this.cw) return;
    const [x0, y0, x1, y1] = b ? [b.x + b.box[0], b.y + b.box[1] - 1, b.x + b.box[2], b.y + b.box[3]] : this.bounds;
    const top = this.insetTop ? this.insetTop() : 0, bot = this.insetBottom ? this.insetBottom() : 0, h = Math.max(80, this.ch - top - bot);
    this.scale = Math.max(2, Math.min(90, Math.min(this.cw / (x1 - x0 + 2.5), h / (y1 - y0 + 2.5))));
    this.ox = (x0 + x1) / 2 - this.cw / 2 / this.scale;
    this.oy = (y0 + y1) / 2 - (top + h / 2) / this.scale;
    this.dirty = true;
  }

  zoomAt(k, sx, sy) {
    const ns = Math.max(2, Math.min(160, this.scale * k));
    this.ox += sx / this.scale - sx / ns; this.oy += sy / this.scale - sy / ns;
    this.scale = ns; this.dirty = true;
  }

  _input() {
    const c = this.layers[2], pts = new Map();
    let moved = 0, pinch = 0;
    const mid = () => { const [a, b] = [...pts.values()]; return [(a[0] + b[0]) / 2, (a[1] + b[1]) / 2, Math.hypot(a[0] - b[0], a[1] - b[1])]; };
    c.addEventListener('pointerdown', e => {
      e.preventDefault();
      if (e.isPrimary) { pts.clear(); moved = 0; }
      try { c.setPointerCapture(e.pointerId); } catch { /* pointer already gone */ }
      pts.set(e.pointerId, [e.offsetX, e.offsetY]);
      if (pts.size === 2) { pinch = mid(); moved = 99; }
    });
    c.addEventListener('pointermove', e => {
      const p = pts.get(e.pointerId);
      if (!p) return;
      pts.set(e.pointerId, [e.offsetX, e.offsetY]);
      if (pts.size === 1) {
        moved += Math.abs(e.offsetX - p[0]) + Math.abs(e.offsetY - p[1]);
        this.ox -= (e.offsetX - p[0]) / this.scale; this.oy -= (e.offsetY - p[1]) / this.scale;
      } else if (pts.size === 2) {
        const m = mid();
        this.ox -= (m[0] - pinch[0]) / this.scale; this.oy -= (m[1] - pinch[1]) / this.scale;
        if (pinch[2] > 0 && m[2] > 0) this.zoomAt(m[2] / pinch[2], m[0], m[1]);
        pinch = m;
      }
      this.dirty = true;
    });
    const up = e => {
      if (!pts.has(e.pointerId)) return;
      const tap = e.type === 'pointerup' && pts.size === 1 && moved < 8;
      pts.delete(e.pointerId);
      if (tap) {
        const x = e.offsetX / this.scale + this.ox, y = e.offsetY / this.scale + this.oy;
        this.onTap(this.builds.find(b => x >= b.x + b.box[0] - 1 && x <= b.x + b.box[2] + 1 && y >= b.y + b.box[1] - 2 && y <= b.y + b.box[3] + 1) || null);
      }
    };
    for (const t of ['pointerup', 'pointercancel', 'lostpointercapture']) c.addEventListener(t, up);
    c.addEventListener('contextmenu', e => e.preventDefault());
    c.addEventListener('wheel', e => { e.preventDefault(); this.zoomAt(Math.exp(-e.deltaY * 0.0015), e.offsetX, e.offsetY); }, { passive: false });
  }

  shown() {
    const x1 = this.ox + this.cw / this.scale, y1 = this.oy + this.ch / this.scale;
    return this.builds.filter(b => b.x + b.box[2] > this.ox - 1 && b.x + b.box[0] < x1 + 1 && b.y + b.box[3] > this.oy - 1 && b.y + b.box[1] < y1 + 2);
  }

  draw() {
    if (!this.cw) return;
    if (this.dirty) { this.dirty = false; this._drawGround(); this._drawTop(); }
    this._drawItems();
  }

  _clear(ctx) { ctx.setTransform(this.dpr, 0, 0, this.dpr, 0, 0); ctx.clearRect(0, 0, this.cw, this.ch); }
  // tile units, the origin at the centre of the layout's tile (0, 0)
  _enter(ctx, b) { const s = this.scale * this.dpr; ctx.setTransform(s, 0, 0, s, (b.x - this.ox) * s, (b.y - this.oy) * s); }

  _drawGround() {
    const ctx = this.ctx[0], s = this.scale;
    ctx.setTransform(this.dpr, 0, 0, this.dpr, 0, 0);
    const step = s < 4 ? 2 : 1;
    const x0 = Math.floor((this.ox - 1) / step) * step, y0 = Math.floor((this.oy - 1) / step) * step;
    for (let y = y0; (y - this.oy - 0.5) * s < this.ch; y += step)
      for (let x = x0; (x - this.ox - 0.5) * s < this.cw; x += step) {
        ctx.fillStyle = ground(x, y);
        ctx.fillRect(Math.floor((x - this.ox - 0.5) * s), Math.floor((y - this.oy - 0.5) * s), Math.ceil(step * s) + 1, Math.ceil(step * s) + 1);
      }
    if (s >= 7) {
      ctx.strokeStyle = `rgba(18,40,26,${Math.min(0.5, s / 60)})`; ctx.lineWidth = Math.max(0.6, s * 0.022);
      ctx.beginPath();
      for (let x = x0; (x - this.ox - 0.5) * s < this.cw; x++) { const p = (x - this.ox - 0.5) * s; ctx.moveTo(p, 0); ctx.lineTo(p, this.ch); }
      for (let y = y0; (y - this.oy - 0.5) * s < this.ch; y++) { const p = (y - this.oy - 0.5) * s; ctx.moveTo(0, p); ctx.lineTo(this.cw, p); }
      ctx.stroke();
    }
    for (const b of this.shown()) this._drawBelts(ctx, b);
  }

  _drawBelts(ctx, b) {
    this._enter(ctx, b);
    const nodes = [...b.w.belt.values()].map(n => [n, openSides(n)]);
    ctx.lineCap = 'butt'; ctx.lineJoin = 'round';
    ctx.strokeStyle = 'rgba(14,32,20,0.38)'; ctx.lineWidth = 0.84;                     // shadow
    ctx.save(); ctx.translate(-0.07, 0.07); for (const [n, o] of nodes) lane(ctx, n, o); ctx.restore();
    ctx.strokeStyle = RAIL_DARK; ctx.lineWidth = 0.84; for (const [n, o] of nodes) lane(ctx, n, o);
    ctx.strokeStyle = RAIL; ctx.lineWidth = 0.78; for (const [n, o] of nodes) lane(ctx, n, o);
    ctx.strokeStyle = BED; ctx.lineWidth = 0.6; for (const [n, o] of nodes) lane(ctx, n, o);
    if (this.scale >= 13) {
      ctx.fillStyle = JOINT;                                                            // rail joints between tiles
      for (const [n, o] of nodes) for (const d of o) {
        const [dx, dy] = DV[d], x = n.x + dx * 0.5, y = n.y + dy * 0.5;
        for (const k of [-0.345, 0.345]) ctx.fillRect(x + dy * k - (dx ? 0.05 : 0.05), y + dx * k - (dy ? 0.05 : 0.05), 0.1, 0.1);
      }
    }
    if (this.scale >= 8) {
      ctx.fillStyle = TEAL;
      for (const [n, o] of nodes) {
        if (n.sub === 1) { for (const d of o) if (d !== ((n.dir + 2) & 3)) chevron(ctx, n.x + DV[d][0] * 0.27, n.y + DV[d][1] * 0.27, DV[d]); continue; }
        if (n.sub === 2) { continue; }
        chevron(ctx, n.x + DV[n.dir][0] * 0.25, n.y + DV[n.dir][1] * 0.25, DV[n.dir]);
        if (n.sub === 0) for (const d of o) if (d !== n.dir) chevron(ctx, n.x + DV[d][0] * 0.25, n.y + DV[d][1] * 0.25, [-DV[d][0], -DV[d][1]]);
      }
    }
  }

  _drawItems() {
    const ctx = this.ctx[1], s = this.scale;
    this._clear(ctx);
    if (!this.items || s < 3) return;
    const r = 0.13 * s;
    for (const b of this.shown()) {
      const X = b.x - this.ox, Y = b.y - this.oy;
      for (const g of b.w.segs) {
        if (!g.flag || !g.items.length) continue;
        let at = g.L;
        for (let i = 0; i < g.items.length; i++) {
          at -= g.items[i];
          const p = g.pointAt(at), sx = (p[0] + X) * s, sy = (p[1] + Y) * s;
          if (sx < -s || sy < -s || sx > this.cw + s || sy > this.ch + s) continue;
          const img = this._rock(g.kinds[i], (g.idx * 3 + i) & 3, r);
          ctx.drawImage(img, sx - img.w / 2, sy - img.w / 2, img.w, img.w);
        }
      }
    }
  }

  // a small faceted lump, drawn once per colour, shape and size
  _rock(kind, v, r) {
    const q = Math.max(2, Math.round(r * 2) / 2), k = kind + '|' + v + '|' + q;
    let c = this.sprites.get(k);
    if (c) return c;
    if (this.sprites.size > 400) this.sprites.clear();
    c = document.createElement('canvas');
    c.w = Math.ceil(q * 2.8); c.width = c.height = c.w * this.dpr;
    const x = c.getContext('2d'), base = kind === 'Copper Ore' ? '#5b8fd6' : itemColor(kind);
    x.scale(this.dpr, this.dpr); x.translate(c.w / 2, c.w / 2);
    const pts = [];
    for (let i = 0; i < 7; i++) { const a = i / 7 * 6.2832 + v, R = q * (0.95 + 0.3 * hash(i, v, 5)); pts.push([Math.cos(a) * R, Math.sin(a) * R]); }
    for (let i = 0; i < 7; i++) {
      const p = pts[i], n = pts[(i + 1) % 7], l = (p[0] + n[0] + p[1] + n[1]) / (4 * q);   // light from the upper left
      x.beginPath(); x.moveTo(-q * 0.15, -q * 0.15); x.lineTo(p[0], p[1]); x.lineTo(n[0], n[1]); x.closePath();
      x.fillStyle = shade(base, -l * 0.35); x.fill(); x.strokeStyle = x.fillStyle; x.lineWidth = 0.6; x.stroke();
    }
    this.sprites.set(k, c);
    return c;
  }

  _drawTop() {
    const ctx = this.ctx[2], s = this.scale;
    this._clear(ctx);
    for (const b of this.shown()) {
      this._enter(ctx, b);
      for (const n of b.w.belt.values()) if (n.sub === 2 || n.sub === 3) hood(ctx, n, s);
      for (const o of b.w.buildings) if (o.id === 3011) crate(ctx, o);
      if (this.marks) {
        ctx.lineWidth = Math.max(0.09, 1.5 / s);
        for (const [n, k] of b.kinds) { ctx.strokeStyle = MARK[k]; ctx.strokeRect(n.x - 0.44, n.y - 0.44, 0.88, 0.88); }
      }
      if (b === this.sel) {
        ctx.strokeStyle = '#ffd34d'; ctx.lineWidth = 2 / s; ctx.setLineDash([6 / s, 4 / s]);
        ctx.strokeRect(-0.55, -0.55, b.W + 0.1, b.H + 0.1); ctx.setLineDash([]);
      }
      ctx.setTransform(this.dpr, 0, 0, this.dpr, 0, 0);
      const px = Math.max(10, Math.min(18, s * 0.6)), x = (b.x - 0.5 - this.ox) * s, y = (b.y + b.box[1] - 0.62 - this.oy) * s;
      ctx.font = `700 ${px}px system-ui, sans-serif`; ctx.textBaseline = 'bottom'; ctx.textAlign = 'left';
      ctx.lineWidth = 3; ctx.lineJoin = 'round'; ctx.strokeStyle = 'rgba(12,28,18,0.75)'; ctx.fillStyle = '#fff';
      // a label wider than its box plus the gap would run into the next one: then just "N  +11" (the card keeps the words)
      let t = `${b.no}. ${b.W}x${b.H}` + (b.chip ? '  ' + b.chip : '');
      if (ctx.measureText(t).width > (b.box[2] - b.box[0] + 1 + GAP) * s) t = `${b.no}` + (b.chip ? '  ' + b.chip.split(' ')[0] : '');
      ctx.strokeText(t, x, y); ctx.fillText(t, x, y);
    }
  }
}
export const MARK = { three: '#ffb02e', two: '#6fd3ff', guard: '#c79bff', storage: '#c79bff', swap: '#ff8ad0', trivial: '#ff5f52', idle: '#ff5f52' };

function shade(hex, k) {
  const n = parseInt(hex.slice(1), 16), f = c => Math.max(0, Math.min(255, Math.round(k > 0 ? c + (255 - c) * k : c * (1 + k))));
  return `rgb(${f(n >> 16 & 255)},${f(n >> 8 & 255)},${f(n & 255)})`;
}
// the sides of a tile a lane runs through: every output side of a splitter is open, whatever stands there
function openSides(n) {
  if (n.sub === 1) return [0, 1, 2, 3];
  if (n.sub === 2) return [(n.dir + 2) & 3];
  if (n.sub === 3) return [n.dir];
  const ins = n.inputs.map(m => m.kind === 2 ? (m.dir + 2) & 3 : DV.findIndex(v => v[0] === m.x - n.x && v[1] === m.y - n.y)).filter(d => d >= 0);
  return [n.dir, ...(ins.length ? ins : [(n.dir + 2) & 3])];
}
function lane(ctx, n, o) {
  const p = (d, k = 0.505) => [n.x + DV[d][0] * k, n.y + DV[d][1] * k];
  ctx.beginPath();
  if (n.sub === 2 || n.sub === 3) { ctx.moveTo(...p(o[0])); ctx.lineTo(n.x, n.y); }
  else if (o.length === 2 && ((o[0] ^ o[1]) & 1)) {                  // a curve: round outside, sharp inside
    ctx.moveTo(...p(o[0])); ctx.lineTo(...p(o[0], 0.3)); ctx.arcTo(n.x, n.y, ...p(o[1], 0.3), 0.3); ctx.lineTo(...p(o[1]));
  } else {
    if (o.includes(0) && o.includes(2)) { ctx.moveTo(...p(0)); ctx.lineTo(...p(2)); }
    if (o.includes(1) && o.includes(3)) { ctx.moveTo(...p(1)); ctx.lineTo(...p(3)); }
    for (const d of o) if (!o.includes((d + 2) & 3)) { ctx.moveTo(...p(d)); ctx.lineTo(n.x, n.y); }
  }
  ctx.stroke();
}
function chevron(ctx, x, y, [dx, dy]) {
  const a = 0.075, w = 0.095, q = (f, r) => [x + dx * f - dy * r, y + dy * f + dx * r];
  ctx.beginPath();
  [[a, 0], [0, w], [-a, w], [-a * 0.15, 0], [-a, -w], [0, -w]].forEach((c, i) => i ? ctx.lineTo(...q(...c)) : ctx.moveTo(...q(...c)));
  ctx.closePath(); ctx.fill();
}
// tunnel entrance or exit: a tapered hood, open where the belt goes in or comes out
function hood(ctx, n, s) {
  const [dx, dy] = DV[n.sub === 2 ? n.dir : (n.dir + 2) & 3];       // from the mouth to the closed end
  const q = (f, r) => [n.x + dx * f - dy * r, n.y + dy * f + dx * r];
  const poly = (pts, c) => { ctx.beginPath(); pts.forEach((p, i) => i ? ctx.lineTo(...q(...p)) : ctx.moveTo(...q(...p))); ctx.closePath(); ctx.fillStyle = c; ctx.fill(); };
  const prof = [[-0.27, 0.42], [0.02, 0.4], [0.27, 0.34], [0.48, 0.23]], edge = k => prof.map(([f, r]) => [f, r * k]);
  ctx.save(); ctx.translate(-0.08, 0.05); poly([...edge(1), ...edge(-1).reverse()], 'rgba(10,20,14,0.42)'); ctx.restore();
  poly([[-0.4, 0.3], [-0.27, 0.3], [-0.27, -0.3], [-0.4, -0.3]], 'rgba(0,0,0,0.4)');
  const cuts = [-1, -0.62, -0.2, 0.25, 0.65, 1];                    // facets, lit from the upper left
  for (let i = 0; i < 5; i++) {
    const m = (cuts[i] + cuts[i + 1]) / 2, l = -(-dy * m + dx * m) * 0.22;
    poly([...edge(cuts[i]), ...edge(cuts[i + 1]).reverse()], shade('#808e8f', l - Math.abs(m) * 0.08));
  }
  if (s >= 8) { ctx.fillStyle = TEAL; chevron(ctx, ...q(0.1, 0), DV[n.dir]); }
}
function crate(ctx, b) {
  const { x, y } = b;
  ctx.fillStyle = 'rgba(10,20,14,0.42)'; ctx.fillRect(x - 0.54, y - 0.38, 0.92, 0.9);
  ctx.fillStyle = '#59646a'; ctx.fillRect(x - 0.45, y - 0.45, 0.9, 0.9);
  ctx.fillStyle = '#8b989a'; ctx.fillRect(x - 0.4, y - 0.42, 0.8, 0.78);
  ctx.fillStyle = '#6f7c80'; ctx.fillRect(x - 0.28, y - 0.28, 0.56, 0.52);
  ctx.fillStyle = TEAL; chevron(ctx, x, y, DV[b.o]);
}

// ------------------------------------------------------------------ the tab
export function initSolveMap({ openInSim }) {
  let view = null, sets = [], cur = null, page = 0, items = 'same', running = true, speed = 1, last = 0, due = 0, raf = 0;
  // list: the layouts on the map now; mode: best, same, beaten or group (one layout and its same-space ones);
  // back: where the Back button returns to
  let list = [], mode = 'best', back = null;
  const active = () => $('tab-map').classList.contains('active');
  const esc = document.createElement('span');
  const html = t => { esc.textContent = t == null ? '' : String(t); return esc.innerHTML; };

  async function start() {
    if (view) { view.resize(); return; }
    view = new MapView($('mapStage'), pick);
    view.insetTop = () => $('mapBar').getBoundingClientRect().height + 12;
    view.insetBottom = () => $('mapCard').hidden ? 8 : $('mapCard').getBoundingClientRect().height + 16;
    const json = f => fetch(f).then(r => { if (!r.ok) throw new Error(f + ': ' + r.status); return r.json(); });
    const [index, cat] = await Promise.all([json('solves/index.json').catch(() => []), json('catalogue.json').catch(() => ({ designs: [] }))]);
    sets = index.map(s => ({ ...s }));
    const ratios = new Map();
    for (const d of cat.designs) {
      if (d.kind !== 'balance' || !d.grid || !d.ins) continue;
      const k = `${d.n}:${d.m}`;
      if (!ratios.has(k)) ratios.set(k, []);
      ratios.get(k).push({ name: d.name, grid: d.grid, ins: d.ins, outs: d.outs, id: d.id, W: d.W, H: d.H });
    }
    // only the smallest boxes of each ratio (the corners of its size graph): a layout goes when another one is no
    // wider, no taller and smaller in one; layouts of the same box all stay
    const corner = (d, all) => !all.some(e => e.W <= d.W && e.H <= d.H && (e.W < d.W || e.H < d.H));
    for (const [k, all] of [...ratios].sort((a, b) => a[0].split(':')[0] - b[0].split(':')[0] || a[0].split(':')[1] - b[0].split(':')[1]))
      sets.push({ name: k + ' balancers', solves: all.filter(d => corner(d, all)).sort((a, b) => a.W * a.H - b.W * b.H) });
    renderSets();
    const want = new URLSearchParams(location.hash.slice(1)).get('map');
    await load(Math.max(0, sets.findIndex(s => (s.file || s.name) === want || s.name === want)));
  }

  // the automatic sets (tools/autopub, "section": "auto", newest first in index.json) get their own group at the top
  function renderSets() {
    $('mapSet').innerHTML = '';
    let auto = null;
    sets.forEach((s, i) => {
      const o = document.createElement('option'); o.value = i; o.textContent = s.name;
      if (s.section === 'auto') {
        if (!auto) { auto = document.createElement('optgroup'); auto.label = 'New (added automatically)'; $('mapSet').append(auto); }
        auto.append(o);
      } else $('mapSet').append(o);
    });
  }

  async function load(i) {
    const s = sets[i];
    if (!s) { $('mapNote').textContent = 'No solves to show yet.'; return; }
    try {
      if (!s.solves) Object.assign(s, { ...(await (await fetch('solves/' + s.file)).json()), name: s.name });
    } catch (e) { $('mapNote').textContent = `Could not load ${s.name}: ${e.message}`; return; }
    cur = s; page = 0; $('mapSet').value = i; $('mapNote').classList.remove('open');
    $('mapView').hidden = !(cur.solves.some(x => x.same) || cur.beaten_file); $('mapView').value = 'best';
    await view_('best');
  }

  // the layouts of the current set for one filter; the beaten ones are fetched the first time they are asked for
  async function view_(m) {
    back = null; $('mapBack').hidden = true; mode = m; page = 0;
    if (m === 'best') list = cur.solves.map(x => ({ ...x, chip: x.same ? `+${x.same.length} same space` : '' }));
    else if (m === 'same') list = cur.solves.flatMap(x => (x.same || []).map(t => ({ ...t, chip: `+${t.extra_gold} gold`, note: `same space as ${x.name}` + (t.note ? '; ' + t.note : '') })));
    else {
      if (!cur.beaten) {
        try { cur.beaten = cur.beaten_file ? (await (await fetch('solves/' + cur.beaten_file)).json()).solves : []; }
        catch (e) { $('mapNote').textContent = `Could not load the beaten layouts: ${e.message}`; return; }
      }
      list = cur.beaten.map(t => ({ ...t, chip: '', note: `beaten by ${t.beaten_by}` + (t.why ? ` (${t.why})` : '') + (t.note ? '; ' + t.note : '') }));
    }
    show();
  }

  // one shown layout and the layouts with the same space, by price, on the same map; Back returns
  function group(s) {
    back = { list, mode, page };
    list = [{ ...s, chip: '+0 gold' }, ...s.same.map(t => ({ ...t, chip: `+${t.extra_gold} gold` }))];
    mode = 'group'; page = 0; $('mapBack').hidden = false;
    show();
  }

  function show() {
    const n = list.length, from = page * PAGE;
    const bad = [];
    const builds = [];
    list.slice(from, from + PAGE).forEach((s, i) => {
      try { const b = new Build(s, items); b.no = from + i + 1; b.chip = s.chip || ''; builds.push(b); } catch (e) { bad.push(from + i + 1); console.error(e); }
    });
    view.builds = builds; view.sel = null; $('mapCard').hidden = true;
    if (builds.length) {
      const h = Math.max(80, (view.ch || 600) - view.insetTop() - 8);
      view.bounds = arrange(builds, (view.cw || 400) / h);
    }
    $('mapPage').textContent = n ? `${from + 1}-${Math.min(n, from + PAGE)} of ${n}` : '0 of 0';
    $('mapPrev').disabled = page === 0; $('mapNext').disabled = from + PAGE >= n;
    const head = { best: '', same: 'Same space: the layouts that use the same space as a shown one, at a higher or equal price. ',
      beaten: 'Beaten: the layouts the space score removes, each with the one that beats it and why (tap one). ',
      group: `${list[0] ? list[0].name : ''} and the layouts with the same space, by price. ` }[mode];
    $('mapNote').textContent = head + (mode === 'best' ? cur.note || '' : '') + (n ? '' : 'None.') + (bad.length ? ` Could not read solve ${bad.join(', ')}.` : '');
    const pages = Math.ceil(n / PAGE);
    $('mapJump').hidden = pages < 4; $('mapJump').max = Math.max(0, pages - 1); $('mapJump').value = page;
    view.fit(); view.draw(); go();
  }

  function pick(b) {
    view.sel = b; view.dirty = true;
    $('mapCard').hidden = !b;
    if (!b) { view.draw(); return; }
    const c = b.stats(), s = b.solve;
    $('mapInfo').innerHTML = `<b>${b.no}. ${html(s.name || cur.name)}</b><br>${b.W}x${b.H}, ${c.pieces} pieces, ${c.tunnels} tunnels<br>` +
      `<span class="mk" style="--c:${MARK.three}"></span>${c.three} three-way <span class="mk" style="--c:${MARK.two}"></span>${c.two} two-way ` +
      `<span class="mk" style="--c:${MARK.guard}"></span>${c.guard} corner, ${c.storage} storage ` +
      `<span class="mk" style="--c:${MARK.swap}"></span>${c.swap} could be storage ` +
      `<span class="mk" style="--c:${MARK.trivial}"></span>${c.trivial + c.idle} not needed${s.note ? '<br>' + html(s.note) : ''}`;
    const a = $('mapActions'); a.innerHTML = '';
    const btn = (t, f) => { const x = document.createElement('button'); x.textContent = t; x.addEventListener('click', f); a.append(x); };
    if (s.same && mode === 'best') btn(`+${s.same.length} same space`, () => group(s));
    btn('Zoom to it', () => { view.fit(b); view.draw(); });
    btn('Open in simulator', () => openInSim(b.rows, { name: s.name || cur.name, inputs: s.ins, outputs: s.outs }, s.id || null));
    a.append(s.id ? bpLinkBits(s.id) : makeBlueprintButton(b.rows, s.name || cur.name, () => {}));
    view.draw();
  }

  function go() { if (!raf && active()) { last = performance.now(); due = 0; raf = requestAnimationFrame(loop); } }
  function loop(now) {
    raf = 0;
    if (!active() || document.hidden) return;
    const dt = Math.min(0.1, (now - last) / 1000); last = now;
    if (running) {
      due += dt * 60 * speed;
      const t0 = performance.now();
      while (due >= 1) { for (const b of view.builds) b.w.tick(); due--; if (performance.now() - t0 > 22) { due = 0; break; } }
    }
    view.draw();
    raf = requestAnimationFrame(loop);
  }
  document.addEventListener('visibilitychange', () => { if (view) go(); });
  const tab = document.querySelector('.tab[data-tab="map"]');
  tab.addEventListener('click', () => setTimeout(async () => { await start(); go(); }, 0));

  $('mapSet').addEventListener('change', e => load(+e.target.value));
  $('mapView').addEventListener('change', e => view_(e.target.value));
  $('mapBack').addEventListener('click', () => { if (!back) return; ({ list, mode, page } = back); back = null; $('mapBack').hidden = true; show(); });
  $('mapNote').addEventListener('click', () => { $('mapNote').classList.toggle('open'); view.fit(); view.draw(); });
  $('mapJump').addEventListener('input', e => { page = +e.target.value; show(); });
  $('mapPrev').addEventListener('click', () => { page--; show(); });
  $('mapNext').addEventListener('click', () => { page++; show(); });
  $('mapFit').addEventListener('click', () => { view.fit(); view.draw(); });
  $('mapPlay').addEventListener('click', () => { running = !running; $('mapPlay').textContent = running ? 'Pause' : 'Play'; });
  $('mapSpeed').addEventListener('change', e => { speed = +e.target.value; });
  $('mapItems').addEventListener('change', e => { items = e.target.value; view.items = items !== 'off'; if (items !== 'off') { const k = [view.scale, view.ox, view.oy]; show(); [view.scale, view.ox, view.oy] = k; view.dirty = true; } });
  $('mapMarks').addEventListener('change', e => { view.marks = e.target.checked; $('mapKey').hidden = !view.marks; view.dirty = true; view.draw(); });
  $('mapClose').addEventListener('click', () => pick(null));
  if (new URLSearchParams(location.hash.slice(1)).has('map')) tab.click();
}

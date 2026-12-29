#!/usr/bin/env node
/**
 * Render Authentic Classic Dune II + Denis Villeneuve Movie Harvester High-Res
 * (144 px/tile) 3D unit sprites, infantry, sandworm, rockets, and visceral
 * domain-warped fBM fiery military explosions for DuneCity.
 *
 * Writes ONLY unit/effect PNGs and _mask.png files under imported_sprites/highres/
 * plus a visual verification contact sheet under /private/tmp/dunecity-work/highres-auth-units/.
 */

import http from 'node:http';
import fs from 'node:fs';
import path from 'node:path';
import zlib from 'node:zlib';
import { spawn } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const __filename = fileURLToPath(import.meta.url);
const __dirname = path.dirname(__filename);
const REPO_ROOT = path.resolve(__dirname, '..');

function parseArgs(argv) {
  const out = {};
  for (let i = 2; i < argv.length; i++) {
    const a = argv[i];
    if (a.startsWith('--')) {
      const k = a.slice(2);
      const v = argv[i + 1] && !argv[i + 1].startsWith('--') ? argv[++i] : 'true';
      out[k] = v;
    }
  }
  return out;
}

const args = parseArgs(process.argv);

const SCRATCH_BASE = '/private/tmp/claude-501/-Users-stefan--omp-workspaces-dunecity/0e0eafe9-d16f-4f48-9e37-ad8a788fafdd/scratchpad';
const PREV_WORK_TMP = '/private/tmp/dunecity-work/highres-sprites';
const HD_WORK_TMP = '/private/tmp/dunecity-work/highres-hd-sprites';
const AUTH_WORK_TMP = '/private/tmp/dunecity-work/highres-auth-units';
const WORK_TMP = '/private/tmp/dunecity-work/highres-polish2';

function firstExisting(candidates) {
  for (const p of candidates) {
    if (p && fs.existsSync(p)) return p;
  }
  return null;
}

const DA_DIR = firstExisting([
  args['da-dir'],
  path.join(WORK_TMP, 'da'),
  path.join(AUTH_WORK_TMP, 'da'),
  path.join(HD_WORK_TMP, 'da'),
  path.join(PREV_WORK_TMP, 'da'),
  path.join(SCRATCH_BASE, 'da'),
]);
const THREE_DIR = firstExisting([
  args['three-dir'],
  path.join(WORK_TMP, 'node_modules/three'),
  path.join(AUTH_WORK_TMP, 'node_modules/three'),
  path.join(HD_WORK_TMP, 'node_modules/three'),
  path.join(PREV_WORK_TMP, 'node_modules/three'),
  path.join(SCRATCH_BASE, 'demo/node_modules/three'),
  path.join(DA_DIR || '', 'node_modules/three'),
]);
const OUT_DIR = path.resolve(args['out-dir'] || path.join(REPO_ROOT, 'imported_sprites/highres'));
const UNITS_PREVIEW = args['contact-sheet']
  ? path.resolve(args['contact-sheet'])
  : path.join(WORK_TMP, 'units_preview.png');
const SOLDIERS_PREVIEW = path.join(path.dirname(UNITS_PREVIEW), 'soldiers_walk_preview.png');
const CHROME_BIN = args.chrome || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome';

if (!DA_DIR) {
  console.error('Error: crocone/dune-arrakis checkout not found. Pass --da-dir.');
  process.exit(1);
}
if (!THREE_DIR) {
  console.error('Error: three package not found. Pass --three-dir.');
  process.exit(1);
}
if (!fs.existsSync(CHROME_BIN)) {
  console.error(`Error: Chrome binary not found at ${CHROME_BIN}`);
  process.exit(1);
}

fs.mkdirSync(OUT_DIR, { recursive: true });
fs.mkdirSync(path.dirname(UNITS_PREVIEW), { recursive: true });
const chromeProfileDir = path.join(WORK_TMP, 'chrome-profile');
fs.mkdirSync(chromeProfileDir, { recursive: true });

// ---------------------------------------------------------------------------
// Fast lossless PNG encoder (RGBA8 & Gray8) with Paeth row filtering
// ---------------------------------------------------------------------------
const CRC_TABLE = new Uint32Array(256);
for (let n = 0; n < 256; n++) {
  let c = n;
  for (let k = 0; k < 8; k++) c = (c & 1) ? (0xedb88320 ^ (c >>> 1)) : (c >>> 1);
  CRC_TABLE[n] = c >>> 0;
}
function crc32(buf) {
  let c = 0xffffffff;
  for (let i = 0; i < buf.length; i++) c = CRC_TABLE[(c ^ buf[i]) & 0xff] ^ (c >>> 8);
  return (c ^ 0xffffffff) >>> 0;
}
function pngChunk(type, data) {
  const out = Buffer.alloc(12 + data.length);
  out.writeUInt32BE(data.length, 0);
  out.write(type, 4, 4, 'ascii');
  data.copy(out, 8);
  out.writeUInt32BE(crc32(out.subarray(4, 8 + data.length)), 8 + data.length);
  return out;
}
function paethPredictor(a, b, c) {
  const p = a + b - c;
  const pa = Math.abs(p - a);
  const pb = Math.abs(p - b);
  const pc = Math.abs(p - c);
  if (pa <= pb && pa <= pc) return a;
  if (pb <= pc) return b;
  return c;
}
function encodePNG(width, height, pixels, channels) {
  const colorType = channels === 1 ? 0 : 6;
  const stride = width * channels;
  const filtered = Buffer.alloc((stride + 1) * height);
  const cand0 = Buffer.alloc(stride);
  const cand1 = Buffer.alloc(stride);
  const cand2 = Buffer.alloc(stride);
  const cand4 = Buffer.alloc(stride);

  for (let y = 0; y < height; y++) {
    const rowOff = y * stride;
    const prevOff = (y - 1) * stride;
    let s0 = 0, s1 = 0, s2 = 0, s4 = 0;
    for (let x = 0; x < stride; x++) {
      const cur = pixels[rowOff + x];
      const left = x >= channels ? pixels[rowOff + x - channels] : 0;
      const up = y > 0 ? pixels[prevOff + x] : 0;
      const upLeft = (y > 0 && x >= channels) ? pixels[prevOff + x - channels] : 0;

      const v0 = cur;
      const v1 = (cur - left) & 0xff;
      const v2 = (cur - up) & 0xff;
      const v4 = (cur - paethPredictor(left, up, upLeft)) & 0xff;

      cand0[x] = v0; s0 += v0 < 128 ? v0 : 256 - v0;
      cand1[x] = v1; s1 += v1 < 128 ? v1 : 256 - v1;
      cand2[x] = v2; s2 += v2 < 128 ? v2 : 256 - v2;
      cand4[x] = v4; s4 += v4 < 128 ? v4 : 256 - v4;
    }
    let bestType = 0, bestBuf = cand0, bestScore = s0;
    if (s1 < bestScore) { bestType = 1; bestBuf = cand1; bestScore = s1; }
    if (s2 < bestScore) { bestType = 2; bestBuf = cand2; bestScore = s2; }
    if (s4 < bestScore) { bestType = 4; bestBuf = cand4; }

    const outOff = y * (stride + 1);
    filtered[outOff] = bestType;
    bestBuf.copy(filtered, outOff + 1);
  }

  const ihdr = Buffer.alloc(13);
  ihdr.writeUInt32BE(width, 0);
  ihdr.writeUInt32BE(height, 4);
  ihdr[8] = 8;
  ihdr[9] = colorType;
  ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0;

  const idat = zlib.deflateSync(filtered, { level: 9 });
  const sig = Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]);
  return Buffer.concat([
    sig,
    pngChunk('IHDR', ihdr),
    pngChunk('IDAT', idat),
    pngChunk('IEND', Buffer.alloc(0)),
  ]);
}

// ---------------------------------------------------------------------------
// Browser Renderer HTML + JS Module
// ---------------------------------------------------------------------------
const RENDERER_HTML = `<!doctype html>
<html>
<head>
<meta charset="utf-8">
<title>Authentic Dune High-Res Unit & Explosion Renderer</title>
<script type="importmap">
{
  "imports": {
    "three": "/three/build/three.module.js",
    "three/addons/": "/three/examples/jsm/"
  }
}
</script>
</head>
<body style="margin:0;background:#111;color:#eee;font-family:monospace">
<div id="status">init</div>
<script type="module" src="/renderer.js"></script>
</body>
</html>`;

const RENDERER_JS = `
import * as THREE from 'three';
import { RoomEnvironment } from 'three/addons/environments/RoomEnvironment.js';
import { Builder } from '/da/src/render/models/builder.js';
import { getMaterial, NO_AO } from '/da/src/render/models/materials.js';
import { INFANTRY_DEFS } from '/da/src/render/models/infantry.js';
import * as kit from '/da/src/render/models/kit.js';

const logEl = document.getElementById('status');
function setStatus(msg) {
  logEl.textContent = msg;
  console.log('[RENDER]', msg);
}

const HD_SCALE = 3; // 144 px/tile
let MAX_ANISO = 8;

// ---------------------------------------------------------------------------
// 512x512 Procedural PBR Texture Sets (Bolted Armor, Machined Metal, Treads)
// ---------------------------------------------------------------------------
function hdRng(seed) {
  let a = seed >>> 0;
  return () => {
    a = (a + 0x6d2b79f5) | 0;
    let t = Math.imul(a ^ (a >>> 15), 1 | a);
    t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
  };
}
const wrapIdx = (v, n) => ((v % n) + n) % n;

function hdNoiseField(n, cells, rng) {
  const g = new Float32Array(cells * cells);
  for (let i = 0; i < g.length; i++) g[i] = rng();
  const out = new Float32Array(n * n);
  const k = cells / n;
  for (let y = 0; y < n; y++) {
    const fy = y * k;
    const y0 = Math.floor(fy);
    const ty = fy - y0;
    const sy = ty * ty * (3 - 2 * ty);
    const r0 = (y0 % cells) * cells;
    const r1 = ((y0 + 1) % cells) * cells;
    for (let x = 0; x < n; x++) {
      const fx = x * k;
      const x0 = Math.floor(fx);
      const tx = fx - x0;
      const sx = tx * tx * (3 - 2 * tx);
      const c0 = x0 % cells;
      const c1 = (x0 + 1) % cells;
      const a = g[r0 + c0], b = g[r0 + c1], c = g[r1 + c0], d = g[r1 + c1];
      out[y * n + x] = a + (b - a) * sx + (c - a) * sy + (a - b - c + d) * sx * sy;
    }
  }
  return out;
}

function hdFbm(n, base, octaves, rng) {
  const out = new Float32Array(n * n);
  let amp = 1, total = 0;
  for (let o = 0; o < octaves; o++) {
    const f = hdNoiseField(n, Math.min(n, base << o), rng);
    for (let i = 0; i < out.length; i++) out[i] += f[i] * amp;
    total += amp;
    amp *= 0.5;
  }
  const inv = 1 / total;
  for (let i = 0; i < out.length; i++) out[i] *= inv;
  return out;
}

function makeTexFromCanvas(canvas, srgb) {
  const t = new THREE.CanvasTexture(canvas);
  t.wrapS = t.wrapT = THREE.RepeatWrapping;
  t.colorSpace = srgb ? THREE.SRGBColorSpace : THREE.NoColorSpace;
  t.anisotropy = MAX_ANISO;
  t.generateMipmaps = true;
  t.minFilter = THREE.LinearMipmapLinearFilter;
  t.magFilter = THREE.LinearFilter;
  t.needsUpdate = true;
  return t;
}

function buildNormalTex(H, n, strength) {
  const c = document.createElement('canvas');
  c.width = c.height = n;
  const ctx = c.getContext('2d');
  const img = ctx.createImageData(n, n);
  const d = img.data;
  for (let y = 0; y < n; y++) {
    const ym = wrapIdx(y - 1, n) * n;
    const y0 = y * n;
    const yp = wrapIdx(y + 1, n) * n;
    for (let x = 0; x < n; x++) {
      const xm = wrapIdx(x - 1, n);
      const xp = wrapIdx(x + 1, n);
      const tl = H[ym + xm], tc = H[ym + x], tr = H[ym + xp];
      const ml = H[y0 + xm],                 mr = H[y0 + xp];
      const bl = H[yp + xm], bc = H[yp + x], br = H[yp + xp];
      let nx = ((tl + 2 * ml + bl) - (tr + 2 * mr + br)) * 0.25 * strength;
      let ny = ((tl + 2 * tc + tr) - (bl + 2 * bc + br)) * 0.25 * strength;
      let nz = 1.0;
      const invLen = 1 / Math.hypot(nx, ny, nz);
      nx *= invLen; ny *= invLen; nz *= invLen;
      const i = (y0 + x) * 4;
      d[i]     = Math.max(0, Math.min(255, Math.round((nx * 0.5 + 0.5) * 255)));
      d[i + 1] = Math.max(0, Math.min(255, Math.round((ny * 0.5 + 0.5) * 255)));
      d[i + 2] = Math.max(0, Math.min(255, Math.round((nz * 0.5 + 0.5) * 255)));
      d[i + 3] = 255;
    }
  }
  ctx.putImageData(img, 0, 0);
  return makeTexFromCanvas(c, false);
}

function buildGrayTex(F, n, srgb, tint = null) {
  const c = document.createElement('canvas');
  c.width = c.height = n;
  const ctx = c.getContext('2d');
  const img = ctx.createImageData(n, n);
  const d = img.data;
  const tr = tint ? tint[0] : 1;
  const tg = tint ? tint[1] : 1;
  const tb = tint ? tint[2] : 1;
  for (let i = 0; i < n * n; i++) {
    const v = Math.max(0, Math.min(1, F[i])) * 255;
    const o = i * 4;
    d[o]     = Math.min(255, Math.round(v * tr));
    d[o + 1] = Math.min(255, Math.round(v * tg));
    d[o + 2] = Math.min(255, Math.round(v * tb));
    d[o + 3] = 255;
  }
  ctx.putImageData(img, 0, 0);
  return makeTexFromCanvas(c, srgb);
}

function stampBolt(H, A, R, n, cx, cy, rad) {
  const ri = Math.ceil(rad + 2);
  for (let dy = -ri; dy <= ri; dy++) {
    const y = wrapIdx(cy + dy, n) * n;
    for (let dx = -ri; dx <= ri; dx++) {
      const dist = Math.hypot(dx, dy);
      if (dist > rad + 1.8) continue;
      const idx = y + wrapIdx(cx + dx, n);
      if (dist <= rad) {
        const k = Math.sqrt(1 - (dist / rad) * (dist / rad));
        H[idx] += 0.34 * k;
        const rim = (dx + dy < 0) ? 1.14 : 0.94;
        A[idx] = Math.min(1.0, A[idx] * (0.98 + 0.14 * k) * rim);
        R[idx] = Math.max(0.28, R[idx] * 0.68);
      } else {
        H[idx] -= 0.12;
        A[idx] *= 0.72;
        R[idx] = Math.min(1.0, R[idx] * 1.15);
      }
    }
  }
}

function buildHDPlatingSet(isAccent = false) {
  const n = 512;
  const rng = hdRng(isAccent ? 2411 : 1337);
  const H = new Float32Array(n * n).fill(0.50);
  const A = new Float32Array(n * n).fill(0.92);
  const R = new Float32Array(n * n).fill(0.80);

  const low = hdFbm(n, 4, 4, rng);
  const mid = hdFbm(n, 24, 3, rng);

  const streak = new Float32Array(n);
  for (let y = 0; y < n; y++) streak[y] = (rng() - 0.5) * 0.055;
  for (let y = 0; y < n; y++) {
    const st = streak[y];
    for (let x = 0; x < n; x++) {
      const i = y * n + x;
      const micro = ((Math.sin(x * 0.45 + y * 1.7) * 0.5 + 0.5) - 0.5) * 0.025 + st;
      H[i] += (mid[i] - 0.5) * 0.045 + micro * 0.4;
      A[i] = (isAccent ? 0.86 : 0.82) + low[i] * (isAccent ? 0.13 : 0.17) + micro;
      R[i] = 0.68 + mid[i] * 0.28 - st * 1.6;
    }
  }

  const xs = [0, 128, 256, 368];
  const ys = [0, 112, 240, 384];

  const drawSeamV = (x0) => {
    for (let y = 0; y < n; y++) {
      const row = y * n;
      for (let w = 0; w < 5; w++) {
        const i = row + wrapIdx(x0 + w, n);
        const depth = (w >= 1 && w <= 3) ? 0.42 : 0.24;
        H[i] -= depth;
        A[i] *= (w >= 1 && w <= 3) ? (isAccent ? 0.54 : 0.44) : 0.72;
        R[i] = 0.96;
      }
      for (let w = 5; w < 8; w++) {
        const i = row + wrapIdx(x0 + w, n);
        H[i] += 0.12;
        A[i] = Math.min(1.0, A[i] * 1.12);
        R[i] = Math.max(0.32, R[i] * 0.74);
      }
    }
  };
  const drawSeamH = (y0) => {
    for (let x = 0; x < n; x++) {
      for (let w = 0; w < 5; w++) {
        const i = wrapIdx(y0 + w, n) * n + x;
        const depth = (w >= 1 && w <= 3) ? 0.42 : 0.24;
        H[i] -= depth;
        A[i] *= (w >= 1 && w <= 3) ? (isAccent ? 0.54 : 0.44) : 0.72;
        R[i] = 0.96;
      }
      for (let w = 5; w < 8; w++) {
        const i = wrapIdx(y0 + w, n) * n + x;
        H[i] += 0.12;
        A[i] = Math.min(1.0, A[i] * 1.12);
        R[i] = Math.max(0.32, R[i] * 0.74);
      }
    }
  };
  for (const x of xs) drawSeamV(x);
  for (const y of ys) drawSeamH(y);

  for (let py = 0; py < ys.length; py++) {
    for (let px = 0; px < xs.length; px++) {
      const x0 = xs[px] + 5, x1 = (px + 1 < xs.length ? xs[px + 1] : n) - 1;
      const y0 = ys[py] + 5, y1 = (py + 1 < ys.length ? ys[py + 1] : n) - 1;
      const dh = (rng() - 0.5) * 0.08;
      const da = (isAccent ? 0.94 : 0.91) + rng() * (isAccent ? 0.09 : 0.14);
      const dr = 0.92 + rng() * 0.16;
      for (let y = y0; y < y1; y++) {
        const row = y * n;
        for (let x = x0; x < x1; x++) {
          const i = row + x;
          H[i] += dh;
          A[i] = Math.min(1.0, A[i] * da);
          R[i] = Math.max(0.25, Math.min(1.0, R[i] * dr));
        }
      }
      const pad = 12, step = 36;
      for (let rx = x0 + pad; rx <= x1 - pad; rx += step) {
        stampBolt(H, A, R, n, rx, y0 + pad, 4.0);
        stampBolt(H, A, R, n, rx, y1 - pad, 4.0);
      }
      for (let ry = y0 + pad + step; ry <= y1 - pad - 10; ry += step) {
        stampBolt(H, A, R, n, x0 + pad, ry, 4.0);
        stampBolt(H, A, R, n, x1 - pad, ry, 4.0);
      }
    }
  }

  const scratchCount = isAccent ? 60 : 100;
  for (let k = 0; k < scratchCount; k++) {
    let x = rng() * n, y = rng() * n;
    const a = rng() * Math.PI * 2;
    const len = 10 + rng() * 34;
    for (let s = 0; s < len; s++) {
      x += Math.cos(a); y += Math.sin(a);
      const i = wrapIdx(Math.round(y), n) * n + wrapIdx(Math.round(x), n);
      H[i] -= 0.05;
      A[i] = Math.min(1.0, A[i] * (isAccent ? 1.10 : 1.18));
      R[i] = Math.max(0.24, R[i] * 0.55);
    }
  }

  return {
    map: buildGrayTex(A, n, true, isAccent ? null : [1.0, 0.992, 0.98]),
    normalMap: buildNormalTex(H, n, isAccent ? 3.8 : 4.2),
    roughnessMap: buildGrayTex(R, n, false),
  };
}

function buildHDMetalSet() {
  const n = 512;
  const rng = hdRng(4099);
  const H = new Float32Array(n * n).fill(0.5);
  const A = new Float32Array(n * n).fill(0.92);
  const R = new Float32Array(n * n).fill(0.68);
  const mid = hdFbm(n, 16, 3, rng);
  const rowGrain = new Float32Array(n);
  for (let y = 0; y < n; y++) rowGrain[y] = (rng() - 0.5) * 0.12;
  for (let y = 0; y < n; y++) {
    const rg = rowGrain[y];
    const row = y * n;
    for (let x = 0; x < n; x++) {
      const i = row + x;
      const fine = Math.sin(x * 0.35 + y * 2.1) * 0.02 + rg;
      H[i] = 0.5 + fine * 0.6 + (mid[i] - 0.5) * 0.06;
      A[i] = 0.84 + mid[i] * 0.14 + rg * 0.6;
      R[i] = 0.45 + mid[i] * 0.38 - rg * 0.8;
    }
  }
  for (const y0 of [0, 256]) {
    for (let x = 0; x < n; x++) {
      for (let w = 0; w < 4; w++) {
        const i = wrapIdx(y0 + w, n) * n + x;
        H[i] -= 0.32; A[i] *= 0.56; R[i] = 0.92;
      }
      for (let w = 4; w < 7; w++) {
        const i = wrapIdx(y0 + w, n) * n + x;
        H[i] += 0.10; A[i] = Math.min(1.0, A[i] * 1.12); R[i] = 0.32;
      }
    }
    for (let bx = 32; bx < n; bx += 64) {
      stampBolt(H, A, R, n, bx, wrapIdx(y0 + 18, n), 4.5);
    }
  }
  return {
    map: buildGrayTex(A, n, true, [0.98, 0.99, 1.0]),
    normalMap: buildNormalTex(H, n, 3.0),
    roughnessMap: buildGrayTex(R, n, false),
  };
}

function buildHDTreadSet() {
  const n = 512;
  const rng = hdRng(909);
  const H = new Float32Array(n * n);
  const A = new Float32Array(n * n);
  const R = new Float32Array(n * n);
  const grit = hdFbm(n, 24, 3, rng);
  for (let y = 0; y < n; y++) {
    const py = y % 128;
    const isCenterNotch = (py >= 56 && py < 72);
    const isEdgePin = (py < 12 || py >= 116);
    const row = y * n;
    for (let x = 0; x < n; x++) {
      const px = x % 64;
      const i = row + x;
      const g = (grit[i] - 0.5) * 0.10;
      let h = 0.35, a = 0.30, r = 0.86;
      if (px < 12) {
        h = 0.02; a = 0.16; r = 0.96;
      } else if (px < 20) {
        const t = (px - 12) / 8;
        h = 0.28 + t * 0.62; a = 0.34 + t * 0.30; r = 0.72 - t * 0.24;
      } else if (px < 42) {
        h = 0.94; a = 0.68; r = 0.42;
        if (px < 25 || px >= 38) { h = 1.0; a = 0.84; r = 0.32; }
        if (isCenterNotch) { h = 0.32; a = 0.24; r = 0.90; }
      } else if (px < 50) {
        const t = (px - 42) / 8;
        h = 0.90 - t * 0.56; a = 0.56 - t * 0.26; r = 0.52 + t * 0.30;
      } else {
        h = 0.34; a = 0.30; r = 0.86;
        if (isEdgePin) { h = 0.54; a = 0.48; r = 0.62; }
      }
      H[i] = Math.max(0, Math.min(1, h + g * 0.5));
      A[i] = Math.max(0.08, Math.min(1, a + g));
      R[i] = Math.max(0.24, Math.min(1, r + g * 0.4));
    }
  }
  return {
    map: buildGrayTex(A, n, true, [0.96, 0.98, 1.0]),
    normalMap: buildNormalTex(H, n, 4.4),
    roughnessMap: buildGrayTex(R, n, false),
  };
}

function buildHDConcreteSet() {
  const n = 512;
  const rng = hdRng(7771);
  const H = new Float32Array(n * n);
  const A = new Float32Array(n * n);
  const R = new Float32Array(n * n);
  const big = hdFbm(n, 4, 3, rng);
  const med = hdFbm(n, 16, 3, rng);
  const fine = hdFbm(n, 64, 2, rng);
  for (let i = 0; i < n * n; i++) {
    const speckle = (rng() - 0.5) * 0.08;
    H[i] = 0.5 + (fine[i] - 0.5) * 0.24 + (med[i] - 0.5) * 0.16 + speckle * 0.6;
    A[i] = 0.78 + big[i] * 0.18 + (fine[i] - 0.5) * 0.12 + speckle;
    R[i] = 0.84 + fine[i] * 0.16;
  }
  return {
    map: buildGrayTex(A, n, true, [1.0, 0.982, 0.945]),
    normalMap: buildNormalTex(H, n, 3.0),
    roughnessMap: buildGrayTex(R, n, false),
  };
}

function buildHDHazardSet() {
  const n = 512;
  const rng = hdRng(8181);
  const H = new Float32Array(n * n).fill(0.5);
  const R = new Float32Array(n * n).fill(0.58);
  const grit = hdFbm(n, 24, 3, rng);
  const c = document.createElement('canvas');
  c.width = c.height = n;
  const ctx = c.getContext('2d');
  const img = ctx.createImageData(n, n);
  const d = img.data;
  for (let y = 0; y < n; y++) {
    for (let x = 0; x < n; x++) {
      const i = y * n + x;
      const stripe = ((x + y) & 63) < 32;
      const g = 0.88 + grit[i] * 0.22;
      let cr, cg, cb;
      if (stripe) { cr = 236 * g; cg = 172 * g; cb = 28 * g; R[i] = 0.52; H[i] = 0.54; }
      else { cr = 38 * g; cg = 42 * g; cb = 48 * g; R[i] = 0.68; H[i] = 0.49; }
      const o = i * 4;
      d[o] = Math.min(255, Math.round(cr));
      d[o + 1] = Math.min(255, Math.round(cg));
      d[o + 2] = Math.min(255, Math.round(cb));
      d[o + 3] = 255;
    }
  }
  ctx.putImageData(img, 0, 0);
  return {
    map: makeTexFromCanvas(c, true),
    normalMap: buildNormalTex(H, n, 2.2),
    roughnessMap: buildGrayTex(R, n, false),
  };
}

function buildHDWormSet() {
  const n = 512;
  const rng = hdRng(5551);
  const H = new Float32Array(n * n);
  const A = new Float32Array(n * n);
  const R = new Float32Array(n * n).fill(0.84);
  const f = hdFbm(n, 16, 4, rng);
  for (let y = 0; y < n; y++) {
    const ringPhase = (y / n) * Math.PI * 2 * 14;
    const ring = Math.sin(ringPhase);
    const segRow = Math.floor((y / n) * 14);
    for (let x = 0; x < n; x++) {
      const cell = Math.sin((x / n) * Math.PI * 2 * 44 + (segRow % 2) * 1.5);
      const ridge = Math.pow(Math.max(0, ring * 0.5 + 0.5), 1.4);
      const i = y * n + x;
      H[i] = 0.25 + ridge * 0.48 + cell * 0.08 + (f[i] - 0.5) * 0.28;
      A[i] = 0.58 + ridge * 0.28 + cell * 0.05 + f[i] * 0.16;
      R[i] = 0.72 + (1 - ridge) * 0.22;
    }
  }
  return {
    map: buildGrayTex(A, n, true, [1.0, 0.96, 0.90]),
    normalMap: buildNormalTex(H, n, 4.0),
    roughnessMap: buildGrayTex(R, n, false),
  };
}

const hdTexCache = new Map();
function getHDTexSet(name) {
  if (hdTexCache.has(name)) return hdTexCache.get(name);
  let s = null;
  switch (name) {
    case 'plating':       s = buildHDPlatingSet(false); break;
    case 'accentPlating': s = buildHDPlatingSet(true);  break;
    case 'metal':         s = buildHDMetalSet();        break;
    case 'tread':         s = buildHDTreadSet();        break;
    case 'concrete':      s = buildHDConcreteSet();     break;
    case 'hazard':        s = buildHDHazardSet();       break;
    case 'worm':          s = buildHDWormSet();         break;
  }
  hdTexCache.set(name, s);
  return s;
}

function applyHDTex(m, setName, normalScale) {
  const s = getHDTexSet(setName);
  if (!s) return;
  m.map = s.map;
  m.normalMap = s.normalMap;
  m.roughnessMap = s.roughnessMap;
  m.normalScale = new THREE.Vector2(normalScale, normalScale);
  m.needsUpdate = true;
}

// ---------------------------------------------------------------------------
// Material Palette (including custom Classic Dune II & Movie Harvester steel!)
// ---------------------------------------------------------------------------
const neutralMatCache = new Map();
const MASK_WHITE = new THREE.MeshBasicMaterial({ color: 0xffffff, side: THREE.DoubleSide, toneMapped: false });
const MASK_BLACK = new THREE.MeshBasicMaterial({ color: 0x000000, side: THREE.DoubleSide, toneMapped: false });

function getNeutralMaterial(key, extra = {}) {
  const ck = key + ':' + (extra.emissiveScale ?? 1);
  if (neutralMatCache.has(ck)) return neutralMatCache.get(ck);

  // Custom authentic materials not in dune-arrakis base palette:
  const customKeys = new Set([
    'siegeDome', 'desertSteel', 'desertSteelDark', 'whiteSteel', 'launcherTan',
    'sonicGold', 'boreBlack', 'warheadRed', 'warheadWhite',
    'trouserKhaki', 'bootBlack', 'rocketWhite', 'shellBrass', 'shellSteel',
  ]);
  let m;
  if (customKeys.has(key)) {
    // Only Builder-built unit meshes supply vertex color attributes; projectile meshes
    // (rockets/shells) use standard Three.js geometries without vertex colors, which
    // otherwise evaluate to black when vertexColors: true is set.
    const needsVertexColors = !['rocketWhite', 'warheadRed', 'warheadWhite', 'shellBrass', 'shellSteel'].includes(key);
    m = new THREE.MeshStandardMaterial({ vertexColors: needsVertexColors });
    m.envMap = null;
    switch (key) {
      case 'siegeDome':
        // Classic Dune II battleship-gray cast steel dome turret (matches Stefan's screenshot!)
        m.color = new THREE.Color(0xaab4c4);
        m.metalness = 0.56;
        m.roughness = 0.36;
        m.envMapIntensity = 0.85;
        applyHDTex(m, 'plating', 1.15);
        break;
      case 'desertSteel':
        // Denis Villeneuve Dune Movie Harvester weathered taupe-gray brutalist armor steel!
        m.color = new THREE.Color(0x9a9184);
        m.metalness = 0.48;
        m.roughness = 0.48;
        m.envMapIntensity = 0.72;
        applyHDTex(m, 'plating', 1.38);
        break;
      case 'desertSteelDark':
        // Recessed shadow plates & structural girders on the Movie Harvester
        m.color = new THREE.Color(0x5d574e);
        m.metalness = 0.56;
        m.roughness = 0.52;
        m.envMapIntensity = 0.58;
        applyHDTex(m, 'plating', 1.35);
        break;
      case 'whiteSteel':
        // Classic Dune II bright silver-white aircraft / Guild Frigate armor plating!
        m.color = new THREE.Color(0xcbd3dc);
        m.metalness = 0.44;
        m.roughness = 0.34;
        m.envMapIntensity = 0.78;
        applyHDTex(m, 'plating', 1.12);
        break;
      case 'launcherTan':
        // Classic Dune II desert-tan/khaki armored missile launcher rack
        m.color = new THREE.Color(0xc2a882);
        m.metalness = 0.36;
        m.roughness = 0.44;
        m.envMapIntensity = 0.62;
        applyHDTex(m, 'plating', 1.18);
        break;
      case 'sonicGold':
        // Classic Dune II warm golden-tan metallic parabolic sonic dish
        m.color = new THREE.Color(0xd8b15e);
        m.metalness = 0.76;
        m.roughness = 0.28;
        m.envMapIntensity = 1.05;
        applyHDTex(m, 'metal', 0.90);
        break;
      case 'boreBlack':
        // Crisp dark gun muzzle bore cavity (always reads cleanly!)
        m.color = new THREE.Color(0x101216);
        m.metalness = 0.15;
        m.roughness = 0.92;
        m.envMapIntensity = 0.10;
        break;
      case 'warheadRed':
        // Crisp high-visibility crimson rocket nose cone & stabilizer fin paint
        m.color = new THREE.Color(0xe63020);
        m.emissive = new THREE.Color(0x5a0e06);
        m.emissiveIntensity = 0.36;
        m.metalness = 0.28;
        m.roughness = 0.32;
        m.envMapIntensity = 0.65;
        break;
      case 'warheadWhite':
        m.color = new THREE.Color(0xf0eee8);
        m.metalness = 0.28;
        m.roughness = 0.32;
        m.envMapIntensity = 0.68;
        break;
      case 'rocketWhite':
        // High-contrast sunlit white-silver rocket fuselage visible over both rock & sand!
        m.color = new THREE.Color(0xfaf8f2);
        m.emissive = new THREE.Color(0x5c5a52);
        m.emissiveIntensity = 0.44;
        m.metalness = 0.28;
        m.roughness = 0.24;
        m.envMapIntensity = 0.90;
        break;
      case 'trouserKhaki':
        // High-contrast gunmetal-khaki combat trousers (readable over BOTH sand & rock!)
        m.color = new THREE.Color(0x636764);
        m.metalness = 0.12;
        m.roughness = 0.82;
        m.envMapIntensity = 0.32;
        break;
      case 'bootBlack':
        // Bold dark charcoal combat boots & tactical leather gear
        m.color = new THREE.Color(0x1b1e23);
        m.metalness = 0.18;
        m.roughness = 0.62;
        m.envMapIntensity = 0.34;
        break;
      case 'shellBrass':
        // Gleaming brass/gold artillery shell & AP tracer bullet casing
        m.color = new THREE.Color(0xf0be48);
        m.emissive = new THREE.Color(0x5c3608);
        m.emissiveIntensity = 0.38;
        m.metalness = 0.82;
        m.roughness = 0.22;
        m.envMapIntensity = 1.25;
        break;
      case 'shellSteel':
        // Gleaming hardened steel AP warhead nose
        m.color = new THREE.Color(0xd2dce6);
        m.emissive = new THREE.Color(0x283038);
        m.emissiveIntensity = 0.22;
        m.metalness = 0.90;
        m.roughness = 0.18;
        m.envMapIntensity = 1.35;
        break;
    }
    neutralMatCache.set(ck, m);
    return m;
  }

  const src = getMaterial(key, 1);
  m = src.clone();
  m.envMap = null;
  m.envMapIntensity = 0.68;

  switch (key) {
    case 'accent':
      m.color = new THREE.Color(0xcfd3d7);
      m.metalness = 0.24;
      m.roughness = 0.40;
      m.envMapIntensity = 0.44;
      applyHDTex(m, 'accentPlating', 1.12);
      break;
    case 'accentGlow':
      m.color = new THREE.Color(0xe6e6e6);
      m.emissive = new THREE.Color(0xe6e6e6);
      m.emissiveIntensity = 0.95 * (extra.emissiveScale ?? 1);
      break;
    case 'hull':
      m.color = new THREE.Color(0x78828d);
      m.metalness = 0.72;
      m.roughness = 0.34;
      m.envMapIntensity = 0.92;
      applyHDTex(m, 'plating', 1.30);
      break;
    case 'hullLight':
      m.color = new THREE.Color(0x96a1ae);
      m.metalness = 0.56;
      m.roughness = 0.40;
      m.envMapIntensity = 0.76;
      applyHDTex(m, 'plating', 1.24);
      break;
    case 'trim':
      m.color = new THREE.Color(0xcfa24a);
      m.metalness = 0.84;
      m.roughness = 0.26;
      m.envMapIntensity = 1.05;
      applyHDTex(m, 'metal', 0.85);
      break;
    case 'dark':
      m.color = new THREE.Color(0x32373e);
      m.metalness = 0.66;
      m.roughness = 0.42;
      m.envMapIntensity = 0.60;
      applyHDTex(m, 'plating', 1.25);
      break;
    case 'metal':
    case 'metal2':
      m.color = new THREE.Color(0xb8c1cb);
      m.metalness = 0.88;
      m.roughness = 0.24;
      m.envMapIntensity = 1.15;
      applyHDTex(m, 'metal', 0.95);
      break;
    case 'chrome':
      m.color = new THREE.Color(0xd6dee6);
      m.metalness = 0.95;
      m.roughness = 0.14;
      m.envMapIntensity = 1.30;
      break;
    case 'brass':
      m.color = new THREE.Color(0xcfa24a);
      m.metalness = 0.90;
      m.roughness = 0.24;
      m.envMapIntensity = 1.10;
      break;
    case 'tread':
      m.color = new THREE.Color(0x88919b);
      m.metalness = 0.52;
      m.roughness = 0.68;
      m.envMapIntensity = 0.52;
      applyHDTex(m, 'tread', 1.52);
      break;
    case 'rubber':
      m.color = new THREE.Color(0x22252a);
      m.metalness = 0.08;
      m.roughness = 0.86;
      m.envMapIntensity = 0.28;
      break;
    case 'hazard':
      m.color = new THREE.Color(0xffffff);
      m.metalness = 0.26;
      m.roughness = 0.44;
      m.envMapIntensity = 0.50;
      applyHDTex(m, 'hazard', 0.95);
      break;
    case 'glass':
      m.color = new THREE.Color(0x163248);
      m.metalness = 0.44;
      m.roughness = 0.08;
      m.emissive = new THREE.Color(0x1d5e85);
      m.emissiveIntensity = 0.48;
      m.envMapIntensity = 1.30;
      break;
    case 'cloth':
      m.color = new THREE.Color(0x6c685c);
      m.roughness = 0.88;
      m.envMapIntensity = 0.30;
      break;
    case 'clothDark':
      m.color = new THREE.Color(0x3a3730);
      m.roughness = 0.90;
      m.envMapIntensity = 0.24;
      break;
    case 'worm':
      m.color = new THREE.Color(0x967554);
      m.roughness = 0.72;
      m.metalness = 0.06;
      m.envMapIntensity = 0.44;
      applyHDTex(m, 'worm', 1.25);
      break;
    case 'membrane':
      m.color = new THREE.Color(0xe2e8ee);
      m.metalness = 0.28;
      m.roughness = 0.24;
      m.opacity = 0.88;
      m.envMapIntensity = 0.90;
      break;
    case 'rocket':
      m.color = new THREE.Color(0xc8c2b8);
      m.metalness = 0.48;
      m.roughness = 0.32;
      m.envMapIntensity = 0.80;
      applyHDTex(m, 'metal', 0.65);
      break;
    case 'glowCyan':
    case 'glowAmber':
    case 'glowGreen':
    case 'glowRed':
    case 'glowWhite':
      m.emissiveIntensity = (src.emissiveIntensity || 2.2) * (extra.emissiveScale ?? 1);
      break;
  }

  neutralMatCache.set(ck, m);
  return m;
}

// ---------------------------------------------------------------------------
// AUTHENTIC CLASSIC DUNE II + MOVIE HARVESTER 3D UNIT MODELS
// Model space: +X forward, +Y up, Z side. 1 unit = 1 tile.
// ---------------------------------------------------------------------------

// Helper: chunky armored tracked hull for Classic Combat Tank (shared by Tank,
// Launcher, Sonic Tank, and Deviator so all 4 turrets align dead-center!)
function buildClassicTankHull(b) {
  b.part('body');
  // Chunky heavy black steel treads
  kit.tracks(b, { len: 0.72, h: 0.16, w: 0.145, gap: 0.255, wheels: 5 });

  // Heavy house-colored side track skirts / mudguards with crisp beveled steel end-caps
  for (const s of [-1, 1]) {
    b.cbox('accent', 0.66, 0.08, 0.16, 0.016, 0.0, 0.165, s * 0.255);
    b.cbox('hullLight', 0.09, 0.065, 0.155, 0.012, 0.33, 0.155, s * 0.255); // front steel fender guard
    b.cbox('hullLight', 0.08, 0.065, 0.155, 0.012, -0.33, 0.155, s * 0.255); // rear steel fender guard
    b.box('dark', 0.56, 0.016, 0.014, 0.0, 0.175, s * 0.338); // armored side skirt trim seam
  }

  // Classic stocky square-ish main armored hull deck in bold house color
  b.cbox('accent', 0.66, 0.14, 0.44, 0.024, 0.0, 0.185, 0);
  // Sloped front glacis armor plate (+X)
  b.tapered('accent', [[0.24, 0.10], [0.37, 0.14], [0.29, 0.25], [0.16, 0.25]], 0.42, 0.38, 0, 0, 0);
  // Front steel tow hooks & headlights
  for (const s of [-1, 1]) {
    b.cbox('metal', 0.04, 0.028, 0.036, 0.006, 0.36, 0.13, s * 0.14);
    kit.lamp(b, 0.34, 0.185, s * 0.18, 'glowAmber', 0.016, 1);
  }
  // Driver armored viewport slit
  b.cbox('dark', 0.06, 0.032, 0.13, 0.006, 0.27, 0.235, 0);
  b.box('glass', 0.02, 0.016, 0.10, 0.295, 0.236, 0);

  // Rear engine deck louvered radiator & twin armored exhausts (-X)
  b.cbox('hull', 0.18, 0.036, 0.36, 0.008, -0.23, 0.258, 0);
  kit.grille(b, 'dark', -0.23, 0.278, 0, 0.28, 0.02, 4, 'z');
  for (const s of [-1, 1]) {
    b.cbox('dark', 0.13, 0.026, 0.12, 0.005, -0.23, 0.275, s * 0.10);
    b.cylX('metal', 0.024, 0.08, 8, -0.34, 0.20, s * 0.14);
    b.cylX('boreBlack', 0.015, 0.01, 8, -0.38, 0.20, s * 0.14);
  }

  // Central turret ring seat at (0, 0.255, 0)
  b.cyl('dark', 0.205, 0.215, 0.028, 20, 0, 0.258, 0);
  b.torus('metal', 0.205, 0.010, 0, 0.268, 0, Math.PI / 2, 0, 0, 20, 6);
}

const AUTH_UNIT_DEFS = {
  // 1. CLASSIC COMBAT TANK
  tank(b) {
    buildClassicTankHull(b);
    b.part('turret', [0, 0.27, 0]);
    // Compact chunky rounded-box Classic Combat Tank turret (house-colored + steel top hatch & mantlet)
    b.cbox('accent', 0.34, 0.135, 0.30, 0.034, -0.02, 0.335, 0);
    // Cast steel sloped turret cheeks & front mantlet shield
    b.cbox('hullLight', 0.20, 0.04, 0.22, 0.016, -0.02, 0.405, 0);
    b.cbox('hullLight', 0.10, 0.105, 0.15, 0.018, 0.14, 0.335, 0);
    // Commander steel cupola hatch + bustle rack
    kit.hatch(b, -0.04, 0.425, 0.045, 0.068, 'hullLight');
    b.cbox('dark', 0.08, 0.07, 0.22, 0.012, -0.20, 0.345, 0); // rear ammo bustle
    kit.antenna(b, -0.17, 0.40, -0.10, 0.16, 'metal', null, 0.03);
    // Crisp sturdy medium cannon barrel extending cleanly to x=0.44
    b.cylX('hull', 0.040, 0.09, 12, 0.20, 0.338, 0); // heavy breech sleeve
    b.cylX('metal', 0.028, 0.24, 12, 0.31, 0.338, 0); // main forged steel barrel
    b.cylX('hullLight', 0.037, 0.055, 10, 0.425, 0.338, 0); // stepped muzzle brake
    b.cylX('boreBlack', 0.021, 0.012, 10, 0.453, 0.338, 0); // dark bore cavity
  },

  // 2. CLASSIC SIEGE TANK (Faithful to Stefan's Screenshot #3!)
  siegeTank(b) {
    b.part('body');
    // Stocky, broad, muscular rectangular hull with chunky heavy black steel treads
    kit.tracks(b, { len: 0.80, h: 0.185, w: 0.175, gap: 0.295, wheels: 5 });

    // Heavy armored side skirts in bold house color + sturdy steel front/rear corner fenders
    for (const s of [-1, 1]) {
      b.cbox('accent', 0.72, 0.095, 0.19, 0.018, 0.0, 0.185, s * 0.295);
      // Iconic steel fender corner guards (matching Stefan's screenshot!)
      b.cbox('siegeDome', 0.11, 0.085, 0.185, 0.016, 0.365, 0.175, s * 0.295);
      b.cbox('siegeDome', 0.10, 0.085, 0.185, 0.016, -0.365, 0.175, s * 0.295);
      b.box('dark', 0.62, 0.018, 0.016, 0.0, 0.195, s * 0.395);
    }

    // Broad muscular rectangular house-colored main hull
    b.cbox('accent', 0.74, 0.165, 0.54, 0.026, 0.0, 0.20, 0);
    // Heavy front glacis plate + armored bumper bar
    b.tapered('accent', [[0.28, 0.10], [0.41, 0.15], [0.33, 0.28], [0.20, 0.28]], 0.50, 0.46, 0, 0, 0);
    b.cbox('hull', 0.05, 0.055, 0.44, 0.01, 0.40, 0.145, 0);
    for (const s of [-1, 1]) {
      kit.lamp(b, 0.37, 0.205, s * 0.20, 'glowAmber', 0.018, 1);
    }
    // Rear armored engine deck + louvers + exhausts
    b.cbox('hull', 0.18, 0.04, 0.44, 0.008, -0.27, 0.285, 0);
    for (const s of [-1, 1]) {
      b.cbox('dark', 0.13, 0.028, 0.15, 0.006, -0.27, 0.30, s * 0.12);
      b.cylX('metal', 0.028, 0.09, 8, -0.38, 0.22, s * 0.16);
    }
    // Wide circular turret ring seat
    b.cyl('dark', 0.275, 0.29, 0.032, 24, 0, 0.285, 0);

    // SIGNATURE CLASSIC SIEGE TANK TURRET (HUGE Heavy Battleship-Gray Steel Dome + Stout Twin-Barrel Shroud!)
    b.part('turret', [0, 0.29, 0]);
    // Broad cast-steel turret base collar with subtle house-color rear insignia trim
    b.cyl('siegeDome', 0.275, 0.288, 0.075, 24, -0.02, 0.325, 0);
    // Subtle house-colored rear trim arc / collar plates so faction identity still pops cleanly
    b.cbox('accent', 0.12, 0.065, 0.34, 0.016, -0.24, 0.335, 0);
    // HUGE, WIDE, HEAVY ROUNDED BATTLESHIP-GRAY STEEL DOME (matches Stefan's screenshot!)
    b.hemi('siegeDome', 0.275, -0.02, 0.352, 0, 24, 0.72);
    // Cast steel dome rim weld ring & subtle armor seam ribs
    b.torus('hull', 0.272, 0.012, -0.02, 0.355, 0, Math.PI / 2, 0, 0, 24, 6);
    // Top cast-steel cupola hatch on crown
    b.cyl('hullLight', 0.088, 0.098, 0.032, 16, -0.06, 0.542, 0);
    b.torus('dark', 0.086, 0.008, -0.06, 0.558, 0, Math.PI / 2, 0, 0, 16, 5);

    // STOUT, THICK, HEAVY ARMORED DOUBLE-BARRELED CANNON SHROUD / MANTLET!
    // Heavy flared mantlet socket joining shroud to dome
    b.cbox('hull', 0.12, 0.145, 0.22, 0.024, 0.17, 0.395, 0);
    // Thick, muscular, boxy-rounded cast-steel twin-cannon barrel casing (NOT skinny sticks!)
    b.cbox('siegeDome', 0.30, 0.132, 0.194, 0.028, 0.305, 0.395, 0);
    // Machined top sight rail & armored muzzle collar
    b.cbox('hullLight', 0.22, 0.024, 0.068, 0.006, 0.28, 0.466, 0);
    b.cbox('hullLight', 0.055, 0.140, 0.204, 0.018, 0.445, 0.395, 0);
    // TWO CRISP DARK HEAVY BORE MUZZLES side-by-side in the armored muzzle face!
    for (const s of [-1, 1]) {
      b.cylX('metal', 0.040, 0.028, 12, 0.468, 0.395, s * 0.048);
      b.cylX('boreBlack', 0.031, 0.028, 12, 0.478, 0.395, s * 0.048);
    }
  },

  // 3. CLASSIC DEVASTATOR (Massive Broad Twin-Tread Nuclear Dreadnought)
  devastator(b) {
    b.part('body');
    // Extra-wide heavy twin caterpillar tracks
    kit.tracks(b, { len: 0.96, h: 0.22, w: 0.21, gap: 0.37, wheels: 6 });

    // Heavy armored track fenders with front ramming teeth & bold house armor
    for (const s of [-1, 1]) {
      b.cbox('accent', 0.88, 0.12, 0.22, 0.022, 0.0, 0.23, s * 0.37);
      b.cbox('hull', 0.14, 0.11, 0.22, 0.018, 0.44, 0.20, s * 0.37);
      b.cbox('hull', 0.12, 0.11, 0.22, 0.018, -0.44, 0.21, s * 0.37);
      // Brutal steel track guard bars
      for (const x of [-0.28, 0, 0.28]) {
        b.cbox('metal', 0.06, 0.13, 0.025, 0.005, x, 0.22, s * 0.485);
      }
    }

    // Super-wide beveled armored dreadnought main hull
    b.cbox('accent', 0.90, 0.21, 0.62, 0.034, 0.0, 0.245, 0);
    // Heavy dark steel sloped armored prow
    b.tapered('hull', [[0.34, 0.11], [0.50, 0.16], [0.42, 0.32], [0.24, 0.32]], 0.56, 0.50, 0, 0, 0);
    for (const s of [-1, 1]) {
      kit.lamp(b, 0.47, 0.22, s * 0.20, 'glowAmber', 0.022, 1);
      // Heavy front ram bumpers
      b.cbox('metal', 0.06, 0.06, 0.08, 0.01, 0.50, 0.15, s * 0.24);
    }

    // Heavy armored rear nuclear reactor carapace with subtle glowing vent slits!
    b.cbox('hull', 0.34, 0.15, 0.56, 0.028, -0.30, 0.37, 0);
    b.cbox('accent', 0.24, 0.05, 0.44, 0.014, -0.30, 0.455, 0);
    for (const s of [-1, 1]) {
      // Glowing reactor cooling vent slits
      b.cbox('dark', 0.22, 0.06, 0.06, 0.008, -0.32, 0.41, s * 0.26);
      b.box('glowAmber', 0.18, 0.022, 0.016, -0.32, 0.41, s * 0.292);
      // Heavy rear exhaust stacks
      kit.stack(b, -0.44, 0.34, s * 0.20, 0.038, 0.14, 'dark');
    }
    b.cyl('dark', 0.27, 0.29, 0.035, 20, 0, 0.355, 0);

    // DEVASTATOR TURRET: Massive armored dreadnought shoulders + twin reinforced plasma cannons!
    b.part('turret', [0, 0.36, 0]);
    b.cbox('accent', 0.46, 0.175, 0.50, 0.035, -0.02, 0.445, 0);
    b.cbox('hullLight', 0.32, 0.055, 0.38, 0.018, -0.02, 0.545, 0);
    b.cbox('accent', 0.20, 0.028, 0.24, 0.008, -0.02, 0.578, 0);
    kit.hatch(b, -0.06, 0.595, 0, 0.075, 'hull');
    // Rear reactor shield cowling on turret
    b.cbox('dark', 0.12, 0.11, 0.36, 0.018, -0.26, 0.46, 0);
    b.box('glowCyan', 0.02, 0.035, 0.24, -0.32, 0.47, 0);

    // TWIN MASSIVE SHOULDER-MOUNTED REINFORCED PLASMA CANNONS!
    for (const s of [-1, 1]) {
      const z = s * 0.175;
      // Heavy armored cannon shoulder housing
      b.cbox('hull', 0.24, 0.145, 0.145, 0.024, 0.16, 0.445, z);
      // Thick forged-steel reinforced cannon barrel
      b.cylX('metal', 0.052, 0.34, 14, 0.36, 0.445, z);
      // Heavy cooling fin collars along the plasma barrel
      for (const fx of [0.27, 0.34, 0.41]) {
        b.cylX('dark', 0.066, 0.026, 12, fx, 0.445, z);
      }
      // Massive beveled plasma muzzle shroud + glowing inner emitter ring
      b.cbox('hullLight', 0.11, 0.135, 0.135, 0.024, 0.515, 0.445, z);
      b.cylX('boreBlack', 0.042, 0.03, 12, 0.562, 0.445, z);
      b.torus('glowAmber', 0.044, 0.010, 0.555, 0.445, z, 0, Math.PI / 2, 0, 12, 5);
    }
  },

  // 4. CLASSIC ROCKET LAUNCHER (mounted on tank_base! Forward armored driver's cab + rear elevated 8-tube rocket rack)
  launcher(b) {
    buildClassicTankHull(b);
    b.part('turret', [0, 0.27, 0]);

    // --- FORWARD ARMORED DRIVER'S CAB / COMPARTMENT (+X front half, iconic Dune II Launcher silhouette!) ---
    // Flush armored deck adapter & forward cab body sitting over front half of tank_base
    b.cbox('accent', 0.30, 0.065, 0.42, 0.014, 0.165, 0.268, 0);
    // Sloped armored driver's cab compartment (broad muscular cab with sloped armored windshield face!)
    b.tapered('accent', [[0.01, 0.255], [0.355, 0.255], [0.275, 0.390], [0.02, 0.390]], 0.41, 0.35, 0, 0, 0);
    // Armored cab steel roof armor cap & top commander hatch + roof rack bars
    b.cbox('hullLight', 0.21, 0.024, 0.31, 0.008, 0.14, 0.396, 0);
    kit.hatch(b, 0.13, 0.410, 0.045, 0.052, 'hull');
    for (const s of [-1, 1]) {
      b.cbox('metal', 0.20, 0.014, 0.014, 0.003, 0.14, 0.408, s * 0.145);
    }
    // DARK TINTED PANORAMIC SLIT WINDSHIELD across sloped front cab face (+X)!
    b.cbox('dark', 0.052, 0.076, 0.31, 0.008, 0.305, 0.328, 0, 0, 0, 0.52);
    b.cbox('glass', 0.028, 0.058, 0.275, 0.005, 0.320, 0.332, 0, 0, 0, 0.52);
    // Crisp central windshield steel mullion pillar + armored visor brow overhang
    b.cbox('hullLight', 0.038, 0.070, 0.026, 0.004, 0.322, 0.332, 0, 0, 0, 0.52);
    b.cbox('hull', 0.060, 0.022, 0.32, 0.006, 0.285, 0.376, 0);
    // Side armored cab vision ports & front cab headlights
    for (const s of [-1, 1]) {
      b.cbox('dark', 0.12, 0.044, 0.024, 0.005, 0.18, 0.332, s * 0.194);
      b.box('glass', 0.095, 0.028, 0.014, 0.18, 0.332, s * 0.202);
      kit.lamp(b, 0.345, 0.275, s * 0.155, 'glowAmber', 0.018, 1);
      // Heavy front bumper brush guard bars
      b.cbox('metal', 0.025, 0.040, 0.045, 0.005, 0.362, 0.258, s * 0.13);
    }

    // --- REAR ELEVATED 8-TUBE ROCKET RACK (-X rear half behind the driver's cab!) ---
    // Rear armored flatbed pedestal & twin elevation trunnion arms
    b.cbox('hull', 0.32, 0.085, 0.38, 0.014, -0.175, 0.295, 0);
    for (const s of [-1, 1]) {
      b.cbox('accent', 0.24, 0.145, 0.052, 0.012, -0.17, 0.385, s * 0.188);
      b.cylZ('metal', 0.040, 0.042, 10, -0.17, 0.425, s * 0.214);
    }

    // Iconic angled desert-tan 8-tube rocket launcher rack elevated cleanly over rear deck!
    const pitch = 0.36; // ~21° upward tilt toward +X
    const px = -0.135, py = 0.485;
    b.cbox('launcherTan', 0.40, 0.185, 0.33, 0.020, px, py, 0, 0, 0, pitch);
    // Steel structural reinforcement bands + house-colored top stripe
    const cosP = Math.cos(pitch), sinP = Math.sin(pitch);
    b.cbox('hull', 0.044, 0.198, 0.346, 0.008, px - 0.10 * cosP, py - 0.10 * sinP, 0, 0, 0, pitch);
    b.cbox('hull', 0.044, 0.198, 0.346, 0.008, px + 0.10 * cosP, py + 0.10 * sinP, 0, 0, 0, pitch);
    b.cbox('accent', 0.28, 0.028, 0.27, 0.008, px - 0.02 * cosP - 0.098 * sinP, py - 0.02 * sinP + 0.098 * cosP, 0, 0, 0, pitch);
    // Dark recessed front tube plate & rear blast exhaust baffle
    b.cbox('dark', 0.038, 0.155, 0.295, 0.006, px + 0.190 * cosP, py + 0.190 * sinP, 0, 0, 0, pitch);
    b.cbox('dark', 0.038, 0.155, 0.295, 0.006, px - 0.190 * cosP, py - 0.190 * sinP, 0, 0, 0, pitch);

    // 8 recessed rocket launch tubes (2 rows x 4 cols) with visible white/red rocket warheads!
    for (let r = 0; r < 2; r++) {
      const localY = (r === 0 ? -0.040 : 0.040);
      for (let c = 0; c < 4; c++) {
        const localZ = -0.105 + c * 0.070;
        const localX = 0.200;
        const wx = px + localX * cosP - localY * sinP;
        const wy = py + localX * sinP + localY * cosP;
        b.cyl('metal', 0.027, 0.027, 0.028, 10, wx, wy, localZ, 0, 0, pitch - Math.PI / 2);
        b.cyl('boreBlack', 0.021, 0.021, 0.032, 10, wx + 0.004 * cosP, wy + 0.004 * sinP, localZ, 0, 0, pitch - Math.PI / 2);
        const nx = wx + 0.024 * cosP;
        const ny = wy + 0.024 * sinP;
        b.cyl('warheadWhite', 0.017, 0.017, 0.026, 8, nx, ny, localZ, 0, 0, pitch - Math.PI / 2);
        b.cone('warheadRed', 0.017, 0.036, 8, nx + 0.026 * cosP, ny + 0.026 * sinP, localZ, 0, 0, pitch - Math.PI / 2);
      }
    }
  },

  // 5. CLASSIC SONIC TANK (mounted on tank_base!)
  sonicTank(b) {
    buildClassicTankHull(b);
    b.part('turret', [0, 0.27, 0]);
    // Armored emitter housing & yoke arms in house color + steel
    b.cyl('hull', 0.195, 0.21, 0.065, 18, 0, 0.30, 0);
    b.cbox('accent', 0.28, 0.135, 0.26, 0.026, -0.08, 0.37, 0);
    b.cbox('hullLight', 0.18, 0.04, 0.20, 0.012, -0.09, 0.445, 0);

    // Twin heavy armored side acoustic capacitor coils
    for (const s of [-1, 1]) {
      const z = s * 0.175;
      b.cylX('metal', 0.056, 0.26, 12, -0.04, 0.38, z);
      b.cylX('accent', 0.062, 0.09, 12, -0.08, 0.38, z);
      b.torus('glowCyan', 0.058, 0.010, 0.03, 0.38, z, 0, Math.PI / 2, 0, 12, 5);
      b.torus('trim', 0.060, 0.010, -0.14, 0.38, z, 0, Math.PI / 2, 0, 12, 5);
      // Yoke bracket arm holding the dish
      b.cbox('accent', 0.18, 0.055, 0.042, 0.01, 0.09, 0.40, s * 0.155);
    }

    // ICONIC CLASSIC CURVED GOLDEN-TAN / STEEL PARABOLIC SONIC WAVE DISH!
    const dishProfile = [
      [0.015, 0.00], [0.065, 0.018], [0.125, 0.055], [0.168, 0.105], [0.185, 0.140],
      [0.174, 0.146], [0.145, 0.096], [0.095, 0.048], [0.035, 0.015], [0.012, 0.008],
    ];
    b.latheX('sonicGold', dishProfile, 24, 0.08, 0.42, 0);
    // Concentric steel dish reinforcement rim
    b.torus('metal', 0.180, 0.012, 0.22, 0.42, 0, 0, Math.PI / 2, 0, 24, 6);
    b.torus('dark', 0.125, 0.008, 0.155, 0.42, 0, 0, Math.PI / 2, 0, 20, 5);

    // Central focus crystal emitter with bright cyan acoustic glint + 3 tripod struts
    b.cylX('metal', 0.032, 0.14, 10, 0.15, 0.42, 0);
    b.sphere('glowCyan', 0.046, 0.245, 0.42, 0, 12, 10);
    b.torus('trim', 0.052, 0.009, 0.23, 0.42, 0, 0, Math.PI / 2, 0, 14, 5);
    for (let i = 0; i < 3; i++) {
      const a = (i / 3) * Math.PI * 2 + Math.PI / 6;
      b.beam('metal', [0.21, 0.42 + Math.cos(a) * 0.165, Math.sin(a) * 0.165], [0.245, 0.42, 0], 0.009, 6);
    }
  },

  // 6. CLASSIC DEVIATOR (mounted on tank_base! Forward armored driver's cab + rear twin chemical missile pod!)
  deviator(b) {
    buildClassicTankHull(b);
    b.part('turret', [0, 0.27, 0]);

    // --- FORWARD ARMORED DRIVER'S CAB / COMPARTMENT (+X front half, iconic Dune II Deviator cab!) ---
    b.cbox('accent', 0.30, 0.065, 0.42, 0.014, 0.165, 0.268, 0);
    b.tapered('accent', [[0.01, 0.255], [0.355, 0.255], [0.275, 0.390], [0.02, 0.390]], 0.41, 0.35, 0, 0, 0);
    b.cbox('hullLight', 0.21, 0.024, 0.31, 0.008, 0.14, 0.396, 0);
    kit.hatch(b, 0.13, 0.410, 0.045, 0.052, 'hull');
    // Dark tinted panoramic slit windshield with center steel mullion
    b.cbox('dark', 0.052, 0.076, 0.31, 0.008, 0.305, 0.328, 0, 0, 0, 0.52);
    b.cbox('glass', 0.028, 0.058, 0.275, 0.005, 0.320, 0.332, 0, 0, 0, 0.52);
    b.cbox('hullLight', 0.038, 0.070, 0.026, 0.004, 0.322, 0.332, 0, 0, 0, 0.52);
    b.cbox('hull', 0.060, 0.022, 0.32, 0.006, 0.285, 0.376, 0);
    for (const s of [-1, 1]) {
      b.cbox('dark', 0.12, 0.044, 0.024, 0.005, 0.18, 0.332, s * 0.194);
      b.box('glass', 0.095, 0.028, 0.014, 0.18, 0.332, s * 0.202);
      kit.lamp(b, 0.345, 0.275, s * 0.155, 'glowAmber', 0.018, 1);
    }

    // --- REAR ELEVATED TWIN CHEMICAL MISSILE POD (-X rear half behind driver's cab!) ---
    b.cbox('hull', 0.32, 0.085, 0.38, 0.014, -0.175, 0.295, 0);
    // Central optical targeting sensor turret between the twin chemical pods
    b.cbox('hull', 0.16, 0.105, 0.11, 0.016, -0.13, 0.445, 0);
    b.box('glowGreen', 0.022, 0.044, 0.075, -0.048, 0.452, 0);

    const pitch = 0.36;
    const cosP = Math.cos(pitch), sinP = Math.sin(pitch);
    const px = -0.135, py = 0.485;
    for (const s of [-1, 1]) {
      const z = s * 0.145;
      // Sleek beveled armored chemical missile pod housing
      b.cbox('hullLight', 0.38, 0.135, 0.126, 0.018, px, py, z, 0, 0, pitch);
      b.cbox('accent', 0.30, 0.034, 0.112, 0.008, px - 0.015 * cosP - 0.068 * sinP, py - 0.015 * sinP + 0.068 * cosP, z, 0, 0, pitch);
      // Dark front launch face + vivid glowing emerald-green chemical missile warheads!
      const fx = px + 0.188 * cosP;
      const fy = py + 0.188 * sinP;
      b.cbox('dark', 0.032, 0.105, 0.105, 0.006, fx, fy, z, 0, 0, pitch);
      for (const dz of [-0.028, 0.028]) {
        const wx = fx + 0.028 * cosP;
        const wy = fy + 0.028 * sinP;
        b.cyl('warheadWhite', 0.021, 0.021, 0.034, 8, wx, wy, z + dz, 0, 0, pitch - Math.PI / 2);
        b.cone('glowGreen', 0.023, 0.060, 8, wx + 0.038 * cosP, wy + 0.038 * sinP, z + dz, 0, 0, pitch - Math.PI / 2);
      }
      // Pressurized emerald-green chemical gas canister slung along rear flank!
      b.cylX('glowGreen', 0.038, 0.18, 10, -0.22, 0.365, s * 0.185);
      for (const cx of [-0.28, -0.16]) {
        b.cylX('metal', 0.044, 0.026, 10, cx, 0.365, s * 0.185);
      }
    }
  },

  // 7. DENIS VILLENEUVE DUNE MOVIE SPICE HARVESTER!
  // Brutalist wide trapezoidal factory-crawler, faceted desert-steel carapace,
  // recessed vertical side louver vents, central spine louvers, wide front
  // spice-intake bay, 4 PAIRS (8 total!) articulated caterpillar track pods,
  // and unmistakable house-colored tactical armor stripes!
  harvester(b) {
    b.part('body');

    // 4 PAIRS (8 TOTAL) OF MASSIVE ARTICULATED CATERPILLAR TRACK PODS protruding cleanly below!
    for (const s of [-1, 1]) {
      const tz = s * 0.355;
      for (const tx of [-0.36, -0.12, 0.12, 0.36]) {
        // Chunky trapezoidal caterpillar track pod
        const podProf = [
          [-0.095, 0.035], [-0.07, 0.0], [0.07, 0.0], [0.095, 0.035],
          [0.078, 0.115], [-0.078, 0.115],
        ];
        b.tapered('tread', podProf, 0.175, 0.155, tx, 0, tz);
        // Steel bogie wheel hubs on outer face of each track pod
        const zo = tz + s * 0.086;
        b.cylZ('metal', 0.032, 0.014, 8, tx - 0.042, 0.052, zo);
        b.cylZ('metal', 0.032, 0.014, 8, tx + 0.042, 0.052, zo);
        b.cylZ('dark', 0.016, 0.018, 6, tx - 0.042, 0.052, zo + s * 0.003);
        b.cylZ('dark', 0.016, 0.018, 6, tx + 0.042, 0.052, zo + s * 0.003);
        // Heavy steel suspension strut arm connecting track pod up into hull belly
        b.cbox('desertSteelDark', 0.11, 0.08, 0.12, 0.01, tx, 0.13, s * 0.28);
      }
      // Armored longitudinal track-pod suspension beam
      b.cbox('dark', 0.88, 0.055, 0.09, 0.01, 0.0, 0.125, s * 0.25);
    }

    // MASSIVE CANTILEVERED BRUTALIST TRAPEZOIDAL ARMORED CARAPACE
    // Lower hull belly chassis
    b.cbox('desertSteelDark', 1.04, 0.11, 0.66, 0.025, 0.0, 0.175, 0);

    // Main faceted trapezoidal upper factory-crawler body (long angular Denis Villeneuve silhouette!)
    const hullProf = [
      [-0.56, 0.18], [0.54, 0.18], [0.60, 0.25], [0.51, 0.39],
      [-0.50, 0.39], [-0.58, 0.27],
    ];
    b.tapered('desertSteel', hullProf, 0.78, 0.64, 0, 0, 0);

    // Heavy stepped upper deck armor superstructure
    b.cbox('desertSteel', 0.92, 0.065, 0.58, 0.02, -0.02, 0.405, 0);

    // WIDE FRONT SPICE-INTAKE BAY / SCOOP (+X bow, just like the movie!)
    // Sloped armored intake brow overhang
    b.cbox('desertSteel', 0.15, 0.072, 0.54, 0.018, 0.53, 0.33, 0);
    // Deep recessed dark spice intake cavern mouth
    b.cbox('boreBlack', 0.10, 0.115, 0.45, 0.006, 0.555, 0.235, 0);
    // Heavy steel intake splitter teeth / feeder vanes inside the mouth
    for (const vz of [-0.16, -0.08, 0, 0.08, 0.16]) {
      b.cbox('metal', 0.09, 0.11, 0.018, 0.003, 0.56, 0.235, vz);
    }
    // Armored lower scoop lip + amber desert work spotlights flanking the bow
    b.cbox('desertSteelDark', 0.12, 0.036, 0.50, 0.008, 0.555, 0.17, 0);
    for (const s of [-1, 1]) {
      b.cbox('desertSteelDark', 0.09, 0.09, 0.08, 0.012, 0.54, 0.24, s * 0.27);
      kit.lamp(b, 0.58, 0.255, s * 0.27, 'glowAmber', 0.020, 1);
    }

    // RECESSED VERTICAL SIDE LOUVER INTAKE VENTS along both brutalist flanks!
    for (const s of [-1, 1]) {
      for (const vx of [-0.31, 0.0, 0.30]) {
        b.cbox('dark', 0.21, 0.105, 0.05, 0.006, vx, 0.285, s * 0.355, -s * 0.32, 0, 0);
        for (const lx of [-0.06, -0.02, 0.02, 0.06]) {
          b.cbox('metal', 0.016, 0.095, 0.024, 0.002, vx + lx, 0.288, s * 0.372, -s * 0.32, 0, 0);
        }
      }
      for (const bx of [-0.44, -0.15, 0.15, 0.44]) {
        b.cbox('desertSteelDark', 0.06, 0.135, 0.075, 0.012, bx, 0.29, s * 0.355, -s * 0.30, 0, 0);
      }
    }

    // CENTRAL DORSAL SPINE LOUVERS, RECESSED CARGO TRENCH & DUST EXHAUST STACKS
    b.cbox('dark', 0.72, 0.038, 0.20, 0.006, -0.05, 0.432, 0);
    for (let i = 0; i < 8; i++) {
      const rx = -0.36 + i * 0.092;
      b.cbox('desertSteelDark', 0.036, 0.048, 0.24, 0.006, rx, 0.444, 0);
      b.cbox('metal', 0.014, 0.014, 0.21, 0.003, rx, 0.468, 0);
    }
    // Forward recessed armored cockpit command bridge deck
    b.cbox('desertSteel', 0.19, 0.068, 0.33, 0.016, 0.36, 0.44, 0);
    b.box('glass', 0.025, 0.028, 0.24, 0.455, 0.445, 0);
    // Rear twin dust/sand separator exhaust vents (-X)
    for (const s of [-1, 1]) {
      b.cbox('desertSteelDark', 0.14, 0.085, 0.14, 0.014, -0.47, 0.43, s * 0.17);
      b.cbox('boreBlack', 0.09, 0.025, 0.09, 0.004, -0.47, 0.474, s * 0.17);
      b.cbox('dark', 0.06, 0.10, 0.14, 0.01, -0.56, 0.28, s * 0.17);
    }

    // CRISP UNMISTAKABLE HOUSE-COLORED TACTICAL ARMOR STRIPES (broken by desert-steel armor ribs so it stays brutalist!)
    for (const s of [-1, 1]) {
      // Twin segmented tactical shoulder panels separated by dark desert-steel structural bulkheads
      b.cbox('accent', 0.26, 0.028, 0.115, 0.008, -0.22, 0.438, s * 0.205);
      b.cbox('accent', 0.26, 0.028, 0.115, 0.008, 0.10, 0.438, s * 0.205);
      b.cbox('desertSteelDark', 0.055, 0.036, 0.14, 0.006, -0.06, 0.440, s * 0.205);
      b.cbox('desertSteelDark', 0.05, 0.036, 0.14, 0.006, 0.25, 0.440, s * 0.205);
    }
    // Crisp transverse tactical identification stripes on rear & forward brow
    b.cbox('accent', 0.085, 0.030, 0.50, 0.008, -0.47, 0.398, 0);
    b.cbox('accent', 0.075, 0.028, 0.44, 0.008, 0.48, 0.372, 0);
  },

  // 8. CLASSIC DUNE II CARRYALL!
  // Chunky, wide, boxy industrial twin-boom heavy lift drop-ship in metallic
  // silver-white + bold house-colored wing-boom plating & quad VTOL thrusters!
  carryall(b) {
    b.part('body');
    // Central heavy armored bridge & blunt forward cockpit nose (+X)
    b.cbox('whiteSteel', 0.68, 0.175, 0.28, 0.032, 0.10, 0.16, 0);
    // Blunt beveled armored nose prow (classic Carryall rounded-box nose!)
    b.tapered('whiteSteel', [[0.34, 0.08], [0.54, 0.125], [0.52, 0.205], [0.34, 0.25]], 0.26, 0.20, 0, 0, 0);
    // Wide armored cockpit canopy window
    b.cbox('dark', 0.16, 0.075, 0.21, 0.018, 0.34, 0.23, 0);
    b.cbox('glass', 0.13, 0.052, 0.18, 0.014, 0.365, 0.235, 0);
    // Bold house-colored nose dorsal stripe & forward stabilizer strakes
    b.cbox('accent', 0.36, 0.032, 0.12, 0.008, 0.12, 0.255, 0);
    b.cbox('accent', 0.10, 0.025, 0.24, 0.006, 0.32, 0.155, 0);

    // WIDE CHUNKY TWIN RECTANGULAR FUSELAGE / WING BOOMS (iconic Classic Carryall H/U silhouette!)
    // Thick armored transverse cross-wing bridge connecting the two heavy booms
    b.cbox('whiteSteel', 0.42, 0.12, 0.94, 0.024, -0.02, 0.165, 0);
    b.cbox('accent', 0.26, 0.032, 0.86, 0.008, -0.02, 0.228, 0);

    for (const s of [-1, 1]) {
      const bz = s * 0.36;
      // Massive chunky boxy wing-boom pod running fore-to-aft!
      b.cbox('whiteSteel', 0.72, 0.165, 0.22, 0.028, -0.06, 0.16, bz);
      // Forward armored boom intake cowl
      b.cbox('hull', 0.14, 0.145, 0.20, 0.020, 0.31, 0.155, bz);
      b.cbox('boreBlack', 0.04, 0.095, 0.14, 0.005, 0.375, 0.155, bz);
      // Bold house-colored armored top plating on each boom!
      b.cbox('accent', 0.50, 0.035, 0.16, 0.010, -0.06, 0.246, bz);
      // Outer squared wingtip stabilizer block + nav beacon
      b.cbox('whiteSteel', 0.44, 0.085, 0.11, 0.016, -0.08, 0.16, s * 0.49);
      b.cbox('accent', 0.34, 0.032, 0.075, 0.008, -0.08, 0.205, s * 0.49);
      b.sphere(s > 0 ? 'glowGreen' : 'glowRed', 0.022, 0.12, 0.165, s * 0.54, 8, 6);

      // Vertical twin tail stabilizer fins on rear of booms
      b.cbox('whiteSteel', 0.22, 0.14, 0.045, 0.010, -0.34, 0.27, bz);
      b.cbox('accent', 0.14, 0.08, 0.052, 0.006, -0.34, 0.285, bz);

      // OUTER VTOL THRUSTER NACELLES (rear of each boom)
      b.cylX('hull', 0.078, 0.14, 14, -0.44, 0.155, bz);
      b.cylX('metal', 0.068, 0.05, 14, -0.50, 0.155, bz);
      b.cylX('glowCyan', 0.054, 0.02, 12, -0.518, 0.155, bz);

      // INNER REAR MAIN THRUSTER NACELLES
      b.cylX('hull', 0.068, 0.14, 14, -0.30, 0.15, s * 0.12);
      b.cylX('glowAmber', 0.048, 0.02, 12, -0.368, 0.15, s * 0.12);

      // Heavy underslung twin lift-boom cargo grapple rails (central bay cleanly open for carried vehicle!)
      b.cbox('dark', 0.36, 0.048, 0.052, 0.008, -0.02, 0.065, s * 0.24);
      b.cbox('metal', 0.075, 0.060, 0.044, 0.008, 0.10, 0.036, s * 0.24);
      b.cbox('metal', 0.075, 0.060, 0.044, 0.008, -0.14, 0.036, s * 0.24);
    }
  },

  // 9. CLASSIC DUNE II MCV (8-Wheel Heavy Mobile Construction Yard Rig!)
  mcv(b) {
    b.part('body');
    // 4 pairs of chunky rugged industrial off-road wheels (matches Classic Dune II MCV!)
    for (const s of [-1, 1]) {
      for (const wx of [-0.37, -0.13, 0.13, 0.37]) {
        kit.wheel(b, 0.105, 0.095, wx, 0.105, s * 0.315);
      }
      // Armored wheel-arch fender guards & heavy hydraulic outrigger boxes
      b.cbox('hull', 0.94, 0.065, 0.11, 0.014, 0.0, 0.215, s * 0.30);
      b.cbox('hazard', 0.14, 0.055, 0.125, 0.008, -0.37, 0.22, s * 0.305);
      b.cbox('hazard', 0.14, 0.055, 0.125, 0.008, 0.37, 0.22, s * 0.305);
    }

    // Heavy armored lower chassis frame
    b.cbox('hull', 1.02, 0.12, 0.50, 0.022, 0.0, 0.19, 0);
    // Forward armored cab (+X) in bold house color
    b.cbox('accent', 0.34, 0.19, 0.52, 0.026, 0.34, 0.30, 0);
    b.cbox('dark', 0.05, 0.075, 0.42, 0.008, 0.50, 0.32, 0);
    b.box('glass', 0.025, 0.055, 0.38, 0.515, 0.325, 0);
    // Heavy steel front bull-bar bumper + amber headlamps
    b.cbox('metal', 0.06, 0.08, 0.56, 0.012, 0.535, 0.18, 0);
    for (const s of [-1, 1]) kit.lamp(b, 0.515, 0.225, s * 0.20, 'glowAmber', 0.020, 1);

    // Packed Construction Yard superstructure on rear flatbed (-X)
    b.cbox('hullLight', 0.60, 0.18, 0.52, 0.024, -0.18, 0.32, 0);
    b.cbox('accent', 0.54, 0.055, 0.48, 0.014, -0.18, 0.425, 0);
    // Folded industrial brass/yellow lattice crane boom stowed along dorsal spine!
    b.cbox('trim', 0.68, 0.065, 0.14, 0.012, -0.06, 0.48, 0);
    b.cbox('dark', 0.58, 0.04, 0.08, 0.006, -0.06, 0.49, 0);
    // Crane turntable drum + twin rear power cylinders
    b.cyl('hull', 0.11, 0.12, 0.09, 14, -0.34, 0.46, 0);
    for (const s of [-1, 1]) {
      b.cylX('metal', 0.045, 0.40, 10, -0.18, 0.46, s * 0.18);
      kit.stack(b, -0.44, 0.34, s * 0.20, 0.026, 0.15, 'dark');
    }
    b.sphere('glowAmber', 0.028, 0.26, 0.415, 0, 8, 6);
  },

  // 10. SLEEK HIGH-DETAIL ARMORED RECON QUAD (Dune II / Dune 2000 Military Desert Recon IFV!)
  // Sculpted armored wheel arches tuck all 4 treaded wheels cleanly under the body
  // so it drives naturally from overhead in all 8 directions! Compact & nimble.
  quad(b) {
    b.part('body');
    // 4 detailed military off-road treaded wheels tucked cleanly inside wheel wells!
    for (const s of [-1, 1]) {
      kit.wheel(b, 0.086, 0.068,  0.185, 0.086, s * 0.185);
      kit.wheel(b, 0.090, 0.072, -0.185, 0.090, s * 0.185);
      // Dark inner wheel-well liners + heavy side rocker armor sill between wheels
      b.cbox('dark', 0.20, 0.065, 0.070, 0.008, 0.0, 0.100, s * 0.188);
      b.cbox('hull', 0.22, 0.032, 0.082, 0.006, 0.0, 0.132, s * 0.195);
      // Sculpted overhanging armored wheel-arch fenders hugging over each wheel!
      for (const fx of [-0.185, 0.185]) {
        b.cbox('accent', 0.175, 0.032, 0.102, 0.010, fx, 0.180, s * 0.190);
        b.cbox('hull', 0.045, 0.056, 0.098, 0.008, fx + (fx > 0 ? 0.082 : -0.082), 0.150, s * 0.190, 0, 0, fx > 0 ? -0.45 : 0.45);
        b.cbox('hull', 0.040, 0.050, 0.096, 0.008, fx + (fx > 0 ? -0.080 : 0.080), 0.152, s * 0.190, 0, 0, fx > 0 ? 0.40 : -0.40);
      }
    }

    // Low-slung riveted dark steel lower hull pan & sleek sloped armored main chassis
    b.cbox('dark', 0.56, 0.075, 0.30, 0.014, 0.0, 0.108, 0);
    b.cbox('accent', 0.54, 0.092, 0.34, 0.020, -0.01, 0.168, 0);

    // Sloped riveted armored forward hood (+X) with recessed louver vents!
    b.tapered('accent', [[0.06, 0.145], [0.31, 0.152], [0.27, 0.212], [0.06, 0.226]], 0.33, 0.28, 0, 0, 0);
    b.cbox('dark', 0.12, 0.018, 0.17, 0.004, 0.195, 0.215, 0, 0, 0, -0.08);
    kit.grille(b, 'metal', 0.195, 0.224, 0, 0.15, 0.012, 4, 'z');
    // Front tubular brush-guard bull-bar + twin amber headlights + tow shackles
    b.cbox('metal', 0.036, 0.052, 0.29, 0.008, 0.322, 0.148, 0);
    b.cbox('dark', 0.028, 0.032, 0.18, 0.005, 0.312, 0.172, 0);
    for (const s of [-1, 1]) {
      kit.lamp(b, 0.305, 0.188, s * 0.115, 'glowAmber', 0.015, 1);
      b.cbox('metal', 0.032, 0.024, 0.026, 0.004, 0.335, 0.125, s * 0.10);
    }

    // Armored crew cabin with recessed dark armored windshield visor & roof hatch!
    b.tapered('accent', [[-0.14, 0.205], [0.11, 0.205], [0.06, 0.296], [-0.14, 0.296]], 0.31, 0.25, 0, 0, 0);
    b.cbox('hullLight', 0.18, 0.020, 0.23, 0.006, -0.04, 0.302, 0);
    // Recessed dark armored visor slit + steel brow & center mullion
    b.cbox('dark', 0.036, 0.054, 0.23, 0.006, 0.084, 0.254, 0, 0, 0, 0.48);
    b.cbox('glass', 0.020, 0.038, 0.205, 0.004, 0.094, 0.256, 0, 0, 0, 0.48);
    b.cbox('hullLight', 0.028, 0.052, 0.020, 0.003, 0.095, 0.256, 0, 0, 0, 0.48);
    for (const s of [-1, 1]) {
      b.cbox('dark', 0.095, 0.034, 0.020, 0.004, -0.02, 0.256, s * 0.140);
      b.box('glass', 0.072, 0.022, 0.012, -0.02, 0.256, s * 0.146);
    }

    // Rear engine deck, louvered grille, spare fuel cans, exhausts & whip radio antenna!
    b.cbox('hull', 0.16, 0.065, 0.27, 0.012, -0.215, 0.232, 0);
    kit.grille(b, 'dark', -0.215, 0.268, 0, 0.18, 0.014, 4, 'z');
    for (const s of [-1, 1]) {
      b.cbox('desertSteelDark', 0.055, 0.072, 0.048, 0.006, -0.295, 0.218, s * 0.095); // rear spare fuel jerrycans
      b.cylX('metal', 0.016, 0.07, 8, -0.30, 0.165, s * 0.075);
    }
    kit.antenna(b, -0.24, 0.26, -0.11, 0.15, 'metal', null, 0.03);

    // Crisp roof-mounted twin heavy autocannons on armored low-profile turret ring!
    b.cyl('dark', 0.092, 0.100, 0.026, 16, -0.04, 0.318, 0);
    b.cbox('hullLight', 0.16, 0.058, 0.135, 0.012, -0.03, 0.352, 0);
    b.cbox('accent', 0.11, 0.028, 0.105, 0.008, -0.05, 0.386, 0);
    b.cbox('dark', 0.06, 0.048, 0.095, 0.008, -0.12, 0.355, 0); // rear ammo box
    for (const s of [-1, 1]) {
      const gz = s * 0.046;
      b.cylX('hull', 0.024, 0.08, 10, 0.06, 0.355, gz);
      b.cylX('metal', 0.016, 0.21, 10, 0.18, 0.355, gz);
      b.cylX('hullLight', 0.021, 0.036, 10, 0.28, 0.355, gz);
      b.cylX('boreBlack', 0.012, 0.012, 8, 0.300, 0.355, gz);
    }
  },

  // 11. CLASSIC DUNE II TRIKE (Compact Sleek 3-Wheel Armored Desert Raider!)
  trike(b) {
    b.part('body');
    // 1 tucked front off-road wheel in heavy armored fork + 2 rear tires with overhanging fenders
    kit.wheel(b, 0.084, 0.072, 0.215, 0.084, 0);
    for (const s of [-1, 1]) {
      kit.wheel(b, 0.098, 0.080, -0.165, 0.098, s * 0.185);
      // Armored rear wheel fender arches tucking the rear wheels cleanly!
      b.cbox('accent', 0.18, 0.032, 0.105, 0.010, -0.165, 0.198, s * 0.185);
      b.cbox('hull', 0.042, 0.052, 0.098, 0.008, -0.252, 0.168, s * 0.185, 0, 0, 0.42);
      // Heavy front fork struts
      b.beam('metal', [0.09, 0.175, s * 0.056], [0.215, 0.090, s * 0.048], 0.016, 6);
    }
    b.cbox('accent', 0.12, 0.028, 0.105, 0.008, 0.205, 0.182, 0); // front mudguard cowl

    // Tapered sleek wedge armored chassis in bold house color
    const trikePlan = [[-0.25, -0.16], [0.13, -0.095], [0.21, 0], [0.13, 0.095], [-0.25, 0.16]];
    b.frustum('accent', trikePlan, 0.095, 0.205, 0.88, 0, 0);
    // Armored cockpit canopy + tinted windscreen + steel roll-bar
    b.cbox('hullLight', 0.19, 0.085, 0.185, 0.018, -0.045, 0.245, 0);
    b.cbox('glass', 0.075, 0.052, 0.155, 0.010, 0.045, 0.244, 0);
    b.torus('metal', 0.095, 0.013, -0.105, 0.255, 0, 0, Math.PI / 2, 0, 14, 6);
    // Rear engine cowl + exhausts + radio whip
    b.cbox('dark', 0.12, 0.090, 0.20, 0.012, -0.21, 0.205, 0);
    kit.antenna(b, -0.22, 0.24, -0.08, 0.13, 'metal', null, 0.025);
    for (const s of [-1, 1]) {
      b.cylX('metal', 0.016, 0.08, 8, -0.275, 0.195, s * 0.07);
      // Dual forward machine guns flanking the nose!
      b.cbox('hull', 0.13, 0.040, 0.040, 0.008, 0.11, 0.215, s * 0.105);
      b.cylX('metal', 0.013, 0.16, 8, 0.23, 0.215, s * 0.105);
      b.cylX('boreBlack', 0.009, 0.010, 6, 0.312, 0.215, s * 0.105);
    }
  },

  // 12. CLASSIC DUNE II ORNITHOPTER (Sleek Dragonfly Fuselage + Shimmering Flapping Wings!)
  ornithopter(b) {
    b.part('body');
    // Sleek armored dragonfly fuselage (house-colored + bright metallic nose & tail)
    b.tapered('accent', [[-0.24, 0.04], [0.22, 0.04], [0.34, 0.09], [0.20, 0.155], [-0.20, 0.145]], 0.17, 0.12, 0, 0, 0);
    // Bulbous armored dragonfly glass cockpit canopy
    b.sphere('glass', 0.082, 0.20, 0.128, 0, 14, 10, 0.85, 1.35, 0.92);
    b.cbox('whiteSteel', 0.26, 0.032, 0.09, 0.008, -0.02, 0.16, 0);
    // Slender metallic tail boom + V-tail stabilizer fins
    b.cylX('hullLight', 0.032, 0.34, 10, -0.34, 0.10, 0);
    b.cbox('accent', 0.10, 0.024, 0.28, 0.006, -0.47, 0.11, 0);
    for (const s of [-1, 1]) {
      b.cbox('whiteSteel', 0.11, 0.075, 0.018, 0.004, -0.46, 0.15, s * 0.06, s * 0.35, 0, 0);
      // Wing shoulder hinge pods
      b.cbox('accent', 0.18, 0.075, 0.08, 0.014, 0.02, 0.12, s * 0.105);
    }
    // Under-nose twin cannon pods
    b.cylX('metal', 0.014, 0.16, 8, 0.30, 0.065, 0);

    // Articulated Left & Right shimmering dragonfly wings (twin blades per side!)
    for (const [pname, s] of [['wingL', -1], ['wingR', 1]]) {
      b.part(pname, [0.02, 0.125, s * 0.11]);
      // Main forward wing blade (metallic leading spar + shimmering translucent wing blade + house root)
      b.cbox('metal', 0.055, 0.018, 0.64, 0.005, 0.08, 0.132, s * 0.43, 0, -s * 0.10, 0);
      b.cbox('whiteSteel', 0.135, 0.012, 0.60, 0.004, 0.02, 0.128, s * 0.42, 0, -s * 0.10, 0);
      b.cbox('accent', 0.095, 0.022, 0.16, 0.005, 0.05, 0.136, s * 0.20, 0, -s * 0.10, 0);
      // Secondary trailing dragonfly wing blade
      b.cbox('metal', 0.044, 0.014, 0.50, 0.004, -0.07, 0.122, s * 0.36, 0, s * 0.18, 0);
      b.cbox('membrane', 0.105, 0.010, 0.48, 0.003, -0.11, 0.118, s * 0.35, 0, s * 0.18, 0);
    }
  },

  // 13. CLASSIC IMPERIAL GUILD FRIGATE (Massive White-Steel Ribbed Armored Cargo Hull!)
  frigate(b) {
    b.part('body');
    // Massive broad white-steel ribbed armored hull (matching md_originals.png frigate!)
    b.cbox('whiteSteel', 1.38, 0.34, 0.78, 0.055, 0.02, 0.18, 0);
    // Heavy beveled forward armored prow (+X)
    b.tapered('whiteSteel', [[0.58, 0.04], [0.82, 0.12], [0.80, 0.25], [0.58, 0.35]], 0.72, 0.56, 0, 0, 0);
    b.cbox('hull', 0.14, 0.10, 0.40, 0.02, 0.76, 0.21, 0);
    b.box('glowAmber', 0.03, 0.045, 0.32, 0.835, 0.215, 0);

    // 6 Iconic raised structural hull ribs across the white-steel dorsal carapace!
    for (let i = 0; i < 6; i++) {
      const rx = -0.48 + i * 0.19;
      b.cbox('hullLight', 0.075, 0.375, 0.82, 0.022, rx, 0.185, 0);
      b.cbox('dark', 0.022, 0.36, 0.80, 0.006, rx + 0.055, 0.185, 0);
    }
    // Subtle crisp house-colored dorsal & side insignia bands
    b.cbox('accent', 0.96, 0.036, 0.14, 0.010, 0.02, 0.382, 0);
    for (const s of [-1, 1]) {
      b.cbox('accent', 0.88, 0.075, 0.04, 0.010, 0.02, 0.22, s * 0.415);
      // Side armored cargo bay pods
      b.cbox('hullLight', 0.92, 0.14, 0.08, 0.02, 0.0, 0.13, s * 0.42);
    }

    // Broad rear Imperial ion thruster bank (-X) with 4 glowing cyan-white engine nozzles!
    b.cbox('hull', 0.16, 0.28, 0.68, 0.028, -0.68, 0.18, 0);
    for (const ez of [-0.24, -0.08, 0.08, 0.24]) {
      b.cylX('dark', 0.072, 0.16, 12, -0.76, 0.18, ez);
      b.cylX('metal', 0.062, 0.04, 12, -0.83, 0.18, ez);
      b.cylX('glowCyan', 0.052, 0.025, 12, -0.848, 0.18, ez);
    }
  },
};

// ---------------------------------------------------------------------------
// TRUE ARTICULATED 3D INFANTRY RIGS (Soldier, Trooper, Saboteur)
// Separate pelvis/hips, thighs (hipL/hipR), shins+boots (shinL/shinR),
// torso+armor+helmet (torso), and arms+weapons (armL/armR)!
// Facing +X, +Y up, -Z left, +Z right. Height ~0.275 units.
// ---------------------------------------------------------------------------
function buildArticulatedSoldier(b, variant) {
  const isTrooper  = variant === 'trooper';
  const isSaboteur = variant === 'saboteur';
  const trouserMat = isSaboteur ? 'clothDark' : 'trouserKhaki';
  const bootMat    = 'bootBlack';
  const armMat     = isSaboteur ? 'dark' : 'accent';
  const forearmMat = isSaboteur ? 'clothDark' : 'trouserKhaki';
  const hipZ       = isTrooper ? 0.033 : 0.029;
  const hipY       = 0.118;
  const kneeY      = 0.062;

  // --- PELVIS / HIPS (body root) ---
  b.part('body');
  b.cbox(trouserMat, 0.056, 0.032, hipZ * 2 + 0.044, 0.008, 0, 0.118, 0);
  // Tactical belt + brass buckle + side ammo pouches
  b.cbox(bootMat, 0.064, 0.017, hipZ * 2 + 0.052, 0.004, 0, 0.132, 0);
  b.box('trim', 0.014, 0.014, 0.022, 0.032, 0.132, 0);
  for (const s of [-1, 1]) {
    b.cbox('dark', 0.032, 0.024, 0.018, 0.004, 0.005, 0.128, s * (hipZ + 0.026));
  }

  // --- LEFT & RIGHT ARTICULATED LEGS (hipL/shinL & hipR/shinR) ---
  for (const [hipName, shinName, s] of [['hipL', 'shinL', -1], ['hipR', 'shinR', 1]]) {
    const z = s * hipZ;
    b.part(hipName, [0, hipY, z], 'body');
    // Hip ball joint (zero gap during big strides!)
    b.sphere(trouserMat, 0.022, 0, hipY - 0.002, z, 10, 8);
    // Thigh in bold high-contrast gunmetal-khaki trousers
    b.cbox(trouserMat, isTrooper ? 0.048 : 0.043, 0.062, isTrooper ? 0.044 : 0.039, 0.009, 0, 0.089, z);
    // Armored knee guard plate (pops cleanly over both sand & rock!)
    b.cbox(isSaboteur ? 'accent' : 'hullLight', 0.018, 0.024, 0.032, 0.005, 0.019, kneeY + 0.004, z);

    b.part(shinName, [0, kneeY, z], hipName);
    // Knee ball joint
    b.sphere(trouserMat, 0.019, 0, kneeY, z, 8, 6);
    // Lower shin trousers
    b.cbox(trouserMat, isTrooper ? 0.042 : 0.038, 0.028, isTrooper ? 0.040 : 0.036, 0.007, 0, 0.048, z);
    // Heavy dark charcoal combat boot shaft
    b.cbox(bootMat, isTrooper ? 0.046 : 0.042, 0.028, isTrooper ? 0.044 : 0.040, 0.007, 0.002, 0.027, z);
    // Bold protruding combat boot foot (clearly readable stride!)
    b.cbox(bootMat, 0.074, 0.026, isTrooper ? 0.046 : 0.042, 0.007, 0.016, 0.013, z);
    // Subtle steel toe cap & heel edge for crisp silhouette contrast
    b.cbox('hull', 0.016, 0.016, 0.034, 0.004, 0.047, 0.011, z);
  }

  // --- ARTICULATED TORSO, ARMOR VEST, BACKPACK & HELMET ---
  b.part('torso', [0, 0.136, 0], 'body');
  if (isTrooper) {
    // Broad heavy armored torso + chest harness + big pauldrons
    b.cbox('accent', 0.082, 0.092, 0.126, 0.018, 0.0, 0.180, 0);
    b.cbox('hull', 0.024, 0.068, 0.088, 0.008, 0.036, 0.182, 0);
    b.cbox('trim', 0.014, 0.018, 0.072, 0.004, 0.046, 0.194, 0);
    for (const s of [-1, 1]) {
      b.cbox('accent', 0.058, 0.034, 0.052, 0.010, 0.0, 0.218, s * 0.072);
      b.cbox('hullLight', 0.056, 0.010, 0.048, 0.003, 0.0, 0.236, s * 0.072);
    }
    // Heavy armored rocket-ammo backpack with 2 spare red-tipped rockets!
    b.cbox('dark', 0.048, 0.086, 0.092, 0.010, -0.056, 0.186, 0);
    for (const s of [-1, 1]) {
      b.cyl('metal', 0.014, 0.014, 0.078, 8, -0.064, 0.196, s * 0.024);
      b.cone('warheadRed', 0.013, 0.024, 8, -0.064, 0.244, s * 0.024);
    }
    // Heavy enclosed combat helmet + amber targeting visor
    b.cyl('dark', 0.024, 0.028, 0.022, 8, 0.002, 0.230, 0);
    b.sphere('hull', 0.036, 0.005, 0.252, 0, 12, 8);
    b.hemi('accent', 0.046, 0.003, 0.254, 0, 14, 1.04);
    b.torus('hullLight', 0.044, 0.006, 0.003, 0.254, 0, Math.PI / 2, 0, 0, 14, 5);
    b.cbox('dark', 0.022, 0.020, 0.052, 0.005, 0.036, 0.250, 0);
    b.box('glowAmber', 0.010, 0.013, 0.044, 0.046, 0.251, 0);
  } else if (isSaboteur) {
    // Sleek dark stealth commando torso with bright house-colored collar/sash/hood trim!
    b.cbox('dark', 0.068, 0.082, 0.102, 0.014, 0.004, 0.176, 0);
    b.cbox('accent', 0.072, 0.022, 0.108, 0.006, 0.004, 0.205, 0); // bold house-colored shoulder mantle
    b.cbox('accent', 0.074, 0.018, 0.044, 0.005, 0.006, 0.172, 0, 0.55, 0, 0); // diagonal bandolier sash
    for (const s of [-1, 1]) {
      b.cbox('accent', 0.044, 0.022, 0.036, 0.007, 0.002, 0.214, s * 0.060);
    }
    // Demolition satchel charge on back/hip with blinking red detonator!
    b.cbox('hull', 0.046, 0.064, 0.078, 0.010, -0.050, 0.172, 0.008);
    b.cbox('hazard', 0.048, 0.018, 0.070, 0.004, -0.052, 0.174, 0.008);
    b.sphere('glowRed', 0.012, -0.050, 0.210, 0.026, 8, 6);
    // Draped stealth hood (house-colored outer hood + dark mask + green NV goggles!)
    b.sphere('dark', 0.034, 0.012, 0.244, 0, 10, 8);
    b.hemi('accent', 0.044, 0.006, 0.246, 0, 12, 1.08);
    b.cbox('accent', 0.034, 0.036, 0.056, 0.010, -0.024, 0.232, 0);
    b.box('glowGreen', 0.012, 0.014, 0.046, 0.043, 0.248, 0);
  } else {
    // Classic Dune II / C&C Rifle Soldier: bold house-colored armor cuirass + pauldrons + combat helmet!
    b.cbox('accent', 0.072, 0.086, 0.114, 0.016, 0.0, 0.178, 0);
    b.cbox('hullLight', 0.020, 0.058, 0.076, 0.006, 0.032, 0.180, 0); // tactical chest plate
    b.cbox('dark', 0.014, 0.022, 0.062, 0.004, 0.040, 0.165, 0); // ammo mag pouches
    for (const s of [-1, 1]) {
      b.cbox('accent', 0.050, 0.026, 0.044, 0.008, 0.0, 0.214, s * 0.066);
      b.cbox('trim', 0.046, 0.008, 0.040, 0.003, 0.0, 0.228, s * 0.066);
    }
    // Tactical field backpack + short radio whip
    b.cbox('dark', 0.042, 0.074, 0.078, 0.010, -0.050, 0.182, 0);
    b.cbox('hullLight', 0.028, 0.024, 0.066, 0.006, -0.052, 0.218, 0);
    b.cyl('metal', 0.004, 0.004, 0.065, 6, -0.058, 0.252, -0.026);
    // Head + skin face + bold house-colored combat helmet with dark tactical visor!
    b.cyl('dark', 0.022, 0.025, 0.020, 8, 0.002, 0.226, 0);
    b.sphere('skin', 0.028, 0.012, 0.244, 0, 10, 8);
    b.hemi('accent', 0.044, 0.002, 0.248, 0, 14, 1.02);
    b.torus('hullLight', 0.043, 0.006, 0.002, 0.248, 0, Math.PI / 2, 0, 0, 14, 5);
    b.cbox('glass', 0.018, 0.016, 0.044, 0.004, 0.036, 0.249, 0);
    b.cbox('trim', 0.054, 0.008, 0.010, 0.003, 0.002, 0.292, 0); // helmet ridge
  }

  // --- LEFT ARM (armL — swings naturally in counterpoint to legs!) ---
  const shZ = isTrooper ? 0.074 : isSaboteur ? 0.060 : 0.068;
  const shY = 0.204;
  b.part('armL', [0, shY, -shZ], 'torso');
  b.sphere(armMat, 0.020, 0, shY, -shZ, 8, 6);
  // Upper arm
  b.cbox(armMat, 0.034, 0.048, 0.034, 0.008, 0.0, shY - 0.024, -shZ);
  // Forearm bent slightly forward (+X) at elbow for natural military march
  b.cbox(forearmMat, 0.054, 0.028, 0.030, 0.007, 0.022, shY - 0.048, -shZ + 0.006);
  b.sphere(bootMat, 0.015, 0.052, shY - 0.048, -shZ + 0.008, 8, 6);

  // --- RIGHT ARM + WEAPON (armR — rifle / shoulder rocket launcher / stealth SMG!) ---
  b.part('armR', [0, shY, shZ], 'torso');
  b.sphere(armMat, 0.020, 0, shY, shZ, 8, 6);
  b.cbox(armMat, 0.034, 0.048, 0.034, 0.008, 0.0, shY - 0.024, shZ);
  if (isTrooper) {
    // Forearm raised to grip heavy shoulder-mounted rocket launcher!
    b.cbox(forearmMat, 0.048, 0.028, 0.030, 0.007, 0.022, shY - 0.020, shZ);
    b.sphere(bootMat, 0.015, 0.044, shY - 0.008, shZ, 8, 6);
    // Heavy shoulder rocket launcher tube sitting right above right shoulder!
    const ly = 0.238, lz = shZ - 0.004;
    b.cylX('dark', 0.026, 0.195, 12, 0.028, ly, lz);
    b.cylX('hullLight', 0.031, 0.026, 12, 0.115, ly, lz); // front muzzle collar
    b.cylX('accent', 0.030, 0.030, 12, 0.015, ly, lz); // house band
    b.cone('metal', 0.033, 0.038, 10, -0.078, ly, lz, 0, 0, -Math.PI / 2); // flared rear venturi
    b.cbox('dark', 0.036, 0.034, 0.022, 0.005, 0.040, ly - 0.026, lz); // grip & sight
    // Visible white+crimson rocket warhead peeking out front!
    b.cylX('rocketWhite', 0.019, 0.022, 10, 0.135, ly, lz);
    b.cone('warheadRed', 0.019, 0.038, 10, 0.162, ly, lz, 0, 0, -Math.PI / 2);
  } else if (isSaboteur) {
    // Agile silenced tactical carbine / detonator held forward-right
    b.cbox(forearmMat, 0.052, 0.026, 0.028, 0.007, 0.024, shY - 0.044, shZ - 0.006);
    b.sphere(bootMat, 0.014, 0.050, shY - 0.044, shZ - 0.008, 8, 6);
    const ry = shY - 0.040, rz = shZ - 0.008;
    b.cbox('dark', 0.095, 0.024, 0.020, 0.004, 0.068, ry, rz);
    b.cylX('metal', 0.008, 0.065, 8, 0.140, ry + 0.003, rz); // suppressor barrel
    b.box('glowRed', 0.008, 0.008, 0.008, 0.095, ry + 0.015, rz);
  } else {
    // Crisp high-detail military assault rifle held at combat-ready forward!
    b.cbox(forearmMat, 0.054, 0.028, 0.030, 0.007, 0.024, shY - 0.046, shZ - 0.006);
    b.sphere(bootMat, 0.015, 0.052, shY - 0.046, shZ - 0.008, 8, 6);
    const ry = shY - 0.042, rz = shZ - 0.008;
    b.cbox('dark', 0.110, 0.026, 0.022, 0.005, 0.060, ry, rz); // rifle receiver
    b.cbox('hull', 0.044, 0.032, 0.020, 0.005, -0.006, ry - 0.004, rz); // buttstock
    b.cbox('dark', 0.024, 0.032, 0.014, 0.003, 0.068, ry - 0.024, rz, 0, 0, 0.18); // curved magazine
    b.cylX('metal', 0.0075, 0.068, 8, 0.142, ry + 0.004, rz); // forged steel barrel
    b.cylX('dark', 0.010, 0.015, 8, 0.175, ry + 0.004, rz); // muzzle flash hider
    b.cbox('hullLight', 0.046, 0.010, 0.012, 0.002, 0.062, ry + 0.017, rz); // carry handle / scope
  }
}

const ARTICULATED_INFANTRY_DEFS = {
  soldier:  (b) => buildArticulatedSoldier(b, 'soldier'),
  trooper:  (b) => buildArticulatedSoldier(b, 'trooper'),
  saboteur: (b) => buildArticulatedSoldier(b, 'saboteur'),
};

// ---------------------------------------------------------------------------
// Template Builder & Model Instantiation (with crisp baked AO)
// ---------------------------------------------------------------------------
const templateCache = new Map();
function buildTemplate(kind, name, style, extraFn = null) {
  const key = kind + ':' + name + ':' + style + (extraFn ? ':x' : '');
  if (templateCache.has(key)) return templateCache.get(key);
  const fn = kind === 'auth'
    ? AUTH_UNIT_DEFS[name]
    : kind === 'artInf'
      ? ARTICULATED_INFANTRY_DEFS[name]
      : INFANTRY_DEFS[name];
  if (!fn) throw new Error('Missing model def: ' + kind + ':' + name);
  const b = new Builder({ style, aoHeight: kind === 'artInf' ? 0.10 : 0.16 });
  fn(b, style);
  if (extraFn) extraFn(b, style);
  const t = b.build();

  const aoGamma = kind === 'artInf' ? 1.12 : 1.24;
  for (const pdef of Object.values(t)) {
    for (const { mat, geo } of pdef.meshes) {
      if (NO_AO.has(mat) || mat === 'boreBlack') continue;
      const colAttr = geo.attributes.color;
      if (!colAttr) continue;
      const arr = colAttr.array;
      for (let i = 0; i < arr.length; i++) {
        arr[i] = Math.pow(Math.max(0, Math.min(1, arr[i])), aoGamma);
      }
      colAttr.needsUpdate = true;
    }
  }
  templateCache.set(key, t);
  return t;
}

function instantiateModel(kind, name, opts = {}) {
  const style = opts.style || 'atreides';
  const t = buildTemplate(kind, name, style, opts.extraFn || null);
  const remapPartMat = opts.remapPartMat || null;
  const houseMats = new Set(['accent', 'accentGlow']);

  const root = new THREE.Group();
  const parts = {};
  for (const pname of Object.keys(t)) {
    parts[pname] = pname === 'body' ? root : new THREE.Group();
  }
  for (const [pname, pdef] of Object.entries(t)) {
    const g = parts[pname];
    if (pname !== 'body') {
      const parent = parts[pdef.parent] || root;
      const pp = t[pdef.parent]?.pivot || [0, 0, 0];
      const pv = pdef.pivot;
      g.position.set(
        pv[0] - (pdef.parent === 'body' ? 0 : pp[0]),
        pv[1] - (pdef.parent === 'body' ? 0 : pp[1]),
        pv[2] - (pdef.parent === 'body' ? 0 : pp[2]),
      );
      parent.add(g);
    }
    for (const { mat: origMat, geo } of pdef.meshes) {
      const matName = remapPartMat ? (remapPartMat(pname, origMat) || origMat) : origMat;
      const mat = getNeutralMaterial(matName, { emissiveScale: opts.emissiveScale ?? 1 });
      const mesh = new THREE.Mesh(geo, mat);
      if (pname !== 'body') {
        mesh.position.set(-pdef.pivot[0], -pdef.pivot[1], -pdef.pivot[2]);
      }
      mesh.castShadow = true;
      mesh.receiveShadow = true;
      mesh.userData.baseMat = mat;
      mesh.userData.matName = matName;
      mesh.userData.partName = pname;
      mesh.userData.isHouseMask = houseMats.has(matName);
      g.add(mesh);
    }
  }
  return { root, parts, template: t };
}

function setMaskPass(obj, enabled) {
  obj.traverse((child) => {
    if (!child.isMesh) return;
    if (enabled) {
      child.material = child.userData.isHouseMask ? MASK_WHITE : MASK_BLACK;
    } else if (child.userData.baseMat) {
      child.material = child.userData.baseMat;
    }
  });
}

// ---------------------------------------------------------------------------
// Shared WebGL Renderer + Bright Sunlit Arrakis Lighting Setup
// ---------------------------------------------------------------------------
const MAX_CELL = 512;
const glRenderer = new THREE.WebGLRenderer({
  antialias: true,
  alpha: true,
  preserveDrawingBuffer: true,
});
glRenderer.setPixelRatio(1);
glRenderer.setSize(MAX_CELL, MAX_CELL, false);
glRenderer.shadowMap.enabled = true;
glRenderer.shadowMap.type = THREE.PCFShadowMap;
glRenderer.toneMapping = THREE.ACESFilmicToneMapping;
glRenderer.toneMappingExposure = 1.08;
MAX_ANISO = Math.min(16, glRenderer.capabilities.getMaxAnisotropy() || 8);
let curGlW = MAX_CELL, curGlH = MAX_CELL;

const pmrem = new THREE.PMREMGenerator(glRenderer);
const envTex = pmrem.fromScene(new RoomEnvironment(), 0.04).texture;

function createBaseScene() {
  const scene = new THREE.Scene();
  scene.environment = envTex;
  scene.environmentIntensity = 0.40;

  const sun = new THREE.DirectionalLight(0xfff2da, 3.60);
  sun.position.set(-7.5, 9.8, -5.0);
  sun.castShadow = true;
  sun.shadow.mapSize.set(2048, 2048);
  sun.shadow.bias = -0.0003;
  sun.shadow.normalBias = 0.010;
  Object.assign(sun.shadow.camera, {
    left: -3.0, right: 3.0, top: 3.0, bottom: -3.0, near: 0.5, far: 30,
  });
  scene.add(sun);

  const fill = new THREE.DirectionalLight(0x88b2e2, 0.36);
  fill.position.set(5.5, 4.8, 6.0);
  scene.add(fill);

  const rim = new THREE.DirectionalLight(0xffebc8, 0.58);
  rim.position.set(4.5, 8.5, -7.5);
  scene.add(rim);

  const hemi = new THREE.HemisphereLight(0xaac6ec, 0x7d6240, 0.32);
  scene.add(hemi);

  return { scene, sun, fill, rim, hemi };
}

function postProcessCell(baseCanvas, maskCanvas, opts = {}) {
  const { sharpen = 0.34, cleanAlpha = true } = opts;
  const w = baseCanvas.width, h = baseCanvas.height;
  const bctx = baseCanvas.getContext('2d', { willReadFrequently: true });
  const img = bctx.getImageData(0, 0, w, h);
  const d = img.data;

  if (cleanAlpha) {
    for (let i = 0; i < d.length; i += 4) {
      if (d[i + 3] < 8) d[i] = d[i + 1] = d[i + 2] = d[i + 3] = 0;
    }
  }

  if (sharpen > 0) {
    const src = new Uint8ClampedArray(d);
    const kWeights = [1, 2, 1, 2, 4, 2, 1, 2, 1];
    for (let y = 0; y < h; y++) {
      for (let x = 0; x < w; x++) {
        const idx = (y * w + x) * 4;
        const a0 = src[idx + 3];
        if (a0 <= 32) continue;
        let sr = 0, sg = 0, sb = 0, sw = 0, ki = 0;
        for (let dy = -1; dy <= 1; dy++) {
          const ny = y + dy;
          for (let dx = -1; dx <= 1; dx++, ki++) {
            const nx = x + dx;
            if (nx < 0 || nx >= w || ny < 0 || ny >= h) continue;
            const nidx = (ny * w + nx) * 4;
            const na = src[nidx + 3];
            if (na <= 20) continue;
            const wt = kWeights[ki] * (na / 255);
            sr += src[nidx] * wt; sg += src[nidx + 1] * wt; sb += src[nidx + 2] * wt; sw += wt;
          }
        }
        if (sw > 0) {
          const amt = sharpen * Math.min(1, (a0 - 32) / 140);
          d[idx]     = Math.max(0, Math.min(255, Math.round(src[idx]     + amt * (src[idx]     - sr / sw))));
          d[idx + 1] = Math.max(0, Math.min(255, Math.round(src[idx + 1] + amt * (src[idx + 1] - sg / sw))));
          d[idx + 2] = Math.max(0, Math.min(255, Math.round(src[idx + 2] + amt * (src[idx + 2] - sb / sw))));
        }
      }
    }
  }
  bctx.putImageData(img, 0, 0);

  if (maskCanvas) {
    const mctx = maskCanvas.getContext('2d', { willReadFrequently: true });
    const mImg = mctx.getImageData(0, 0, w, h);
    const md = mImg.data;
    for (let i = 0; i < d.length; i += 4) {
      const ba = d[i + 3];
      if (ba === 0) {
        md[i] = md[i + 1] = md[i + 2] = 0; md[i + 3] = 255;
      } else if (ba < 250 && md[i] > 0) {
        const unpremul = Math.min(255, Math.round((md[i] * 255) / ba));
        md[i] = md[i + 1] = md[i + 2] = unpremul; md[i + 3] = 255;
      }
    }
    mctx.putImageData(mImg, 0, 0);
  }
}

function renderCellPair(scene, camera, cellW, cellH, rootObj, wantMask, postOpts = { sharpen: 0.34, cleanAlpha: true }) {
  const SS = 2;
  const rw = cellW * SS, rh = cellH * SS;
  if (rw !== curGlW || rh !== curGlH) {
    glRenderer.setSize(rw, rh, false);
    curGlW = rw; curGlH = rh;
  }

  glRenderer.toneMapping = THREE.ACESFilmicToneMapping;
  glRenderer.setClearColor(0x000000, 0);
  setMaskPass(rootObj, false);
  glRenderer.render(scene, camera);

  const baseCanvas = document.createElement('canvas');
  baseCanvas.width = cellW; baseCanvas.height = cellH;
  const bctx = baseCanvas.getContext('2d', { willReadFrequently: true });
  bctx.imageSmoothingEnabled = true;
  bctx.imageSmoothingQuality = 'high';
  bctx.drawImage(glRenderer.domElement, 0, 0, rw, rh, 0, 0, cellW, cellH);

  let maskCanvas = null;
  if (wantMask) {
    glRenderer.toneMapping = THREE.NoToneMapping;
    glRenderer.setClearColor(0x000000, 1);
    setMaskPass(rootObj, true);
    glRenderer.render(scene, camera);

    maskCanvas = document.createElement('canvas');
    maskCanvas.width = cellW; maskCanvas.height = cellH;
    const mctx = maskCanvas.getContext('2d', { willReadFrequently: true });
    mctx.imageSmoothingEnabled = true;
    mctx.imageSmoothingQuality = 'high';
    mctx.drawImage(glRenderer.domElement, 0, 0, rw, rh, 0, 0, cellW, cellH);
    setMaskPass(rootObj, false);
  }

  if (postOpts) postProcessCell(baseCanvas, maskCanvas, postOpts);
  return { baseCanvas, maskCanvas };
}

function makeOrthoCamera(halfW, halfH, pitchDeg, targetX = 0, targetY = 0, targetZ = 0) {
  const cam = new THREE.OrthographicCamera(-halfW, halfW, halfH, -halfH, 0.1, 60);
  const pitch = (pitchDeg * Math.PI) / 180;
  const dist = 20;
  cam.position.set(targetX, targetY + dist * Math.sin(pitch), targetZ + dist * Math.cos(pitch));
  cam.lookAt(targetX, targetY, targetZ);
  cam.updateProjectionMatrix();
  cam.updateMatrixWorld();
  return cam;
}

// ---------------------------------------------------------------------------
// Upload helper
// ---------------------------------------------------------------------------
async function uploadSheet(filename, canvas, isGrayMask = false) {
  const ctx = canvas.getContext('2d', { willReadFrequently: true });
  const { width, height, data } = ctx.getImageData(0, 0, canvas.width, canvas.height);
  let payload;
  if (isGrayMask) {
    payload = new Uint8Array(width * height);
    for (let i = 0, p = 0; i < data.length; i += 4, p++) payload[p] = data[i];
  } else {
    for (let i = 0; i < data.length; i += 4) {
      if (data[i + 3] === 0) data[i] = data[i + 1] = data[i + 2] = 0;
    }
    payload = new Uint8Array(data.buffer, data.byteOffset, data.byteLength);
  }
  const url = '/upload?file=' + encodeURIComponent(filename)
    + '&w=' + width + '&h=' + height + '&ch=' + (isGrayMask ? 1 : 4);
  const resp = await fetch(url, { method: 'POST', body: payload });
  if (!resp.ok) throw new Error('Upload failed for ' + filename + ': ' + resp.status);
}

const renderedSheets = new Map();
async function saveSheetPair(stem, baseCanvas, maskCanvas) {
  renderedSheets.set(stem, { base: baseCanvas, mask: maskCanvas });
  await uploadSheet(stem + '.png', baseCanvas, false);
  if (maskCanvas) await uploadSheet(stem + '_mask.png', maskCanvas, true);
}

// ---------------------------------------------------------------------------
// 1. RENDER ALL 16 AUTHENTIC VEHICLES & AIRCRAFT
//    Clear visual scale hierarchy:
//    Trike < Quad < Combat Tank < Siege Tank < Devastator < Harvester!
// ---------------------------------------------------------------------------
const TANK_PPU  = 34 * HD_SCALE; // Trimmer medium Combat Tank (also launcher/sonic/deviator on tank_base!)
const SIEGE_PPU = 41 * HD_SCALE; // Unmistakably larger, wider, heavier Siege Tank (~34% larger span than Combat Tank, ZERO clipping!)
const DEV_PPU   = 42 * HD_SCALE; // Massive heavy dreadnought on 180x180 (~25% larger than Siege Tank, ZERO clipping!)

const clipWarnings = [];
function measureCellBounds(canvas) {
  const w = canvas.width, h = canvas.height;
  const d = canvas.getContext('2d', { willReadFrequently: true }).getImageData(0, 0, w, h).data;
  let minX = w, maxX = -1, minY = h, maxY = -1;
  for (let y = 0; y < h; y++) {
    for (let x = 0; x < w; x++) {
      if (d[(y * w + x) * 4 + 3] > 12) {
        if (x < minX) minX = x;
        if (x > maxX) maxX = x;
        if (y < minY) minY = y;
        if (y > maxY) maxY = y;
      }
    }
  }
  const clipped = (minX === 0 || maxX === w - 1 || minY === 0 || maxY === h - 1);
  return { minX, maxX, minY, maxY, spanW: maxX >= minX ? maxX - minX + 1 : 0, spanH: maxY >= minY ? maxY - minY + 1 : 0, clipped };
}

function makeSplitFilter(mode) {
  return (root, parts) => {
    if (mode === 'base') {
      if (parts.turret) parts.turret.visible = false;
    } else if (mode === 'gun') {
      for (const child of root.children) {
        if (child.isMesh) child.visible = false;
      }
      if (parts.turret) {
        parts.turret.position.x = 0;
        parts.turret.position.z = 0;
      }
    }
  };
}

const UNIT_SPECS = [
  // Split tracked tanks (exact shared PPU & 3D origin for pixel-perfect hull+turret alignment!)
  { stem: 'tank_base',       model: 'tank',       cols: 8, rows: 1, cellW: 48 * HD_SCALE, cellH: 48 * HD_SCALE, ppu: TANK_PPU,  yOffset: 0.16, split: 'base' },
  { stem: 'tank_gun',        model: 'tank',       cols: 8, rows: 1, cellW: 48 * HD_SCALE, cellH: 48 * HD_SCALE, ppu: TANK_PPU,  yOffset: 0.16, split: 'gun'  },
  { stem: 'siegetank_base',  model: 'siegeTank',  cols: 8, rows: 1, cellW: 48 * HD_SCALE, cellH: 48 * HD_SCALE, ppu: SIEGE_PPU, yOffset: 0.21, split: 'base' },
  { stem: 'siegetank_gun',   model: 'siegeTank',  cols: 8, rows: 1, cellW: 48 * HD_SCALE, cellH: 48 * HD_SCALE, ppu: SIEGE_PPU, yOffset: 0.21, split: 'gun'  },
  { stem: 'devastator_base', model: 'devastator', cols: 8, rows: 1, cellW: 60 * HD_SCALE, cellH: 60 * HD_SCALE, ppu: DEV_PPU,   yOffset: 0.22, split: 'base' },
  { stem: 'devastator_gun',  model: 'devastator', cols: 8, rows: 1, cellW: 60 * HD_SCALE, cellH: 60 * HD_SCALE, ppu: DEV_PPU,   yOffset: 0.22, split: 'gun'  },
  { stem: 'launcher_gun',    model: 'launcher',   cols: 8, rows: 1, cellW: 54 * HD_SCALE, cellH: 54 * HD_SCALE, ppu: TANK_PPU,  yOffset: 0.16, split: 'gun'  },
  { stem: 'sonictank_gun',   model: 'sonicTank',  cols: 8, rows: 1, cellW: 54 * HD_SCALE, cellH: 54 * HD_SCALE, ppu: TANK_PPU,  yOffset: 0.16, split: 'gun'  },
  { stem: 'deviator_gun',    model: 'deviator',   cols: 8, rows: 1, cellW: 54 * HD_SCALE, cellH: 54 * HD_SCALE, ppu: TANK_PPU,  yOffset: 0.16, split: 'gun'  },

  // Light wheeled recon vehicles (compact & nimble — clearly smaller than Combat Tank!)
  { stem: 'quad',  model: 'quad',  cols: 8, rows: 1, cellW: 48 * HD_SCALE, cellH: 48 * HD_SCALE, ppu: 39 * HD_SCALE, yOffset: 0.15 },
  { stem: 'trike', model: 'trike', cols: 8, rows: 1, cellW: 48 * HD_SCALE, cellH: 48 * HD_SCALE, ppu: 36 * HD_SCALE, yOffset: 0.13 },

  // Heavy support vehicles
  { stem: 'harvester', model: 'harvester', cols: 8, rows: 1, cellW: 66 * HD_SCALE, cellH: 66 * HD_SCALE, ppu: 47 * HD_SCALE, yOffset: 0.18 },
  { stem: 'mcv',       model: 'mcv',       cols: 8, rows: 1, cellW: 66 * HD_SCALE, cellH: 66 * HD_SCALE, ppu: 52 * HD_SCALE, yOffset: 0.20 },

  // Air units
  {
    stem: 'carryall', model: 'carryall', cols: 8, rows: 2, cellW: 72 * HD_SCALE, cellH: 72 * HD_SCALE, ppu: 49 * HD_SCALE, yOffset: 0.14,
    onRow: (row, root, parts, extraGroup) => {
      extraGroup.clear();
      if (row === 1) {
        // Active cargo lift: extended twin magnetic grapple clamps framing an OPEN central underside bay
        // (so Carryall::blitToScreen can draw the carried Harvester/Tank slung right underneath!)
        // plus blazing orange-amber VTOL thruster exhaust jets!
        const armMat  = getNeutralMaterial('metal');
        const glowMat = getNeutralMaterial('glowCyan', { emissiveScale: 1.7 });
        for (const s of [-1, 1]) {
          for (const cx of [-0.14, 0.10]) {
            const strut = new THREE.Mesh(new THREE.BoxGeometry(0.052, 0.085, 0.036), armMat);
            strut.position.set(cx, 0.005, s * 0.245);
            strut.userData.isHouseMask = false;
            strut.userData.baseMat = armMat;
            extraGroup.add(strut);

            const lock = new THREE.Mesh(new THREE.BoxGeometry(0.048, 0.022, 0.054), glowMat);
            lock.position.set(cx, -0.032, s * 0.222);
            lock.userData.isHouseMask = false;
            lock.userData.baseMat = glowMat;
            extraGroup.add(lock);
          }
        }

        const flameOuterMat = new THREE.MeshBasicMaterial({ color: 0xff6e18, transparent: true, opacity: 0.90, toneMapped: false });
        const flameCoreMat  = new THREE.MeshBasicMaterial({ color: 0xfff3a8, toneMapped: false });
        for (const [fx, fz, fr, fl] of [[-0.57, -0.36, 0.054, 0.18], [-0.57, 0.36, 0.054, 0.18], [-0.45, -0.12, 0.044, 0.15], [-0.45, 0.12, 0.044, 0.15]]) {
          const flare = new THREE.Mesh(new THREE.ConeGeometry(fr, fl, 12), flameOuterMat);
          flare.rotation.z = Math.PI / 2;
          flare.position.set(fx, 0.155, fz);
          flare.userData.isHouseMask = false;
          flare.userData.baseMat = flameOuterMat;
          extraGroup.add(flare);

          const core = new THREE.Mesh(new THREE.ConeGeometry(fr * 0.56, fl * 0.65, 10), flameCoreMat);
          core.rotation.z = Math.PI / 2;
          core.position.set(fx + fl * 0.20, 0.155, fz);
          core.userData.isHouseMask = false;
          core.userData.baseMat = flameCoreMat;
          extraGroup.add(core);
        }
      }
    },
  },
  { stem: 'frigate', model: 'frigate', cols: 8, rows: 1, cellW: 72 * HD_SCALE, cellH: 72 * HD_SCALE, ppu: 36 * HD_SCALE, yOffset: 0.18 },
  {
    stem: 'ornithopter', model: 'ornithopter', cols: 8, rows: 3, cellW: 48 * HD_SCALE, cellH: 48 * HD_SCALE, ppu: 30 * HD_SCALE, yOffset: 0.11,
    onRow: (row, root, parts) => {
      const flapAngles = [0.58, 0.0, -0.52];
      const f = flapAngles[row] || 0;
      if (parts.wingL) parts.wingL.rotation.x = f;
      if (parts.wingR) parts.wingR.rotation.x = -f;
    },
  },
];

async function renderUnits() {
  const { scene } = createBaseScene();
  for (const spec of UNIT_SPECS) {
    setStatus('Unit: ' + spec.stem);
    const baseSheet = document.createElement('canvas');
    baseSheet.width = spec.cols * spec.cellW;
    baseSheet.height = spec.rows * spec.cellH;
    const bctx = baseSheet.getContext('2d', { willReadFrequently: true });

    const maskSheet = document.createElement('canvas');
    maskSheet.width = baseSheet.width;
    maskSheet.height = baseSheet.height;
    const mctx = maskSheet.getContext('2d', { willReadFrequently: true });

    const holder = new THREE.Group();
    const inst = instantiateModel('auth', spec.model, {});
    const extraGroup = new THREE.Group();
    inst.root.add(extraGroup);
    if (spec.split) makeSplitFilter(spec.split)(inst.root, inst.parts);
    holder.add(inst.root);
    scene.add(holder);

    const halfW = (spec.cellW / 2) / spec.ppu;
    const halfH = (spec.cellH / 2) / spec.ppu;
    const cam = makeOrthoCamera(halfW, halfH, 58, 0, spec.yOffset ?? 0.15, 0);

    let maxSpanW = 0, maxSpanH = 0, anyClip = false;
    for (let row = 0; row < spec.rows; row++) {
      if (spec.onRow) spec.onRow(row, inst.root, inst.parts, extraGroup);
      for (let col = 0; col < spec.cols; col++) {
        // 0=RIGHT(+X), 1=RU, 2=UP(-Z), 3=LU, 4=LEFT(-X), 5=LD, 6=DOWN(+Z), 7=RD
        holder.rotation.y = col * (Math.PI / 4);
        const { baseCanvas, maskCanvas } = renderCellPair(scene, cam, spec.cellW, spec.cellH, holder, true);
        const bnd = measureCellBounds(baseCanvas);
        if (bnd.spanW > maxSpanW) maxSpanW = bnd.spanW;
        if (bnd.spanH > maxSpanH) maxSpanH = bnd.spanH;
        if (bnd.clipped) {
          anyClip = true;
          clipWarnings.push(spec.stem + '[r=' + row + ',c=' + col + '] bounds=' + bnd.minX + '..' + bnd.maxX + ',' + bnd.minY + '..' + bnd.maxY + ' / ' + spec.cellW + 'x' + spec.cellH);
        }
        bctx.drawImage(baseCanvas, col * spec.cellW, row * spec.cellH);
        mctx.drawImage(maskCanvas, col * spec.cellW, row * spec.cellH);
      }
    }
    console.log('[RENDER] Bounds ' + spec.stem + ': maxSpan=' + maxSpanW + 'x' + maxSpanH + ' in ' + spec.cellW + 'x' + spec.cellH + (anyClip ? ' [CLIPPED!]' : ' [OK]'));

    scene.remove(holder);
    await saveSheetPair(spec.stem, baseSheet, maskSheet);
  }
}

// ---------------------------------------------------------------------------
// 2. RENDER ARTICULATED INFANTRY (4x3 single 90x90 + 4x4 3-man squads 126x126)
//    40° tactical 3/4 isometric camera (C&C Remastered / Dune 2000 feel!)
//    ZERO whole-body sliding jitter — true articulated leg/knee/arm walk cycle!
// ---------------------------------------------------------------------------
const INFANTRY_SPECS = [
  { stem: 'soldier',  model: 'soldier',  cols: 4, rows: 3, cellW: 30 * HD_SCALE, cellH: 30 * HD_SCALE, ppu: 71 * HD_SCALE, squad: false },
  { stem: 'trooper',  model: 'trooper',  cols: 4, rows: 3, cellW: 30 * HD_SCALE, cellH: 30 * HD_SCALE, ppu: 67 * HD_SCALE, squad: false },
  { stem: 'saboteur', model: 'saboteur', cols: 4, rows: 3, cellW: 30 * HD_SCALE, cellH: 30 * HD_SCALE, ppu: 74 * HD_SCALE, squad: false },
  { stem: 'infantry', model: 'soldier',  cols: 4, rows: 4, cellW: 42 * HD_SCALE, cellH: 42 * HD_SCALE, ppu: 60 * HD_SCALE, squad: true  },
  { stem: 'troopers', model: 'trooper',  cols: 4, rows: 4, cellW: 42 * HD_SCALE, cellH: 42 * HD_SCALE, ppu: 57 * HD_SCALE, squad: true  },
];

// Pose tables matching InfantryBase.cpp:260 walk animation!
// 3-row single soldiers play 0 -> 1 -> 2 -> 1 -> 0 (ping-pong) and stop on Row 0:
//   Row 0 = Left leg forward (+36°), right leg back (-32°) — great walking stride AND heroic stopped combat stance!
//   Row 1 = Neutral passing mid-stride (legs vertical/together, tiny +0.008 vertical lift)
//   Row 2 = Right leg forward (+36°), left leg back (-32°)
const SINGLE_WALK_POSES = [
  // Row 0: Left leg forward stride
  { hipL: +0.63, shinL: -0.14, hipR: -0.56, shinR: -0.28, armL: -0.44, armR: +0.20, torsoY: +0.10, bob: 0.000 },
  // Row 1: Neutral passing mid-stride
  { hipL: +0.04, shinL: -0.06, hipR: -0.04, shinR: -0.08, armL:  0.00, armR:  0.00, torsoY:  0.00, bob: 0.008 },
  // Row 2: Right leg forward stride
  { hipL: -0.56, shinL: -0.28, hipR: +0.63, shinR: -0.14, armL: +0.44, armR: -0.20, torsoY: -0.10, bob: 0.000 },
];

// 4-row 3-man squads play 0 -> 1 -> 2 -> 3 -> 0 (staggered per soldier as (row + idx) % 4):
const SQUAD_WALK_POSES = [
  // Phase 0: Left leg forward stride
  { hipL: +0.63, shinL: -0.14, hipR: -0.56, shinR: -0.28, armL: -0.44, armR: +0.20, torsoY: +0.10, bob: 0.000 },
  // Phase 1: Passing (left planted, right knee lifted forward slightly)
  { hipL: -0.05, shinL: -0.04, hipR: +0.34, shinR: -0.66, armL: +0.08, armR: -0.06, torsoY:  0.00, bob: 0.008 },
  // Phase 2: Right leg forward stride
  { hipL: -0.56, shinL: -0.28, hipR: +0.63, shinR: -0.14, armL: +0.44, armR: -0.20, torsoY: -0.10, bob: 0.000 },
  // Phase 3: Passing (right planted, left knee lifted forward slightly)
  { hipL: +0.34, shinL: -0.66, hipR: -0.05, shinR: -0.04, armL: -0.08, armR: +0.06, torsoY:  0.00, bob: 0.008 },
];

function applyInfantryPose(parts, pose, isSaboteur) {
  if (parts.hipL)  parts.hipL.rotation.z  = pose.hipL  * (isSaboteur ? 1.06 : 1.0);
  if (parts.shinL) parts.shinL.rotation.z = pose.shinL;
  if (parts.hipR)  parts.hipR.rotation.z  = pose.hipR  * (isSaboteur ? 1.06 : 1.0);
  if (parts.shinR) parts.shinR.rotation.z = pose.shinR;
  if (parts.armL)  parts.armL.rotation.z  = pose.armL;
  if (parts.armR)  parts.armR.rotation.z  = pose.armR;
  if (parts.torso) {
    parts.torso.rotation.y = pose.torsoY;
    // Saboteur leans slightly into an agile stealth stalk; soldiers march upright!
    parts.torso.rotation.z = isSaboteur ? -0.14 : -0.03;
  }
}

async function renderInfantry() {
  const { scene } = createBaseScene();
  for (const spec of INFANTRY_SPECS) {
    setStatus('Infantry: ' + spec.stem);
    const baseSheet = document.createElement('canvas');
    baseSheet.width = spec.cols * spec.cellW;
    baseSheet.height = spec.rows * spec.cellH;
    const bctx = baseSheet.getContext('2d', { willReadFrequently: true });

    const maskSheet = document.createElement('canvas');
    maskSheet.width = baseSheet.width;
    maskSheet.height = baseSheet.height;
    const mctx = maskSheet.getContext('2d', { willReadFrequently: true });

    const holder = new THREE.Group();
    const figures = [];
    // Clean 3-man tactical triangle formation with generous spacing & zero clipping
    const offsets = spec.squad ? [[-0.13, -0.11], [0.13, -0.10], [-0.01, 0.12]] : [[0, 0]];

    for (const [ox, oz] of offsets) {
      const sub = new THREE.Group();
      const inst = instantiateModel('artInf', spec.model, { style: 'atreides' });
      sub.add(inst.root);
      sub.position.set(ox, 0, oz);
      holder.add(sub);
      figures.push({ sub, parts: inst.parts, ox, oz });
    }
    scene.add(holder);

    const halfW = (spec.cellW / 2) / spec.ppu;
    const halfH = (spec.cellH / 2) / spec.ppu;
    // 40° tactical 3/4 isometric camera so human silhouette, torso, helmet, weapon & striding legs read clearly!
    const cam = makeOrthoCamera(halfW, halfH, 40, 0, 0.14, 0);
    // Col 0=RIGHT(+X), Col 1=UP(-Z), Col 2=LEFT(-X), Col 3=DOWN(+Z) matching InfantryBase.cpp!
    const dirAngles = [0, Math.PI / 2, Math.PI, (3 * Math.PI) / 2];

    let maxSpanW = 0, maxSpanH = 0, anyClip = false;
    for (let row = 0; row < spec.rows; row++) {
      for (let col = 0; col < spec.cols; col++) {
        const theta = dirAngles[col];
        figures.forEach(({ sub, parts, ox, oz }, idx) => {
          const pose = spec.squad
            ? SQUAD_WALK_POSES[(row + idx) % 4]
            : SINGLE_WALK_POSES[row % 3];
          applyInfantryPose(parts, pose, spec.model === 'saboteur');
          // ZERO whole-body forward/backward sliding jitter! Root stays cleanly anchored at (ox, bob, oz)!
          sub.position.set(ox, pose.bob, oz);
          sub.rotation.set(0, theta, 0);
        });
        const { baseCanvas, maskCanvas } = renderCellPair(scene, cam, spec.cellW, spec.cellH, holder, true, { sharpen: 0.36, cleanAlpha: true });
        const bnd = measureCellBounds(baseCanvas);
        if (bnd.spanW > maxSpanW) maxSpanW = bnd.spanW;
        if (bnd.spanH > maxSpanH) maxSpanH = bnd.spanH;
        if (bnd.clipped) {
          anyClip = true;
          clipWarnings.push(spec.stem + '[r=' + row + ',c=' + col + '] bounds=' + bnd.minX + '..' + bnd.maxX + ',' + bnd.minY + '..' + bnd.maxY + ' / ' + spec.cellW + 'x' + spec.cellH);
        }
        bctx.drawImage(baseCanvas, col * spec.cellW, row * spec.cellH);
        mctx.drawImage(maskCanvas, col * spec.cellW, row * spec.cellH);
      }
    }
    console.log('[RENDER] Bounds ' + spec.stem + ': maxSpan=' + maxSpanW + 'x' + maxSpanH + ' in ' + spec.cellW + 'x' + spec.cellH + (anyClip ? ' [CLIPPED!]' : ' [OK]'));

    scene.remove(holder);
    await saveSheetPair(spec.stem, baseSheet, maskSheet);
  }
}

// ---------------------------------------------------------------------------
// 3. RENDER SANDWORM (1x9 vertical strip, 216x1944)
// ---------------------------------------------------------------------------
async function renderSandworm() {
  setStatus('Unit: sandworm');
  const { scene } = createBaseScene();
  const cellW = 72 * HD_SCALE, cellH = 72 * HD_SCALE, rows = 9;
  const sheet = document.createElement('canvas');
  sheet.width = cellW;
  sheet.height = rows * cellH;
  const ctx = sheet.getContext('2d', { willReadFrequently: true });

  const openness = [0.08, 0.34, 0.62, 0.86, 1.0, 0.86, 0.62, 0.34, 0.08];
  const cam = makeOrthoCamera(0.76, 0.76, 62, 0, 0.16, 0);

  for (let r = 0; r < rows; r++) {
    const k = openness[r];
    const holder = new THREE.Group();
    const sandSet = getHDTexSet('concrete');
    const sandMat = new THREE.MeshStandardMaterial({
      color: 0xc99c62, emissive: 0x3b2610, emissiveIntensity: 0.14,
      map: sandSet.map, normalMap: sandSet.normalMap, normalScale: new THREE.Vector2(1.4, 1.4),
      roughnessMap: sandSet.roughnessMap, roughness: 0.94, metalness: 0.0,
    });
    const ringRadius = 0.26 + k * 0.27;
    const sandRing = new THREE.Mesh(new THREE.TorusGeometry(ringRadius, 0.095 + k * 0.04, 12, 28), sandMat);
    sandRing.rotation.x = Math.PI / 2;
    sandRing.position.y = 0.04;
    sandRing.scale.set(1, 1, 0.52);
    sandRing.userData.baseMat = sandMat;
    holder.add(sandRing);

    for (let i = 0; i < 12; i++) {
      const a = (i / 12) * Math.PI * 2 + r * 0.45;
      const rad = ringRadius + 0.07 + (i % 3) * 0.04;
      const lump = new THREE.Mesh(new THREE.DodecahedronGeometry(0.055 + (i % 2) * 0.025, 0), sandMat);
      lump.position.set(Math.cos(a) * rad, 0.06, Math.sin(a) * rad);
      lump.scale.set(1.2, 0.5, 1.0);
      lump.userData.baseMat = sandMat;
      holder.add(lump);
    }

    if (k > 0.15) {
      const inst = instantiateModel('inf', 'sandworm', { style: 'atreides' });
      inst.root.rotation.z = Math.PI / 2;
      inst.root.rotation.y = r * 0.18;
      const s = 0.42 + k * 0.52;
      inst.root.scale.set(s, s, s);
      inst.root.position.y = -0.18 + k * 0.36;
      if (inst.parts.mouth) {
        const ms = 0.55 + k * 0.50;
        inst.parts.mouth.scale.set(1, ms, ms);
      }
      holder.add(inst.root);
    }

    scene.add(holder);
    const { baseCanvas } = renderCellPair(scene, cam, cellW, cellH, holder, false, { sharpen: 0.30, cleanAlpha: true });
    ctx.drawImage(baseCanvas, 0, r * cellH);
    scene.remove(holder);
  }
  await saveSheetPair('sandworm', sheet, null);
}

// ---------------------------------------------------------------------------
// 4. CRISP VISIBLE 3D FLYING ROCKETS (16x1 = 1440x90 each)
//    Bright sunlit white-silver fuselage, crisp crimson nose cone & tail fins,
//    dark panel band, and bold fiery orange-gold-white exhaust plume!
// ---------------------------------------------------------------------------
function makeRocketMesh(variant) {
  const g = new THREE.Group();
  // Sized to streak boldly across 90x90 cells at all 16 directions with zero clipping!
  const cfg = variant === 'large'
    ? { bodyLen: 0.35, bodyR: 0.068, noseLen: 0.155, flameLen: 0.29, flameR: 0.080, finLen: 0.13, finSpan: 2.8 }
    : variant === 'medium'
      ? { bodyLen: 0.30, bodyR: 0.056, noseLen: 0.13, flameLen: 0.28, flameR: 0.068, finLen: 0.11, finSpan: 2.7 }
      : { bodyLen: 0.24, bodyR: 0.044, noseLen: 0.105, flameLen: 0.22, flameR: 0.054, finLen: 0.09, finSpan: 2.6 };

  const add = (geo, mat, px, py, pz, rz = 0, rx = 0) => {
    const m = new THREE.Mesh(geo, mat);
    m.position.set(px, py, pz);
    m.rotation.set(rx, 0, rz);
    m.userData.baseMat = mat;
    g.add(m);
  };

  const bodyMat  = getNeutralMaterial('rocketWhite');
  const redMat   = getNeutralMaterial('warheadRed');
  const darkMat  = getNeutralMaterial('dark');
  const metalMat = getNeutralMaterial('metal');

  const flameTailMat  = new THREE.MeshBasicMaterial({ color: 0xe63a08, transparent: true, opacity: 0.78, toneMapped: false });
  const flameOuterMat = new THREE.MeshBasicMaterial({ color: 0xff8218, transparent: true, opacity: 0.94, toneMapped: false });
  const flameCoreMat  = new THREE.MeshBasicMaterial({ color: 0xfff8c4, toneMapped: false });

  // Shift rocket slightly forward (+X) so center of mass + exhaust plume sits symmetrically centered in 90x90 cell!
  const xC = 0.105;
  // Bright white-silver cylindrical missile fuselage
  add(new THREE.CylinderGeometry(cfg.bodyR, cfg.bodyR * 0.96, cfg.bodyLen, 14), bodyMat, xC, 0, 0, -Math.PI / 2);
  // Crisp dark charcoal structural mid-body panel band (high contrast on bright desert sand!)
  add(new THREE.CylinderGeometry(cfg.bodyR * 1.04, cfg.bodyR * 1.04, cfg.bodyLen * 0.20, 14), darkMat, xC - cfg.bodyLen * 0.04, 0, 0, -Math.PI / 2);
  // Crimson warhead collar band + sharp crimson ogive nose cone
  add(new THREE.CylinderGeometry(cfg.bodyR * 1.03, cfg.bodyR * 1.03, cfg.bodyLen * 0.14, 14), redMat, xC + cfg.bodyLen * 0.34, 0, 0, -Math.PI / 2);
  add(new THREE.ConeGeometry(cfg.bodyR * 1.02, cfg.noseLen, 14), redMat, xC + cfg.bodyLen / 2 + cfg.noseLen / 2, 0, 0, -Math.PI / 2);
  // Metallic exhaust nozzle collar at tail
  add(new THREE.CylinderGeometry(cfg.bodyR * 0.72, cfg.bodyR * 0.92, 0.045, 12), metalMat, xC - cfg.bodyLen / 2 - 0.018, 0, 0, -Math.PI / 2);

  // 4 crisp crimson-and-dark stabilizer tail fins!
  for (let i = 0; i < 4; i++) {
    const a = (i * Math.PI) / 4;
    add(new THREE.BoxGeometry(cfg.finLen, cfg.bodyR * cfg.finSpan, 0.016), i % 2 === 0 ? redMat : darkMat,
      xC - cfg.bodyLen * 0.34, 0, 0, 0, a);
  }

  // Multi-stage blazing orange-gold-white rocket exhaust plume trailing behind (-X)!
  const nozzleX = xC - cfg.bodyLen / 2 - 0.032;
  add(new THREE.ConeGeometry(cfg.flameR * 0.85, cfg.flameLen * 1.18, 12), flameTailMat, nozzleX - cfg.flameLen * 0.56, 0, 0, Math.PI / 2);
  add(new THREE.ConeGeometry(cfg.flameR, cfg.flameLen * 0.84, 12), flameOuterMat, nozzleX - cfg.flameLen * 0.40, 0, 0, Math.PI / 2);
  add(new THREE.ConeGeometry(cfg.flameR * 0.60, cfg.flameLen * 0.54, 10), flameCoreMat, nozzleX - cfg.flameLen * 0.24, 0, 0, Math.PI / 2);
  add(new THREE.SphereGeometry(cfg.flameR * 0.55, 10, 8), flameCoreMat, nozzleX - 0.015, 0, 0);
  return g;
}

async function renderRockets() {
  const { scene } = createBaseScene();
  const variants = [
    ['bullet_small_rocket', 'small'],
    ['bullet_medium_rocket', 'medium'],
    ['bullet_large_rocket', 'large'],
  ];
  const cellW = 30 * HD_SCALE, cellH = 30 * HD_SCALE, cols = 16;
  // 58° isometric pitch & balanced half-size (0.48) so even large rockets streak boldly with ZERO clipping!
  const cam = makeOrthoCamera(0.48, 0.48, 58, 0, 0, 0);

  for (const [stem, variant] of variants) {
    setStatus('Rocket: ' + stem);
    const sheet = document.createElement('canvas');
    sheet.width = cols * cellW;
    sheet.height = cellH;
    const ctx = sheet.getContext('2d', { willReadFrequently: true });
    const holder = new THREE.Group();
    holder.add(makeRocketMesh(variant));
    scene.add(holder);

    let maxSpanW = 0, maxSpanH = 0, anyClip = false;
    for (let col = 0; col < cols; col++) {
      holder.rotation.y = col * (Math.PI / 8);
      const { baseCanvas } = renderCellPair(scene, cam, cellW, cellH, holder, false, { sharpen: 0.34, cleanAlpha: true });
      const bnd = measureCellBounds(baseCanvas);
      if (bnd.spanW > maxSpanW) maxSpanW = bnd.spanW;
      if (bnd.spanH > maxSpanH) maxSpanH = bnd.spanH;
      if (bnd.clipped) {
        anyClip = true;
        clipWarnings.push(stem + '[c=' + col + '] bounds=' + bnd.minX + '..' + bnd.maxX + ',' + bnd.minY + '..' + bnd.maxY);
      }
      ctx.drawImage(baseCanvas, col * cellW, 0);
    }
    console.log('[RENDER] Bounds ' + stem + ': maxSpan=' + maxSpanW + 'x' + maxSpanH + ' in ' + cellW + 'x' + cellH + (anyClip ? ' [CLIPPED!]' : ' [OK]'));
    scene.remove(holder);
    await saveSheetPair(stem, sheet, null);
  }
}

// ---------------------------------------------------------------------------
// 4b. NEW CRISP HIGH-RES FLYING ARTILLERY SHELLS & AP TRACER BULLETS!
//     bullet_small.png (54x54), bullet_medium.png (72x72), bullet_large.png (90x90)
//     1x1 RGBA pointing EAST (+X) — rotated in Bullet::blitToScreen() along flight vector!
// ---------------------------------------------------------------------------
function makeArtilleryShellMesh(tier) {
  const g = new THREE.Group();
  const cfg = tier === 'large'
    ? { bodyLen: 0.25, bodyR: 0.080, noseLen: 0.145, wakeLen: 0.40, wakeR: 0.078, hasRedBand: true  }
    : tier === 'medium'
      ? { bodyLen: 0.23, bodyR: 0.072, noseLen: 0.135, wakeLen: 0.39, wakeR: 0.068, hasRedBand: false }
      : { bodyLen: 0.21, bodyR: 0.064, noseLen: 0.125, wakeLen: 0.38, wakeR: 0.058, hasRedBand: false };

  const add = (geo, mat, px, py, pz, rz = 0) => {
    const m = new THREE.Mesh(geo, mat);
    m.position.set(px, py, pz);
    m.rotation.z = rz;
    m.userData.baseMat = mat;
    g.add(m);
  };

  const brassMat = getNeutralMaterial('shellBrass');
  const steelMat = getNeutralMaterial('shellSteel');
  const darkMat  = getNeutralMaterial('dark');
  const redMat   = getNeutralMaterial('warheadRed');

  const wakeTailMat  = new THREE.MeshBasicMaterial({ color: 0xe84c0c, transparent: true, opacity: 0.72, toneMapped: false });
  const wakeMidMat   = new THREE.MeshBasicMaterial({ color: 0xffa420, transparent: true, opacity: 0.92, toneMapped: false });
  const wakeCoreMat  = new THREE.MeshBasicMaterial({ color: 0xfff8cc, toneMapped: false });

  // Shell sits on leading (+X) side while hot supersonic tracer wake trails (-X)!
  const xC = 0.14;
  // Gleaming metallic shell casing + dark steel driving band (for crisp contrast over bright desert sand!)
  add(new THREE.CylinderGeometry(cfg.bodyR, cfg.bodyR * 0.94, cfg.bodyLen, 16), tier === 'small' ? brassMat : steelMat, xC, 0, 0, -Math.PI / 2);
  add(new THREE.CylinderGeometry(cfg.bodyR * 1.05, cfg.bodyR * 1.05, cfg.bodyLen * 0.22, 16), darkMat, xC - cfg.bodyLen * 0.18, 0, 0, -Math.PI / 2);
  add(new THREE.CylinderGeometry(cfg.bodyR * 1.04, cfg.bodyR * 1.04, cfg.bodyLen * 0.18, 16), cfg.hasRedBand ? redMat : brassMat, xC + cfg.bodyLen * 0.26, 0, 0, -Math.PI / 2);

  // Streamlined pointed armor-piercing ogive nose cone pointing EAST (+X)!
  const ogive = [
    [cfg.bodyR, 0.0],
    [cfg.bodyR * 0.88, cfg.noseLen * 0.35],
    [cfg.bodyR * 0.60, cfg.noseLen * 0.68],
    [cfg.bodyR * 0.24, cfg.noseLen * 0.90],
    [0.004, cfg.noseLen],
  ].map(([r, y]) => new THREE.Vector2(r, y));
  const noseGeo = new THREE.LatheGeometry(ogive, 16);
  const noseMesh = new THREE.Mesh(noseGeo, tier === 'small' ? brassMat : steelMat);
  noseMesh.position.set(xC + cfg.bodyLen / 2, 0, 0);
  noseMesh.rotation.z = -Math.PI / 2;
  noseMesh.userData.baseMat = noseMesh.material;
  g.add(noseMesh);

  // Tight, razor-sharp directional golden-orange supersonic tracer streak trailing behind (-X)!
  const baseX = xC - cfg.bodyLen / 2;
  add(new THREE.ConeGeometry(cfg.wakeR * 0.82, cfg.wakeLen * 1.15, 14), wakeTailMat, baseX - cfg.wakeLen * 0.54, 0, 0, Math.PI / 2);
  add(new THREE.ConeGeometry(cfg.wakeR * 0.96, cfg.wakeLen * 0.78, 14), wakeMidMat,  baseX - cfg.wakeLen * 0.36, 0, 0, Math.PI / 2);
  add(new THREE.ConeGeometry(cfg.wakeR * 0.58, cfg.wakeLen * 0.48, 12), wakeCoreMat, baseX - cfg.wakeLen * 0.20, 0, 0, Math.PI / 2);
  add(new THREE.SphereGeometry(cfg.wakeR * 0.54, 10, 8), wakeCoreMat, baseX - 0.01, 0, 0);

  return g;
}

async function renderShells() {
  const { scene } = createBaseScene();
  const specs = [
    { stem: 'bullet_small',  tier: 'small',  size: 54 },
    { stem: 'bullet_medium', tier: 'medium', size: 72 },
    { stem: 'bullet_large',  tier: 'large',  size: 90 },
  ];
  // Side-overhead 25° viewing pitch so the rotated 2D sprite shows crisp cylindrical 3D specular highlight + ogive point!
  const cam = makeOrthoCamera(0.46, 0.46, 25, 0, 0, 0);

  for (const s of specs) {
    setStatus('Shell: ' + s.stem);
    const holder = new THREE.Group();
    holder.add(makeArtilleryShellMesh(s.tier));
    scene.add(holder);

    const { baseCanvas } = renderCellPair(scene, cam, s.size, s.size, holder, false, { sharpen: 0.36, cleanAlpha: true });
    // Add a subtle crisp 1px dark contrast halo around the metallic shell head so it pops even over sunlit sand!
    const bnd = measureCellBounds(baseCanvas);
    console.log('[RENDER] Bounds ' + s.stem + ': span=' + bnd.spanW + 'x' + bnd.spanH + ' in ' + s.size + 'x' + s.size + (bnd.clipped ? ' [CLIPPED!]' : ' [OK]'));
    if (bnd.clipped) clipWarnings.push(s.stem + ' bounds=' + bnd.minX + '..' + bnd.maxX + ',' + bnd.minY + '..' + bnd.maxY);

    scene.remove(holder);
    await saveSheetPair(s.stem, baseCanvas, null);
  }
}

// ---------------------------------------------------------------------------
// 5. VISCERAL, VARIED FIERY MILITARY EXPLOSIONS, SPICE BLOOM, GAS & SMOKE!
//    Per-pixel domain-warped 4-octave fBM turbulence + multi-lobe asymmetric
//    fire plumes + blackbody fire-to-carbon-soot shading + jagged directional
//    blast spikes + flying incandescent shrapnel & sparks (ZERO bland circles!)
// ---------------------------------------------------------------------------
const PERM = new Uint8Array(512);
const VALS = new Float32Array(256);
{
  const r = hdRng(918273);
  const p = new Uint8Array(256);
  for (let i = 0; i < 256; i++) { p[i] = i; VALS[i] = r(); }
  for (let i = 255; i > 0; i--) {
    const j = Math.floor(r() * (i + 1));
    const tmp = p[i]; p[i] = p[j]; p[j] = tmp;
  }
  for (let i = 0; i < 512; i++) PERM[i] = p[i & 255];
}

function vNoise(x, y) {
  const xi = Math.floor(x), yi = Math.floor(y);
  const xf = x - xi, yf = y - yi;
  const u = xf * xf * (3 - 2 * xf);
  const v = yf * yf * (3 - 2 * yf);
  const X = xi & 255, Y = yi & 255;
  const aa = VALS[PERM[PERM[X] + Y]];
  const ba = VALS[PERM[PERM[(X + 1) & 255] + Y]];
  const ab = VALS[PERM[PERM[X] + ((Y + 1) & 255)]];
  const bb = VALS[PERM[PERM[(X + 1) & 255] + ((Y + 1) & 255)]];
  return (aa + (ba - aa) * u) + ((ab + (bb - ab) * u) - (aa + (ba - aa) * u)) * v;
}

function fbm4(x, y) {
  let v = 0, amp = 0.52, freq = 1;
  for (let o = 0; o < 4; o++) {
    v += vNoise(x * freq, y * freq) * amp;
    // Slight rotation per octave eliminates grid alignment!
    const nx = x * 0.80 - y * 0.60 + 13.7;
    const ny = x * 0.60 + y * 0.80 + 7.3;
    x = nx; y = ny;
    freq *= 2.06;
    amp *= 0.48;
  }
  return v; // ~[0..1]
}

function ridged4(x, y) {
  let v = 0, amp = 0.54, freq = 1;
  for (let o = 0; o < 4; o++) {
    const n = 1.0 - Math.abs(vNoise(x * freq, y * freq) * 2.0 - 1.0);
    v += n * n * amp;
    const nx = x * 0.80 - y * 0.60 + 5.1;
    const ny = x * 0.60 + y * 0.80 + 11.9;
    x = nx; y = ny;
    freq *= 2.08;
    amp *= 0.48;
  }
  return v;
}

function clamp01(v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
function smoothstep(e0, e1, x) {
  const t = clamp01((x - e0) / (e1 - e0));
  return t * t * (3 - 2 * t);
}

// Blackbody fire ramp (temp in 0..1 -> rich cinematic RGB)
function fireColor(temp, warmShift = 0) {
  const t = clamp01(temp);
  let r, g, b;
  if (t > 0.80) {
    // Blinding incandescent white-gold core
    const k = (t - 0.80) / 0.20;
    r = 255;
    g = 228 + 27 * k;
    b = 128 + 122 * k;
  } else if (t > 0.54) {
    // Blazing bright yellow-orange fireball
    const k = (t - 0.54) / 0.26;
    r = 255;
    g = 128 + 100 * k;
    b = 18 + 110 * k * k;
  } else if (t > 0.28) {
    // Fierce orange to deep crimson-red flames
    const k = (t - 0.28) / 0.26;
    r = 188 + 67 * k;
    g = 28 + 100 * k;
    b = 6 + 12 * k;
  } else {
    // Deep smoldering ember crimson fading into hot dark soot
    const k = t / 0.28;
    r = 55 + 133 * k;
    g = 16 + 12 * k;
    b = 12 - 6 * k;
  }
  // Optional color-temperature shift for variation between explosion variants!
  if (warmShift > 0) {
    g = Math.min(255, g + warmShift * 26 * t);
    b = Math.min(255, b + warmShift * 18 * t * t);
  } else if (warmShift < 0) {
    g = Math.max(0, g + warmShift * 28 * (1 - t * 0.4));
    b = Math.max(0, b + warmShift * 12);
  }
  return [r, g, b];
}

function renderFireExplosionFrame(size, frameIdx, numFrames, cfg) {
  const c = document.createElement('canvas');
  c.width = c.height = size;
  const ctx = c.getContext('2d', { willReadFrequently: true });
  const img = ctx.createImageData(size, size);
  const d = img.data;

  const t = frameIdx / (numFrames - 1); // 0, 0.25, 0.5, 0.75, 1.0
  const rng = hdRng(cfg.seed);
  const ox = (rng() - 0.5) * 40;
  const oy = (rng() - 0.5) * 40;

  // Generate BIG, BOLD, ASYMMETRIC multi-plume blast lobes filling 75%-88% of frame width!
  // Zero circular/round silhouette — directional blowout jets + uneven secondary plumes!
  const lobes = [];
  const baseAngle = cfg.jetAngle ?? (rng() * Math.PI * 2);

  // Off-center churning central anchor core (keeps mid-frames cohesive, never a donut!)
  const cAng = baseAngle + 0.6;
  const growth = Math.sin(Math.min(1, t * 0.88 + 0.16) * Math.PI * 0.76);
  lobes.push({
    cx: Math.cos(cAng) * (0.04 + t * 0.08),
    cy: Math.sin(cAng) * (0.04 + t * 0.08) - t * 0.04,
    r: 0.30 + growth * 0.26,
    hotness: 1.16,
  });

  // 2-3 dramatic directional blowout jets shooting further out asymmetrically!
  const jetCount = cfg.jetCount || 2;
  for (let j = 0; j < jetCount; j++) {
    const jAng = baseAngle + j * (Math.PI * 0.82) + (rng() - 0.5) * 0.45;
    const reach = (0.34 + rng() * 0.18) * (0.35 + Math.pow(t, 0.65) * 0.82);
    lobes.push({
      cx: Math.cos(jAng) * reach,
      cy: Math.sin(jAng) * reach - t * 0.06,
      r: (0.24 + rng() * 0.12) * (0.72 + growth * 0.48),
      hotness: 1.18 + rng() * 0.18,
    });
  }

  for (let i = 0; i < cfg.lobeCount; i++) {
    const ang = baseAngle + (i / cfg.lobeCount) * Math.PI * 2 + (rng() - 0.5) * 0.78;
    const speed = (0.38 + rng() * 0.46) * cfg.asymmetry;
    const rad0 = 0.20 + rng() * 0.14;
    const rad1 = 0.34 + rng() * 0.18;
    const hotness = 0.85 + rng() * 0.42;
    const rise = 0.04 + rng() * 0.09;
    lobes.push({
      cx: Math.cos(ang) * speed * (0.16 + Math.pow(t, 0.72) * 0.54),
      cy: Math.sin(ang) * speed * (0.16 + Math.pow(t, 0.72) * 0.54) - t * rise,
      r: rad0 + (rad1 - rad0) * growth,
      hotness,
    });
  }
  if (cfg.secondaryBurst) {
    const sAng = baseAngle + 2.15;
    lobes.push({
      cx: Math.cos(sAng) * (0.18 + t * 0.32),
      cy: Math.sin(sAng) * (0.18 + t * 0.32) - t * 0.08,
      r: 0.30 + growth * 0.18,
      hotness: 1.24,
    });
  }

  // Sharp irregular directional flame tongues using unit vectors (zero atan2 wraparound!)
  const spikes = [];
  for (let i = 0; i < cfg.spikeCount; i++) {
    const ang = baseAngle + (i / cfg.spikeCount) * Math.PI * 2 + (rng() - 0.5) * 0.52;
    const isMajor = (i % 3 === 0);
    spikes.push({
      dx: Math.cos(ang),
      dy: Math.sin(ang),
      len: (isMajor ? 0.62 : 0.44) + rng() * 0.34,
      cosW: Math.cos((isMajor ? 0.14 : 0.10) + rng() * 0.14),
    });
  }

  const half = size * 0.5;
  const invHalf = 1 / half;
  const nScale = cfg.noiseScale;
  const evolve = frameIdx * 0.64;

  for (let py = 0; py < size; py++) {
    const ny = (py - half + 0.5) * invHalf; // -1..+1
    for (let px = 0; px < size; px++) {
      const nx = (px - half + 0.5) * invHalf; // -1..+1
      const dist = Math.hypot(nx, ny);
      if (dist >= 0.985) continue;

      // Push fade out to 0.85..0.98 so fiery plumes boldly fill 78%-88% of frame with zero hard edge!
      const edgeFade = 1.0 - smoothstep(0.84, 0.98, dist);

      // Strong domain-warped turbulent coordinates for jagged curling flame tongues!
      const wx = fbm4(nx * nScale + ox + evolve * 0.4, ny * nScale + oy - evolve * 0.5) - 0.5;
      const wy = fbm4(nx * nScale + ox + 17.3 - evolve * 0.3, ny * nScale + oy + 23.1 + evolve * 0.4) - 0.5;
      const warpAmt = 0.32 + t * 0.24;
      const qx = nx + wx * warpAmt;
      const qy = ny + wy * warpAmt;

      const turb = fbm4(qx * (nScale * 1.45) + ox + 3.1, qy * (nScale * 1.45) + oy + evolve);
      const ridge = ridged4(qx * (nScale * 1.90) + ox - 9.2, qy * (nScale * 1.90) + oy - evolve * 0.7);
      const fine = vNoise(qx * nScale * 4.5 + ox, qy * nScale * 4.5 + oy);

      // Accumulate multi-lobe volumetric fire & dark smoke density
      let fireField = 0;
      let smokeField = 0;
      for (let i = 0; i < lobes.length; i++) {
        const L = lobes[i];
        const ld = Math.hypot(qx - L.cx, qy - L.cy) / L.r;
        const fall = Math.max(0, 1.0 - ld * ld);
        if (fall > 0) {
          fireField = Math.max(fireField, fall * L.hotness);
          smokeField += fall * 0.62;
        }
      }

      // Dramatic jagged flame tongues & blowout spikes on frames 0, 1, and 2!
      let spikeVal = 0;
      if (t <= 0.62 && dist > 0.02) {
        const ux = nx / dist, uy = ny / dist;
        const spikeLife = 1.0 - t / 0.66;
        for (let i = 0; i < spikes.length; i++) {
          const sp = spikes[i];
          const dot = ux * sp.dx + uy * sp.dy;
          if (dot > sp.cosW) {
            const angFall = Math.pow((dot - sp.cosW) / (1.0 - sp.cosW), 1.45);
            const reach = sp.len * (0.76 + t * 0.46) * (0.74 + turb * 0.52);
            const rFall = Math.max(0, 1.0 - dist / reach);
            spikeVal = Math.max(spikeVal, angFall * rFall * spikeLife * 1.15);
          }
        }
      }

      // Jagged incandescent blast core (warped by qx/qy so it's NEVER a smooth circle!)
      const coreDist = Math.hypot(qx, qy);
      const coreFall = Math.max(0, 1.0 - coreDist / (0.36 + t * 0.18));
      const coreBoost = (t < 0.45) ? coreFall * coreFall * (1.0 - t / 0.45) * 0.92 : 0;

      // Raw turbulent fire & billowing dark smoke signals
      const fireDecay = (t === 0) ? 1.12 : (t === 0.25) ? 1.08 : (t === 0.5) ? 0.92 : (t === 0.75) ? 0.54 : 0.22;
      const rawFire = (fireField * 0.84 + spikeVal * 0.96 + coreBoost) * fireDecay
        + (ridge - 0.44) * 0.54 * fireDecay
        + (turb - 0.48) * 0.34;

      const smokePresence = (t === 0) ? 0.34 : (t === 0.25) ? 0.80 : (t === 0.5) ? 1.06 : (t === 0.75) ? 1.14 : 0.90;
      const rawSmoke = (Math.min(1.65, smokeField) * 0.82 + (turb - 0.32) * 0.76 + (fine - 0.5) * 0.20)
        * smokePresence * cfg.smokeWeight;

      const fireAlpha = smoothstep(0.20, 0.54, rawFire) * edgeFade;
      const smokeAlpha = smoothstep(0.22 + t * 0.08, 0.66, rawSmoke) * edgeFade * (t === 1.0 ? 0.68 : 0.96);

      const totalAlpha = Math.max(fireAlpha, smokeAlpha);
      if (totalAlpha <= 0.015) continue;

      // Rich billowing black-brown carbon smoke wrapping bright fiery cores!
      const lightDir = clamp01(0.52 - (nx * 0.45 + ny * 0.45) + (turb - 0.5) * 0.58);
      const sootBase = 20 + lightDir * 52 + (fine - 0.5) * 18;
      const emberGlow = clamp01((1.0 - dist * 1.05) * (1.0 - t * 0.62) * (0.48 + ridge * 0.78));
      let sr = sootBase * 1.06 + emberGlow * 165;
      let sg = sootBase * 0.88 + emberGlow * 54;
      let sb = sootBase * 0.78 + emberGlow * 12;

      // Blackbody fire temperature: scorching white-gold heart -> fierce orange/crimson fire plumes!
      const fireTemp = clamp01((rawFire - 0.22) * 0.80 + coreBoost * 0.36 + (ridge - 0.34) * 0.30 - t * 0.24);
      const [fr, fg, fb] = fireColor(fireTemp, cfg.warmShift);

      let outR, outG, outB, outA;
      if (t === 0) {
        // Frame 0: jagged high-explosive fiery star-burst with dark carbon curls framing the tongues
        const sootEdge = smoothstep(0.36, 0.82, rawSmoke) * (1.0 - fireAlpha * 0.75) * 0.45;
        const fMix = clamp01(fireAlpha * (1.10 - sootEdge));
        outR = sr * (1 - fMix) + fr * fMix;
        outG = sg * (1 - fMix) + fg * fMix;
        outB = sb * (1 - fMix) + fb * fMix;
        outA = Math.min(1, fireAlpha + smokeAlpha * (1 - fireAlpha) * 0.88);
      } else {
        // Frames 1..4: thick billowing dark smoke pockets carve dramatic high-contrast folds around roaring fire!
        const sootOcc = smoothstep(0.36, 0.80, rawSmoke) * (0.32 + t * 0.56);
        const fMix = clamp01(fireAlpha * (1.0 - sootOcc * 0.76));
        outR = sr * (1 - fMix) + fr * fMix;
        outG = sg * (1 - fMix) + fg * fMix;
        outB = sb * (1 - fMix) + fb * fMix;
        outA = Math.min(1, smokeAlpha + fireAlpha * (1 - smokeAlpha));
      }

      const idx = (py * size + px) * 4;
      d[idx]     = Math.max(0, Math.min(255, Math.round(outR)));
      d[idx + 1] = Math.max(0, Math.min(255, Math.round(outG)));
      d[idx + 2] = Math.max(0, Math.min(255, Math.round(outB)));
      d[idx + 3] = Math.max(0, Math.min(255, Math.round(outA * 255)));
    }
  }
  ctx.putImageData(img, 0, 0);

  // Crisp flying dark debris chunks + incandescent sparks & shrapnel streaks shooting OUTWARD!
  const sRng = hdRng(cfg.seed + 7001);
  const cx = half, cy = half, R = half;
  const sparkCount = Math.round(cfg.sparkCount * (size / 180));
  for (let i = 0; i < sparkCount; i++) {
    const ang = sRng() * Math.PI * 2;
    const v0 = 0.48 + sRng() * 0.52;
    const roll = sRng();
    const isDebris = roll < 0.22;
    const isEmber  = !isDebris && roll < 0.58;
    const maxLife = 0.64 + sRng() * 0.42;
    if (t > maxLife) continue;
    const life = 1.0 - t / maxLife;

    const dist = R * Math.min(0.95, (0.34 + Math.pow(t + 0.07, 0.64) * v0 * 0.74));
    const sx = cx + Math.cos(ang) * dist;
    const sy = cy + Math.sin(ang) * dist + t * t * R * 0.14;
    const tailLen = R * (isEmber ? 0.055 : 0.105 + (1 - t) * 0.085) * (0.65 + sRng() * 0.55);
    const tx = sx - Math.cos(ang) * tailLen;
    const ty = sy - Math.sin(ang) * tailLen;

    ctx.save();
    ctx.lineCap = 'round';
    if (isDebris) {
      // Flying dark jagged armor/rock shrapnel chunk with faint smoke wisp
      const sz = Math.max(1.6, R * (0.016 + sRng() * 0.012));
      ctx.fillStyle = 'rgba(32,26,22,' + (life * 0.90).toFixed(3) + ')';
      ctx.translate(sx, sy);
      ctx.rotate(ang + t * 4.5);
      ctx.fillRect(-sz * 0.6, -sz * 0.35, sz * 1.2, sz * 0.7);
    } else if (isEmber) {
      const rad = Math.max(1.4, R * (0.013 + sRng() * 0.009) * (0.5 + 0.5 * life));
      ctx.strokeStyle = 'rgba(240,95,18,' + (life * 0.80).toFixed(3) + ')';
      ctx.lineWidth = rad * 1.15;
      ctx.beginPath(); ctx.moveTo(tx, ty); ctx.lineTo(sx, sy); ctx.stroke();

      ctx.fillStyle = 'rgba(255,205,80,' + Math.min(1, life * 1.15).toFixed(3) + ')';
      ctx.beginPath(); ctx.arc(sx, sy, rad, 0, Math.PI * 2); ctx.fill();
    } else {
      ctx.strokeStyle = 'rgba(255,175,45,' + (life * 0.90).toFixed(3) + ')';
      ctx.lineWidth = Math.max(1.3, R * 0.014 * life);
      ctx.beginPath(); ctx.moveTo(tx, ty); ctx.lineTo(sx, sy); ctx.stroke();

      ctx.fillStyle = 'rgba(255,252,218,' + Math.min(1, life * 1.2).toFixed(3) + ')';
      ctx.beginPath(); ctx.arc(sx, sy, Math.max(1.3, R * 0.015 * life), 0, Math.PI * 2); ctx.fill();
    }
    ctx.restore();
  }

  return c;
}

function renderCloudEffectFrame(size, frameIdx, numFrames, kind, seed) {
  const c = document.createElement('canvas');
  c.width = c.height = size;
  const ctx = c.getContext('2d', { willReadFrequently: true });
  const img = ctx.createImageData(size, size);
  const d = img.data;

  const t = numFrames > 1 ? frameIdx / (numFrames - 1) : 0.5;
  const rng = hdRng(seed);
  const ox = (rng() - 0.5) * 40;
  const oy = (rng() - 0.5) * 40;
  const half = size * 0.5;
  const invHalf = 1 / half;

  const lobes = [];
  const count = kind === 'spice' ? 6 : kind === 'gas' ? 5 : 4;
  for (let i = 0; i < count; i++) {
    const ang = (i / count) * Math.PI * 2 + rng() * 0.8;
    const sp = 0.14 + rng() * 0.26;
    lobes.push({
      cx: Math.cos(ang) * sp * (0.3 + t * 0.7),
      cy: Math.sin(ang) * sp * (0.3 + t * 0.7) - t * (kind === 'smoke' ? 0.16 : 0.05),
      r: (kind === 'smoke' ? 0.34 : 0.30) + rng() * 0.16 + t * 0.10,
    });
  }

  const nScale = kind === 'gas' ? 3.2 : 2.8;
  const evolve = frameIdx * 0.55;

  for (let py = 0; py < size; py++) {
    const ny = (py - half + 0.5) * invHalf;
    for (let px = 0; px < size; px++) {
      const nx = (px - half + 0.5) * invHalf;
      const dist = Math.hypot(nx, ny);
      if (dist >= 0.96) continue;
      const edgeFade = 1.0 - smoothstep(0.72, 0.95, dist);

      const wx = fbm4(nx * nScale + ox + evolve * 0.4, ny * nScale + oy) - 0.5;
      const wy = fbm4(nx * nScale + ox + 11.2, ny * nScale + oy + 19.4 - evolve * 0.4) - 0.5;
      const qx = nx + wx * 0.34;
      const qy = ny + wy * 0.34;

      const turb = fbm4(qx * nScale * 1.4 + ox, qy * nScale * 1.4 + oy + evolve);
      const ridge = ridged4(qx * nScale * 1.7 + ox + 5.0, qy * nScale * 1.7 + oy - evolve * 0.5);

      let dens = 0;
      for (const L of lobes) {
        const ld = Math.hypot(qx - L.cx, qy - L.cy) / L.r;
        if (ld < 1) dens += (1 - ld * ld) * 0.75;
      }
      const val = dens * 0.78 + (turb - 0.35) * 0.72;
      let a = smoothstep(0.28 + t * 0.08, 0.78, val) * edgeFade;
      if (a <= 0.015) continue;

      let r, g, b;
      const light = clamp01(0.55 - (nx * 0.4 + ny * 0.4) + (turb - 0.5) * 0.55);
      if (kind === 'spice') {
        // Rich turbulent melange cinnamon-orange & sunlit gold geyser!
        const hot = clamp01(ridge * 0.7 + (1 - dist) * 0.55 - t * 0.25);
        r = 165 + hot * 90;
        g = 62 + hot * 128 + light * 22;
        b = 14 + hot * 58;
        a *= (0.94 - t * 0.18);
      } else if (kind === 'gas') {
        // Swirling toxic emerald-chartreuse Deviator vapor cloud
        const life = Math.sin(Math.min(1, t * 0.85 + 0.15) * Math.PI);
        const bright = clamp01(ridge * 0.75 + light * 0.35);
        r = 28 + bright * 145;
        g = 115 + bright * 138;
        b = 32 + bright * 58;
        a *= Math.max(0.28, life * 0.90);
      } else {
        // Rising turbulent dark battlefield smoke wisps
        const sh = 42 + light * 76 + (1 - t) * 14;
        r = sh + 4; g = sh + 1; b = sh;
        a *= (0.76 - t * 0.24);
      }

      const idx = (py * size + px) * 4;
      d[idx]     = Math.max(0, Math.min(255, Math.round(r)));
      d[idx + 1] = Math.max(0, Math.min(255, Math.round(g)));
      d[idx + 2] = Math.max(0, Math.min(255, Math.round(b)));
      d[idx + 3] = Math.max(0, Math.min(255, Math.round(a * 255)));
    }
  }
  ctx.putImageData(img, 0, 0);

  // Sparkling airborne spice dust flecks for spicebloom!
  if (kind === 'spice') {
    const sr = hdRng(seed + frameIdx * 313);
    for (let i = 0; i < 28; i++) {
      const ang = sr() * Math.PI * 2;
      const rad = half * (0.20 + sr() * 0.68);
      const sx = half + Math.cos(ang) * rad;
      const sy = half + Math.sin(ang) * rad;
      ctx.fillStyle = sr() < 0.5 ? 'rgba(255,228,145,0.85)' : 'rgba(235,120,28,0.80)';
      ctx.beginPath();
      ctx.arc(sx, sy, 1.5 + sr() * 2.2, 0, Math.PI * 2);
      ctx.fill();
    }
  }
  return c;
}

async function renderEffects() {
  const FIRE_SPECS = [
    {
      stem: 'explosion_small', frames: 5, size: 48 * HD_SCALE,
      seed: 1103, lobeCount: 5, spikeCount: 10, jetCount: 2, jetAngle: 0.4, noiseScale: 2.7, asymmetry: 1.02,
      smokeWeight: 0.92, warmShift: 0.15, sparkCount: 20, secondaryBurst: false,
    },
    {
      stem: 'explosion_medium1', frames: 5, size: 60 * HD_SCALE,
      seed: 2207, lobeCount: 6, spikeCount: 12, jetCount: 2, jetAngle: -0.7, noiseScale: 2.8, asymmetry: 1.12,
      smokeWeight: 0.90, warmShift: 0.32, sparkCount: 28, secondaryBurst: false,
    },
    {
      stem: 'explosion_medium2', frames: 5, size: 60 * HD_SCALE,
      seed: 7919, lobeCount: 5, spikeCount: 9, jetCount: 3, jetAngle: 2.2, noiseScale: 2.4, asymmetry: 1.24,
      smokeWeight: 1.20, warmShift: -0.35, sparkCount: 24, secondaryBurst: true,
    },
    {
      stem: 'explosion_large1', frames: 5, size: 108 * HD_SCALE,
      seed: 4409, lobeCount: 7, spikeCount: 14, jetCount: 3, jetAngle: 1.1, noiseScale: 3.0, asymmetry: 1.16,
      smokeWeight: 1.08, warmShift: 0.10, sparkCount: 40, secondaryBurst: false,
    },
    {
      stem: 'explosion_large2', frames: 5, size: 108 * HD_SCALE,
      seed: 9341, lobeCount: 6, spikeCount: 11, jetCount: 3, jetAngle: -2.1, noiseScale: 2.6, asymmetry: 1.28,
      smokeWeight: 1.18, warmShift: 0.42, sparkCount: 44, secondaryBurst: true,
    },
  ];

  for (const cfg of FIRE_SPECS) {
    setStatus('Explosion: ' + cfg.stem);
    const sheet = document.createElement('canvas');
    sheet.width = cfg.frames * cfg.size;
    sheet.height = cfg.size;
    const ctx = sheet.getContext('2d', { willReadFrequently: true });
    for (let f = 0; f < cfg.frames; f++) {
      const frameCanvas = renderFireExplosionFrame(cfg.size, f, cfg.frames, cfg);
      ctx.drawImage(frameCanvas, f * cfg.size, 0);
    }
    await saveSheetPair(cfg.stem, sheet, null);
  }

  const CLOUD_SPECS = [
    { stem: 'explosion_spicebloom', frames: 3, size: 72 * HD_SCALE, kind: 'spice', seed: 6061 },
    { stem: 'hit_gas',              frames: 5, size: 48 * HD_SCALE, kind: 'gas',   seed: 7073 },
    { stem: 'smoke',                frames: 3, size: 48 * HD_SCALE, kind: 'smoke', seed: 8087 },
  ];
  for (const spec of CLOUD_SPECS) {
    setStatus('Effect: ' + spec.stem);
    const sheet = document.createElement('canvas');
    sheet.width = spec.frames * spec.size;
    sheet.height = spec.size;
    const ctx = sheet.getContext('2d', { willReadFrequently: true });
    for (let f = 0; f < spec.frames; f++) {
      const frameCanvas = renderCloudEffectFrame(spec.size, f, spec.frames, spec.kind, spec.seed);
      ctx.drawImage(frameCanvas, f * spec.size, 0);
    }
    await saveSheetPair(spec.stem, sheet, null);
  }
}

// ---------------------------------------------------------------------------
// 6. VISUAL VERIFICATION CONTACT SHEETS (Units in 3 Houses + ALL Explosions!)
// ---------------------------------------------------------------------------
function tintPreview(baseCanvas, maskCanvas, rgb) {
  const out = document.createElement('canvas');
  out.width = baseCanvas.width; out.height = baseCanvas.height;
  const ctx = out.getContext('2d', { willReadFrequently: true });
  ctx.drawImage(baseCanvas, 0, 0);
  if (!maskCanvas) return out;
  const bImg = ctx.getImageData(0, 0, out.width, out.height);
  const mImg = maskCanvas.getContext('2d', { willReadFrequently: true }).getImageData(0, 0, maskCanvas.width, maskCanvas.height);
  const bd = bImg.data, md = mImg.data;
  const [hr, hg, hb] = rgb;
  for (let i = 0; i < bd.length; i += 4) {
    if (bd[i + 3] === 0) continue;
    const mv = Math.max(md[i], md[i + 1], md[i + 2]);
    if (mv === 0) continue;
    const t = mv / 255;
    const lum = (0.299 * bd[i] + 0.587 * bd[i + 1] + 0.114 * bd[i + 2]) / 255;
    const shapedLum = Math.pow(Math.max(0, Math.min(1, lum)), 1.06);
    const litScale = 1.12;
    let tr = hr * shapedLum * litScale;
    let tg = hg * shapedLum * litScale;
    let tb = hb * shapedLum * litScale;
    if (lum > 0.92) {
      const sp = ((lum - 0.92) / 0.08) * 0.25;
      tr += (255 - tr) * sp; tg += (255 - tg) * sp; tb += (255 - tb) * sp;
    }
    bd[i]     = Math.max(0, Math.min(255, Math.round(bd[i]     * (1 - t) + tr * t)));
    bd[i + 1] = Math.max(0, Math.min(255, Math.round(bd[i + 1] * (1 - t) + tg * t)));
    bd[i + 2] = Math.max(0, Math.min(255, Math.round(bd[i + 2] * (1 - t) + tb * t)));
  }
  ctx.putImageData(bImg, 0, 0);
  return out;
}

async function loadImage(url) {
  return new Promise((resolve) => {
    const img = new Image();
    img.onload = () => resolve(img);
    img.onerror = () => resolve(null);
    img.src = url;
  });
}

function fillTerrainRect(ctx, terrainImg, tileCol, tileRow, rx, ry, rw, rh, fallbackHex) {
  ctx.save();
  ctx.beginPath(); ctx.rect(rx, ry, rw, rh); ctx.clip();
  if (terrainImg) {
    const srcTile = Math.round(terrainImg.width / 11);
    const dstTile = 144;
    const sx = tileCol * srcTile, sy = tileRow * srcTile;
    for (let y = ry; y < ry + rh; y += dstTile) {
      for (let x = rx; x < rx + rw; x += dstTile) {
        ctx.drawImage(terrainImg, sx, sy, srcTile, srcTile, x, y, dstTile, dstTile);
      }
    }
  } else {
    ctx.fillStyle = fallbackHex; ctx.fillRect(rx, ry, rw, rh);
  }
  ctx.restore();
}

async function renderContactSheets() {
  setStatus('Building contact sheets...');
  const terrainImg = await loadImage('/terrain.png');
  const SAND_COL = 3, SAND_ROW = 0;
  const ROCK_COL = 8, ROCK_ROW = 1;
  const ATREIDES  = [36, 118, 242];
  const HARKONNEN = [224, 36, 28];
  const ORDOS     = [28, 196, 94];

  const drawLabel = (ctx, text, x, y) => {
    ctx.fillStyle = 'rgba(14,12,10,0.88)';
    ctx.fillRect(x - 3, y - 14, text.length * 7.8 + 10, 18);
    ctx.fillStyle = '#fff6e0';
    ctx.font = 'bold 13px monospace';
    ctx.fillText(text, x + 2, y - 1);
  };

  const drawVehicle = (ctx, baseStem, gunStem, rgb, ang, gunAng, cx, cy, row = 0) => {
    const bEntry = renderedSheets.get(baseStem);
    const gEntry = gunStem ? renderedSheets.get(gunStem) : null;
    const bTint = tintPreview(bEntry.base, bEntry.mask, rgb);
    const gTint = gEntry ? tintPreview(gEntry.base, gEntry.mask, rgb) : null;
    const bRows = baseStem === 'carryall' ? 2 : baseStem === 'ornithopter' ? 3 : 1;
    const bCellW = bTint.width / 8;
    const bCellH = bTint.height / bRows;
    ctx.drawImage(bTint, ang * bCellW, row * bCellH, bCellW, bCellH,
      Math.round(cx - bCellW / 2), Math.round(cy - bCellH / 2), bCellW, bCellH);
    if (gTint) {
      const gCellW = gTint.width / 8;
      const gCellH = gTint.height;
      ctx.drawImage(gTint, gunAng * gCellW, 0, gCellW, gCellH,
        Math.round(cx - gCellW / 2), Math.round(cy - gCellH / 2), gCellW, gCellH);
    }
  };

  // --- 1. UNITS_PREVIEW.PNG: Side-by-side scale comparison, Quad/Launcher/Deviator angles, Carryall, Rockets/Shells & Big Explosions ---
  const W = 2240, H = 2040;
  const c = document.createElement('canvas');
  c.width = W; c.height = H;
  const ctx = c.getContext('2d', { willReadFrequently: true });

  fillTerrainRect(ctx, terrainImg, SAND_COL, SAND_ROW, 0, 0, W, 620, '#d2aa70');
  fillTerrainRect(ctx, terrainImg, ROCK_COL, ROCK_ROW, 0, 620, W, 460, '#85735e');
  fillTerrainRect(ctx, terrainImg, SAND_COL, SAND_ROW, 0, 1080, W, H - 1080, '#c89e64');

  // Row 1: SIDE-BY-SIDE SCALE HIERARCHY (Trike < Quad < Combat Tank < Siege Tank < Devastator < Harvester + Carryall Row 0 & Row 1!)
  drawLabel(ctx, 'SCALE HIERARCHY (1:1 NATIVE 144px/TILE): TRIKE < QUAD < COMBAT TANK < SIEGE TANK < DEVASTATOR < HARVESTER | CARRYALL ROW 0 & 1', 16, 24);
  const scaleRow = [
    ['Trike',           'trike',           null,             ORDOS,     7, 0, 0],
    ['Quad (New!)',     'quad',            null,             HARKONNEN, 7, 0, 0],
    ['Combat Tank',     'tank_base',       'tank_gun',       ATREIDES,  7, 7, 0],
    ['Siege Tank (+24%)','siegetank_base', 'siegetank_gun',  ATREIDES,  7, 7, 0],
    ['Devastator',      'devastator_base', 'devastator_gun', HARKONNEN, 7, 7, 0],
    ['Harvester',       'harvester',       null,             ATREIDES,  7, 0, 0],
    ['Carryall Empty',  'carryall',        null,             ATREIDES,  7, 0, 0],
    ['Carryall Loaded', 'carryall',        null,             HARKONNEN, 7, 0, 1],
  ];
  let vx = 18;
  for (const [lbl, bs, gs, rgb, ang, gang, row] of scaleRow) {
    const slotW = bs === 'carryall' ? 236 : bs === 'harvester' ? 216 : bs === 'devastator_base' ? 198 : 168;
    // Draw subtle tile reference box (144x144) behind ground units so scale comparison is instant!
    if (bs !== 'carryall') {
      ctx.strokeStyle = 'rgba(255,255,255,0.22)';
      ctx.lineWidth = 1;
      ctx.strokeRect(Math.round(vx + slotW / 2 - 72), Math.round(142 - 72), 144, 144);
    }
    drawVehicle(ctx, bs, gs, rgb, ang, gang, vx + slotW / 2, 142, row);
    drawLabel(ctx, lbl, vx + 8, 260);
    vx += slotW + 14;
  }

  // Row 2: LAUNCHER & DEVIATOR (Driver's Cab Alignment across angles!) + NEW QUAD across angles + SIEGE TANK angles!
  drawLabel(ctx, 'DRIVER CAB ALIGNMENT (LAUNCHER & DEVIATOR OVER TANK_BASE) + NEW SLEEK QUAD (4 DIRECTIONS) + SIEGE TANK ANGLES', 16, 300);
  const detailRow = [
    ['Launcher E(0)',   'tank_base',      'launcher_gun',  ATREIDES,  0, 0],
    ['Launcher SE(7)',  'tank_base',      'launcher_gun',  ATREIDES,  7, 7],
    ['Launcher S(6)',   'tank_base',      'launcher_gun',  HARKONNEN, 6, 6],
    ['Launcher NW(3)',  'tank_base',      'launcher_gun',  ATREIDES,  3, 3],
    ['Deviator E(0)',   'tank_base',      'deviator_gun',  ORDOS,     0, 0],
    ['Deviator SE(7)',  'tank_base',      'deviator_gun',  ORDOS,     7, 7],
    ['Deviator SW(5)',  'tank_base',      'deviator_gun',  ORDOS,     5, 5],
    ['Quad E(0)',       'quad',           null,            ATREIDES,  0, 0],
    ['Quad NE(1)',      'quad',           null,            HARKONNEN, 1, 0],
    ['Quad N(2)',       'quad',           null,            ORDOS,     2, 0],
    ['Quad S(6)',       'quad',           null,            ATREIDES,  6, 0],
    ['Siege SE(7/0)',   'siegetank_base', 'siegetank_gun', HARKONNEN, 7, 0],
  ];
  vx = 18;
  for (const [lbl, bs, gs, rgb, ang, gang] of detailRow) {
    const slotW = 172;
    drawVehicle(ctx, bs, gs, rgb, ang, gang, vx + slotW / 2, 424);
    drawLabel(ctx, lbl, vx + 10, 536);
    vx += slotW + 12;
  }

  // Row 3 (ON ROCK): FLYING ROCKETS (small/medium/large across directions) + NEW ARTILLERY SHELLS (bullet_small/medium/large on ROCK & SAND!) + SONIC/MCV/CARRYALL-CARGO MOCK!
  drawLabel(ctx, 'CRISP FLYING ROCKETS (SMALL/MED/LARGE) + NEW ARTILLERY SHELLS (ON ROCK & SAND) + CARRYALL CARRYING HARVESTER PREVIEW', 16, 646);
  const rSmall  = renderedSheets.get('bullet_small_rocket').base;
  const rMed    = renderedSheets.get('bullet_medium_rocket').base;
  const rLarge  = renderedSheets.get('bullet_large_rocket').base;
  const shSmall = renderedSheets.get('bullet_small').base;
  const shMed   = renderedSheets.get('bullet_medium').base;
  const shLarge = renderedSheets.get('bullet_large').base;

  // Show 4 crisp rocket directions (E=0, NE=2, N=4, SW=10) for each size on rock!
  const rDirs = [0, 2, 4, 10];
  let rx = 20;
  for (const [lbl, sheet] of [['small_rocket', rSmall], ['medium_rocket', rMed], ['large_rocket', rLarge]]) {
    for (let i = 0; i < rDirs.length; i++) {
      ctx.drawImage(sheet, rDirs[i] * 90, 0, 90, 90, rx + i * 92, 676, 90, 90);
    }
    drawLabel(ctx, lbl + ' (dirs 0,2,4,10)', rx, 784);
    rx += 388;
  }

  // New artillery shells on ROCK AND on a SAND inset box right next to it!
  ctx.drawImage(shSmall, rx + 10, 694);
  ctx.drawImage(shMed,   rx + 84, 685);
  ctx.drawImage(shLarge, rx + 174, 676);
  drawLabel(ctx, 'shells on rock (54/72/90)', rx + 8, 784);

  // Sand inset for shells + rockets contrast check
  fillTerrainRect(ctx, terrainImg, SAND_COL, SAND_ROW, rx + 290, 668, 420, 128, '#d2aa70');
  ctx.drawImage(shSmall, rx + 302, 694);
  ctx.drawImage(shMed,   rx + 370, 685);
  ctx.drawImage(shLarge, rx + 454, 676);
  ctx.drawImage(rMed,    0, 0, 90, 90, rx + 556, 676, 90, 90);
  drawLabel(ctx, 'shells + rocket on sand', rx + 300, 784);

  // Bottom strip of Row 3: Carryall Row 1 OVER Harvester mock + Sonic Tank + MCV + Trike E/N/S
  drawVehicle(ctx, 'harvester', null, ATREIDES, 7, 0, 150, 940, 0);
  drawVehicle(ctx, 'carryall',  null, ATREIDES, 7, 0, 150, 906, 1);
  drawLabel(ctx, 'Carryall Row1 + Harvester', 24, 1054);

  drawVehicle(ctx, 'tank_base', 'sonictank_gun', ATREIDES, 7, 7, 390, 930);
  drawLabel(ctx, 'Sonic Tank', 330, 1054);
  drawVehicle(ctx, 'mcv', null, HARKONNEN, 7, 0, 610, 930);
  drawLabel(ctx, 'MCV', 575, 1054);
  drawVehicle(ctx, 'trike', null, ORDOS, 0, 0, 810, 930);
  drawLabel(ctx, 'Trike E', 775, 1054);
  drawVehicle(ctx, 'trike', null, ATREIDES, 6, 0, 960, 930);
  drawLabel(ctx, 'Trike S', 925, 1054);

  // Quick 1:1 soldier glimpse on rock as well
  for (const [idx, [stem, rgb, sz]] of [['soldier', ATREIDES, 90], ['trooper', HARKONNEN, 90], ['saboteur', ORDOS, 90], ['infantry', ATREIDES, 126], ['troopers', HARKONNEN, 126]].entries()) {
    const e = renderedSheets.get(stem);
    const t = tintPreview(e.base, e.mask, rgb);
    const sx = 1090 + idx * 138;
    ctx.drawImage(t, 0, 0, sz, sz, sx, 870, sz, sz);
    drawLabel(ctx, stem, sx, 1020);
  }

  // Row 4..6 (ON DESERT SAND): BIG DRAMATIC ASYMMETRIC EXPLOSIONS (ALL 5 FIRE EXPLOSIONS!)
  const yEx = 1106;
  drawLabel(ctx, 'BIG DRAMATIC ASYMMETRIC EXPLOSIONS (75-88% FRAME FILL, ZERO WIMPY CIRCLES) — 5 FRAMES EACH', 16, yEx);
  ctx.drawImage(renderedSheets.get('explosion_small').base, 18, yEx + 24);
  drawLabel(ctx, 'explosion_small (5x144)', 18, yEx + 186);

  ctx.drawImage(renderedSheets.get('explosion_medium1').base, 764, yEx + 8);
  drawLabel(ctx, 'explosion_medium1 (5x180)', 764, yEx + 206);

  ctx.drawImage(renderedSheets.get('explosion_medium2').base, 18, yEx + 224);
  drawLabel(ctx, 'explosion_medium2 (5x180)', 18, yEx + 422);

  ctx.drawImage(renderedSheets.get('explosion_spicebloom').base, 955, yEx + 216);
  drawLabel(ctx, 'explosion_spicebloom (3x216)', 955, yEx + 448);

  ctx.drawImage(renderedSheets.get('hit_gas').base, 1630, yEx + 222, 540, 108);
  drawLabel(ctx, 'hit_gas (5x144)', 1630, yEx + 346);
  ctx.drawImage(renderedSheets.get('smoke').base, 1630, yEx + 358, 360, 120);
  drawLabel(ctx, 'smoke (3x144)', 1630, yEx + 494);

  const lScale = 0.67;
  const lw = Math.round(1620 * lScale), lh = Math.round(324 * lScale);
  ctx.drawImage(renderedSheets.get('explosion_large1').base, 18, yEx + 478, lw, lh);
  drawLabel(ctx, 'explosion_large1 (5x324)', 18, yEx + 478 + lh + 18);

  ctx.drawImage(renderedSheets.get('explosion_large2').base, 18 + lw + 20, yEx + 478, lw, lh);
  drawLabel(ctx, 'explosion_large2 (5x324)', 18 + lw + 20, yEx + 478 + lh + 18);

  await uploadSheet('__units_preview__.png', c, false);

  // --- 2. SOLDIERS_WALK_PREVIEW.PNG: 1:1 Native Walk Strips + 2x Stride Verification! ---
  const sw = 1860, sh = 1660;
  const c2 = document.createElement('canvas');
  c2.width = sw; c2.height = sh;
  const ctx2 = c2.getContext('2d', { willReadFrequently: true });

  fillTerrainRect(ctx2, terrainImg, SAND_COL, SAND_ROW, 0, 0, sw, 920, '#d2aa70');
  fillTerrainRect(ctx2, terrainImg, ROCK_COL, ROCK_ROW, 0, 920, sw, sh - 920, '#85735e');

  drawLabel(ctx2, '1:1 NATIVE ARTICULATED INFANTRY WALK SHEETS (40° CAMERA, ZERO SLIDING JITTER) — COLS: E(0), N(1), W(2), S(3) | ROWS: 0..2 / 0..3', 16, 24);

  // Top half (on SAND): 1:1 native full sprite sheets for Soldier (Atreides), Trooper (Harkonnen), Saboteur (Ordos), plus Infantry & Troopers squads!
  const singleStrips = [
    ['soldier (Atreides 4x3 = 360x270)',  'soldier',  ATREIDES,  24],
    ['trooper (Harkonnen 4x3 = 360x270)', 'trooper',  HARKONNEN, 424],
    ['saboteur (Ordos 4x3 = 360x270)',    'saboteur', ORDOS,     824],
  ];
  for (const [lbl, stem, rgb, sx] of singleStrips) {
    const e = renderedSheets.get(stem);
    const t = tintPreview(e.base, e.mask, rgb);
    ctx2.drawImage(t, sx, 48);
    // Draw subtle cell grid & center vertical reference lines to prove ZERO horizontal jitter!
    ctx2.strokeStyle = 'rgba(255,255,255,0.28)';
    ctx2.lineWidth = 1;
    for (let col = 0; col < 4; col++) {
      for (let row = 0; row < 3; row++) {
        ctx2.strokeRect(sx + col * 90, 48 + row * 90, 90, 90);
      }
      ctx2.strokeStyle = 'rgba(255,230,80,0.22)';
      ctx2.beginPath();
      ctx2.moveTo(sx + col * 90 + 45, 48);
      ctx2.lineTo(sx + col * 90 + 45, 48 + 270);
      ctx2.stroke();
      ctx2.strokeStyle = 'rgba(255,255,255,0.28)';
    }
    drawLabel(ctx2, lbl, sx, 340);
  }

  // Right column on SAND: 2x ZOOMED SIDE-WALK CYCLE (0 -> 1 -> 2 -> 1) for Soldier, Trooper & Saboteur so legs/boots are crystal-clear!
  drawLabel(ctx2, '2x ZOOM WALK CYCLE (EAST: ROW 0 -> 1 -> 2 -> 1)', 1228, 44);
  const zoomSeq = [0, 1, 2, 1];
  const zoomUnits = [
    ['soldier',  ATREIDES,  60],
    ['trooper',  HARKONNEN, 250],
    ['saboteur', ORDOS,     440],
  ];
  for (const [stem, rgb, zy] of zoomUnits) {
    const e = renderedSheets.get(stem);
    const t = tintPreview(e.base, e.mask, rgb);
    for (let i = 0; i < zoomSeq.length; i++) {
      const r = zoomSeq[i];
      const dx = 1228 + i * 154;
      ctx2.drawImage(t, 0, r * 90, 90, 90, dx, zy, 150, 150);
      ctx2.strokeStyle = 'rgba(255,240,120,0.35)';
      ctx2.beginPath(); ctx2.moveTo(dx + 75, zy); ctx2.lineTo(dx + 75, zy + 150); ctx2.stroke();
    }
    drawLabel(ctx2, stem + ' E: r0->r1->r2->r1', 1228, zy + 168);
  }

  // Middle row on SAND: 1:1 Native 3-man Squads (infantry 504x504 + troopers 504x504)!
  const sqInf = tintPreview(renderedSheets.get('infantry').base, renderedSheets.get('infantry').mask, ATREIDES);
  const sqTrp = tintPreview(renderedSheets.get('troopers').base, renderedSheets.get('troopers').mask, HARKONNEN);
  ctx2.drawImage(sqInf, 24, 376);
  ctx2.drawImage(sqTrp, 560, 376);
  for (const sx of [24, 560]) {
    ctx2.strokeStyle = 'rgba(255,255,255,0.22)';
    for (let col = 0; col < 4; col++) {
      for (let row = 0; row < 4; row++) {
        ctx2.strokeRect(sx + col * 126, 376 + row * 126, 126, 126);
      }
    }
  }
  drawLabel(ctx2, 'infantry squad (Atreides 4x4 = 504x504, staggered walk)', 24, 904);
  drawLabel(ctx2, 'troopers squad (Harkonnen 4x4 = 504x504, staggered walk)', 560, 904);

  // Bottom half (ON ROCK): Verify leg/boot/armor contrast over dark rock for all 5 infantry sheets!
  drawLabel(ctx2, 'CONTRAST CHECK ON ROCK (1:1 NATIVE): SOLDIER, TROOPER, SABOTEUR, INFANTRY SQUAD & TROOPERS SQUAD', 16, 948);
  const rockSingles = [
    ['soldier (Hrk)',  'soldier',  HARKONNEN, 24],
    ['trooper (Atr)',  'trooper',  ATREIDES,  410],
    ['saboteur (Ord)', 'saboteur', ORDOS,     796],
  ];
  for (const [lbl, stem, rgb, sx] of rockSingles) {
    const e = renderedSheets.get(stem);
    const t = tintPreview(e.base, e.mask, rgb);
    ctx2.drawImage(t, sx, 972);
    drawLabel(ctx2, lbl, sx, 1264);
  }
  const sqInfRock = tintPreview(renderedSheets.get('infantry').base, renderedSheets.get('infantry').mask, ORDOS);
  const sqTrpRock = tintPreview(renderedSheets.get('troopers').base, renderedSheets.get('troopers').mask, ATREIDES);
  ctx2.drawImage(sqInfRock, 1188, 972);
  drawLabel(ctx2, 'infantry squad (Ordos on rock)', 1188, 1498);
  ctx2.drawImage(sqTrpRock, 24, 1290, 504, 340); // first ~2.7 rows preview
  drawLabel(ctx2, 'troopers squad (Atreides on rock)', 24, 1648);

  // Show 2x zoom SOUTH walk cycle (col 3) on rock so vertical leg alternation is verified too!
  drawLabel(ctx2, '2x ZOOM SOUTH WALK (COL 3: r0->r1->r2->r1)', 560, 1308);
  for (let i = 0; i < zoomSeq.length; i++) {
    const r = zoomSeq[i];
    const tSol = tintPreview(renderedSheets.get('soldier').base, renderedSheets.get('soldier').mask, ATREIDES);
    const tTrp = tintPreview(renderedSheets.get('trooper').base, renderedSheets.get('trooper').mask, HARKONNEN);
    ctx2.drawImage(tSol, 3 * 90, r * 90, 90, 90, 560 + i * 150, 1324, 146, 146);
    ctx2.drawImage(tTrp, 3 * 90, r * 90, 90, 90, 560 + i * 150, 1484, 146, 146);
  }

  await uploadSheet('__soldiers_walk_preview__.png', c2, false);
}

// ---------------------------------------------------------------------------
// Run Unit & Explosion Pipeline
// ---------------------------------------------------------------------------
try {
  await renderUnits();
  await renderInfantry();
  await renderSandworm();
  await renderRockets();
  await renderShells();
  await renderEffects();
  await renderContactSheets();
  if (clipWarnings.length > 0) {
    console.warn('[RENDER] CLIP WARNINGS (' + clipWarnings.length + '):', clipWarnings.join(' | '));
  } else {
    console.log('[RENDER] ZERO CLIPPING across all units, infantry, rockets & shells!');
  }
  setStatus('ALL DONE');
  await fetch('/done', { method: 'POST' });
} catch (err) {
  console.error('[RENDER ERROR]', err);
  await fetch('/error', { method: 'POST', body: String(err && err.stack || err) });
}
`;

// ---------------------------------------------------------------------------
// Local HTTP Server + Headless Chrome Orchestrator
// ---------------------------------------------------------------------------
const MIME = {
  '.html': 'text/html; charset=utf-8',
  '.js': 'application/javascript; charset=utf-8',
  '.mjs': 'application/javascript; charset=utf-8',
  '.json': 'application/json; charset=utf-8',
  '.png': 'image/png',
};

function serveStaticFile(res, filePath) {
  if (!fs.existsSync(filePath) || fs.statSync(filePath).isDirectory()) {
    res.writeHead(404);
    res.end('Not found: ' + filePath);
    return;
  }
  const ext = path.extname(filePath).toLowerCase();
  res.writeHead(200, { 'Content-Type': MIME[ext] || 'application/octet-stream' });
  fs.createReadStream(filePath).pipe(res);
}

let uploadedFiles = [];
let resolveDone, rejectDone;
const donePromise = new Promise((res, rej) => { resolveDone = res; rejectDone = rej; });

const server = http.createServer((req, res) => {
  const url = new URL(req.url, 'http://127.0.0.1');
  if (url.pathname === '/' || url.pathname === '/index.html') {
    res.writeHead(200, { 'Content-Type': MIME['.html'] });
    res.end(RENDERER_HTML);
    return;
  }
  if (url.pathname === '/renderer.js') {
    res.writeHead(200, { 'Content-Type': MIME['.js'] });
    res.end(RENDERER_JS);
    return;
  }
  if (url.pathname.startsWith('/three/')) {
    serveStaticFile(res, path.join(THREE_DIR, url.pathname.slice('/three/'.length)));
    return;
  }
  if (url.pathname.startsWith('/da/')) {
    serveStaticFile(res, path.join(DA_DIR, url.pathname.slice('/da/'.length)));
    return;
  }
  if (url.pathname === '/terrain.png') {
    serveStaticFile(res, path.join(OUT_DIR, 'terrain.png'));
    return;
  }
  if (url.pathname === '/upload' && req.method === 'POST') {
    const file = url.searchParams.get('file');
    const w = parseInt(url.searchParams.get('w'), 10);
    const h = parseInt(url.searchParams.get('h'), 10);
    const ch = parseInt(url.searchParams.get('ch'), 10);
    const chunks = [];
    req.on('data', (d) => chunks.push(d));
    req.on('end', () => {
      try {
        const raw = Buffer.concat(chunks);
        const png = encodePNG(w, h, raw, ch);
        const target = file === '__units_preview__.png'
          ? UNITS_PREVIEW
          : file === '__soldiers_walk_preview__.png'
            ? SOLDIERS_PREVIEW
            : path.join(OUT_DIR, path.basename(file));
        fs.writeFileSync(target, png);
        if (file !== '__units_preview__.png' && file !== '__soldiers_walk_preview__.png') {
          uploadedFiles.push({ file: path.basename(file), w, h, ch, bytes: png.length });
        }
        process.stdout.write(`  wrote ${file} (${w}x${h}, ${ch === 1 ? 'gray8' : 'rgba8'}, ${(png.length / 1024).toFixed(1)} KB)\n`);
        res.writeHead(200);
        res.end('ok');
      } catch (e) {
        console.error('Failed encoding', file, e);
        res.writeHead(500);
        res.end(String(e));
      }
    });
    return;
  }
  if (url.pathname === '/done' && req.method === 'POST') {
    res.writeHead(200);
    res.end('ok');
    resolveDone();
    return;
  }
  if (url.pathname === '/error' && req.method === 'POST') {
    const chunks = [];
    req.on('data', (d) => chunks.push(d));
    req.on('end', () => {
      const msg = Buffer.concat(chunks).toString('utf8');
      res.writeHead(200);
      res.end('ok');
      rejectDone(new Error(msg));
    });
    return;
  }
  res.writeHead(404);
  res.end('Not found');
});

await new Promise((resolve) => server.listen(0, '127.0.0.1', resolve));
const { port } = server.address();
const pageUrl = `http://127.0.0.1:${port}/`;
console.log(`Rendering Authentic Dune Units & Explosions via headless Chrome at ${pageUrl}`);
console.log(`  da-dir:    ${DA_DIR}`);
console.log(`  three-dir: ${THREE_DIR}`);
console.log(`  out-dir:   ${OUT_DIR}`);

const chromeArgs = [
  '--headless=new',
  '--use-angle=metal',
  '--enable-webgl',
  '--ignore-gpu-blocklist',
  '--no-first-run',
  '--no-default-browser-check',
  '--disable-background-networking',
  '--enable-logging=stderr',
  `--user-data-dir=${chromeProfileDir}`,
  '--window-size=640,480',
  pageUrl,
];

const chrome = spawn(CHROME_BIN, chromeArgs, { stdio: ['ignore', 'pipe', 'pipe'] });
chrome.stderr.on('data', (buf) => {
  const s = buf.toString('utf8');
  for (const line of s.split('\n')) {
    if (line.includes('CONSOLE') || line.includes('ERROR') || line.includes('RENDER')) {
      process.stderr.write('[chrome] ' + line + '\n');
    }
  }
});

let exitCode = 0;
try {
  const timeout = setTimeout(() => {
    rejectDone(new Error('Timed out waiting for headless Chrome renderer (180s)'));
  }, 180_000);
  await donePromise;
  clearTimeout(timeout);
  const totalBytes = uploadedFiles.reduce((a, f) => a + f.bytes, 0);
  console.log(`\nDone! Generated ${uploadedFiles.length} sprite files (${(totalBytes / (1024 * 1024)).toFixed(2)} MB total).`);
  console.log(`Units preview:    ${UNITS_PREVIEW}`);
  console.log(`Soldiers preview: ${SOLDIERS_PREVIEW}`);
} catch (err) {
  console.error('\nRender failed:', err);
  exitCode = 1;
} finally {
  chrome.kill('SIGTERM');
  server.close();
}
process.exit(exitCode);

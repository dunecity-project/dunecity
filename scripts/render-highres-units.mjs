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
const WORK_TMP = '/private/tmp/dunecity-work/highres-auth-units';

function firstExisting(candidates) {
  for (const p of candidates) {
    if (p && fs.existsSync(p)) return p;
  }
  return null;
}

const DA_DIR = firstExisting([
  args['da-dir'],
  path.join(WORK_TMP, 'da'),
  path.join(HD_WORK_TMP, 'da'),
  path.join(PREV_WORK_TMP, 'da'),
  path.join(SCRATCH_BASE, 'da'),
]);
const THREE_DIR = firstExisting([
  args['three-dir'],
  path.join(WORK_TMP, 'node_modules/three'),
  path.join(HD_WORK_TMP, 'node_modules/three'),
  path.join(PREV_WORK_TMP, 'node_modules/three'),
  path.join(SCRATCH_BASE, 'demo/node_modules/three'),
  path.join(DA_DIR || '', 'node_modules/three'),
]);
const OUT_DIR = path.resolve(args['out-dir'] || path.join(REPO_ROOT, 'imported_sprites/highres'));
const CONTACT_SHEET = args['contact-sheet']
  ? path.resolve(args['contact-sheet'])
  : path.join(WORK_TMP, 'contact_sheet.png');
const EXPLOSION_SHEET = path.join(path.dirname(CONTACT_SHEET), 'explosions_sheet.png');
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
fs.mkdirSync(path.dirname(CONTACT_SHEET), { recursive: true });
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
  const customKeys = new Set(['siegeDome', 'desertSteel', 'desertSteelDark', 'whiteSteel', 'launcherTan', 'sonicGold', 'boreBlack', 'warheadRed', 'warheadWhite']);
  let m;
  if (customKeys.has(key)) {
    m = new THREE.MeshStandardMaterial({ vertexColors: true });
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
        m.color = new THREE.Color(0xd83424);
        m.metalness = 0.30;
        m.roughness = 0.36;
        m.envMapIntensity = 0.60;
        break;
      case 'warheadWhite':
        m.color = new THREE.Color(0xeceae4);
        m.metalness = 0.28;
        m.roughness = 0.34;
        m.envMapIntensity = 0.65;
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

  // 4. CLASSIC ROCKET LAUNCHER (mounted on tank_base!)
  launcher(b) {
    buildClassicTankHull(b);
    b.part('turret', [0, 0.27, 0]);
    // Rotating armored elevating pedestal & twin side trunnion arms
    b.cyl('hull', 0.19, 0.21, 0.065, 18, 0, 0.30, 0);
    for (const s of [-1, 1]) {
      b.cbox('accent', 0.24, 0.13, 0.055, 0.014, -0.02, 0.36, s * 0.185);
      b.cylZ('metal', 0.042, 0.04, 10, -0.02, 0.40, s * 0.215);
    }

    // Classic angled desert-tan / industrial steel boxy 8-tube missile pod!
    const pitch = 0.30; // elevated ~17° upward toward +X
    const px = 0.02, py = 0.455;
    b.cbox('launcherTan', 0.42, 0.195, 0.33, 0.022, px, py, 0, 0, 0, pitch);
    // Steel structural reinforcement bands + house-colored top & side trim stripes
    b.cbox('hull', 0.045, 0.208, 0.345, 0.008, px - 0.10, py - 0.03, 0, 0, 0, pitch);
    b.cbox('hull', 0.045, 0.208, 0.345, 0.008, px + 0.10, py + 0.03, 0, 0, 0, pitch);
    b.cbox('accent', 0.28, 0.028, 0.28, 0.008, px - 0.02, py + 0.105, 0, 0, 0, pitch);
    // Dark recessed front tube housing plate + rear blast exhaust baffle
    b.cbox('dark', 0.04, 0.16, 0.29, 0.006, px + 0.195, py + 0.06, 0, 0, 0, pitch);
    b.cbox('dark', 0.04, 0.16, 0.29, 0.006, px - 0.195, py - 0.06, 0, 0, 0, pitch);

    // 8 recessed rocket launch tubes (2 rows x 4 cols) with visible white/red rocket warheads!
    const cosP = Math.cos(pitch), sinP = Math.sin(pitch);
    for (let r = 0; r < 2; r++) {
      const localY = (r === 0 ? -0.042 : 0.042);
      for (let c = 0; c < 4; c++) {
        const localZ = -0.105 + c * 0.070;
        const localX = 0.205;
        const wx = px + localX * cosP - localY * sinP;
        const wy = py + localX * sinP + localY * cosP;
        // Tube rim
        b.cyl('metal', 0.028, 0.028, 0.03, 10, wx, wy, localZ, 0, 0, pitch - Math.PI / 2);
        b.cyl('boreBlack', 0.022, 0.022, 0.034, 10, wx + 0.004 * cosP, wy + 0.004 * sinP, localZ, 0, 0, pitch - Math.PI / 2);
        // Visible rocket nosecone peeking out!
        const nx = wx + 0.026 * cosP;
        const ny = wy + 0.026 * sinP;
        b.cyl('warheadWhite', 0.017, 0.017, 0.028, 8, nx, ny, localZ, 0, 0, pitch - Math.PI / 2);
        b.cone('warheadRed', 0.017, 0.038, 8, nx + 0.028 * cosP, ny + 0.028 * sinP, localZ, 0, 0, pitch - Math.PI / 2);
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

  // 6. CLASSIC DEVIATOR (mounted on tank_base!)
  deviator(b) {
    buildClassicTankHull(b);
    b.part('turret', [0, 0.27, 0]);
    // Sleek beveled house-colored & dark gunmetal chemical turret base
    b.cyl('hull', 0.19, 0.21, 0.06, 18, 0, 0.298, 0);
    b.cbox('accent', 0.30, 0.11, 0.28, 0.024, -0.02, 0.355, 0);
    // Central optical targeting sensor dome
    b.cbox('hull', 0.16, 0.095, 0.11, 0.016, 0.03, 0.44, 0);
    b.box('glowGreen', 0.02, 0.042, 0.075, 0.11, 0.445, 0);

    // Twin sleek angled armored chemical missile pods (elevated ~18°)
    const pitch = 0.31;
    const cosP = Math.cos(pitch), sinP = Math.sin(pitch);
    for (const s of [-1, 1]) {
      const z = s * 0.148;
      // Sleek beveled pod housing (steel + house-colored top cheek)
      b.cbox('hullLight', 0.38, 0.132, 0.125, 0.018, 0.03, 0.46, z, 0, 0, pitch);
      b.cbox('accent', 0.30, 0.034, 0.112, 0.008, 0.01, 0.525, z, 0, 0, pitch);
      // Dark front launch face + vivid emerald-green tipped chemical missile warheads peeking out!
      const fx = 0.03 + 0.19 * cosP;
      const fy = 0.46 + 0.19 * sinP;
      b.cbox('dark', 0.032, 0.105, 0.105, 0.006, fx, fy, z, 0, 0, pitch);
      for (const dz of [-0.028, 0.028]) {
        const wx = fx + 0.030 * cosP;
        const wy = fy + 0.030 * sinP;
        b.cyl('warheadWhite', 0.022, 0.022, 0.036, 8, wx, wy, z + dz, 0, 0, pitch - Math.PI / 2);
        b.cone('glowGreen', 0.024, 0.062, 8, wx + 0.040 * cosP, wy + 0.040 * sinP, z + dz, 0, 0, pitch - Math.PI / 2);
      }
      // Pressurized emerald-green chemical gas canister slung along rear flank!
      b.cylX('glowGreen', 0.038, 0.17, 10, -0.14, 0.395, s * 0.18);
      for (const cx of [-0.20, -0.08]) {
        b.cylX('metal', 0.044, 0.026, 10, cx, 0.395, s * 0.18);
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

      // Heavy underslung cargo grapple clamp rails beneath central bay!
      b.cbox('dark', 0.36, 0.055, 0.055, 0.008, -0.02, 0.055, s * 0.18);
      b.cbox('metal', 0.08, 0.07, 0.045, 0.008, 0.10, 0.025, s * 0.18);
      b.cbox('metal', 0.08, 0.07, 0.045, 0.008, -0.14, 0.025, s * 0.18);
    }
    // Central cargo hoist ring
    b.torus('metal', 0.11, 0.018, -0.02, 0.065, 0, Math.PI / 2, 0, 0, 16, 6);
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

  // 10. CLASSIC DUNE II QUAD (Squat Wide Armored 4-Wheel Scout Buggy)
  quad(b) {
    b.part('body');
    // 4 big chunky off-road tires on wide squat stance
    for (const s of [-1, 1]) {
      kit.wheel(b, 0.105, 0.095, 0.19, 0.105, s * 0.225);
      kit.wheel(b, 0.115, 0.105, -0.18, 0.115, s * 0.23);
    }
    // Wide muscular beveled house-colored armored body
    b.cbox('accent', 0.54, 0.125, 0.38, 0.022, 0.0, 0.165, 0);
    b.tapered('accent', [[0.14, 0.11], [0.32, 0.145], [0.22, 0.235], [0.06, 0.235]], 0.36, 0.30, 0, 0, 0);
    // Armored cockpit canopy + steel roll-cage
    b.cbox('hullLight', 0.24, 0.105, 0.26, 0.022, -0.04, 0.265, 0);
    b.cbox('glass', 0.10, 0.068, 0.22, 0.012, 0.075, 0.262, 0);
    // Rear engine block & exhausts
    b.cbox('dark', 0.14, 0.095, 0.28, 0.014, -0.22, 0.24, 0);
    for (const s of [-1, 1]) {
      b.cylX('metal', 0.020, 0.09, 8, -0.30, 0.22, s * 0.10);
      kit.lamp(b, 0.31, 0.175, s * 0.12, 'glowAmber', 0.016, 1);
      // Iconic twin shoulder-mounted heavy gun/rocket pods!
      b.cbox('hull', 0.22, 0.068, 0.068, 0.012, 0.06, 0.295, s * 0.165);
      b.cylX('metal', 0.020, 0.18, 10, 0.23, 0.295, s * 0.165);
      b.cylX('boreBlack', 0.014, 0.012, 8, 0.322, 0.295, s * 0.165);
    }
    // Front steel bull-bar bumper
    b.cbox('metal', 0.04, 0.045, 0.32, 0.008, 0.33, 0.135, 0);
  },

  // 11. CLASSIC DUNE II TRIKE (3-Wheel Armored Desert Raider Buggy)
  trike(b) {
    b.part('body');
    // 1 front off-road wheel in heavy steel fork + 2 chunky rear tires
    kit.wheel(b, 0.095, 0.085, 0.235, 0.095, 0);
    for (const s of [-1, 1]) {
      kit.wheel(b, 0.115, 0.10, -0.17, 0.115, s * 0.215);
      // Front wheel steel fork struts
      b.beam('metal', [0.10, 0.19, s * 0.065], [0.235, 0.10, s * 0.055], 0.018, 6);
    }
    b.cbox('hull', 0.10, 0.03, 0.12, 0.008, 0.22, 0.205, 0); // front mudguard

    // Tapered classic wedge armored cockpit chassis in bold house color
    const trikePlan = [[-0.26, -0.18], [0.14, -0.11], [0.22, 0], [0.14, 0.11], [-0.26, 0.18]];
    b.frustum('accent', trikePlan, 0.11, 0.225, 0.88, 0, 0);
    // Open armored roll-cage cockpit + tinted windscreen
    b.cbox('hullLight', 0.20, 0.095, 0.21, 0.020, -0.05, 0.265, 0);
    b.cbox('glass', 0.08, 0.058, 0.17, 0.012, 0.045, 0.262, 0);
    // Roll bar hoop
    b.torus('metal', 0.105, 0.014, -0.11, 0.275, 0, 0, Math.PI / 2, 0, 14, 6);
    // Rear engine cowl + twin exhausts
    b.cbox('dark', 0.13, 0.10, 0.22, 0.014, -0.22, 0.22, 0);
    for (const s of [-1, 1]) {
      b.cylX('metal', 0.018, 0.09, 8, -0.29, 0.21, s * 0.08);
      // Dual forward machine guns flanking the nose!
      b.cbox('hull', 0.14, 0.044, 0.044, 0.008, 0.12, 0.23, s * 0.115);
      b.cylX('metal', 0.015, 0.17, 8, 0.25, 0.23, s * 0.115);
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
// Template Builder & Model Instantiation (with crisp baked AO)
// ---------------------------------------------------------------------------
const templateCache = new Map();
function buildTemplate(kind, name, style, extraFn = null) {
  const key = kind + ':' + name + ':' + style + (extraFn ? ':x' : '');
  if (templateCache.has(key)) return templateCache.get(key);
  const fn = kind === 'auth' ? AUTH_UNIT_DEFS[name] : INFANTRY_DEFS[name];
  if (!fn) throw new Error('Missing model def: ' + kind + ':' + name);
  const b = new Builder({ style, aoHeight: 0.16 });
  fn(b, style);
  if (extraFn) extraFn(b, style);
  const t = b.build();

  const aoGamma = 1.24;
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
// ---------------------------------------------------------------------------
const TANK_PPU  = 50 * HD_SCALE; // tank_base/gun (144px), launcher/sonic/deviator_gun (162px)
const SIEGE_PPU = 43 * HD_SCALE; // siegetank_base/gun (144px) — ample breathing room at all 8 angles!
const DEV_PPU   = 45 * HD_SCALE; // devastator_base/gun (180px)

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
  { stem: 'siegetank_base',  model: 'siegeTank',  cols: 8, rows: 1, cellW: 48 * HD_SCALE, cellH: 48 * HD_SCALE, ppu: SIEGE_PPU, yOffset: 0.18, split: 'base' },
  { stem: 'siegetank_gun',   model: 'siegeTank',  cols: 8, rows: 1, cellW: 48 * HD_SCALE, cellH: 48 * HD_SCALE, ppu: SIEGE_PPU, yOffset: 0.18, split: 'gun'  },
  { stem: 'devastator_base', model: 'devastator', cols: 8, rows: 1, cellW: 60 * HD_SCALE, cellH: 60 * HD_SCALE, ppu: DEV_PPU,   yOffset: 0.22, split: 'base' },
  { stem: 'devastator_gun',  model: 'devastator', cols: 8, rows: 1, cellW: 60 * HD_SCALE, cellH: 60 * HD_SCALE, ppu: DEV_PPU,   yOffset: 0.22, split: 'gun'  },
  { stem: 'launcher_gun',    model: 'launcher',   cols: 8, rows: 1, cellW: 54 * HD_SCALE, cellH: 54 * HD_SCALE, ppu: TANK_PPU,  yOffset: 0.16, split: 'gun'  },
  { stem: 'sonictank_gun',   model: 'sonicTank',  cols: 8, rows: 1, cellW: 54 * HD_SCALE, cellH: 54 * HD_SCALE, ppu: TANK_PPU,  yOffset: 0.16, split: 'gun'  },
  { stem: 'deviator_gun',    model: 'deviator',   cols: 8, rows: 1, cellW: 54 * HD_SCALE, cellH: 54 * HD_SCALE, ppu: TANK_PPU,  yOffset: 0.16, split: 'gun'  },

  // Light wheeled vehicles
  { stem: 'quad',  model: 'quad',  cols: 8, rows: 1, cellW: 48 * HD_SCALE, cellH: 48 * HD_SCALE, ppu: 64 * HD_SCALE, yOffset: 0.14 },
  { stem: 'trike', model: 'trike', cols: 8, rows: 1, cellW: 48 * HD_SCALE, cellH: 48 * HD_SCALE, ppu: 66 * HD_SCALE, yOffset: 0.13 },

  // Heavy support vehicles
  { stem: 'harvester', model: 'harvester', cols: 8, rows: 1, cellW: 66 * HD_SCALE, cellH: 66 * HD_SCALE, ppu: 52 * HD_SCALE, yOffset: 0.18 },
  { stem: 'mcv',       model: 'mcv',       cols: 8, rows: 1, cellW: 66 * HD_SCALE, cellH: 66 * HD_SCALE, ppu: 52 * HD_SCALE, yOffset: 0.20 },

  // Air units
  {
    stem: 'carryall', model: 'carryall', cols: 8, rows: 2, cellW: 72 * HD_SCALE, cellH: 72 * HD_SCALE, ppu: 52 * HD_SCALE, yOffset: 0.14,
    onRow: (row, root, parts, extraGroup) => {
      extraGroup.clear();
      if (row === 1) {
        // Active cargo lift: glowing cyan grapple ring + blazing orange-amber VTOL thruster flames!
        const clamp = new THREE.Mesh(
          new THREE.TorusGeometry(0.13, 0.024, 8, 20),
          getNeutralMaterial('glowCyan', { emissiveScale: 1.8 }),
        );
        clamp.rotation.x = Math.PI / 2;
        clamp.position.set(-0.02, 0.01, 0);
        clamp.userData.isHouseMask = false;
        clamp.userData.baseMat = clamp.material;
        extraGroup.add(clamp);

        const flameOuterMat = new THREE.MeshBasicMaterial({ color: 0xff6e18, transparent: true, opacity: 0.90, toneMapped: false });
        const flameCoreMat  = new THREE.MeshBasicMaterial({ color: 0xfff3a8, toneMapped: false });
        for (const [fx, fz, fr, fl] of [[-0.60, -0.36, 0.056, 0.22], [-0.60, 0.36, 0.056, 0.22], [-0.47, -0.12, 0.046, 0.18], [-0.47, 0.12, 0.046, 0.18]]) {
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
    stem: 'ornithopter', model: 'ornithopter', cols: 8, rows: 3, cellW: 48 * HD_SCALE, cellH: 48 * HD_SCALE, ppu: 36 * HD_SCALE, yOffset: 0.11,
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

    for (let row = 0; row < spec.rows; row++) {
      if (spec.onRow) spec.onRow(row, inst.root, inst.parts, extraGroup);
      for (let col = 0; col < spec.cols; col++) {
        // 0=RIGHT(+X), 1=RU, 2=UP(-Z), 3=LU, 4=LEFT(-X), 5=LD, 6=DOWN(+Z), 7=RD
        holder.rotation.y = col * (Math.PI / 4);
        const { baseCanvas, maskCanvas } = renderCellPair(scene, cam, spec.cellW, spec.cellH, holder, true);
        bctx.drawImage(baseCanvas, col * spec.cellW, row * spec.cellH);
        mctx.drawImage(maskCanvas, col * spec.cellW, row * spec.cellH);
      }
    }

    scene.remove(holder);
    await saveSheetPair(spec.stem, baseSheet, maskSheet);
  }
}

// ---------------------------------------------------------------------------
// 2. RENDER INFANTRY (4x3 single 90x90 + 4x4 3-man squads 126x126)
// ---------------------------------------------------------------------------
const INFANTRY_SPECS = [
  { stem: 'soldier',  model: 'soldier',  style: 'atreides', cols: 4, rows: 3, cellW: 30 * HD_SCALE, cellH: 30 * HD_SCALE, ppu: 106 * HD_SCALE, squad: false },
  { stem: 'trooper',  model: 'trooper',  style: 'atreides', cols: 4, rows: 3, cellW: 30 * HD_SCALE, cellH: 30 * HD_SCALE, ppu: 100 * HD_SCALE, squad: false },
  {
    stem: 'saboteur', model: 'saboteur', style: 'ordos', cols: 4, rows: 3, cellW: 30 * HD_SCALE, cellH: 30 * HD_SCALE, ppu: 106 * HD_SCALE, squad: false,
    extraFn: (b) => {
      b.cbox('accent', 0.045, 0.024, 0.10, 0.005, 0.005, 0.152, 0);
      b.hemi('accent', 0.038, 0.024, 0.168, 0, 10);
    },
  },
  { stem: 'infantry', model: 'soldier',  style: 'atreides', cols: 4, rows: 4, cellW: 42 * HD_SCALE, cellH: 42 * HD_SCALE, ppu: 84 * HD_SCALE,  squad: true },
  { stem: 'troopers', model: 'trooper',  style: 'atreides', cols: 4, rows: 4, cellW: 42 * HD_SCALE, cellH: 42 * HD_SCALE, ppu: 80 * HD_SCALE,  squad: true },
];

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
    const offsets = spec.squad ? [[-0.10, -0.09], [0.10, -0.09], [0.0, 0.11]] : [[0, 0]];

    for (const [ox, oz] of offsets) {
      const sub = new THREE.Group();
      const inst = instantiateModel('inf', spec.model, {
        style: spec.style,
        extraFn: spec.extraFn,
        remapPartMat: (part, mat) => {
          if ((spec.model === 'soldier' || spec.model === 'trooper') && mat === 'hull') return 'accent';
          return mat;
        },
      });
      sub.add(inst.root);
      sub.position.set(ox, 0, oz);
      holder.add(sub);
      figures.push({ sub, ox, oz });
    }
    scene.add(holder);

    const halfW = (spec.cellW / 2) / spec.ppu;
    const halfH = (spec.cellH / 2) / spec.ppu;
    const cam = makeOrthoCamera(halfW, halfH, 55, 0, 0.10, 0);
    const dirAngles = [0, Math.PI / 2, Math.PI, (3 * Math.PI) / 2];

    for (let row = 0; row < spec.rows; row++) {
      for (let col = 0; col < spec.cols; col++) {
        const theta = dirAngles[col];
        figures.forEach(({ sub, ox, oz }, idx) => {
          const phase = (row + idx) % 4;
          const stride = phase === 0 ? -0.016 : phase === 2 ? 0.016 : 0;
          const bob = (phase === 0 || phase === 2) ? 0.014 : 0;
          const lean = phase === 0 ? 0.12 : phase === 2 ? -0.12 : 0;
          sub.position.set(ox + Math.cos(theta) * stride, bob, oz - Math.sin(theta) * stride);
          sub.rotation.set(0, theta, lean * 0.6);
        });
        const { baseCanvas, maskCanvas } = renderCellPair(scene, cam, spec.cellW, spec.cellH, holder, true);
        bctx.drawImage(baseCanvas, col * spec.cellW, row * spec.cellH);
        mctx.drawImage(maskCanvas, col * spec.cellW, row * spec.cellH);
      }
    }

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
// 4. RENDER 3D ROCKETS (16x1 = 1440x90 each)
// ---------------------------------------------------------------------------
function makeRocketMesh(variant) {
  const g = new THREE.Group();
  const cfg = variant === 'large'
    ? { bodyLen: 0.40, bodyR: 0.062, noseLen: 0.16, flameLen: 0.38, flameR: 0.072, band: 'glowRed' }
    : variant === 'medium'
      ? { bodyLen: 0.34, bodyR: 0.048, noseLen: 0.13, flameLen: 0.32, flameR: 0.056, band: 'glowAmber' }
      : { bodyLen: 0.28, bodyR: 0.036, noseLen: 0.11, flameLen: 0.26, flameR: 0.044, band: 'glowAmber' };

  const add = (geo, mat, px, py, pz, rz = 0) => {
    const m = new THREE.Mesh(geo, mat);
    m.position.set(px, py, pz);
    m.rotation.z = rz;
    m.userData.baseMat = mat;
    g.add(m);
  };

  const steel = getNeutralMaterial('whiteSteel');
  const dark = getNeutralMaterial('dark');
  const band = getNeutralMaterial(cfg.band, { emissiveScale: 1.5 });
  const flameOuter = new THREE.MeshBasicMaterial({ color: 0xff6a14, transparent: true, opacity: 0.88, toneMapped: false });
  const flameCore = new THREE.MeshBasicMaterial({ color: 0xfff3a8, toneMapped: false });

  add(new THREE.CylinderGeometry(cfg.bodyR, cfg.bodyR * 0.95, cfg.bodyLen, 12), steel, 0.06, 0, 0, -Math.PI / 2);
  add(new THREE.CylinderGeometry(cfg.bodyR * 1.04, cfg.bodyR * 1.04, cfg.bodyLen * 0.22, 12), band, 0.06 + cfg.bodyLen * 0.3, 0, 0, -Math.PI / 2);
  add(new THREE.ConeGeometry(cfg.bodyR, cfg.noseLen, 12), variant === 'large' ? band : steel, 0.06 + cfg.bodyLen / 2 + cfg.noseLen / 2, 0, 0, -Math.PI / 2);
  for (let i = 0; i < 4; i++) {
    const fin = new THREE.Mesh(new THREE.BoxGeometry(0.11, cfg.bodyR * 2.4, 0.014), dark);
    fin.position.set(0.06 - cfg.bodyLen * 0.36, 0, 0);
    fin.rotation.x = (i * Math.PI) / 4;
    fin.userData.baseMat = dark;
    g.add(fin);
  }
  add(new THREE.ConeGeometry(cfg.flameR, cfg.flameLen, 12), flameOuter, 0.06 - cfg.bodyLen / 2 - cfg.flameLen / 2, 0, 0, Math.PI / 2);
  add(new THREE.ConeGeometry(cfg.flameR * 0.56, cfg.flameLen * 0.65, 10), flameCore, 0.06 - cfg.bodyLen / 2 - cfg.flameLen * 0.28, 0, 0, Math.PI / 2);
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
  const cam = makeOrthoCamera(0.46, 0.46, 78, 0, 0, 0);

  for (const [stem, variant] of variants) {
    setStatus('Rocket: ' + stem);
    const sheet = document.createElement('canvas');
    sheet.width = cols * cellW;
    sheet.height = cellH;
    const ctx = sheet.getContext('2d', { willReadFrequently: true });
    const holder = new THREE.Group();
    holder.add(makeRocketMesh(variant));
    scene.add(holder);

    for (let col = 0; col < cols; col++) {
      holder.rotation.y = col * (Math.PI / 8);
      const { baseCanvas } = renderCellPair(scene, cam, cellW, cellH, holder, false, { sharpen: 0.32, cleanAlpha: true });
      ctx.drawImage(baseCanvas, col * cellW, 0);
    }
    scene.remove(holder);
    await saveSheetPair(stem, sheet, null);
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

  // Generate persistent asymmetric blast lobes (INCLUDING a cohesive central churning plume
  // so mid/late frames billow naturally instead of splitting into a hollow donut!)
  const lobes = [];
  const baseAngle = rng() * Math.PI * 2;
  // Central billowing anchor lobe (slightly offset so it's never symmetric)
  const cAng = rng() * Math.PI * 2;
  lobes.push({
    cx: Math.cos(cAng) * (0.04 + t * 0.07),
    cy: Math.sin(cAng) * (0.04 + t * 0.07) - t * 0.05,
    r: 0.24 + Math.sin(Math.min(1, t * 0.9 + 0.15) * Math.PI * 0.72) * 0.22,
    hotness: 1.08,
  });

  for (let i = 0; i < cfg.lobeCount; i++) {
    const ang = baseAngle + (i / cfg.lobeCount) * Math.PI * 2 + (rng() - 0.5) * 0.72;
    const speed = (0.30 + rng() * 0.48) * cfg.asymmetry;
    const rad0 = 0.16 + rng() * 0.13;
    const rad1 = 0.26 + rng() * 0.18;
    const hotness = 0.78 + rng() * 0.40;
    const rise = 0.04 + rng() * 0.08;
    lobes.push({
      cx: Math.cos(ang) * speed * (0.10 + Math.pow(t, 0.78) * 0.46),
      cy: Math.sin(ang) * speed * (0.10 + Math.pow(t, 0.78) * 0.46) - t * rise,
      r: rad0 + (rad1 - rad0) * Math.sin(Math.min(1, t * 0.9 + 0.1) * Math.PI * 0.78),
      hotness,
    });
  }
  if (cfg.secondaryBurst) {
    const sAng = baseAngle + 1.95;
    lobes.push({
      cx: Math.cos(sAng) * (0.14 + t * 0.24),
      cy: Math.sin(sAng) * (0.14 + t * 0.24) - t * 0.06,
      r: 0.24 + t * 0.15,
      hotness: 1.18,
    });
  }

  // Generate sharp irregular directional flame spikes using UNIT VECTORS (ZERO atan2 wraparound bug!)
  const spikes = [];
  for (let i = 0; i < cfg.spikeCount; i++) {
    const ang = (i / cfg.spikeCount) * Math.PI * 2 + (rng() - 0.5) * 0.48;
    spikes.push({
      dx: Math.cos(ang),
      dy: Math.sin(ang),
      len: 0.36 + rng() * 0.44,
      cosW: Math.cos(0.11 + rng() * 0.14), // angular half-width in cosine space
    });
  }

  const half = size * 0.5;
  const invHalf = 1 / half;
  const nScale = cfg.noiseScale;
  const evolve = frameIdx * 0.62;

  for (let py = 0; py < size; py++) {
    const ny = (py - half + 0.5) * invHalf; // -1..+1
    for (let px = 0; px < size; px++) {
      const nx = (px - half + 0.5) * invHalf; // -1..+1
      const dist = Math.hypot(nx, ny);
      if (dist >= 0.97) continue;

      const edgeFade = 1.0 - smoothstep(0.76, 0.96, dist);

      // Domain-warped turbulent coordinates for licking curling flame tongues
      const wx = fbm4(nx * nScale + ox + evolve * 0.4, ny * nScale + oy - evolve * 0.5) - 0.5;
      const wy = fbm4(nx * nScale + ox + 17.3 - evolve * 0.3, ny * nScale + oy + 23.1 + evolve * 0.4) - 0.5;
      const warpAmt = 0.26 + t * 0.24;
      const qx = nx + wx * warpAmt;
      const qy = ny + wy * warpAmt;

      const turb = fbm4(qx * (nScale * 1.45) + ox + 3.1, qy * (nScale * 1.45) + oy + evolve);
      const ridge = ridged4(qx * (nScale * 1.85) + ox - 9.2, qy * (nScale * 1.85) + oy - evolve * 0.7);
      const fine = vNoise(qx * nScale * 4.5 + ox, qy * nScale * 4.5 + oy);

      // Accumulate multi-lobe volumetric fire & smoke density
      let fireField = 0;
      let smokeField = 0;
      for (let i = 0; i < lobes.length; i++) {
        const L = lobes[i];
        const ld = Math.hypot(qx - L.cx, qy - L.cy) / L.r;
        const fall = Math.max(0, 1.0 - ld * ld);
        if (fall > 0) {
          fireField = Math.max(fireField, fall * L.hotness);
          smokeField += fall * 0.58;
        }
      }

      // Branch-cut-free directional jagged flame spikes on frames 0 & 1!
      let spikeVal = 0;
      if (t <= 0.42 && dist > 0.02) {
        const ux = nx / dist, uy = ny / dist;
        const spikeLife = 1.0 - t / 0.42;
        for (let i = 0; i < spikes.length; i++) {
          const sp = spikes[i];
          const dot = ux * sp.dx + uy * sp.dy;
          if (dot > sp.cosW) {
            const angFall = Math.pow((dot - sp.cosW) / (1.0 - sp.cosW), 1.6);
            const reach = sp.len * (0.68 + t * 0.58) * (0.76 + turb * 0.48);
            const rFall = Math.max(0, 1.0 - dist / reach);
            spikeVal = Math.max(spikeVal, angFall * rFall * spikeLife * 0.95);
          }
        }
      }

      // Compact intense incandescent core on frame 0 (NOT a giant flat white circle!)
      const coreDist = Math.hypot(qx, qy);
      const coreFall = Math.max(0, 1.0 - coreDist / (0.30 + t * 0.16));
      const coreBoost = (t < 0.35) ? coreFall * coreFall * (1.0 - t / 0.35) * 0.85 : 0;

      // Raw turbulent fire & smoke signals
      const fireDecay = (t === 0) ? 1.05 : (t === 0.25) ? 1.00 : (t === 0.5) ? 0.84 : (t === 0.75) ? 0.46 : 0.16;
      const rawFire = (fireField * 0.78 + spikeVal * 0.88 + coreBoost) * fireDecay
        + (ridge - 0.45) * 0.48 * fireDecay
        + (turb - 0.5) * 0.30;

      const smokePresence = (t === 0) ? 0.22 : (t === 0.25) ? 0.68 : (t === 0.5) ? 0.96 : (t === 0.75) ? 1.06 : 0.84;
      const rawSmoke = (Math.min(1.5, smokeField) * 0.78 + (turb - 0.34) * 0.72 + (fine - 0.5) * 0.18)
        * smokePresence * cfg.smokeWeight;

      const fireAlpha = smoothstep(0.22, 0.58, rawFire) * edgeFade;
      const smokeAlpha = smoothstep(0.24 + t * 0.10, 0.72, rawSmoke) * edgeFade * (t === 1.0 ? 0.62 : 0.94);

      const totalAlpha = Math.max(fireAlpha, smokeAlpha);
      if (totalAlpha <= 0.015) continue;

      // Smoke color: sunlit top-left warm ash vs deep dark carbon charcoal in lower-right folds
      const lightDir = clamp01(0.55 - (nx * 0.45 + ny * 0.45) + (turb - 0.5) * 0.55);
      const sootBase = 24 + lightDir * 56 + (fine - 0.5) * 18;
      const emberGlow = clamp01((1.0 - dist * 1.15) * (1.0 - t * 0.68) * (0.45 + ridge * 0.75));
      let sr = sootBase + emberGlow * 155;
      let sg = sootBase * 0.90 + emberGlow * 55;
      let sb = sootBase * 0.85 + emberGlow * 14;

      // Rich blackbody temperature: compact white-yellow core -> huge blazing orange/crimson flames!
      const fireTemp = clamp01((rawFire - 0.24) * 0.78 + coreBoost * 0.35 + (ridge - 0.35) * 0.28 - t * 0.26);
      const [fr, fg, fb] = fireColor(fireTemp, cfg.warmShift);

      let outR, outG, outB, outA;
      if (t === 0) {
        // Frame 0: blazing orange-gold flash burst with crisp fiery tongues + subtle dark soot collar
        const fMix = clamp01(fireAlpha * 1.12);
        outR = sr * (1 - fMix) + fr * fMix;
        outG = sg * (1 - fMix) + fg * fMix;
        outB = sb * (1 - fMix) + fb * fMix;
        outA = Math.min(1, fireAlpha + smokeAlpha * (1 - fireAlpha) * 0.80);
      } else {
        // Frames 1..4: churning dark carbon smoke pockets carve dramatic contrast across roaring orange flames!
        const sootOcc = smoothstep(0.40, 0.84, rawSmoke) * (0.28 + t * 0.58);
        const fMix = clamp01(fireAlpha * (1.0 - sootOcc * 0.78));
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

  // Flying incandescent sparks & fiery shrapnel streaks shooting OUTWARD past the fireball!
  const sRng = hdRng(cfg.seed + 7001);
  const cx = half, cy = half, R = half;
  const sparkCount = Math.round(cfg.sparkCount * (size / 180));
  for (let i = 0; i < sparkCount; i++) {
    const ang = sRng() * Math.PI * 2;
    const v0 = 0.42 + sRng() * 0.54;
    const isEmber = sRng() < 0.35;
    const maxLife = 0.58 + sRng() * 0.46;
    if (t > maxLife) continue;
    const life = 1.0 - t / maxLife;

    const dist = R * Math.min(0.93, (0.30 + Math.pow(t + 0.06, 0.68) * v0 * 0.76));
    const sx = cx + Math.cos(ang) * dist;
    const sy = cy + Math.sin(ang) * dist + t * t * R * 0.12;
    const tailLen = R * (isEmber ? 0.045 : 0.085 + (1 - t) * 0.08) * (0.6 + sRng() * 0.6);
    const tx = sx - Math.cos(ang) * tailLen;
    const ty = sy - Math.sin(ang) * tailLen;

    ctx.save();
    ctx.lineCap = 'round';
    if (isEmber) {
      // Glowing molten ember fragment streaking outward
      const rad = Math.max(1.2, R * (0.011 + sRng() * 0.008) * (0.5 + 0.5 * life));
      ctx.strokeStyle = 'rgba(235,95,20,' + (life * 0.72).toFixed(3) + ')';
      ctx.lineWidth = rad * 1.1;
      ctx.beginPath(); ctx.moveTo(tx, ty); ctx.lineTo(sx, sy); ctx.stroke();

      ctx.fillStyle = 'rgba(255,195,75,' + Math.min(1, life * 1.1).toFixed(3) + ')';
      ctx.beginPath(); ctx.arc(sx, sy, rad, 0, Math.PI * 2); ctx.fill();
    } else {
      // Supersonic incandescent gold-white spark streak
      ctx.strokeStyle = 'rgba(255,170,45,' + (life * 0.85).toFixed(3) + ')';
      ctx.lineWidth = Math.max(1.1, R * 0.012 * life);
      ctx.beginPath(); ctx.moveTo(tx, ty); ctx.lineTo(sx, sy); ctx.stroke();

      ctx.fillStyle = 'rgba(255,250,210,' + Math.min(1, life * 1.15).toFixed(3) + ')';
      ctx.beginPath(); ctx.arc(sx, sy, Math.max(1.1, R * 0.013 * life), 0, Math.PI * 2); ctx.fill();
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
      seed: 1103, lobeCount: 5, spikeCount: 9, noiseScale: 2.8, asymmetry: 0.90,
      smokeWeight: 0.85, warmShift: 0.15, sparkCount: 16, secondaryBurst: false,
    },
    {
      stem: 'explosion_medium1', frames: 5, size: 60 * HD_SCALE,
      seed: 2207, lobeCount: 6, spikeCount: 11, noiseScale: 2.9, asymmetry: 1.05,
      smokeWeight: 0.82, warmShift: 0.35, sparkCount: 24, secondaryBurst: false,
    },
    {
      stem: 'explosion_medium2', frames: 5, size: 60 * HD_SCALE,
      seed: 7919, lobeCount: 5, spikeCount: 8, noiseScale: 2.5, asymmetry: 1.18,
      smokeWeight: 1.15, warmShift: -0.35, sparkCount: 20, secondaryBurst: true,
    },
    {
      stem: 'explosion_large1', frames: 5, size: 108 * HD_SCALE,
      seed: 4409, lobeCount: 7, spikeCount: 14, noiseScale: 3.1, asymmetry: 1.08,
      smokeWeight: 1.02, warmShift: 0.10, sparkCount: 34, secondaryBurst: false,
    },
    {
      stem: 'explosion_large2', frames: 5, size: 108 * HD_SCALE,
      seed: 9341, lobeCount: 6, spikeCount: 11, noiseScale: 2.7, asymmetry: 1.22,
      smokeWeight: 1.12, warmShift: 0.45, sparkCount: 38, secondaryBurst: true,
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

  // --- MAIN CONTACT SHEET: ALL REDESIGNED UNITS (3 HOUSES ON SAND & ROCK) + ALL EXPLOSIONS ---
  const W = 2200, H = 2020;
  const c = document.createElement('canvas');
  c.width = W; c.height = H;
  const ctx = c.getContext('2d', { willReadFrequently: true });

  fillTerrainRect(ctx, terrainImg, SAND_COL, SAND_ROW, 0, 0, W, 720, '#d2aa70');
  fillTerrainRect(ctx, terrainImg, ROCK_COL, ROCK_ROW, 0, 720, W, 420, '#85735e');
  fillTerrainRect(ctx, terrainImg, SAND_COL, SAND_ROW, 0, 1140, W, H - 1140, '#c89e64');

  drawLabel(ctx, 'AUTHENTIC CLASSIC DUNE II UNITS & MOVIE HARVESTER (144px/TILE) — ATREIDES / HARKONNEN / ORDOS', 16, 24);

  // Row 1: Hero showcase — Siege Tank (3 houses + angles!), Movie Harvester (3 houses!), Classic Carryall (empty & cargo!)
  const heroRow = [
    ['Siege (Atr 6/5)',  'siegetank_base', 'siegetank_gun', ATREIDES,  6, 5, 0],
    ['Siege (Hrk 7/0)',  'siegetank_base', 'siegetank_gun', HARKONNEN, 7, 0, 0],
    ['Siege (Ord 1/1)',  'siegetank_base', 'siegetank_gun', ORDOS,     1, 1, 0],
    ['Harvester (Atr)',  'harvester',      null,            ATREIDES,  7, 0, 0],
    ['Harvester (Hrk)',  'harvester',      null,            HARKONNEN, 1, 0, 0],
    ['Harvester (Ord)',  'harvester',      null,            ORDOS,     5, 0, 0],
    ['Carryall (Atr)',   'carryall',       null,            ATREIDES,  7, 0, 0],
    ['Carryall Cargo',   'carryall',       null,            HARKONNEN, 1, 0, 1],
    ['Carryall (Ord)',   'carryall',       null,            ORDOS,     0, 0, 0],
  ];
  let vx = 18;
  for (const [lbl, bs, gs, rgb, ang, gang, row] of heroRow) {
    const slotW = bs === 'carryall' ? 236 : bs === 'harvester' ? 222 : 176;
    drawVehicle(ctx, bs, gs, rgb, ang, gang, vx + slotW / 2, 148, row);
    drawLabel(ctx, lbl, vx + 8, 266);
    vx += slotW + 12;
  }

  // Row 2: Full Tank & Vehicle Roster on Sand
  const vehRow2 = [
    ['Tank (Atr)',       'tank_base',       'tank_gun',       ATREIDES,  7, 0],
    ['Tank (Hrk)',       'tank_base',       'tank_gun',       HARKONNEN, 1, 1],
    ['Devast (Hrk)',     'devastator_base', 'devastator_gun', HARKONNEN, 7, 7],
    ['Devast (Atr)',     'devastator_base', 'devastator_gun', ATREIDES,  1, 0],
    ['Launcher (Atr)',   'tank_base',       'launcher_gun',   ATREIDES,  7, 7],
    ['Sonic (Atr)',      'tank_base',       'sonictank_gun',  ATREIDES,  7, 7],
    ['Deviator (Ord)',   'tank_base',       'deviator_gun',   ORDOS,     7, 7],
    ['Quad (Hrk)',       'quad',            null,             HARKONNEN, 7, 0],
    ['Trike (Ord)',      'trike',           null,             ORDOS,     7, 0],
    ['MCV (Atr)',        'mcv',             null,             ATREIDES,  7, 0],
  ];
  vx = 18;
  for (const [lbl, bs, gs, rgb, ang, gang] of vehRow2) {
    const slotW = bs === 'mcv' ? 216 : bs === 'devastator_base' ? 198 : 178;
    drawVehicle(ctx, bs, gs, rgb, ang, gang, vx + slotW / 2, 412);
    drawLabel(ctx, lbl, vx + 8, 524);
    vx += slotW + 10;
  }

  // Row 3: Air, Frigate, Infantry, Sandworm, Rockets on Sand/Rock
  drawLabel(ctx, 'FRIGATE, ORNITHOPTER (3 FLAP ROWS), INFANTRY, SANDWORM & ROCKETS ON ROCK', 16, 746);
  drawVehicle(ctx, 'frigate', null, ATREIDES,  7, 0, 128, 886);
  drawLabel(ctx, 'Frigate (Atr)', 44, 1004);
  drawVehicle(ctx, 'frigate', null, HARKONNEN, 0, 0, 368, 886);
  drawLabel(ctx, 'Frigate (Hrk)', 284, 1004);
  for (let r = 0; r < 3; r++) {
    drawVehicle(ctx, 'ornithopter', null, r === 0 ? ATREIDES : r === 1 ? HARKONNEN : ORDOS, 7, 0, 565 + r * 150, 886, r);
    drawLabel(ctx, 'Orni row ' + r, 515 + r * 150, 1004);
  }
  const infItems = [
    ['soldier',  ATREIDES,  90],
    ['trooper',  HARKONNEN, 90],
    ['saboteur', ORDOS,     90],
    ['infantry', ATREIDES,  126],
    ['troopers', HARKONNEN, 126],
  ];
  vx = 980;
  for (const [stem, rgb, sz] of infItems) {
    const e = renderedSheets.get(stem);
    const t = tintPreview(e.base, e.mask, rgb);
    ctx.drawImage(t, 0, 0, sz, sz, vx, 780, sz, sz);
    ctx.drawImage(t, 3 * sz, sz, sz, sz, vx, 780 + sz + 4, sz, sz);
    drawLabel(ctx, stem, vx, 1044);
    vx += sz + 14;
  }
  const worm = renderedSheets.get('sandworm').base;
  ctx.drawImage(worm, 0, 4 * 216, 216, 216, vx + 8, 780, 216, 216);
  drawLabel(ctx, 'sandworm[4]', vx + 30, 1014);
  ctx.drawImage(renderedSheets.get('bullet_large_rocket').base, 0, 0, 4 * 90, 90, vx + 236, 820, 4 * 90, 90);
  drawLabel(ctx, 'rockets (90x90)', vx + 240, 932);

  // Row 4..6: ALL EXPLOSION FRAMES SIDE-BY-SIDE ON REAL DESERT SAND!
  const yEx = 1164;
  drawLabel(ctx, 'VISCERAL TURBULENT FIERY EXPLOSIONS (5 FRAMES EACH) + SPICEBLOOM + GAS + SMOKE', 16, yEx);
  // Small (5x144) + Medium1 (5x180) + Medium2 (5x180)
  ctx.drawImage(renderedSheets.get('explosion_small').base, 18, yEx + 24);
  drawLabel(ctx, 'explosion_small (5x144)', 18, yEx + 186);

  ctx.drawImage(renderedSheets.get('explosion_medium1').base, 764, yEx + 8);
  drawLabel(ctx, 'explosion_medium1 (HE Gold-Orange, 5x180)', 764, yEx + 206);

  ctx.drawImage(renderedSheets.get('explosion_medium2').base, 18, yEx + 220);
  drawLabel(ctx, 'explosion_medium2 (Fuel-Air Crimson+Soot, 5x180)', 18, yEx + 418);

  // Spicebloom (3x216) + Hit Gas (5x144 scaled slightly) + Smoke (3x144)
  ctx.drawImage(renderedSheets.get('explosion_spicebloom').base, 945, yEx + 216);
  drawLabel(ctx, 'explosion_spicebloom (3x216)', 945, yEx + 448);

  ctx.drawImage(renderedSheets.get('hit_gas').base, 1620, yEx + 220, 540, 108);
  drawLabel(ctx, 'hit_gas (5x144)', 1620, yEx + 344);
  ctx.drawImage(renderedSheets.get('smoke').base, 1620, yEx + 356, 360, 120);
  drawLabel(ctx, 'smoke (3x144)', 1620, yEx + 492);

  // Large1 (5x324 -> 1620px wide, draw at 0.65x so BOTH large1 & large2 fit side by side cleanly!)
  const lScale = 0.66;
  const lw = Math.round(1620 * lScale), lh = Math.round(324 * lScale);
  ctx.drawImage(renderedSheets.get('explosion_large1').base, 18, yEx + 470, lw, lh);
  drawLabel(ctx, 'explosion_large1 (Multi-Lobe Military Blast, 5x324)', 18, yEx + 470 + lh + 18);

  ctx.drawImage(renderedSheets.get('explosion_large2').base, 18 + lw + 20, yEx + 470, lw, lh);
  drawLabel(ctx, 'explosion_large2 (Secondary Cookoff Blast, 5x324)', 18 + lw + 20, yEx + 470 + lh + 18);

  await uploadSheet('__contact_sheet__.png', c, false);

  // --- DEDICATED 1:1 NATIVE CLOSE-UP SHEET OF HERO UNITS + EXPLOSIONS ---
  const cw = 1660, ch = 1220;
  const c2 = document.createElement('canvas');
  c2.width = cw; c2.height = ch;
  const ctx2 = c2.getContext('2d', { willReadFrequently: true });
  fillTerrainRect(ctx2, terrainImg, SAND_COL, SAND_ROW, 0, 0, cw, ch, '#d2aa70');
  drawLabel(ctx2, '1:1 NATIVE CLOSE-UP: SIEGE TANK (8 ANGLES), MOVIE HARVESTER (4 ANGLES), CARRYALL & LARGE EXPLOSIONS', 16, 22);

  // Siege Tank 8 angles (Atreides Blue, matching Stefan's screenshot!)
  for (let a = 0; a < 8; a++) {
    drawVehicle(ctx2, 'siegetank_base', 'siegetank_gun', ATREIDES, a, (a + 7) % 8, 96 + a * 195, 118);
  }
  // Movie Harvester 4 angles (Atreides, Harkonnen, Ordos, Atreides)
  const hRGBs = [ATREIDES, HARKONNEN, ORDOS, ATREIDES];
  const hAngs = [0, 1, 5, 7];
  for (let i = 0; i < 4; i++) {
    drawVehicle(ctx2, 'harvester', null, hRGBs[i], hAngs[i], 0, 125 + i * 235, 326);
  }
  // Classic Carryall 2 angles (empty & carrying)
  drawVehicle(ctx2, 'carryall', null, ATREIDES,  7, 0, 1135, 326, 0);
  drawVehicle(ctx2, 'carryall', null, HARKONNEN, 1, 0, 1410, 326, 1);

  // 1:1 Native Large Explosion 1 (5x324 = 1620x324) + Large Explosion 2 (5x324 = 1620x324)!
  ctx2.drawImage(renderedSheets.get('explosion_large1').base, 20, 480);
  drawLabel(ctx2, 'explosion_large1 — 1:1 NATIVE 324x324 FRAMES 0..4', 20, 822);
  ctx2.drawImage(renderedSheets.get('explosion_large2').base, 20, 855);
  drawLabel(ctx2, 'explosion_large2 — 1:1 NATIVE 324x324 FRAMES 0..4', 20, 1197);

  await uploadSheet('__explosion_sheet__.png', c2, false);
}

// ---------------------------------------------------------------------------
// Run Unit & Explosion Pipeline
// ---------------------------------------------------------------------------
try {
  await renderUnits();
  await renderInfantry();
  await renderSandworm();
  await renderRockets();
  await renderEffects();
  await renderContactSheets();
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
        const target = file === '__contact_sheet__.png'
          ? CONTACT_SHEET
          : file === '__explosion_sheet__.png'
            ? EXPLOSION_SHEET
            : path.join(OUT_DIR, path.basename(file));
        fs.writeFileSync(target, png);
        if (file !== '__contact_sheet__.png' && file !== '__explosion_sheet__.png') {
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
  console.log(`Contact sheet:   ${CONTACT_SHEET}`);
  console.log(`Explosion sheet: ${EXPLOSION_SHEET}`);
} catch (err) {
  console.error('\nRender failed:', err);
  exitCode = 1;
} finally {
  chrome.kill('SIGTERM');
  server.close();
}
process.exit(exitCode);

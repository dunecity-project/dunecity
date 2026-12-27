#!/usr/bin/env node
/**
 * Render True-HD (144 px/tile, 3x zoom-2) faithful 3D recreations of ALL 17
 * iconic original Dune II (Classic PC & Mega Drive) buildings and their
 * house-color masks (_mask.png) via headless Chrome (Metal/WebGL) + Three.js.
 *
 * Self-contained procedural 3D architectural renderer — authentic Arrakis
 * weathered sandstone, hammered bronze, olive armored bunkers, and riveted
 * industrial battleship steel with tasteful 12%-24% house-colored faction
 * accents (banners, stripes, crests, trim — never neon-painted roofs!).
 *
 * Usage:
 *   node scripts/render-highres-buildings.mjs \
 *     [--three-dir /path/to/node_modules/three] \
 *     [--out-dir imported_sprites/highres] \
 *     [--contact-sheet /private/tmp/dunecity-work/highres-auth-buildings/contact_sheet.png]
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
const WORK_TMP = '/private/tmp/dunecity-work/highres-auth-buildings';

function firstExisting(candidates) {
  for (const p of candidates) {
    if (p && fs.existsSync(p)) return p;
  }
  return null;
}

const THREE_DIR = firstExisting([
  args['three-dir'],
  path.join(WORK_TMP, 'node_modules/three'),
  '/private/tmp/dunecity-work/highres-hd-sprites/node_modules/three',
  '/private/tmp/dunecity-work/highres-sprites/node_modules/three',
  path.join(SCRATCH_BASE, 'demo/node_modules/three'),
  path.join(SCRATCH_BASE, 'da/node_modules/three'),
]);
const OUT_DIR = path.resolve(args['out-dir'] || path.join(REPO_ROOT, 'imported_sprites/highres'));
const CONTACT_SHEET = args['contact-sheet']
  ? path.resolve(args['contact-sheet'])
  : path.join(WORK_TMP, 'contact_sheet.png');
const CHROME_BIN = args.chrome || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome';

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
<title>Authentic Dune II HighRes Building Renderer</title>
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
import { mergeGeometries } from 'three/addons/utils/BufferGeometryUtils.js';
import { ConvexGeometry } from 'three/addons/geometries/ConvexGeometry.js';

const logEl = document.getElementById('status');
function setStatus(msg) {
  logEl.textContent = msg;
  console.log('[BLDG]', msg);
}

const TILE_PX = 144; // 3x zoom-2 (144 px/tile)
let MAX_ANISO = 8;

// ---------------------------------------------------------------------------
// Deterministic PRNG + 512x512 Procedural PBR Texture Generators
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
  const R = new Float32Array(n * n).fill(0.76);
  const low = hdFbm(n, 4, 4, rng);
  const mid = hdFbm(n, 24, 3, rng);
  const streak = new Float32Array(n);
  for (let y = 0; y < n; y++) streak[y] = (rng() - 0.5) * 0.05;

  for (let y = 0; y < n; y++) {
    const st = streak[y];
    for (let x = 0; x < n; x++) {
      const i = y * n + x;
      const micro = ((Math.sin(x * 0.45 + y * 1.7) * 0.5 + 0.5) - 0.5) * 0.025 + st;
      H[i] += (mid[i] - 0.5) * 0.05 + micro * 0.4;
      A[i] = (isAccent ? 0.87 : 0.83) + low[i] * (isAccent ? 0.12 : 0.16) + micro;
      R[i] = 0.64 + mid[i] * 0.28 - st * 1.4;
    }
  }

  const xs = [0, 128, 256, 384];
  const ys = [0, 128, 256, 384];
  const drawSeamV = (x0) => {
    for (let y = 0; y < n; y++) {
      const row = y * n;
      for (let w = 0; w < 5; w++) {
        const i = row + wrapIdx(x0 + w, n);
        H[i] -= (w >= 1 && w <= 3) ? 0.42 : 0.22;
        A[i] *= (w >= 1 && w <= 3) ? (isAccent ? 0.56 : 0.46) : 0.74;
        R[i] = 0.96;
      }
      for (let w = 5; w < 8; w++) {
        const i = row + wrapIdx(x0 + w, n);
        H[i] += 0.12;
        A[i] = Math.min(1.0, A[i] * 1.12);
        R[i] = Math.max(0.30, R[i] * 0.74);
      }
    }
  };
  const drawSeamH = (y0) => {
    for (let x = 0; x < n; x++) {
      for (let w = 0; w < 5; w++) {
        const i = wrapIdx(y0 + w, n) * n + x;
        H[i] -= (w >= 1 && w <= 3) ? 0.42 : 0.22;
        A[i] *= (w >= 1 && w <= 3) ? (isAccent ? 0.56 : 0.46) : 0.74;
        R[i] = 0.96;
      }
      for (let w = 5; w < 8; w++) {
        const i = wrapIdx(y0 + w, n) * n + x;
        H[i] += 0.12;
        A[i] = Math.min(1.0, A[i] * 1.12);
        R[i] = Math.max(0.30, R[i] * 0.74);
      }
    }
  };
  for (const x of xs) drawSeamV(x);
  for (const y of ys) drawSeamH(y);

  for (let py = 0; py < ys.length; py++) {
    for (let px = 0; px < xs.length; px++) {
      const x0 = xs[px] + 5, x1 = (px + 1 < xs.length ? xs[px + 1] : n) - 1;
      const y0 = ys[py] + 5, y1 = (py + 1 < ys.length ? ys[py + 1] : n) - 1;
      const dh = (rng() - 0.5) * 0.07;
      const da = (isAccent ? 0.94 : 0.91) + rng() * (isAccent ? 0.09 : 0.14);
      for (let y = y0; y < y1; y++) {
        const row = y * n;
        for (let x = x0; x < x1; x++) {
          const i = row + x;
          H[i] += dh;
          A[i] = Math.min(1.0, A[i] * da);
        }
      }
      const pad = 12, step = 36;
      for (let rx = x0 + pad; rx <= x1 - pad; rx += step) {
        stampBolt(H, A, R, n, rx, y0 + pad, 3.8);
        stampBolt(H, A, R, n, rx, y1 - pad, 3.8);
      }
      for (let ry = y0 + pad + step; ry <= y1 - pad - 10; ry += step) {
        stampBolt(H, A, R, n, x0 + pad, ry, 3.8);
        stampBolt(H, A, R, n, x1 - pad, ry, 3.8);
      }
    }
  }

  // Fine metallic wear scratches
  for (let k = 0; k < (isAccent ? 45 : 90); k++) {
    let x = rng() * n, y = rng() * n;
    const a = rng() * Math.PI * 2;
    const len = 10 + rng() * 34;
    for (let s = 0; s < len; s++) {
      x += Math.cos(a); y += Math.sin(a);
      const i = wrapIdx(Math.round(y), n) * n + wrapIdx(Math.round(x), n);
      H[i] -= 0.04;
      A[i] = Math.min(1.0, A[i] * 1.15);
      R[i] = Math.max(0.24, R[i] * 0.58);
    }
  }

  return {
    map: buildGrayTex(A, n, true, isAccent ? null : [0.99, 0.995, 1.0]),
    normalMap: buildNormalTex(H, n, isAccent ? 3.5 : 4.0),
    roughnessMap: buildGrayTex(R, n, false),
  };
}

function buildHDMetalSet() {
  const n = 512;
  const rng = hdRng(4099);
  const H = new Float32Array(n * n).fill(0.5);
  const A = new Float32Array(n * n).fill(0.92);
  const R = new Float32Array(n * n).fill(0.60);
  const mid = hdFbm(n, 16, 3, rng);
  const rowGrain = new Float32Array(n);
  for (let y = 0; y < n; y++) rowGrain[y] = (rng() - 0.5) * 0.10;
  for (let y = 0; y < n; y++) {
    const rg = rowGrain[y];
    const row = y * n;
    for (let x = 0; x < n; x++) {
      const i = row + x;
      H[i] = 0.5 + rg * 0.5 + (mid[i] - 0.5) * 0.06;
      A[i] = 0.86 + mid[i] * 0.13 + rg * 0.5;
      R[i] = 0.40 + mid[i] * 0.34 - rg * 0.6;
    }
  }
  for (const y0 of [0, 256]) {
    for (let x = 0; x < n; x++) {
      for (let w = 0; w < 4; w++) {
        const i = wrapIdx(y0 + w, n) * n + x;
        H[i] -= 0.30; A[i] *= 0.58; R[i] = 0.90;
      }
      for (let w = 4; w < 7; w++) {
        const i = wrapIdx(y0 + w, n) * n + x;
        H[i] += 0.10; A[i] = Math.min(1.0, A[i] * 1.12); R[i] = 0.30;
      }
    }
    for (let bx = 32; bx < n; bx += 64) stampBolt(H, A, R, n, bx, wrapIdx(y0 + 18, n), 4.2);
  }
  return {
    map: buildGrayTex(A, n, true),
    normalMap: buildNormalTex(H, n, 2.8),
    roughnessMap: buildGrayTex(R, n, false),
  };
}

function buildHDBronzeHammeredSet() {
  // Hammered imperial gold/bronze texture for Palace domes, Windtrap hoods, Starport vaults
  const n = 512;
  const rng = hdRng(6161);
  const H = new Float32Array(n * n).fill(0.5);
  const A = new Float32Array(n * n).fill(0.92);
  const R = new Float32Array(n * n).fill(0.36);
  const low = hdFbm(n, 6, 4, rng);
  const fine = hdFbm(n, 32, 3, rng);

  for (let i = 0; i < n * n; i++) {
    H[i] = 0.5 + (fine[i] - 0.5) * 0.12 + (low[i] - 0.5) * 0.08;
    A[i] = 0.84 + low[i] * 0.16;
    R[i] = 0.28 + fine[i] * 0.26;
  }
  // Subtle ribbed architectural metal seams every 64px
  for (let x0 = 0; x0 < n; x0 += 64) {
    for (let y = 0; y < n; y++) {
      const row = y * n;
      for (let w = 0; w < 4; w++) {
        const i = row + wrapIdx(x0 + w, n);
        H[i] -= 0.28; A[i] *= 0.68; R[i] = 0.72;
      }
      for (let w = 4; w < 7; w++) {
        const i = row + wrapIdx(x0 + w, n);
        H[i] += 0.10; A[i] = Math.min(1, A[i] * 1.12); R[i] = 0.22;
      }
    }
  }
  // Subtle horizontal course rings
  for (let y0 = 0; y0 < n; y0 += 128) {
    for (let x = 0; x < n; x++) {
      for (let w = 0; w < 3; w++) {
        const i = wrapIdx(y0 + w, n) * n + x;
        H[i] -= 0.20; A[i] *= 0.76; R[i] = 0.65;
      }
    }
  }
  return {
    map: buildGrayTex(A, n, true, [1.0, 0.97, 0.90]),
    normalMap: buildNormalTex(H, n, 2.6),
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
  for (const pos of [0, 256]) {
    for (let k = 0; k < n; k++) {
      for (let w = 0; w < 6; w++) {
        const iH = wrapIdx(pos + w, n) * n + k;
        const iV = k * n + wrapIdx(pos + w, n);
        const d = (w >= 1 && w <= 4) ? 0.46 : 0.22;
        const m = (w >= 1 && w <= 4) ? 0.44 : 0.72;
        H[iH] -= d; A[iH] *= m; R[iH] = 0.98;
        H[iV] -= d; A[iV] *= m; R[iV] = 0.98;
      }
      for (let w = 6; w < 9; w++) {
        const iH = wrapIdx(pos + w, n) * n + k;
        const iV = k * n + wrapIdx(pos + w, n);
        H[iH] += 0.08; A[iH] = Math.min(1, A[iH] * 1.09);
        H[iV] += 0.08; A[iV] = Math.min(1, A[iV] * 1.09);
      }
    }
  }
  for (let c = 0; c < 12; c++) {
    let x = rng() * n, y = rng() * n;
    let a = rng() * Math.PI * 2;
    const len = 45 + rng() * 95;
    for (let s = 0; s < len; s++) {
      a += (rng() - 0.5) * 0.55;
      x += Math.cos(a); y += Math.sin(a);
      const i = wrapIdx(Math.round(y), n) * n + wrapIdx(Math.round(x), n);
      H[i] -= 0.32; A[i] *= 0.66;
    }
  }
  return {
    map: buildGrayTex(A, n, true, [1.0, 0.985, 0.955]),
    normalMap: buildNormalTex(H, n, 3.2),
    roughnessMap: buildGrayTex(R, n, false),
  };
}

function buildHDSandstoneSet() {
  const n = 512;
  const rng = hdRng(42421);
  const H = new Float32Array(n * n);
  const A = new Float32Array(n * n);
  const R = new Float32Array(n * n);
  const big = hdFbm(n, 4, 3, rng);
  const fine = hdFbm(n, 64, 2, rng);

  for (let i = 0; i < n * n; i++) {
    const grain = (rng() - 0.5) * 0.07;
    H[i] = 0.5 + (fine[i] - 0.5) * 0.24 + (big[i] - 0.5) * 0.12 + grain * 0.5;
    A[i] = 0.80 + big[i] * 0.18 + grain;
    R[i] = 0.82 + fine[i] * 0.18;
  }
  // Dressed desert sandstone ashlar masonry courses (8 rows x 4 blocks)
  for (let row = 0; row < 8; row++) {
    const y0 = row * 64;
    const off = (row % 2) * 64;
    for (let b = 0; b < 4; b++) {
      const bx = b * 128 + off;
      const shade = 0.90 + rng() * 0.17;
      const dh = (rng() - 0.5) * 0.09;
      for (let y = y0 + 5; y < y0 + 64; y++) {
        const rIdx = wrapIdx(y, n) * n;
        const topBevel = (y < y0 + 8) ? 1.09 : 1.0;
        for (let x = bx + 5; x < bx + 128; x++) {
          const i = rIdx + wrapIdx(x, n);
          const leftBevel = (x < bx + 8) ? 1.06 : 1.0;
          A[i] = Math.min(1, A[i] * shade * topBevel * leftBevel);
          H[i] += dh + (topBevel > 1 || leftBevel > 1 ? 0.08 : 0);
        }
      }
      for (let y = y0; y < y0 + 64; y++) {
        const rIdx = wrapIdx(y, n) * n;
        for (let w = 0; w < 5; w++) {
          const i = rIdx + wrapIdx(bx + w, n);
          H[i] -= 0.46; A[i] *= 0.48; R[i] = 0.98;
        }
      }
    }
    for (let x = 0; x < n; x++) {
      for (let w = 0; w < 5; w++) {
        const i = wrapIdx(y0 + w, n) * n + x;
        H[i] -= 0.46; A[i] *= 0.48; R[i] = 0.98;
      }
    }
  }
  return {
    map: buildGrayTex(A, n, true, [1.0, 0.96, 0.89]),
    normalMap: buildNormalTex(H, n, 3.4),
    roughnessMap: buildGrayTex(R, n, false),
  };
}

function buildHDGrateSet() {
  // Iconic Dune II industrial perforated silver-steel landing pad / docking bay grate!
  const n = 512;
  const rng = hdRng(31415);
  const H = new Float32Array(n * n).fill(0.5);
  const A = new Float32Array(n * n).fill(0.86);
  const R = new Float32Array(n * n).fill(0.46);
  const grit = hdFbm(n, 24, 3, rng);

  // 8x8 crisp recessed square steel grate cells per 512px (64px pitch)
  for (let y = 0; y < n; y++) {
    const cy = y % 64;
    const row = y * n;
    for (let x = 0; x < n; x++) {
      const cx = x % 64;
      const i = row + x;
      const g = (grit[i] - 0.5) * 0.08;
      const isMainRib = (cx < 12 || cy < 12);
      const isBevel = (!isMainRib && (cx < 16 || cy < 16 || cx >= 60 || cy >= 60));
      const isSubBar = (!isMainRib && !isBevel && ((cx >= 34 && cx < 40) || (cy >= 34 && cy < 40)));
      if (isMainRib) {
        H[i] = 0.88 + g * 0.3;
        A[i] = 0.90 + g;
        R[i] = 0.38;
      } else if (isBevel) {
        H[i] = 0.52 + g * 0.2;
        A[i] = 0.62 + g;
        R[i] = 0.58;
      } else if (isSubBar) {
        H[i] = 0.58 + g * 0.2;
        A[i] = 0.66 + g;
        R[i] = 0.52;
      } else {
        // Deep dark recessed grate hole
        H[i] = 0.08;
        A[i] = 0.16 + g * 0.3;
        R[i] = 0.95;
      }
    }
  }
  return {
    map: buildGrayTex(A, n, true, [0.97, 0.99, 1.0]),
    normalMap: buildNormalTex(H, n, 4.4),
    roughnessMap: buildGrayTex(R, n, false),
  };
}

function buildHDHazardSet() {
  const n = 512;
  const rng = hdRng(8181);
  const H = new Float32Array(n * n).fill(0.5);
  const R = new Float32Array(n * n).fill(0.54);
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
      const g = 0.90 + grit[i] * 0.18;
      let cr, cg, cb;
      if (stripe) {
        cr = 238 * g; cg = 176 * g; cb = 30 * g;
        R[i] = 0.48; H[i] = 0.54;
      } else {
        cr = 38 * g; cg = 42 * g; cb = 48 * g;
        R[i] = 0.66; H[i] = 0.48;
      }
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

function buildHDSpiceSet() {
  // Granular cinnamon-orange melange spice texture for full Spice Silos
  const n = 512;
  const rng = hdRng(9919);
  const H = new Float32Array(n * n);
  const A = new Float32Array(n * n);
  const R = new Float32Array(n * n).fill(0.74);
  const med = hdFbm(n, 16, 4, rng);
  const fine = hdFbm(n, 64, 2, rng);
  for (let i = 0; i < n * n; i++) {
    const sp = (rng() - 0.5) * 0.14;
    H[i] = 0.35 + med[i] * 0.45 + fine[i] * 0.18 + sp * 0.3;
    A[i] = 0.74 + med[i] * 0.24 + sp;
    R[i] = 0.65 + (1 - fine[i]) * 0.30;
  }
  return {
    map: buildGrayTex(A, n, true, [1.0, 0.68, 0.24]),
    normalMap: buildNormalTex(H, n, 3.6),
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
    case 'bronze':        s = buildHDBronzeHammeredSet(); break;
    case 'concrete':      s = buildHDConcreteSet();     break;
    case 'sandstone':     s = buildHDSandstoneSet();    break;
    case 'grate':         s = buildHDGrateSet();        break;
    case 'hazard':        s = buildHDHazardSet();       break;
    case 'spice':         s = buildHDSpiceSet();        break;
  }
  hdTexCache.set(name, s);
  return s;
}

// ---------------------------------------------------------------------------
// Material Library: Authentic Sunlit Arrakis Materials (ZERO Neon Paint Buckets!)
// ---------------------------------------------------------------------------
const UV_SCALE = {
  sandstone: 0.72,
  sandstoneDark: 0.72,
  terracotta: 0.78,
  concrete: 0.72,
  concreteDark: 0.72,
  steel: 0.85,
  steelLight: 0.85,
  steelDark: 0.90,
  oliveArmor: 0.85,
  oliveDark: 0.88,
  bronzeGold: 0.80,
  bronzeDark: 0.85,
  metal: 1.0,
  grate: 1.55,
  hazard: 1.4,
  accent: 0.95,
  spice: 1.15,
  default: 0.9,
};

const NO_AO = new Set([
  'glowCyan', 'glowAmber', 'glowGreen', 'glowRed', 'glowWhite', 'accentGlow',
]);

const MASK_WHITE = new THREE.MeshBasicMaterial({ color: 0xffffff, side: THREE.DoubleSide, toneMapped: false });
const MASK_BLACK = new THREE.MeshBasicMaterial({ color: 0x000000, side: THREE.DoubleSide, toneMapped: false });

const matCache = new Map();
function getMat(key, extra = {}) {
  const ck = key + ':' + (extra.emissiveScale ?? 1);
  if (matCache.has(ck)) return matCache.get(ck);

  const mk = (cfg) => {
    const m = new THREE.MeshStandardMaterial({
      vertexColors: !NO_AO.has(key),
      metalness: cfg.metalness ?? 0.2,
      roughness: cfg.roughness ?? 0.65,
      color: new THREE.Color(cfg.color ?? 0xffffff),
      envMapIntensity: cfg.env ?? 0.65,
    });
    if (cfg.emissive) {
      m.emissive = new THREE.Color(cfg.emissive);
      m.emissiveIntensity = (cfg.emissiveIntensity ?? 1.0) * (extra.emissiveScale ?? 1);
    }
    if (cfg.tex) {
      const s = getHDTexSet(cfg.tex);
      m.map = s.map;
      m.normalMap = s.normalMap;
      m.roughnessMap = s.roughnessMap;
      const ns = cfg.ns ?? 1.15;
      m.normalScale = new THREE.Vector2(ns, ns);
    }
    return m;
  };

  let m;
  switch (key) {
    // House-colored faction accent (masked WHITE in _mask.png -> tinted by C++)
    case 'accent':
      m = mk({ color: 0xd0d4d8, metalness: 0.24, roughness: 0.38, env: 0.44, tex: 'accentPlating', ns: 1.08 });
      break;
    case 'accentGlow':
      m = mk({ color: 0xe6e6e6, emissive: 0xe6e6e6, emissiveIntensity: 0.95, metalness: 0.1, roughness: 0.3 });
      break;

    // Classic Dune II Imperial Sandstone & Ochre Masonry (Palace, Starport, Windtrap)
    case 'sandstone':
      m = mk({ color: 0xd2a872, metalness: 0.04, roughness: 0.80, env: 0.36, tex: 'sandstone', ns: 1.32 });
      break;
    case 'sandstoneDark':
      m = mk({ color: 0x9b764c, metalness: 0.04, roughness: 0.86, env: 0.28, tex: 'sandstone', ns: 1.35 });
      break;
    case 'terracotta':
      // Classic Mega Drive Windtrap warm ochre-brown tiled deck!
      m = mk({ color: 0xa46c44, metalness: 0.08, roughness: 0.78, env: 0.32, tex: 'concrete', ns: 1.28 });
      break;

    // Hammered Imperial Bronze & Gold (Palace domes, Windtrap cowls, Starport domes)
    case 'bronzeGold':
      m = mk({ color: 0xe4ad3e, metalness: 0.78, roughness: 0.28, env: 1.08, tex: 'bronze', ns: 0.95 });
      break;
    case 'bronzeDark':
      m = mk({ color: 0x996d2c, metalness: 0.72, roughness: 0.36, env: 0.85, tex: 'bronze', ns: 1.05 });
      break;

    // Classic Dune II Battleship-Gray Industrial Steel (Refinery, Heavy/Light/HighTech Factory, Radar, Silo, IX, Repair)
    case 'steel':
      m = mk({ color: 0x8e99a6, metalness: 0.62, roughness: 0.36, env: 0.88, tex: 'plating', ns: 1.28 });
      break;
    case 'steelLight':
      m = mk({ color: 0xb4bec9, metalness: 0.70, roughness: 0.30, env: 0.96, tex: 'plating', ns: 1.18 });
      break;
    case 'steelDark':
      m = mk({ color: 0x454d58, metalness: 0.64, roughness: 0.42, env: 0.62, tex: 'plating', ns: 1.24 });
      break;
    case 'metal':
      m = mk({ color: 0xc2cbd4, metalness: 0.86, roughness: 0.24, env: 1.12, tex: 'metal', ns: 0.92 });
      break;

    // Classic Dune II Olive-Gray Armored Bunkers (Gun Turret, Rocket Turret, Barracks, WOR)
    case 'oliveArmor':
      m = mk({ color: 0x868a6e, metalness: 0.34, roughness: 0.54, env: 0.54, tex: 'plating', ns: 1.24 });
      break;
    case 'oliveDark':
      m = mk({ color: 0x565a47, metalness: 0.38, roughness: 0.58, env: 0.44, tex: 'plating', ns: 1.26 });
      break;

    // Concrete Foundations, Pads & Fortified Walls
    case 'concrete':
      m = mk({ color: 0xa69c8d, metalness: 0.04, roughness: 0.84, env: 0.34, tex: 'concrete', ns: 1.28 });
      break;
    case 'concreteDark':
      m = mk({ color: 0x6f675b, metalness: 0.04, roughness: 0.88, env: 0.28, tex: 'concrete', ns: 1.30 });
      break;

    // Industrial Perforated Steel Grating (Refinery pad, Starport pad, High-Tech pad, Repair bay)
    case 'grate':
      m = mk({ color: 0xa0aab6, metalness: 0.66, roughness: 0.38, env: 0.82, tex: 'grate', ns: 1.48 });
      break;

    // Hazard Stripes (Construction Yard crane, bay thresholds)
    case 'hazard':
      m = mk({ color: 0xffffff, metalness: 0.22, roughness: 0.44, env: 0.48, tex: 'hazard', ns: 0.92 });
      break;

    // Industrial Yellow-Amber Crane Steel
    case 'craneYellow':
      m = mk({ color: 0xdea124, metalness: 0.48, roughness: 0.38, env: 0.72, tex: 'metal', ns: 0.85 });
      break;

    // Dark recessed shadow throat / interior cavity
    case 'pit':
      m = mk({ color: 0x1b1e23, metalness: 0.30, roughness: 0.78, env: 0.16 });
      break;

    // Glass cockpit / observation slits
    case 'glass':
      m = mk({ color: 0x183850, emissive: 0x1c6592, emissiveIntensity: 0.48, metalness: 0.45, roughness: 0.10, env: 1.28 });
      break;

    // Rich Granular Melange Spice (Full Silos & Refinery Unload) — sculptural sunlit spice cone!
    case 'spice':
      m = mk({ color: 0xec7c1a, emissive: 0x8f3004, emissiveIntensity: 0.16, metalness: 0.04, roughness: 0.84, env: 0.24, tex: 'spice', ns: 1.95 });
      break;

    // Emissive Energy & Beacons (calibrated for ACESFilmic so colors stay vivid cyan/amber/green/red, never washed white!)
    case 'glowCyan':
      m = mk({ color: 0x18d8ff, emissive: 0x00b4f0, emissiveIntensity: 1.35, metalness: 0.08, roughness: 0.22 });
      break;
    case 'glowAmber':
      m = mk({ color: 0xffb236, emissive: 0xf47e08, emissiveIntensity: 1.40, metalness: 0.08, roughness: 0.22 });
      break;
    case 'glowGreen':
      m = mk({ color: 0x38ee64, emissive: 0x10c438, emissiveIntensity: 1.35, metalness: 0.08, roughness: 0.22 });
      break;
    case 'glowRed':
      m = mk({ color: 0xff4632, emissive: 0xe6140c, emissiveIntensity: 1.45, metalness: 0.08, roughness: 0.22 });
      break;
    case 'glowWhite':
      m = mk({ color: 0xc8f4ff, emissive: 0x62dcff, emissiveIntensity: 1.55, metalness: 0.08, roughness: 0.22 });
      break;
    default:
      m = mk({ color: 0x999999 });
  }
  matCache.set(ck, m);
  return m;
}

// ---------------------------------------------------------------------------
// Self-Contained Procedural 3D Architectural Builder (with baked AO & UVs!)
// ---------------------------------------------------------------------------
const _m = new THREE.Matrix4();
const _q = new THREE.Quaternion();
const _e = new THREE.Euler();
const _s = new THREE.Vector3();
const _p = new THREE.Vector3();
const _up = new THREE.Vector3(0, 1, 0);
const _a = new THREE.Vector3();
const _b = new THREE.Vector3();
const _c = new THREE.Vector3();

const smooth = (e0, e1, x) => {
  const t = Math.min(1, Math.max(0, (x - e0) / (e1 - e0)));
  return t * t * (3 - 2 * t);
};

class Builder {
  constructor(opts = {}) {
    this.aoHeight = opts.aoHeight ?? 0.28;
    this.parts = new Map();
    this.partDefs = new Map();
    this.part('body');
  }

  part(name, pivot = [0, 0, 0], parent = 'body') {
    if (!this.partDefs.has(name)) {
      this.partDefs.set(name, { pivot, parent: name === 'body' ? null : parent });
      this.parts.set(name, new Map());
    }
    this.cur = name;
    return this;
  }

  add(mat, geo, x = 0, y = 0, z = 0, rx = 0, ry = 0, rz = 0, sx = 1, sy = 1, sz = 1) {
    _e.set(rx, ry, rz);
    _q.setFromEuler(_e);
    _s.set(sx, sy, sz);
    _p.set(x, y, z);
    _m.compose(_p, _q, _s);
    geo.applyMatrix4(_m);
    const bucket = this.parts.get(this.cur);
    if (!bucket.has(mat)) bucket.set(mat, []);
    bucket.get(mat).push(geo);
    return this;
  }

  box(mat, w, h, d, x, y, z, rx = 0, ry = 0, rz = 0) {
    return this.add(mat, new THREE.BoxGeometry(w, h, d), x, y, z, rx, ry, rz);
  }

  cbox(mat, w, h, d, c, x, y, z, rx = 0, ry = 0, rz = 0) {
    const cc = Math.min(c, w / 2 - 0.001, h / 2 - 0.001, d / 2 - 0.001);
    const hw = w / 2, hh = h / 2, hd = d / 2;
    const pts = [];
    for (const sx of [-1, 1]) for (const sy of [-1, 1]) for (const sz of [-1, 1]) {
      pts.push(new THREE.Vector3(sx * hw, sy * (hh - cc), sz * (hd - cc)));
      pts.push(new THREE.Vector3(sx * (hw - cc), sy * hh, sz * (hd - cc)));
      pts.push(new THREE.Vector3(sx * (hw - cc), sy * (hh - cc), sz * hd));
    }
    return this.add(mat, new ConvexGeometry(pts), x, y, z, rx, ry, rz);
  }

  cyl(mat, rt, rb, h, seg, x, y, z, rx = 0, ry = 0, rz = 0) {
    return this.add(mat, new THREE.CylinderGeometry(rt, rb, h, seg), x, y, z, rx, ry, rz);
  }

  cylX(mat, r, len, seg, x, y, z) {
    return this.cyl(mat, r, r, len, seg, x, y, z, 0, 0, Math.PI / 2);
  }

  cylZ(mat, r, len, seg, x, y, z) {
    return this.cyl(mat, r, r, len, seg, x, y, z, Math.PI / 2, 0, 0);
  }

  sphere(mat, r, x, y, z, ws = 14, hs = 10, sy = 1, sx = 1, sz = 1) {
    return this.add(mat, new THREE.SphereGeometry(r, ws, hs), x, y, z, 0, 0, 0, sx, sy, sz);
  }

  hemi(mat, r, x, y, z, seg = 18, sy = 1, ry = 0) {
    return this.add(mat, new THREE.SphereGeometry(r, seg, 10, 0, Math.PI * 2, 0, Math.PI / 2), x, y, z, 0, ry, 0, 1, sy, 1);
  }

  cone(mat, r, h, seg, x, y, z, rx = 0, ry = 0, rz = 0) {
    return this.add(mat, new THREE.ConeGeometry(r, h, seg), x, y, z, rx, ry, rz);
  }

  torus(mat, r, tube, x, y, z, rx = 0, ry = 0, rz = 0, seg = 20, tseg = 8) {
    return this.add(mat, new THREE.TorusGeometry(r, tube, tseg, seg), x, y, z, rx, ry, rz);
  }

  lathe(mat, profile, seg, x, y, z, rx = 0, ry = 0, rz = 0, sx = 1, sy = 1, sz = 1) {
    const pts = profile.map((p) => new THREE.Vector2(p[0], p[1]));
    return this.add(mat, new THREE.LatheGeometry(pts, seg), x, y, z, rx, ry, rz, sx, sy, sz);
  }

  beam(mat, p0, p1, r, seg = 6, r1 = r) {
    _a.set(p0[0], p0[1], p0[2]);
    _b.set(p1[0], p1[1], p1[2]);
    const len = _a.distanceTo(_b);
    if (len < 1e-5) return this;
    _c.copy(_b).sub(_a).normalize();
    const geo = new THREE.CylinderGeometry(r1, r, len, seg);
    _q.setFromUnitVectors(_up, _c);
    _m.compose(_p.copy(_a).add(_b).multiplyScalar(0.5), _q, _s.set(1, 1, 1));
    geo.applyMatrix4(_m);
    const bucket = this.parts.get(this.cur);
    if (!bucket.has(mat)) bucket.set(mat, []);
    bucket.get(mat).push(geo);
    return this;
  }

  pipe(mat, pts, r, seg = 8) {
    for (let i = 0; i < pts.length - 1; i++) this.beam(mat, pts[i], pts[i + 1], r, seg);
    for (let i = 1; i < pts.length - 1; i++) this.sphere(mat, r * 1.05, pts[i][0], pts[i][1], pts[i][2], seg, 6);
    return this;
  }

  // Semicircular vaulted barrel roof along X or Z
  vault(mat, r, len, seg, x, y, z, axis = 'z') {
    const geo = new THREE.CylinderGeometry(r, r, len, seg, 1, false, 0, Math.PI);
    if (axis === 'z') {
      // Half-cylinder lying along Z, arch facing +Y
      geo.rotateZ(Math.PI / 2);
      geo.rotateY(Math.PI / 2);
    } else {
      // Half-cylinder lying along X, arch facing +Y
      geo.rotateZ(Math.PI / 2);
    }
    return this.add(mat, geo, x, y, z);
  }

  // Ribbed golden/bronze imperial dome (authentic Dune II Palace / Starport dome!)
  ribbedDome(domeMat, ribMat, r, hScale, ribs, x, y, z) {
    this.hemi(domeMat, r, x, y, z, 28, hScale);
    for (let i = 0; i < ribs; i++) {
      const a = (i / ribs) * Math.PI * 2;
      const steps = 6;
      for (let s = 0; s < steps; s++) {
        const phi0 = (s / steps) * (Math.PI * 0.48);
        const phi1 = ((s + 1) / steps) * (Math.PI * 0.48);
        const r0 = Math.cos(phi0) * (r + 0.006);
        const y0 = Math.sin(phi0) * r * hScale;
        const r1 = Math.cos(phi1) * (r + 0.006);
        const y1 = Math.sin(phi1) * r * hScale;
        this.beam(ribMat,
          [x + Math.cos(a) * r0, y + y0, z + Math.sin(a) * r0],
          [x + Math.cos(a) * r1, y + y1, z + Math.sin(a) * r1],
          Math.max(0.012, r * 0.032), 6);
      }
    }
    // Crown ring & finial spire
    this.torus(ribMat, r * 0.14, r * 0.04, x, y + r * hScale * 0.97, z, Math.PI / 2, 0, 0, 14, 6);
    this.cyl(ribMat, r * 0.025, r * 0.075, r * 0.24, 10, x, y + r * hScale + r * 0.10, z);
    this.sphere(domeMat, r * 0.065, x, y + r * hScale + r * 0.22, z, 10, 8);
    return this;
  }

  // Standard grounded concrete/sandstone foundation pad
  foundation(w, h, baseMat = 'concrete', trimMat = 'concreteDark', withHazard = false) {
    this.cbox(baseMat, w - 0.04, 0.11, h - 0.04, 0.024, w / 2, 0.055, h / 2);
    const t = 0.032;
    this.box(trimMat, w - 0.08, 0.014, t, w / 2, 0.112, 0.05);
    this.box(trimMat, w - 0.08, 0.014, t, w / 2, 0.112, h - 0.05);
    this.box(trimMat, t, 0.014, h - 0.14, 0.05, 0.112, h / 2);
    this.box(trimMat, t, 0.014, h - 0.14, w - 0.05, 0.112, h / 2);
    if (withHazard) {
      for (const [x, z] of [[0.14, 0.14], [w - 0.14, 0.14], [0.14, h - 0.14], [w - 0.14, h - 0.14]]) {
        this.box('hazard', 0.10, 0.008, 0.026, x, 0.116, z);
        this.box('hazard', 0.026, 0.008, 0.10, x, 0.116, z);
      }
    }
    return this;
  }

  // Upright imperial/faction banner pole + cloth pennant (house-colored!)
  banner(x, y, z, poleH = 0.42, flagW = 0.16, flagH = 0.22, rotY = 0) {
    this.cyl('bronzeDark', 0.016, 0.020, poleH, 8, x, y + poleH / 2, z);
    this.sphere('bronzeGold', 0.026, x, y + poleH + 0.015, z, 8, 6);
    const fx = x + Math.cos(rotY) * (flagW * 0.52);
    const fz = z - Math.sin(rotY) * (flagW * 0.52);
    this.cbox('accent', flagW, flagH, 0.024, 0.006, fx, y + poleH - flagH * 0.52, fz, 0, rotY, 0);
    // Gold crossbar
    this.cyl('bronzeGold', 0.012, 0.012, flagW * 1.15, 6, fx, y + poleH - 0.015, fz, 0, rotY, Math.PI / 2);
    return this;
  }

  build() {
    const out = {};
    for (const [name, bucket] of this.parts) {
      const meshes = [];
      for (const [mat, geos] of bucket) {
        const uvScale = UV_SCALE[mat] ?? UV_SCALE.default;
        const noAO = NO_AO.has(mat);
        const norm = geos.map((g) => {
          const gg = g.index ? g.toNonIndexed() : g;
          for (const k of Object.keys(gg.attributes)) {
            if (k !== 'position' && k !== 'normal') gg.deleteAttribute(k);
          }
          if (!gg.attributes.normal) gg.computeVertexNormals();
          this._bake(gg, uvScale, noAO);
          return gg;
        });
        const merged = mergeGeometries(norm, false);
        merged.computeBoundingSphere();
        meshes.push({ mat, geo: merged });
      }
      out[name] = { meshes, ...this.partDefs.get(name) };
    }
    return out;
  }

  _bake(g, uvScale, noAO) {
    const pos = g.attributes.position;
    const nor = g.attributes.normal;
    const n = pos.count;
    const uv = new Float32Array(n * 2);
    const col = new Float32Array(n * 3);
    const aoH = this.aoHeight;
    for (let i = 0; i < n; i += 3) {
      const nx = Math.abs(nor.getX(i) + nor.getX(i + 1) + nor.getX(i + 2));
      const ny = Math.abs(nor.getY(i) + nor.getY(i + 1) + nor.getY(i + 2));
      const nz = Math.abs(nor.getZ(i) + nor.getZ(i + 1) + nor.getZ(i + 2));
      const axis = nx >= ny && nx >= nz ? 0 : ny >= nz ? 1 : 2;
      for (let k = 0; k < 3; k++) {
        const j = i + k;
        const px = pos.getX(j), py = pos.getY(j), pz = pos.getZ(j);
        let u, v;
        if (axis === 0) { u = pz; v = py; } else if (axis === 1) { u = px; v = pz; } else { u = px; v = py; }
        uv[j * 2] = u * uvScale;
        uv[j * 2 + 1] = v * uvScale;
        if (noAO) {
          col[j * 3] = col[j * 3 + 1] = col[j * 3 + 2] = 1;
        } else {
          const ny2 = nor.getY(j);
          let ao = 0.62 + 0.38 * smooth(0.0, aoH, py);
          ao *= 0.82 + 0.18 * (ny2 * 0.5 + 0.5);
          ao = Math.pow(Math.max(0, Math.min(1, ao)), 1.18);
          const up = Math.max(0, ny2);
          col[j * 3] = ao;
          col[j * 3 + 1] = ao * (1 - 0.03 * up);
          col[j * 3 + 2] = ao * (1 - 0.09 * up);
        }
      }
    }
    g.setAttribute('uv', new THREE.BufferAttribute(uv, 2));
    g.setAttribute('color', new THREE.BufferAttribute(col, 3));
  }
}

function instantiateBuilder(b) {
  const tpl = b.build();
  const root = new THREE.Group();
  const parts = {};
  for (const pname of Object.keys(tpl)) {
    parts[pname] = pname === 'body' ? root : new THREE.Group();
  }
  for (const [pname, pdef] of Object.entries(tpl)) {
    const g = parts[pname];
    if (pname !== 'body') {
      const parent = parts[pdef.parent] || root;
      const pp = tpl[pdef.parent]?.pivot || [0, 0, 0];
      const pv = pdef.pivot;
      g.position.set(
        pv[0] - (pdef.parent === 'body' ? 0 : pp[0]),
        pv[1] - (pdef.parent === 'body' ? 0 : pp[1]),
        pv[2] - (pdef.parent === 'body' ? 0 : pp[2]),
      );
      parent.add(g);
    }
    for (const { mat: matName, geo } of pdef.meshes) {
      const mat = getMat(matName);
      const mesh = new THREE.Mesh(geo, mat);
      if (pname !== 'body') {
        mesh.position.set(-pdef.pivot[0], -pdef.pivot[1], -pdef.pivot[2]);
      }
      mesh.castShadow = true;
      mesh.receiveShadow = true;
      mesh.userData.baseMat = mat;
      mesh.userData.matName = matName;
      mesh.userData.isHouseMask = (matName === 'accent' || matName === 'accentGlow');
      g.add(mesh);
    }
  }
  return { root, parts };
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

// ===========================================================================
// AUTHENTIC DUNE II (CLASSIC PC & MEGA DRIVE) 3D BUILDING MODELS — ALL 17!
// ===========================================================================

// 1. PALACE (3x3, 432x432) — Grand Imperial Arrakis Sandstone & Hammered Gold Citadel!
function buildPalace() {
  const b = new Builder({ aoHeight: 0.36 });
  const Y0 = 0.11;
  // Fortified sandstone base terrace
  b.foundation(3, 3, 'sandstoneDark', 'concreteDark', false);
  // Recessed inner stone courtyard floor
  b.cbox('sandstone', 2.74, 0.08, 2.74, 0.02, 1.5, Y0 + 0.04, 1.5);
  b.box('concreteDark', 2.40, 0.02, 2.40, 1.5, Y0 + 0.085, 1.5);
  // Imperial house-colored courtyard carpet runner & border mosaic leading up to the central stairs
  b.cbox('accent', 0.56, 0.020, 1.00, 0.005, 1.5, Y0 + 0.095, 2.28);
  b.cbox('bronzeGold', 0.64, 0.012, 1.04, 0.004, 1.5, Y0 + 0.09, 2.28);
  // Tasteful house-colored heraldic parapet banners inlaid along N, W, E, S curtain walls
  b.cbox('accent', 1.16, 0.045, 0.14, 0.008, 1.50, Y0 + 0.39, 0.22);
  b.cbox('accent', 0.14, 0.045, 0.88, 0.008, 0.22, Y0 + 0.39, 1.32);
  b.cbox('accent', 0.14, 0.045, 0.88, 0.008, 2.78, Y0 + 0.39, 1.32);
  b.cbox('accent', 0.62, 0.045, 0.14, 0.008, 0.62, Y0 + 0.39, 2.78);
  b.cbox('accent', 0.62, 0.045, 0.14, 0.008, 2.38, Y0 + 0.39, 2.78);

  // Outer crenellated sandstone perimeter walls (with grand open front gateway)
  // Back wall (N)
  b.cbox('sandstone', 2.70, 0.34, 0.24, 0.025, 1.5, Y0 + 0.21, 0.20);
  // Left & Right curtain walls (W & E)
  b.cbox('sandstone', 0.24, 0.34, 2.50, 0.025, 0.20, Y0 + 0.21, 1.50);
  b.cbox('sandstone', 0.24, 0.34, 2.50, 0.025, 2.80, Y0 + 0.21, 1.50);
  // Front perimeter walls flanking grand entrance gate
  b.cbox('sandstone', 0.88, 0.34, 0.24, 0.025, 0.62, Y0 + 0.21, 2.78);
  b.cbox('sandstone', 0.88, 0.34, 0.24, 0.025, 2.38, Y0 + 0.21, 2.78);

  // Crenellated merlons along outer battlements
  for (let i = 0; i < 9; i++) {
    const x = 0.30 + i * 0.30;
    b.cbox('sandstoneDark', 0.14, 0.09, 0.16, 0.01, x, Y0 + 0.41, 0.18);
  }
  for (let i = 0; i < 8; i++) {
    const z = 0.44 + i * 0.30;
    b.cbox('sandstoneDark', 0.16, 0.09, 0.14, 0.01, 0.18, Y0 + 0.41, z);
    b.cbox('sandstoneDark', 0.16, 0.09, 0.14, 0.01, 2.82, Y0 + 0.41, z);
  }
  // Grand recessed entrance arch & stepped stairs at South front
  b.cbox('sandstone', 0.24, 0.50, 0.36, 0.02, 1.06, Y0 + 0.31, 2.74);
  b.cbox('sandstone', 0.24, 0.50, 0.36, 0.02, 1.94, Y0 + 0.31, 2.74);
  b.cbox('sandstoneDark', 1.12, 0.14, 0.30, 0.015, 1.50, Y0 + 0.56, 2.74);
  // Crisp house-colored gate crest lintel
  b.cbox('accent', 0.78, 0.09, 0.22, 0.01, 1.50, Y0 + 0.58, 2.78);
  b.cbox('bronzeGold', 0.22, 0.12, 0.24, 0.01, 1.50, Y0 + 0.60, 2.80);
  // Stepped front stairs
  b.cbox('sandstone', 0.72, 0.04, 0.24, 0.008, 1.50, Y0 + 0.10, 2.78);
  b.cbox('sandstone', 0.68, 0.07, 0.18, 0.008, 1.50, Y0 + 0.12, 2.66);

  // Arched sandstone colonnade walkways connecting the 4 corner dome bastions to the central drum
  const bastions = [
    [0.54, 0.64], [2.46, 0.64], [0.54, 2.04], [2.46, 2.04],
  ];
  for (const [bx, bz] of bastions) {
    // Diagonal connecting sandstone colonnade bridge into central drum
    const mx = (bx + 1.5) * 0.5, mz = (bz + 1.30) * 0.5;
    const ang = Math.atan2(1.30 - bz, 1.5 - bx);
    b.cbox('sandstone', 1.08, 0.38, 0.32, 0.02, mx, Y0 + 0.28, mz, 0, -ang, 0);
    b.cbox('bronzeDark', 1.06, 0.04, 0.36, 0.008, mx, Y0 + 0.48, mz, 0, -ang, 0);
    // House-colored heraldic awning stripe inlaid along each bridge roof
    b.cbox('accent', 0.66, 0.030, 0.20, 0.006, mx, Y0 + 0.51, mz, 0, -ang, 0);

    // Octagonal stepped sandstone corner bastion tower
    b.cyl('sandstoneDark', 0.42, 0.46, 0.26, 8, bx, Y0 + 0.21, bz, 0, Math.PI / 8, 0);
    b.cyl('sandstone', 0.36, 0.39, 0.34, 8, bx, Y0 + 0.49, bz, 0, Math.PI / 8, 0);
    // Crisp house-colored enameled collar ring under subsidiary dome
    b.cyl('accent', 0.39, 0.39, 0.095, 8, bx, Y0 + 0.65, bz, 0, Math.PI / 8, 0);
    b.cyl('bronzeDark', 0.40, 0.38, 0.06, 12, bx, Y0 + 0.72, bz);
    // Iconic smaller hammered golden-bronze dome (matching md_originals.png!)
    b.ribbedDome('bronzeGold', 'bronzeDark', 0.30, 0.88, 8, bx, Y0 + 0.74, bz);
  }

  // MASSIVE CENTRAL IMPERIAL OCTAGONAL DRUM + HUGE GOLDEN-BRONZE RIBBED DOME!
  const cx = 1.50, cz = 1.30;
  b.cyl('sandstoneDark', 0.94, 1.00, 0.28, 8, cx, Y0 + 0.22, cz, 0, Math.PI / 8, 0);
  b.cyl('sandstone', 0.84, 0.88, 0.46, 12, cx, Y0 + 0.56, cz);
  // Arched recessed colonnade pilasters around the central drum
  for (let i = 0; i < 12; i++) {
    const a = (i / 12) * Math.PI * 2;
    const px = cx + Math.cos(a) * 0.85;
    const pz = cz + Math.sin(a) * 0.85;
    b.cbox('sandstoneDark', 0.10, 0.42, 0.12, 0.01, px, Y0 + 0.56, pz, 0, -a, 0);
    const a2 = ((i + 0.5) / 12) * Math.PI * 2;
    b.box('pit', 0.06, 0.22, 0.14, cx + Math.cos(a2) * 0.83, Y0 + 0.58, cz + Math.sin(a2) * 0.83, 0, -a2, 0);
  }
  // Crisp house-colored imperial cornice band & bronze molding around main dome drum
  b.cyl('accent', 0.88, 0.88, 0.12, 16, cx, Y0 + 0.80, cz);
  b.cyl('bronzeDark', 0.90, 0.87, 0.07, 24, cx, Y0 + 0.89, cz);
  // HUGE CENTRAL RIBBED HAMMERED-GOLD IMPERIAL DOME!
  b.ribbedDome('bronzeGold', 'bronzeDark', 0.75, 0.92, 12, cx, Y0 + 0.92, cz);

  // Four proud imperial house-colored banners flanking the entrance & side walls
  b.banner(0.84, Y0 + 0.40, 2.74, 0.52, 0.24, 0.30, 0.22);
  b.banner(2.16, Y0 + 0.40, 2.74, 0.52, 0.24, 0.30, -0.22);
  b.banner(0.24, Y0 + 0.40, 1.32, 0.48, 0.22, 0.26, 0.15);
  b.banner(2.76, Y0 + 0.40, 1.32, 0.48, 0.22, 0.26, -0.15);

  // Twin entrance braziers (glow in frame 3)
  b.cyl('bronzeDark', 0.08, 0.06, 0.14, 8, 1.18, Y0 + 0.17, 2.52);
  b.cyl('bronzeDark', 0.08, 0.06, 0.14, 8, 1.82, Y0 + 0.17, 2.52);
  return b;
}

// 2. CONSTRUCTION YARD (2x2, 288x288) — Authentic Dune II Open Fabrication Yard + Diagonal Truss Crane!
//    (ZERO C&C gold dome!)
function buildConstructionYard() {
  const b = new Builder({ aoHeight: 0.26 });
  const Y0 = 0.11;
  b.foundation(2, 2, 'concreteDark', 'steelDark', true);

  // Recessed dark steel/grate fabrication pit occupying center & bottom-right
  b.box('pit', 1.24, 0.02, 1.24, 1.18, Y0 + 0.01, 1.18);
  b.box('grate', 1.16, 0.024, 1.16, 1.18, Y0 + 0.02, 1.18);
  // Yellow-black hazard safety border framing the fabrication pit
  b.box('hazard', 1.28, 0.025, 0.06, 1.18, Y0 + 0.032, 0.56);
  b.box('hazard', 1.28, 0.025, 0.06, 1.18, Y0 + 0.032, 1.80);
  b.box('hazard', 0.06, 0.025, 1.28, 0.56, Y0 + 0.032, 1.18);
  b.box('hazard', 0.06, 0.025, 1.28, 1.80, Y0 + 0.032, 1.18);

  // Left & Top open industrial steel/ochre fabrication girder frame (matching md_originals.png!)
  // Left heavy steel bay wall + ribbed ochre-bronze industrial housings
  b.cbox('steel', 0.42, 0.34, 1.62, 0.025, 0.30, Y0 + 0.18, 1.00);
  b.cbox('bronzeDark', 0.36, 0.06, 0.44, 0.01, 0.30, Y0 + 0.37, 0.44);
  b.cbox('bronzeDark', 0.36, 0.06, 0.44, 0.01, 0.30, Y0 + 0.37, 1.00);
  // Exposed vertical & overhead steel girder framework along top edge
  b.cbox('steel', 1.12, 0.28, 0.36, 0.02, 0.92, Y0 + 0.15, 0.28);
  for (let i = 0; i < 4; i++) {
    const x = 0.44 + i * 0.28;
    b.cbox('craneYellow', 0.06, 0.14, 0.34, 0.008, x, Y0 + 0.34, 0.28);
  }
  b.beam('steelLight', [0.22, Y0 + 0.40, 0.28], [1.34, Y0 + 0.40, 0.28], 0.032, 6);
  b.beam('steelLight', [0.22, Y0 + 0.40, 0.28], [0.22, Y0 + 0.40, 1.72], 0.032, 6);

  // Armored control bunker at bottom-left with crisp house-colored roof stripe & faction badge!
  b.cbox('steelDark', 0.52, 0.38, 0.48, 0.025, 0.36, Y0 + 0.20, 1.62);
  b.cbox('accent', 0.46, 0.055, 0.40, 0.01, 0.36, Y0 + 0.40, 1.62);
  b.cbox('glass', 0.10, 0.09, 0.24, 0.01, 0.61, Y0 + 0.28, 1.62);
  // Crisp house-colored trim stripes along left gantry & top bulkhead (~14% total)
  b.cbox('accent', 0.16, 0.045, 0.96, 0.008, 0.40, Y0 + 0.37, 0.82);
  b.cbox('accent', 0.64, 0.045, 0.14, 0.008, 0.88, Y0 + 0.31, 0.42);
  b.cbox('accent', 0.22, 0.04, 0.22, 0.008, 1.68, Y0 + 0.19, 1.48);

  // Half-assembled heavy armored module/chassis sitting on the fabrication jig (center-bottom)
  b.cbox('steelDark', 0.54, 0.12, 0.40, 0.015, 1.06, Y0 + 0.09, 1.44);
  b.cbox('craneYellow', 0.46, 0.12, 0.30, 0.015, 1.06, Y0 + 0.19, 1.44);
  b.cbox('steelLight', 0.24, 0.08, 0.22, 0.01, 1.02, Y0 + 0.28, 1.44);
  // Supply crates & pipes on right apron
  b.cbox('sandstoneDark', 0.22, 0.16, 0.22, 0.015, 1.68, Y0 + 0.10, 1.48);
  b.cbox('steelLight', 0.20, 0.14, 0.26, 0.015, 1.68, Y0 + 0.09, 1.06);
  b.pipe('metal', [[0.52, Y0 + 0.16, 0.50], [0.52, Y0 + 0.16, 1.24], [0.76, Y0 + 0.16, 1.24]], 0.032, 8);

  // ICONIC DIAGONAL TRUSS-BOOM CRANE mounted at Upper-Right (1.62, 0.40)!
  // Base pedestal
  b.cyl('steelDark', 0.24, 0.28, 0.24, 12, 1.62, Y0 + 0.12, 0.40);
  b.cyl('hazard', 0.25, 0.25, 0.06, 12, 1.62, Y0 + 0.25, 0.40);

  // Rotating crane part (animates between frames 2 & 3!)
  b.part('crane', [1.62, Y0 + 0.28, 0.40]);
  // Turret house + counterweight (with house-color emblem panel!)
  b.cbox('steel', 0.34, 0.24, 0.30, 0.02, 1.62, Y0 + 0.40, 0.40, 0, Math.PI / 4, 0);
  b.cbox('accent', 0.26, 0.06, 0.26, 0.008, 1.62, Y0 + 0.54, 0.40, 0, Math.PI / 4, 0);
  // Long open-lattice yellow-steel truss boom extending diagonally down-left (-X, +Z)!
  const pStart = [1.56, Y0 + 0.48, 0.46];
  const pEnd = [0.84, Y0 + 0.92, 1.18];
  const off = [0.065, 0.065]; // width perpendicular to diagonal
  // 4 corner boom chords
  const d00 = [pStart[0] - off[0], pStart[1], pStart[2] - off[1]];
  const d01 = [pStart[0] + off[0], pStart[1], pStart[2] + off[1]];
  const d10 = [pEnd[0] - off[0] * 0.65, pEnd[1], pEnd[2] - off[1] * 0.65];
  const d11 = [pEnd[0] + off[0] * 0.65, pEnd[1], pEnd[2] + off[1] * 0.65];
  const u0 = [pStart[0], pStart[1] + 0.14, pStart[2]];
  const u1 = [pEnd[0], pEnd[1] + 0.10, pEnd[2]];
  b.beam('craneYellow', d00, d10, 0.024, 6);
  b.beam('craneYellow', d01, d11, 0.024, 6);
  b.beam('craneYellow', u0, u1, 0.024, 6);
  // Truss cross-struts
  for (let i = 0; i <= 5; i++) {
    const t = i / 5;
    const lx = d00[0] + (d10[0] - d00[0]) * t, ly = d00[1] + (d10[1] - d00[1]) * t, lz = d00[2] + (d10[2] - d00[2]) * t;
    const rx = d01[0] + (d11[0] - d01[0]) * t, ry = d01[1] + (d11[1] - d01[1]) * t, rz = d01[2] + (d11[2] - d01[2]) * t;
    const ux = u0[0] + (u1[0] - u0[0]) * t, uy = u0[1] + (u1[1] - u0[1]) * t, uz = u0[2] + (u1[2] - u0[2]) * t;
    b.beam('steelDark', [lx, ly, lz], [rx, ry, rz], 0.013, 5);
    b.beam('steelDark', [lx, ly, lz], [ux, uy, uz], 0.013, 5);
    b.beam('steelDark', [rx, ry, rz], [ux, uy, uz], 0.013, 5);
  }
  // Hoist cable & heavy hook block hanging down over the chassis
  b.beam('metal', [pEnd[0], pEnd[1], pEnd[2]], [pEnd[0], Y0 + 0.42, pEnd[2]], 0.012, 5);
  b.cbox('hazard', 0.11, 0.09, 0.11, 0.01, pEnd[0], Y0 + 0.40, pEnd[2]);
  return b;
}

// 3. WINDTRAP (2x2, 288x288) — Iconic 3 Curved Hooded Wind-Catcher Cowls + Glowing Cyan Turbine Shafts!
function buildWindtrap() {
  const b = new Builder({ aoHeight: 0.28 });
  const Y0 = 0.11;
  // Warm ochre/terracotta tiled Dune II windtrap courtyard foundation!
  b.foundation(2, 2, 'terracotta', 'sandstoneDark', false);

  // Recessed tiled courtyard grooves (matching md_originals.png warm reddish-ochre masonry!)
  b.cbox('sandstoneDark', 1.84, 0.06, 1.84, 0.015, 1.0, Y0 + 0.03, 1.0);
  b.box('terracotta', 1.72, 0.03, 1.72, 1.0, Y0 + 0.06, 1.0);
  // Crisp structural stone divider channels across the deck
  b.box('sandstoneDark', 1.72, 0.036, 0.055, 1.0, Y0 + 0.072, 0.98);
  b.box('sandstoneDark', 0.055, 0.036, 1.72, 0.98, Y0 + 0.072, 1.0);
  // Perimeter beveled coping wall
  b.cbox('sandstone', 1.88, 0.12, 0.10, 0.015, 1.0, Y0 + 0.08, 0.09);
  b.cbox('sandstone', 1.88, 0.12, 0.10, 0.015, 1.0, Y0 + 0.08, 1.91);
  b.cbox('sandstone', 0.10, 0.12, 1.88, 0.015, 0.09, Y0 + 0.08, 1.0);
  b.cbox('sandstone', 0.10, 0.12, 1.88, 0.015, 1.91, Y0 + 0.08, 1.0);

  // Crisp tasteful house-colored faction trim strips along perimeter coping & power junction (~13%)
  b.cbox('accent', 0.84, 0.045, 0.10, 0.008, 1.40, Y0 + 0.145, 0.10);
  b.cbox('accent', 0.10, 0.045, 0.84, 0.008, 0.10, Y0 + 0.145, 1.40);
  b.cbox('accent', 0.48, 0.045, 0.10, 0.008, 1.56, Y0 + 0.145, 1.90);
  // Compact condenser junction box at bottom-left
  b.cbox('steelDark', 0.38, 0.18, 0.38, 0.02, 0.38, Y0 + 0.15, 1.58);
  b.cbox('accent', 0.30, 0.045, 0.30, 0.008, 0.38, Y0 + 0.25, 1.58);

  // Helper to build one iconic Dune II semicircular hooded wind-catcher cowl!
  // Open mouth faces SOUTH-EAST (+X, +Z) directly toward the camera so the deep
  // recessed electric-blue/cyan turbine intake shaft is unmistakably visible!
  const addCowl = (cx, cz) => {
    const r = 0.37;
    const baseY = Y0 + 0.08;
    // Recessed dark octagonal turbine intake pit directly under & in front of the hood
    b.cyl('steelDark', r * 0.98, r * 1.04, 0.09, 20, cx, baseY + 0.035, cz);
    b.cyl('pit', r * 0.84, r * 0.84, 0.10, 18, cx, baseY + 0.04, cz);

    // Three.js SphereGeometry theta=0 is at (+X, 0), theta=PI/2 is at (0, -Z),
    // theta=PI is at (-X, 0), theta=3*PI/2 is at (0, +Z).
    // We want the SOLID curved bronze hood on the NW back (-X, -Z: theta ~ PI/4 to 5*PI/4)
    // and the WIDE OPEN MOUTH facing SE (+X, +Z: theta ~ 5*PI/4 to 9*PI/4)!
    // So rotateY = +Math.PI/4 puts phiStart=0 -> (-Z/+X) through (-X,-Z) to (-X/+Z)!
    // Let's construct explicitly: phiStart=0, phiLength=Math.PI*1.12, rotated around Y by +0.68*Math.PI
    // Wait: let's verify exact Three.js SphereGeometry coordinates:
    //   x = -r * cos(phi) * sin(theta), z = r * sin(phi) * sin(theta)
    //   At phi = 0: (-r, 0) = -X.
    //   At phi = PI/2: (0, +r) = +Z.
    //   At phi = PI: (+r, 0) = +X.
    //   At phi = 3*PI/2: (0, -r) = -Z.
    // So to cover NW (-X, -Z) through N (0, -Z) and W (-X, 0) and leave SE (+X, +Z) WIDE OPEN:
    //   Cover phi from -0.65*PI (SW-W) through -0.25*PI (NW) to +0.15*PI? Wait:
    //   phi=0 is -X (West). phi=3*PI/2 (-PI/2) is -Z (North).
    //   So NW is phi = -PI/4 (= 1.75*PI)!
    //   Covering phi from 1.15*PI (ESE? No: PI is +X, 1.5*PI is -Z, 2*PI is -X, 0.5*PI is +Z!)
    //   YES! Let's check:
    //     phi = 0.0*PI -> (-1,  0) West
    //     phi = 0.5*PI -> ( 0, +1) South
    //     phi = 1.0*PI -> (+1,  0) East
    //     phi = 1.5*PI -> ( 0, -1) North
    //   Therefore SE (+X, +Z) is centered at phi = 0.75*PI!
    //   Therefore NW (-X, -Z) hood should span phi from 1.18*PI to 2.32*PI (length = 1.14*PI)!
    const phiStart = Math.PI * 1.18;
    const phiLen = Math.PI * 1.14;
    const hoodGeo = new THREE.SphereGeometry(r, 22, 12, phiStart, phiLen, 0, Math.PI * 0.56);
    b.add('bronzeGold', hoodGeo, cx, baseY + 0.14, cz, 0, 0, 0, 1.0, 1.12, 1.0);

    // Matching curved bronze lower collar wall along the exact same NW arc
    // Note: CylinderGeometry uses x = r * sin(theta), z = r * cos(theta)
    //   theta = 0 -> (0, +1) South, PI/2 -> (+1, 0) East, PI -> (0, -1) North, 3*PI/2 -> (-1, 0) West!
    //   So NW (-X, -Z) is theta = 1.25*PI! Span theta from 0.68*PI to 1.82*PI (length = 1.14*PI)!
    const wallGeo = new THREE.CylinderGeometry(r * 0.99, r * 1.03, 0.24, 20, 1, false, Math.PI * 0.68, Math.PI * 1.14);
    b.add('bronzeDark', wallGeo, cx, baseY + 0.14, cz);

    // Raised bronze meridian stiffening ribs arching over the NW hood crown
    for (const a of [Math.PI * 1.0, Math.PI * 1.25, Math.PI * 1.5]) {
      // Direction vector in XZ toward NW: (-cos, -sin) -> let's use direct angle where 1.25*PI = (-0.707, -0.707)
      const dx = Math.cos(a), dz = Math.sin(a);
      b.beam('bronzeDark',
        [cx + dx * (r * 0.98), baseY + 0.14, cz + dz * (r * 0.98)],
        [cx + dx * (r * 0.20), baseY + 0.52, cz + dz * (r * 0.20)],
        0.025, 6);
    }

    // Crisp house-colored heraldic chevron plate on the upper-NW crown of each hood
    b.cbox('accent', 0.20, 0.055, 0.13, 0.008, cx - 0.13, baseY + 0.48, cz - 0.13, 0, -Math.PI / 4, 0);

    // Sculpted bronze intake lip frame at the SE mouth + visible recessed turbine louver slats!
    b.cbox('bronzeDark', 0.055, 0.24, 0.055, 0.008, cx + 0.29, baseY + 0.14, cz - 0.18);
    b.cbox('bronzeDark', 0.055, 0.24, 0.055, 0.008, cx - 0.18, baseY + 0.14, cz + 0.29);

    // Visible glowing electric-blue/cyan turbine condenser core right inside the open SE mouth!
    const mx = cx + 0.10, mz = cz + 0.10;
    b.cyl('steelDark', 0.16, 0.18, 0.06, 16, mx, baseY + 0.08, mz);
    b.cyl('glowCyan', 0.125, 0.135, 0.14, 16, mx, baseY + 0.13, mz);
    b.torus('steelLight', 0.15, 0.022, mx, baseY + 0.16, mz, Math.PI / 2, 0, 0, 16, 6);
  };

  // Classic 3-cowl Dune II Windtrap triangle layout (exact md_originals.png!)
  addCowl(0.54, 0.54);
  addCowl(1.44, 0.84);
  addCowl(1.02, 1.48);

  // Connecting condenser pipes between cowls
  b.pipe('metal', [[0.56, Y0 + 0.14, 0.90], [0.56, Y0 + 0.14, 1.38], [0.76, Y0 + 0.14, 1.44]], 0.028, 8);
  b.pipe('metal', [[0.92, Y0 + 0.14, 0.56], [1.26, Y0 + 0.14, 0.56]], 0.028, 8);
  return b;
}

// 4. REFINERY (3x2, 432x288) — Riveted Steel Spice Processing Complex (Left) + Grated Harvester Bay (Right)!
function buildRefinery() {
  const b = new Builder({ aoHeight: 0.30 });
  const Y0 = 0.11;
  b.foundation(3, 2, 'concreteDark', 'steelDark', false);

  // LEFT/CENTER: Heavy battleship-gray riveted steel spice processing complex (x = 0.08..2.02)
  b.cbox('steelDark', 1.94, 0.16, 1.82, 0.02, 1.04, Y0 + 0.08, 1.00);
  // Central horizontal armored refinery hall & separator deck
  b.cbox('steel', 1.18, 0.42, 0.92, 0.03, 1.36, Y0 + 0.30, 0.94);
  b.cbox('steelLight', 0.96, 0.10, 0.72, 0.02, 1.36, Y0 + 0.54, 0.94);
  // Raised armored ribs across separator roof
  for (let i = 0; i < 4; i++) {
    b.cbox('steelDark', 0.10, 0.06, 0.78, 0.01, 0.96 + i * 0.26, Y0 + 0.58, 0.94);
  }
  // Twin large vertical cylindrical steel distillation/cracking tanks on the left (matching md_originals.png!)
  for (const [tx, tz, r] of [[0.52, 0.56, 0.34], [0.52, 1.40, 0.36]]) {
    b.cyl('steel', r, r * 1.04, 0.50, 18, tx, Y0 + 0.34, tz);
    b.cyl('steelDark', r * 1.05, r * 1.05, 0.06, 18, tx, Y0 + 0.26, tz);
    b.cyl('steelDark', r * 1.05, r * 1.05, 0.06, 18, tx, Y0 + 0.48, tz);
    b.hemi('steelLight', r * 0.92, tx, Y0 + 0.58, tz, 18, 0.45);
    // Top pressure valve cap & bronze spice viewport
    b.cyl('bronzeDark', 0.09, 0.11, 0.08, 10, tx, Y0 + 0.72, tz);
    b.cyl('spice', 0.055, 0.055, 0.09, 10, tx, Y0 + 0.73, tz);
  }
  // Overhead heavy steel spice transfer pipelines linking tanks -> separator -> unloading hopper
  b.pipe('metal', [[0.52, Y0 + 0.62, 0.56], [1.00, Y0 + 0.62, 0.56], [1.00, Y0 + 0.56, 0.80]], 0.048, 8);
  b.pipe('metal', [[0.52, Y0 + 0.62, 1.40], [1.00, Y0 + 0.62, 1.40], [1.00, Y0 + 0.56, 1.12]], 0.048, 8);
  b.pipe('metal', [[1.62, Y0 + 0.56, 0.72], [2.04, Y0 + 0.56, 0.72], [2.04, Y0 + 0.36, 0.72]], 0.052, 8);
  b.pipe('metal', [[1.62, Y0 + 0.56, 1.18], [2.04, Y0 + 0.56, 1.18], [2.04, Y0 + 0.36, 1.18]], 0.052, 8);

  // Armored upper control tower & exhaust stacks (top-center)
  b.cbox('steelDark', 0.58, 0.34, 0.42, 0.02, 1.46, Y0 + 0.28, 0.32);
  b.cbox('glass', 0.36, 0.08, 0.12, 0.01, 1.46, Y0 + 0.38, 0.50);
  // Crisp house-colored faction accent bands (~13% — trim stripes & control roof, NOT whole building!)
  b.cbox('accent', 0.56, 0.055, 0.34, 0.01, 1.46, Y0 + 0.47, 0.32);
  b.cbox('accent', 1.06, 0.048, 0.24, 0.008, 1.36, Y0 + 0.61, 0.94);
  b.cbox('accent', 0.68, 0.05, 0.22, 0.008, 1.36, Y0 + 0.22, 1.66);
  b.cyl('accent', 0.355, 0.355, 0.05, 18, 0.52, Y0 + 0.38, 0.56);
  b.cyl('accent', 0.375, 0.375, 0.05, 18, 0.52, Y0 + 0.38, 1.40);

  // Twin industrial exhaust stacks
  b.cyl('steelDark', 0.075, 0.09, 0.44, 10, 1.06, Y0 + 0.42, 1.66);
  b.cyl('steelDark', 0.075, 0.09, 0.44, 10, 1.72, Y0 + 0.42, 1.66);
  b.torus('bronzeDark', 0.08, 0.018, 1.06, Y0 + 0.62, 1.66, Math.PI / 2, 0, 0, 12, 6);
  b.torus('bronzeDark', 0.08, 0.018, 1.72, Y0 + 0.62, 1.66, Math.PI / 2, 0, 0, 12, 6);

  // RIGHT SIDE: Wide open grated steel Harvester docking bay (x = 2.04..2.92)!
  b.box('pit', 0.86, 0.02, 1.66, 2.47, Y0 + 0.02, 1.00);
  b.box('grate', 0.82, 0.036, 1.62, 2.47, Y0 + 0.04, 1.00);
  // Heavy beveled steel docking guide rails on left, top, and right of bay
  b.cbox('steel', 0.10, 0.16, 1.68, 0.015, 2.03, Y0 + 0.12, 1.00);
  b.cbox('steel', 0.10, 0.16, 1.68, 0.015, 2.91, Y0 + 0.12, 1.00);
  b.cbox('steel', 0.96, 0.18, 0.16, 0.015, 2.47, Y0 + 0.13, 0.16);
  // Yellow-black hazard threshold at bottom entry & top bumper
  b.box('hazard', 0.80, 0.03, 0.09, 2.47, Y0 + 0.055, 1.82);
  b.box('hazard', 0.78, 0.04, 0.08, 2.47, Y0 + 0.22, 0.16);
  // Overhead spice suction hopper arm extending slightly over the bay
  b.cbox('steelLight', 0.24, 0.26, 0.56, 0.02, 2.06, Y0 + 0.34, 0.94);
  b.cbox('accent', 0.16, 0.045, 0.44, 0.008, 2.06, Y0 + 0.48, 0.94);
  return b;
}

// Detailed authentic Dune II Harvester for Refinery docked frames 8-9!
function buildDockedHarvester() {
  const b = new Builder({ aoHeight: 0.18 });
  // Twin heavy armored steel tracks
  b.cbox('steelDark', 0.14, 0.15, 0.84, 0.02, -0.24, 0.08, 0);
  b.cbox('steelDark', 0.14, 0.15, 0.84, 0.02, +0.24, 0.08, 0);
  // Wide heavy armored harvester hull (steel + spice bin + house-colored cab stripe!)
  b.cbox('steel', 0.44, 0.20, 0.88, 0.03, 0, 0.16, 0);
  // Forward armored cab (facing South/+Z)
  b.cbox('accent', 0.38, 0.14, 0.28, 0.025, 0, 0.28, 0.24);
  b.cbox('glass', 0.30, 0.06, 0.08, 0.01, 0, 0.31, 0.36);
  // Rear spice storage hopper brimming with melange!
  b.cbox('steelDark', 0.40, 0.18, 0.46, 0.02, 0, 0.28, -0.18);
  b.cbox('spice', 0.30, 0.08, 0.36, 0.02, 0, 0.37, -0.18);
  // Twin side house-color trim panels
  b.cbox('accent', 0.05, 0.10, 0.56, 0.008, -0.22, 0.23, -0.05);
  b.cbox('accent', 0.05, 0.10, 0.56, 0.008, +0.22, 0.23, -0.05);
  return b;
}

// 5. HEAVY FACTORY (3x2, 432x288) — Classic Riveted Gray-Steel Armored L-Hangar + Open Rollout Bay!
//    (ZERO white slatted C&C roof!)
function buildHeavyFactory() {
  const b = new Builder({ aoHeight: 0.32 });
  const Y0 = 0.11;
  b.foundation(3, 2, 'concreteDark', 'steelDark', false);

  // Open concrete & grated steel vehicle rollout bay at bottom-right (x = 1.38..2.88, z = 0.94..1.88)
  b.box('concrete', 1.48, 0.03, 0.94, 2.13, Y0 + 0.02, 1.41);
  b.box('grate', 1.24, 0.036, 0.72, 2.13, Y0 + 0.035, 1.41);
  // Yellow-black hazard threshold along rollout apron
  b.box('hazard', 1.36, 0.025, 0.07, 2.13, Y0 + 0.048, 1.82);
  b.box('hazard', 0.07, 0.025, 0.78, 2.84, Y0 + 0.048, 1.41);

  // MASSIVE RIVETED GRAY-STEEL HANGAR (Upper 3x1 + Left 1.35x1 inverted-L silhouette from md_originals.png!)
  // Upper full-width heavy armored main hall
  b.cbox('steel', 2.74, 0.54, 0.88, 0.04, 1.50, Y0 + 0.28, 0.54);
  // Sloped upper armored superstructure roof deck
  b.cbox('steelLight', 2.48, 0.14, 0.66, 0.035, 1.50, Y0 + 0.58, 0.52);
  // Left heavy armored wing extending to bottom-left
  b.cbox('steel', 1.24, 0.46, 0.94, 0.04, 0.74, Y0 + 0.24, 1.38);
  b.cbox('steelLight', 1.02, 0.12, 0.76, 0.03, 0.74, Y0 + 0.50, 1.38);

  // Heavy structural steel transverse armor ribs across the main hangar roof
  for (let i = 0; i < 6; i++) {
    const x = 0.34 + i * 0.46;
    b.cbox('steelDark', 0.11, 0.10, 0.74, 0.015, x, Y0 + 0.62, 0.52);
  }
  // Heavy angled armor buttresses along top & left perimeter
  for (let i = 0; i < 5; i++) {
    b.cbox('steelDark', 0.14, 0.40, 0.14, 0.015, 0.36 + i * 0.56, Y0 + 0.20, 0.12);
  }
  // Twin circular heavy exhaust vents / turbine housings on upper-left roof (classic md_originals.png!)
  for (const [vx, vz] of [[0.56, 0.52], [0.56, 1.32]]) {
    b.cyl('steelDark', 0.24, 0.27, 0.14, 16, vx, Y0 + 0.64, vz);
    b.cyl('pit', 0.17, 0.17, 0.15, 14, vx, Y0 + 0.65, vz);
    b.box('steelLight', 0.32, 0.03, 0.04, vx, Y0 + 0.70, vz);
    b.box('steelLight', 0.04, 0.03, 0.32, vx, Y0 + 0.70, vz);
  }
  // Heavy exhaust smoke stacks & hydraulic manifold pipes
  b.cyl('steelDark', 0.08, 0.10, 0.42, 10, 2.66, Y0 + 0.74, 0.34);
  b.cyl('steelDark', 0.08, 0.10, 0.42, 10, 2.40, Y0 + 0.74, 0.34);
  b.pipe('metal', [[0.84, Y0 + 0.60, 0.52], [1.20, Y0 + 0.60, 0.52], [1.20, Y0 + 0.52, 1.06]], 0.042, 8);

  // Recessed armored tank rollout bay doorway facing into the bottom-right courtyard
  b.cbox('steelDark', 0.18, 0.38, 0.64, 0.015, 1.38, Y0 + 0.22, 1.38);
  b.box('pit', 0.08, 0.30, 0.52, 1.44, Y0 + 0.18, 1.38);
  // Overhead steel gantry rail spanning over the open rollout bay
  b.cbox('craneYellow', 0.12, 0.08, 0.86, 0.01, 2.08, Y0 + 0.42, 1.40);
  b.beam('steelDark', [1.44, Y0 + 0.40, 1.00], [2.78, Y0 + 0.40, 1.00], 0.035, 6);
  b.beam('steelDark', [2.78, Y0 + 0.04, 1.00], [2.78, Y0 + 0.42, 1.00], 0.042, 6);
  b.beam('steelDark', [2.78, Y0 + 0.04, 1.80], [2.78, Y0 + 0.42, 1.80], 0.042, 6);
  b.beam('steelDark', [2.78, Y0 + 0.40, 1.00], [2.78, Y0 + 0.40, 1.80], 0.035, 6);

  // Crisp tasteful house-colored faction command stripes (~14% — roofline bands + bay header!)
  b.cbox('accent', 1.76, 0.055, 0.24, 0.008, 1.70, Y0 + 0.67, 0.52);
  b.cbox('accent', 0.26, 0.055, 0.72, 0.008, 1.04, Y0 + 0.58, 1.38);
  b.cbox('accent', 0.88, 0.05, 0.14, 0.008, 2.04, Y0 + 0.55, 0.94);
  b.cbox('accent', 0.42, 0.045, 0.12, 0.008, 0.56, Y0 + 0.58, 1.78);
  return b;
}

// 6. LIGHT FACTORY (2x2, 288x288) — Classic Inverted-L Armored Steel Workshop + Rollout Courtyard!
function buildLightFactory() {
  const b = new Builder({ aoHeight: 0.28 });
  const Y0 = 0.11;
  b.foundation(2, 2, 'concreteDark', 'steelDark', false);

  // Open concrete/grate rollout courtyard at bottom-right (x = 0.92..1.88, z = 0.92..1.88)
  b.box('concrete', 0.96, 0.028, 0.96, 1.40, Y0 + 0.02, 1.40);
  b.box('grate', 0.76, 0.034, 0.76, 1.40, Y0 + 0.034, 1.40);
  b.box('hazard', 0.88, 0.024, 0.06, 1.40, Y0 + 0.046, 1.85);
  b.box('hazard', 0.06, 0.024, 0.88, 1.85, Y0 + 0.046, 1.40);

  // Classic inverted-L riveted steel workshop wrapping Top & Left (matching md_originals.png!)
  b.cbox('steel', 1.76, 0.44, 0.76, 0.035, 1.00, Y0 + 0.24, 0.48);
  b.cbox('steelLight', 1.56, 0.10, 0.56, 0.025, 1.00, Y0 + 0.49, 0.48);
  b.cbox('steel', 0.76, 0.40, 1.04, 0.035, 0.48, Y0 + 0.22, 1.34);
  b.cbox('steelLight', 0.56, 0.10, 0.86, 0.025, 0.48, Y0 + 0.45, 1.34);

  // Transverse riveted roof ribs
  for (let i = 0; i < 4; i++) {
    b.cbox('steelDark', 0.09, 0.07, 0.62, 0.01, 0.36 + i * 0.42, Y0 + 0.53, 0.48);
  }
  for (let i = 0; i < 3; i++) {
    b.cbox('steelDark', 0.62, 0.07, 0.09, 0.01, 0.48, Y0 + 0.49, 0.98 + i * 0.34);
  }
  // Exhaust louver vents & pipe conduit
  b.cyl('steelDark', 0.14, 0.16, 0.12, 12, 0.48, Y0 + 0.54, 0.48);
  b.cyl('pit', 0.09, 0.09, 0.13, 10, 0.48, Y0 + 0.545, 0.48);
  b.pipe('metal', [[0.86, Y0 + 0.42, 0.86], [0.86, Y0 + 0.42, 1.66]], 0.032, 8);

  // Recessed armored garage doorway facing into the courtyard
  b.cbox('steelDark', 0.12, 0.32, 0.48, 0.012, 0.88, Y0 + 0.18, 1.36);
  b.box('pit', 0.06, 0.24, 0.38, 0.92, Y0 + 0.15, 1.36);

  // Tasteful house-colored faction stripe along L-roof cornice (~14%)
  b.cbox('accent', 1.24, 0.050, 0.22, 0.008, 1.18, Y0 + 0.56, 0.48);
  b.cbox('accent', 0.22, 0.050, 0.84, 0.008, 0.48, Y0 + 0.52, 1.34);
  return b;
}

// 7. HIGH-TECH FACTORY (3x2, 432x288) — Sleek Ribbed Silver Aerospace Vault + Gear Ring + Launch Pad!
function buildHighTechFactory() {
  const b = new Builder({ aoHeight: 0.32 });
  const Y0 = 0.11;
  b.foundation(3, 2, 'concreteDark', 'steelDark', false);

  // LEFT (x = 0.14..1.04): Sleek curved ribbed silver-steel aerospace hangar vault (matching md_originals.png!)
  b.cbox('steel', 0.88, 0.24, 1.72, 0.03, 0.58, Y0 + 0.12, 1.00);
  // Half-cylinder ribbed fuselage hangar vault running along Z
  b.vault('steelLight', 0.42, 1.60, 22, 0.58, Y0 + 0.24, 1.00, 'z');
  // Sleek transverse structural ribs wrapping over the curved silver vault
  for (let i = 0; i < 6; i++) {
    const z = 0.30 + i * 0.28;
    b.torus('steelDark', 0.428, 0.026, 0.58, Y0 + 0.24, z, 0, 0, 0, 20, 6);
  }
  // Curved observation viewport windows on the vault front/side
  b.cbox('glass', 0.16, 0.12, 0.56, 0.015, 0.58, Y0 + 0.64, 0.58);
  // Crisp house-colored racing stripe along vault crest & side trim (~12%)
  b.cbox('accent', 0.22, 0.05, 1.54, 0.01, 0.58, Y0 + 0.67, 1.00);

  // CENTER (x = 1.04..2.02): Horizontal bridge + iconic circular mechanical gear assembly ring!
  b.cbox('steel', 0.96, 0.34, 0.64, 0.03, 1.52, Y0 + 0.18, 0.46);
  b.cbox('steelLight', 0.80, 0.08, 0.44, 0.02, 1.52, Y0 + 0.38, 0.46);
  b.cbox('accent', 0.78, 0.045, 0.24, 0.008, 1.52, Y0 + 0.43, 0.46);
  // Large circular recessed gear/turntable assembly ring at bottom-center (1.52, 1.38)
  b.cyl('steelDark', 0.46, 0.48, 0.12, 24, 1.52, Y0 + 0.06, 1.38);
  b.torus('steelLight', 0.40, 0.052, 1.52, Y0 + 0.13, 1.38, Math.PI / 2, 0, 0, 24, 8);
  b.cyl('pit', 0.34, 0.34, 0.11, 20, 1.52, Y0 + 0.07, 1.38);
  // Geared outer teeth & inner radial spokes
  for (let i = 0; i < 12; i++) {
    const a = (i / 12) * Math.PI * 2;
    b.cbox('steel', 0.08, 0.08, 0.06, 0.008, 1.52 + Math.cos(a) * 0.44, Y0 + 0.12, 1.38 + Math.sin(a) * 0.44, 0, -a, 0);
  }
  for (let i = 0; i < 4; i++) {
    const a = (i / 4) * Math.PI;
    b.box('metal', 0.66, 0.03, 0.045, 1.52, Y0 + 0.12, 1.38, 0, a, 0);
  }
  b.cyl('steelLight', 0.13, 0.15, 0.12, 14, 1.52, Y0 + 0.12, 1.38);
  b.cyl('glowCyan', 0.08, 0.08, 0.13, 12, 1.52, Y0 + 0.13, 1.38);

  // RIGHT (x = 2.04..2.88): Square gridded silver-steel aircraft launch pad!
  b.cbox('steelDark', 0.88, 0.10, 1.72, 0.02, 2.46, Y0 + 0.05, 1.00);
  b.box('grate', 0.76, 0.04, 1.54, 2.46, Y0 + 0.10, 1.00);
  b.box('hazard', 0.78, 0.03, 0.06, 2.46, Y0 + 0.115, 0.20);
  b.box('hazard', 0.78, 0.03, 0.06, 2.46, Y0 + 0.115, 1.80);
  // Corner launch beacon bollards + house trim caps
  for (const [bx, bz] of [[2.10, 0.22], [2.82, 0.22], [2.10, 1.78], [2.82, 1.78]]) {
    b.cyl('steelDark', 0.055, 0.07, 0.18, 8, bx, Y0 + 0.18, bz);
    b.cyl('accent', 0.06, 0.06, 0.04, 8, bx, Y0 + 0.24, bz);
  }
  return b;
}

// 8. REPAIR YARD (3x2, 432x288) — Steel Workshop (Left/Top) + Open Recessed Repair Bay + Moving Overhead Gantry Crane!
function buildRepairYard() {
  const b = new Builder({ aoHeight: 0.30 });
  const Y0 = 0.11;
  b.foundation(3, 2, 'concreteDark', 'steelDark', false);

  // LEFT & TOP: Armored battleship-steel repair workshop & spare-parts depot (matching md_originals.png!)
  b.cbox('steel', 1.04, 0.36, 1.76, 0.03, 0.60, Y0 + 0.19, 1.00);
  b.cbox('steelLight', 0.84, 0.08, 1.52, 0.02, 0.60, Y0 + 0.40, 1.00);
  // Top workshop annex & power bank
  b.cbox('steel', 1.76, 0.30, 0.48, 0.025, 1.98, Y0 + 0.16, 0.34);
  b.cbox('steelDark', 1.56, 0.06, 0.32, 0.015, 1.98, Y0 + 0.33, 0.34);
  // Warm bronze/ochre spare-part crates & hydraulic tanks on left deck
  b.cbox('bronzeDark', 0.32, 0.14, 0.44, 0.015, 0.44, Y0 + 0.48, 0.56);
  b.cbox('bronzeGold', 0.24, 0.12, 0.30, 0.015, 0.44, Y0 + 0.48, 1.34);
  b.pipe('metal', [[0.82, Y0 + 0.44, 0.36], [0.82, Y0 + 0.44, 1.62], [1.14, Y0 + 0.44, 1.62]], 0.038, 8);
  // Crisp house-colored trim stripes (~13%)
  b.cbox('accent', 0.24, 0.05, 1.44, 0.008, 0.86, Y0 + 0.46, 1.00);
  b.cbox('accent', 1.38, 0.05, 0.20, 0.008, 1.98, Y0 + 0.37, 0.34);

  // RIGHT/BOTTOM: Open recessed concrete & grated steel armored vehicle repair bay (x = 1.16..2.86, z = 0.62..1.86)
  b.box('pit', 1.66, 0.02, 1.20, 2.00, Y0 + 0.02, 1.24);
  b.box('grate', 1.54, 0.034, 1.08, 2.00, Y0 + 0.036, 1.24);
  // Raised concrete ramp entry on right/bottom + hazard safety lines
  b.box('hazard', 1.58, 0.024, 0.07, 2.00, Y0 + 0.052, 0.66);
  b.box('hazard', 1.58, 0.024, 0.07, 2.00, Y0 + 0.052, 1.82);

  // Heavy fixed steel crane rails running E-W along top & bottom of repair bay
  b.cbox('steelDark', 1.66, 0.10, 0.12, 0.015, 2.00, Y0 + 0.44, 0.66);
  b.cbox('steelDark', 1.66, 0.10, 0.12, 0.015, 2.00, Y0 + 0.44, 1.82);
  // Vertical rail support stanchions
  for (const sx of [1.22, 2.00, 2.78]) {
    b.cbox('steel', 0.10, 0.44, 0.10, 0.012, sx, Y0 + 0.22, 0.66);
    b.cbox('steel', 0.10, 0.44, 0.10, 0.012, sx, Y0 + 0.22, 1.82);
  }

  // MOVING OVERHEAD REPAIR GANTRY BRIDGE (animates left-to-right across frames 6-9!)
  b.part('gantry', [1.96, Y0 + 0.48, 1.24]);
  b.cbox('craneYellow', 0.24, 0.12, 1.32, 0.015, 1.96, Y0 + 0.54, 1.24);
  b.cbox('steelLight', 0.16, 0.06, 1.24, 0.01, 1.96, Y0 + 0.62, 1.24);
  b.cbox('accent', 0.26, 0.08, 0.18, 0.01, 1.96, Y0 + 0.56, 0.66);
  b.cbox('accent', 0.26, 0.08, 0.18, 0.01, 1.96, Y0 + 0.56, 1.82);
  // Twin articulated hydraulic welding arms hanging underneath gantry bridge
  for (const wz of [0.96, 1.52]) {
    b.cbox('steelDark', 0.14, 0.14, 0.14, 0.015, 1.96, Y0 + 0.42, wz);
    b.beam('metal', [1.96, Y0 + 0.36, wz], [1.96, Y0 + 0.22, wz + (wz < 1.24 ? 0.08 : -0.08)], 0.025, 6);
  }
  return b;
}

// 9. STARPORT (3x3, 432x432) — Warm Sandstone & Bronze CHOAM Orbital Terminal (Top/Left) + Grated Frigate Landing Pad (Bottom-Right)!
function buildStarport() {
  const b = new Builder({ aoHeight: 0.34 });
  const Y0 = 0.11;
  b.foundation(3, 3, 'sandstoneDark', 'steelDark', false);

  // BOTTOM-RIGHT (x = 1.38..2.88, z = 1.38..2.88): Crisp square grated silver-steel Frigate landing pad!
  b.cbox('steelDark', 1.54, 0.10, 1.54, 0.02, 2.12, Y0 + 0.05, 2.12);
  b.box('grate', 1.38, 0.036, 1.38, 2.12, Y0 + 0.105, 2.12);
  // Classic Dune II inward-pointing landing cross / directional chevron channels!
  b.box('steelDark', 1.34, 0.042, 0.14, 2.12, Y0 + 0.11, 2.12);
  b.box('steelDark', 0.14, 0.042, 1.34, 2.12, Y0 + 0.11, 2.12);
  b.cyl('steelLight', 0.22, 0.24, 0.05, 16, 2.12, Y0 + 0.112, 2.12);
  b.cyl('pit', 0.12, 0.12, 0.056, 12, 2.12, Y0 + 0.115, 2.12);
  // Directional yellow-black hazard arrows at N, S, E, W of landing pad
  b.box('hazard', 0.28, 0.046, 0.08, 2.12, Y0 + 0.116, 1.48);
  b.box('hazard', 0.28, 0.046, 0.08, 2.12, Y0 + 0.116, 2.76);
  b.box('hazard', 0.08, 0.046, 0.28, 1.48, Y0 + 0.116, 2.12);
  b.box('hazard', 0.08, 0.046, 0.28, 2.76, Y0 + 0.116, 2.12);
  // 4 corner landing guide towers
  for (const [lx, lz] of [[1.44, 1.44], [2.80, 1.44], [1.44, 2.80], [2.80, 2.80]]) {
    b.cyl('steelDark', 0.07, 0.09, 0.24, 8, lx, Y0 + 0.18, lz);
    b.cyl('accent', 0.075, 0.075, 0.05, 8, lx, Y0 + 0.26, lz);
  }

  // TOP & LEFT L-WRAP: Warm Sandstone & Hammered Bronze CHOAM Orbital Terminal (matching md_originals.png!)
  // Top orbital terminal gallery (x = 0.14..2.86, z = 0.16..1.26)
  b.cbox('sandstone', 2.68, 0.42, 1.04, 0.04, 1.50, Y0 + 0.22, 0.68);
  b.cbox('bronzeDark', 2.46, 0.08, 0.84, 0.02, 1.50, Y0 + 0.46, 0.68);
  // Left orbital cargo wing (x = 0.14..1.28, z = 1.26..2.86)
  b.cbox('sandstone', 1.08, 0.42, 1.62, 0.04, 0.68, Y0 + 0.22, 2.02);
  b.cbox('bronzeDark', 0.86, 0.08, 1.42, 0.02, 0.68, Y0 + 0.46, 2.02);

  // 3 Iconic Circular Sandstone & Hammered-Bronze Orbital Cargo Towers (NW, NE, SW — matching md_originals.png!)
  const towers = [
    [0.64, 0.66, 0.44, 0.34], // NW main command tower
    [2.38, 0.66, 0.38, 0.28], // NE cargo dome
    [0.64, 2.34, 0.38, 0.28], // SW cargo dome
  ];
  for (const [tx, tz, r, h] of towers) {
    b.cyl('sandstoneDark', r, r * 1.06, h, 16, tx, Y0 + 0.48 + h / 2, tz);
    b.cyl('accent', r * 1.02, r * 1.02, 0.075, 16, tx, Y0 + 0.48 + h - 0.06, tz);
    b.cyl('bronzeDark', r * 1.05, r * 1.02, 0.06, 16, tx, Y0 + 0.48 + h + 0.02, tz);
    b.ribbedDome('bronzeGold', 'bronzeDark', r * 0.86, 0.78, 8, tx, Y0 + 0.48 + h + 0.04, tz);
  }
  // Curved connecting orbital pipeways & cargo conduits along the terminal roof
  b.pipe('metal', [[0.64, Y0 + 0.56, 1.08], [0.64, Y0 + 0.56, 1.94]], 0.055, 8);
  b.pipe('metal', [[1.06, Y0 + 0.56, 0.66], [1.98, Y0 + 0.56, 0.66]], 0.055, 8);
  b.cbox('steelLight', 0.56, 0.16, 0.44, 0.02, 1.52, Y0 + 0.56, 0.66);
  b.cbox('steelLight', 0.44, 0.16, 0.56, 0.02, 0.68, Y0 + 0.56, 1.50);

  // Crisp house-colored cornice accent bands (~12% total area!)
  b.cbox('accent', 1.12, 0.055, 0.26, 0.008, 1.52, Y0 + 0.66, 0.66);
  b.cbox('accent', 0.26, 0.055, 1.10, 0.008, 0.68, Y0 + 0.66, 1.50);
  b.cbox('accent', 1.10, 0.045, 0.10, 0.008, 2.12, Y0 + 0.13, 1.38);
  b.cbox('accent', 0.10, 0.045, 1.10, 0.008, 1.38, Y0 + 0.13, 2.12);
  b.banner(1.22, Y0 + 0.48, 1.24, 0.46, 0.22, 0.26, -Math.PI / 4);

  // Rotating orbital traffic beacon mast on NW command tower (compact height -> zero top clip!)
  b.part('beacon', [0.64, Y0 + 1.12, 0.66]);
  b.cyl('metal', 0.030, 0.042, 0.16, 8, 0.64, Y0 + 1.18, 0.66);
  b.cbox('steelLight', 0.30, 0.06, 0.055, 0.01, 0.64, Y0 + 1.26, 0.66);
  b.sphere('glowCyan', 0.046, 0.78, Y0 + 1.26, 0.66, 8, 6);
  b.sphere('glowAmber', 0.046, 0.50, Y0 + 1.26, 0.66, 8, 6);
  return b;
}

// 10. BARRACKS (2x2, 288x288) — Iconic 4-Corner Fortified Olive-Sandstone Bunkers + Central Open Drill Courtyard!
function buildBarracks() {
  const b = new Builder({ aoHeight: 0.28 });
  const Y0 = 0.11;
  b.foundation(2, 2, 'concreteDark', 'oliveDark', false);

  // Central sunken infantry drill courtyard (open cross passages N/S/E/W — exact md_originals.png silhouette!)
  b.box('concrete', 1.62, 0.025, 1.62, 1.0, Y0 + 0.015, 1.0);
  b.box('concreteDark', 0.88, 0.03, 0.88, 1.0, Y0 + 0.022, 1.0);
  // Subtle paved drill emblem in courtyard center
  b.cyl('sandstoneDark', 0.24, 0.24, 0.035, 16, 1.0, Y0 + 0.026, 1.0);
  b.cyl('accent', 0.13, 0.13, 0.040, 12, 1.0, Y0 + 0.028, 1.0);

  // FOUR ICONIC L-SHAPED CORNER BUNKER BLOCKS (NW, NE, SW, SE)!
  const corners = [
    [-1, -1], [+1, -1], [-1, +1], [+1, +1],
  ];
  for (const [sx, sz] of corners) {
    const cx = 1.0 + sx * 0.60;
    const cz = 1.0 + sz * 0.60;
    // Main corner bastion square block
    b.cbox('oliveArmor', 0.56, 0.36, 0.56, 0.03, cx, Y0 + 0.19, cz);
    // Extending horizontal wing along outer wall (leaving wide central N/S/E/W courtyard gates)
    b.cbox('oliveArmor', 0.30, 0.32, 0.36, 0.025, cx - sx * 0.34, Y0 + 0.17, cz + sz * 0.10);
    // Extending vertical wing along outer wall
    b.cbox('oliveArmor', 0.36, 0.32, 0.30, 0.025, cx + sx * 0.10, Y0 + 0.17, cz - sz * 0.34);

    // Beveled concrete/sandstone rooftop parapet caps
    b.cbox('sandstone', 0.44, 0.06, 0.44, 0.015, cx, Y0 + 0.39, cz);
    // Corner armored rooftop hatch / ventilation dome
    b.cyl('oliveDark', 0.11, 0.13, 0.07, 10, cx, Y0 + 0.44, cz);
    b.cyl('steelLight', 0.07, 0.07, 0.08, 10, cx, Y0 + 0.45, cz);

    // Crisp house-colored faction stripe along each corner bunker's parapet (~13%)
    b.cbox('accent', 0.34, 0.05, 0.18, 0.008, cx - sx * 0.24, Y0 + 0.36, cz + sz * 0.10);
    b.cbox('accent', 0.18, 0.05, 0.34, 0.008, cx + sx * 0.10, Y0 + 0.36, cz - sz * 0.24);
    b.cbox('accent', 0.20, 0.045, 0.20, 0.008, cx, Y0 + 0.43, cz);

    // Dark recessed firing slits facing outward
    b.box('pit', 0.18, 0.05, 0.04, cx, Y0 + 0.26, cz + sz * 0.28);
    b.box('pit', 0.04, 0.05, 0.18, cx + sx * 0.28, Y0 + 0.26, cz);
  }

  // Twin small house banners flanking the South gateway
  b.banner(0.68, Y0 + 0.34, 1.76, 0.32, 0.13, 0.16, 0.20);
  b.banner(1.32, Y0 + 0.34, 1.76, 0.32, 0.13, 0.16, -0.20);
  return b;
}

// 11. WOR (2x2, 288x288) — Heavier Armored Steel & Dark-Olive Heavy-Trooper War Fortress!
function buildWOR() {
  const b = new Builder({ aoHeight: 0.30 });
  const Y0 = 0.11;
  b.foundation(2, 2, 'steelDark', 'concreteDark', false);

  // Sunken fortified dark-steel grated drill court (heavier/more martial than Barracks!)
  b.box('pit', 1.62, 0.02, 1.62, 1.0, Y0 + 0.012, 1.0);
  b.box('grate', 1.48, 0.028, 1.48, 1.0, Y0 + 0.022, 1.0);
  // Central tactical weapons/ammo rack + hazard cross inside sunken court
  b.cbox('steelDark', 0.44, 0.10, 0.44, 0.015, 1.0, Y0 + 0.07, 1.0);
  b.cbox('bronzeDark', 0.28, 0.08, 0.14, 0.01, 1.0, Y0 + 0.15, 0.92);
  b.cbox('bronzeDark', 0.28, 0.08, 0.14, 0.01, 1.0, Y0 + 0.15, 1.08);
  b.box('hazard', 0.36, 0.03, 0.06, 1.0, Y0 + 0.036, 1.72);
  b.box('hazard', 0.36, 0.03, 0.06, 1.0, Y0 + 0.036, 0.28);

  // FOUR HEAVY ARMORED STEEL-AND-OLIVE CORNER BASTIONS (chunkier, more angular than Barracks!)
  const corners = [
    [-1, -1], [+1, -1], [-1, +1], [+1, +1],
  ];
  for (const [sx, sz] of corners) {
    const cx = 1.0 + sx * 0.60;
    const cz = 1.0 + sz * 0.60;
    // Heavy beveled dark-olive & steel bastion base
    b.cbox('oliveDark', 0.62, 0.42, 0.62, 0.04, cx, Y0 + 0.22, cz);
    // Extending armored steel flank walls
    b.cbox('steel', 0.34, 0.36, 0.38, 0.03, cx - sx * 0.35, Y0 + 0.19, cz + sz * 0.10);
    b.cbox('steel', 0.38, 0.36, 0.34, 0.03, cx + sx * 0.10, Y0 + 0.19, cz - sz * 0.35);

    // Raised octagonal gunmetal armored cupola / pillbox turret cap on each corner!
    b.cyl('steelDark', 0.22, 0.26, 0.14, 8, cx, Y0 + 0.48, cz, 0, Math.PI / 8, 0);
    b.cyl('steelLight', 0.14, 0.16, 0.07, 8, cx, Y0 + 0.57, cz, 0, Math.PI / 8, 0);

    // Bold house-colored armored shoulder plates on the corner bastions (~14%)
    b.cbox('accent', 0.36, 0.06, 0.22, 0.008, cx - sx * 0.24, Y0 + 0.39, cz + sz * 0.10);
    b.cbox('accent', 0.22, 0.06, 0.36, 0.008, cx + sx * 0.10, Y0 + 0.39, cz - sz * 0.24);
    b.cyl('accent', 0.235, 0.235, 0.06, 8, cx, Y0 + 0.50, cz, 0, Math.PI / 8, 0);

    // Armored gun embrasures
    b.box('pit', 0.22, 0.06, 0.04, cx, Y0 + 0.30, cz + sz * 0.30);
    b.box('pit', 0.04, 0.06, 0.22, cx + sx * 0.30, Y0 + 0.30, cz);
  }

  // Twin bold house war banners on South gate bastions
  b.banner(0.62, Y0 + 0.44, 1.72, 0.38, 0.15, 0.20, 0.18);
  b.banner(1.38, Y0 + 0.44, 1.72, 0.38, 0.15, 0.20, -0.18);
  return b;
}

// 12. RADAR OUTPOST (2x2, 288x288) — Armored Octagonal Steel Hub (Upper-Right) + Rotating Open-Lattice Parabolic Dish (Upper-Left)!
function buildRadar() {
  const b = new Builder({ aoHeight: 0.30 });
  const Y0 = 0.11;
  b.foundation(2, 2, 'concreteDark', 'steelDark', false);

  // Grated steel machinery deck on lower half
  b.box('grate', 1.72, 0.03, 0.82, 1.0, Y0 + 0.025, 1.44);

  // UPPER-RIGHT (1.36, 0.66): Armored riveted battleship-steel octagonal sensor hub (exact md_originals.png!)
  b.cyl('steel', 0.50, 0.54, 0.44, 8, 1.36, Y0 + 0.22, 0.66, 0, Math.PI / 8, 0);
  b.cyl('steelLight', 0.42, 0.46, 0.12, 8, 1.36, Y0 + 0.48, 0.66, 0, Math.PI / 8, 0);
  // Radial armored seam ribs on sensor dome
  for (let i = 0; i < 4; i++) {
    b.box('steelDark', 0.84, 0.04, 0.055, 1.36, Y0 + 0.55, 0.66, 0, (i * Math.PI) / 4, 0);
  }
  b.cyl('steelDark', 0.14, 0.17, 0.10, 10, 1.36, Y0 + 0.58, 0.66);
  // Crisp house-colored collar ring & roof trim on octagonal sensor hub (~13% total)
  b.cyl('accent', 0.525, 0.525, 0.10, 8, 1.36, Y0 + 0.38, 0.66, 0, Math.PI / 8, 0);
  b.cyl('accent', 0.24, 0.26, 0.05, 8, 1.36, Y0 + 0.56, 0.66, 0, Math.PI / 8, 0);

  // BOTTOM-RIGHT (1.34, 1.54): Armored signal relay console + heavy pipes
  b.cbox('steel', 0.96, 0.30, 0.48, 0.025, 1.34, Y0 + 0.16, 1.54);
  b.cbox('steelLight', 0.78, 0.07, 0.32, 0.015, 1.34, Y0 + 0.33, 1.54);
  b.cbox('accent', 0.70, 0.055, 0.24, 0.008, 1.34, Y0 + 0.38, 1.54);
  // Connecting silver-steel signal conduits linking dish pedestal -> sensor dome -> relay console
  b.pipe('metal', [[0.60, Y0 + 0.18, 0.96], [0.60, Y0 + 0.18, 1.48], [0.90, Y0 + 0.18, 1.48]], 0.044, 8);
  b.pipe('metal', [[1.18, Y0 + 0.22, 1.06], [1.18, Y0 + 0.22, 1.36]], 0.042, 8);
  b.pipe('metal', [[1.52, Y0 + 0.22, 1.06], [1.52, Y0 + 0.22, 1.36]], 0.042, 8);

  // UPPER-LEFT (0.62, 0.74): Heavy radar turret pedestal (positioned safely inside cell for 360° sweep!)
  b.cyl('steelDark', 0.34, 0.40, 0.24, 12, 0.62, Y0 + 0.12, 0.74);
  b.cyl('steel', 0.24, 0.28, 0.14, 12, 0.62, Y0 + 0.28, 0.74);
  b.cyl('accent', 0.27, 0.27, 0.07, 12, 0.62, Y0 + 0.24, 0.74);

  // ROTATING LARGE OPEN-LATTICE PARABOLIC RADAR DISH (4 angles across frames 2..5, zero top clip!)
  b.part('dish', [0.62, Y0 + 0.38, 0.74]);
  // Elevation yoke + rear counterweight
  b.cbox('steelDark', 0.14, 0.18, 0.20, 0.015, 0.62, Y0 + 0.45, 0.74);
  b.cbox('bronzeGold', 0.14, 0.13, 0.15, 0.015, 0.50, Y0 + 0.48, 0.74);
  // Tilted parabolic dish facing +X and slightly upward (+30°)
  const dcx = 0.68, dcy = Y0 + 0.58, dcz = 0.74;
  const tilt = -0.50;
  const dishProf = [
    [0.01, 0.00], [0.12, 0.02], [0.24, 0.07], [0.34, 0.14], [0.39, 0.20],
  ];
  b.lathe('steelLight', dishProf, 20, dcx, dcy, dcz, 0, 0, -Math.PI / 2 - tilt);
  const nx = Math.cos(-tilt), ny = Math.sin(-tilt);
  const rimX = dcx + nx * 0.20, rimY = dcy + ny * 0.20;
  b.torus('metal', 0.39, 0.024, rimX, rimY, dcz, 0, Math.PI / 2, -tilt, 24, 6);
  for (let i = 0; i < 8; i++) {
    const a = (i / 8) * Math.PI * 2;
    const ry = Math.sin(a) * 0.38;
    const rz = Math.cos(a) * 0.38;
    b.beam('steelDark', [dcx, dcy, dcz], [rimX - ny * ry, rimY + nx * ry, dcz + rz], 0.014, 5);
  }
  const fx = dcx + nx * 0.35, fy = dcy + ny * 0.35;
  for (let i = 0; i < 3; i++) {
    const a = (i / 3) * Math.PI * 2 + 0.3;
    const ry = Math.sin(a) * 0.34, rz = Math.cos(a) * 0.34;
    b.beam('metal', [rimX - ny * ry, rimY + nx * ry, dcz + rz], [fx, fy, dcz], 0.013, 5);
  }
  b.cyl('bronzeGold', 0.038, 0.050, 0.08, 10, fx, fy, dcz, 0, 0, -Math.PI / 2 - tilt);
  b.sphere('glowCyan', 0.042, fx + nx * 0.045, fy + ny * 0.045, dcz, 10, 8);
  return b;
}

// 13. SPICE SILO (2x2, 288x288) — Twin Diagonal Recessed Circular Steel Vats on Riveted Deck (Empty f2 -> Full Glowing Spice f3)!
function buildSilo() {
  const b = new Builder({ aoHeight: 0.28 });
  const Y0 = 0.11;
  b.foundation(2, 2, 'steelDark', 'concreteDark', false);

  // Heavy riveted battleship-steel deck plate filling the 2x2 footprint (exact md_originals.png!)
  b.cbox('steel', 1.84, 0.24, 1.84, 0.03, 1.00, Y0 + 0.12, 1.00);
  b.cbox('steelDark', 1.70, 0.04, 1.70, 0.015, 1.00, Y0 + 0.25, 1.00);

  // Twin large diagonal recessed circular vertical storage vats:
  // Upper-Left (0.64, 0.64) and Lower-Right (1.26, 1.32) — exact md_originals.png!
  const vats = [[0.64, 0.64], [1.26, 1.32]];
  for (const [vx, vz] of vats) {
    // Thick bolted silver-steel raised circular collar flange
    b.cyl('steelLight', 0.48, 0.52, 0.20, 24, vx, Y0 + 0.32, vz);
    b.torus('metal', 0.44, 0.048, vx, Y0 + 0.43, vz, Math.PI / 2, 0, 0, 24, 8);
    // Radial locking clamps around vat rim
    for (let i = 0; i < 8; i++) {
      const a = (i / 8) * Math.PI * 2;
      b.cbox('steelDark', 0.08, 0.10, 0.07, 0.008,
        vx + Math.cos(a) * 0.48, Y0 + 0.41, vz + Math.sin(a) * 0.48, 0, -a, 0);
    }
    // Deep recessed dark-metallic vat interior cavity (visible in empty frame 2!)
    b.cyl('pit', 0.39, 0.39, 0.18, 22, vx, Y0 + 0.34, vz);
    b.cyl('grate', 0.36, 0.36, 0.04, 20, vx, Y0 + 0.28, vz);
    // Concentric hatch crossbars inside empty vat
    b.box('steelDark', 0.72, 0.025, 0.035, vx, Y0 + 0.31, vz);
    b.box('steelDark', 0.035, 0.025, 0.72, vx, Y0 + 0.31, vz);
  }

  // Right/Top-Right valve manifold, pressure canisters & catwalk pipes (matching md_originals.png!)
  b.cbox('steelDark', 0.36, 0.20, 0.62, 0.02, 1.66, Y0 + 0.34, 0.54);
  for (let i = 0; i < 3; i++) {
    b.cyl('bronzeDark', 0.075, 0.075, 0.14, 10, 1.66, Y0 + 0.48, 0.34 + i * 0.20);
    b.cyl('metal', 0.045, 0.045, 0.18, 10, 1.66, Y0 + 0.49, 0.34 + i * 0.20);
  }
  b.pipe('metal', [[1.12, Y0 + 0.34, 0.56], [1.48, Y0 + 0.34, 0.56]], 0.045, 8);
  b.pipe('metal', [[0.42, Y0 + 0.34, 1.12], [0.42, Y0 + 0.34, 1.56], [0.80, Y0 + 0.34, 1.56]], 0.045, 8);

  // Crisp house-colored trim strips along perimeter deck & bottom-left control module (~13%)
  b.cbox('accent', 0.48, 0.08, 0.42, 0.015, 0.40, Y0 + 0.31, 1.62);
  b.cbox('accent', 0.20, 0.055, 0.64, 0.008, 1.76, Y0 + 0.30, 1.38);
  b.cbox('accent', 0.66, 0.055, 0.18, 0.008, 1.38, Y0 + 0.30, 0.20);
  return b;
}

// 14. HOUSE OF IX (2x2, 288x288) — Curved Ribbed Silver Ovoid Lab (Left) + Recessed Glowing Cyan Tech Reactor Ring (Bottom-Right)!
function buildIX() {
  const b = new Builder({ aoHeight: 0.30 });
  const Y0 = 0.11;
  b.foundation(2, 2, 'steelDark', 'concreteDark', false);

  // Perforated futuristic tech grating deck across right/center
  b.box('grate', 1.72, 0.032, 1.72, 1.00, Y0 + 0.026, 1.00);

  // LEFT (0.56, 0.86): Iconic streamlined curved ribbed silver-steel ovoid laboratory hall (md_originals.png!)
  b.cbox('steel', 0.80, 0.26, 1.48, 0.04, 0.56, Y0 + 0.14, 0.86);
  // Sleek ovoid/capsule domed metallic lab vault
  b.sphere('steelLight', 0.42, 0.56, Y0 + 0.26, 0.86, 22, 14, 0.92, 0.96, 1.72);
  // Futuristic transverse structural ribs wrapping the silver ovoid shell
  for (const rz of [0.42, 0.68, 0.94, 1.20]) {
    const t = Math.abs((rz - 0.86) / 0.72);
    const rr = Math.sqrt(Math.max(0.08, 1 - t * t)) * 0.415;
    b.torus('steelDark', rr, 0.024, 0.56, Y0 + 0.26, rz, 0, 0, 0, 20, 6);
  }
  // Glowing cyan laboratory observation slits along ovoid flanks
  b.cbox('glowCyan', 0.06, 0.06, 0.42, 0.01, 0.92, Y0 + 0.38, 0.86);
  b.cbox('glass', 0.22, 0.08, 0.26, 0.015, 0.56, Y0 + 0.60, 0.54);
  // Sleek house-colored chevron accent spine along the silver ovoid crest (~13% total)
  b.cbox('accent', 0.22, 0.055, 0.96, 0.01, 0.56, Y0 + 0.63, 0.94);

  // TOP-RIGHT (1.44, 0.38): Sleek stepped silver laboratory annex
  b.cbox('steelLight', 0.74, 0.28, 0.44, 0.03, 1.44, Y0 + 0.16, 0.38);
  b.cbox('accent', 0.62, 0.055, 0.22, 0.008, 1.44, Y0 + 0.32, 0.38);

  // Heavy twin power conduits bridging ovoid lab -> circular tech reactor
  b.pipe('metal', [[0.84, Y0 + 0.22, 1.18], [1.14, Y0 + 0.22, 1.18]], 0.044, 8);
  b.pipe('metal', [[0.84, Y0 + 0.22, 1.46], [1.10, Y0 + 0.22, 1.46]], 0.044, 8);

  // BOTTOM-RIGHT (1.42, 1.38): Iconic recessed circular toothed silver-steel technological reactor ring!
  b.cyl('steelDark', 0.46, 0.49, 0.16, 24, 1.42, Y0 + 0.09, 1.38);
  b.torus('steelLight', 0.39, 0.058, 1.42, Y0 + 0.19, 1.38, Math.PI / 2, 0, 0, 24, 8);
  // Radial gear/emitter fins around reactor ring
  for (let i = 0; i < 12; i++) {
    const a = (i / 12) * Math.PI * 2;
    b.cbox('metal', 0.09, 0.09, 0.055, 0.008,
      1.42 + Math.cos(a) * 0.43, Y0 + 0.18, 1.38 + Math.sin(a) * 0.43, 0, -a, 0);
  }
  b.cyl('pit', 0.33, 0.33, 0.16, 20, 1.42, Y0 + 0.10, 1.38);
  // Inner recessed glowing cyan/teal Ixian reactor core + containment rings!
  b.cyl('glowCyan', 0.21, 0.21, 0.13, 18, 1.42, Y0 + 0.12, 1.38);
  b.torus('steelDark', 0.17, 0.024, 1.42, Y0 + 0.20, 1.38, Math.PI / 2, 0, 0, 18, 6);
  b.sphere('glowCyan', 0.08, 1.42, Y0 + 0.21, 1.38, 12, 10);
  // Bottom-left house-colored conduit node
  b.cbox('steelDark', 0.40, 0.18, 0.32, 0.02, 0.44, Y0 + 0.12, 1.70);
  b.cbox('accent', 0.32, 0.055, 0.22, 0.008, 0.44, Y0 + 0.22, 1.70);
  return b;
}

// 15. GUN TURRET (1x1, 144x144, 10 frames) — Olive-Steel Armored Bunker Base + Low Domed Gunmetal Cupola + Stout Cannon!
function buildGunTurret() {
  const b = new Builder({ aoHeight: 0.20 });
  const Y0 = 0.08;
  // Grounded 1x1 concrete/olive-steel armored bunker base (matching md_originals.png!)
  b.cbox('concreteDark', 0.88, 0.09, 0.88, 0.025, 0.50, 0.045, 0.50);
  b.cbox('oliveArmor', 0.78, 0.16, 0.78, 0.04, 0.50, Y0 + 0.08, 0.50);
  // Sloped armored corner reinforcement pads
  for (const [sx, sz] of [[-1, -1], [1, -1], [-1, 1], [1, 1]]) {
    b.cbox('oliveDark', 0.20, 0.12, 0.20, 0.02, 0.50 + sx * 0.32, Y0 + 0.06, 0.50 + sz * 0.32);
  }
  // Subtle house-colored corner bumper stripes on bunker base (~14% total with cupola band)
  b.cbox('accent', 0.34, 0.045, 0.09, 0.008, 0.50, Y0 + 0.165, 0.14);
  b.cbox('accent', 0.34, 0.045, 0.09, 0.008, 0.50, Y0 + 0.165, 0.86);
  b.cbox('accent', 0.09, 0.045, 0.34, 0.008, 0.14, Y0 + 0.165, 0.50);
  b.cbox('accent', 0.09, 0.045, 0.34, 0.008, 0.86, Y0 + 0.165, 0.50);
  // Recessed dark steel circular turret race ring
  b.cyl('steelDark', 0.34, 0.37, 0.08, 20, 0.50, Y0 + 0.18, 0.50);

  // ROTATING TURRET PART (barrel points along +X at rotation.y = 0, compact length for zero N clip!)
  b.part('turret', [0.50, Y0 + 0.22, 0.50]);
  // Classic low heavy domed olive-gunmetal armored cupola!
  b.cyl('oliveArmor', 0.29, 0.31, 0.10, 20, 0.50, Y0 + 0.25, 0.50);
  b.hemi('oliveArmor', 0.29, 0.50, Y0 + 0.30, 0.50, 22, 0.62);
  // Crisp house-colored armored identification stripe across turret rear/crown
  b.cbox('accent', 0.22, 0.11, 0.34, 0.025, 0.35, Y0 + 0.36, 0.50);
  // Commander hatch & armored rangefinder box on cupola top
  b.cyl('oliveDark', 0.095, 0.105, 0.05, 12, 0.48, Y0 + 0.47, 0.44);
  b.cbox('steelDark', 0.10, 0.08, 0.10, 0.01, 0.52, Y0 + 0.45, 0.62);
  // Heavy mantlet + stout single forged-steel cannon barrel (+X, fits cleanly inside 144x144!)
  b.cbox('steelDark', 0.15, 0.14, 0.18, 0.02, 0.70, Y0 + 0.31, 0.50);
  b.cylX('steel', 0.060, 0.18, 12, 0.79, Y0 + 0.31, 0.50);
  b.cylX('metal', 0.044, 0.24, 12, 0.88, Y0 + 0.31, 0.50);
  // Flared muzzle collar
  b.cylX('steelDark', 0.062, 0.068, 12, 0.99, Y0 + 0.31, 0.50);
  return b;
}

// 16. ROCKET TURRET (1x1, 144x144, 10 frames) — Olive-Steel Bunker Base + Central Cupola + Twin Boxy Multi-Tube Steel Missile Pods!
function buildRocketTurret() {
  const b = new Builder({ aoHeight: 0.22 });
  const Y0 = 0.08;
  // Matching reinforced 1x1 olive-steel & concrete bunker base (exact md_originals.png!)
  b.cbox('concreteDark', 0.90, 0.09, 0.90, 0.025, 0.50, 0.045, 0.50);
  b.cbox('oliveArmor', 0.80, 0.17, 0.80, 0.04, 0.50, Y0 + 0.085, 0.50);
  for (const [sx, sz] of [[-1, -1], [1, -1], [-1, 1], [1, 1]]) {
    b.cbox('steelDark', 0.21, 0.14, 0.21, 0.02, 0.50 + sx * 0.32, Y0 + 0.07, 0.50 + sz * 0.32);
  }
  b.cyl('steelDark', 0.36, 0.39, 0.09, 20, 0.50, Y0 + 0.19, 0.50);

  // ROTATING ROCKET TURRET (points along +X at rotation.y = 0)
  b.part('turret', [0.50, Y0 + 0.23, 0.50]);
  // Low armored central cupola & guidance sensor housing
  b.cyl('oliveArmor', 0.21, 0.24, 0.14, 16, 0.48, Y0 + 0.29, 0.50);
  b.hemi('oliveArmor', 0.21, 0.48, Y0 + 0.36, 0.50, 16, 0.58);
  // Crisp house-colored armored crest band on central cupola
  b.cbox('accent', 0.18, 0.06, 0.22, 0.015, 0.44, Y0 + 0.47, 0.50);
  // Stout twin forward targeting barrels/sensors projecting from center cupola (+X)
  b.cylX('metal', 0.028, 0.28, 10, 0.72, Y0 + 0.36, 0.44);
  b.cylX('metal', 0.028, 0.28, 10, 0.72, Y0 + 0.36, 0.56);
  b.cbox('steelDark', 0.10, 0.08, 0.10, 0.01, 0.64, Y0 + 0.42, 0.50);
  b.sphere('glowRed', 0.028, 0.70, Y0 + 0.42, 0.50, 8, 6);

  // TWIN FLANKING BOXY MULTI-TUBE STEEL MISSILE PODS (Left & Right, z = 0.50 ± 0.25, matching md_originals.png!)
  for (const side of [-1, 1]) {
    const pz = 0.50 + side * 0.245;
    // Heavy yoke arm linking pod to central turret
    b.cbox('steelDark', 0.18, 0.12, 0.12, 0.015, 0.48, Y0 + 0.34, 0.50 + side * 0.16);
    // Boxy riveted olive-steel missile pod casing (tilted slightly upward +12°!)
    b.cbox('steel', 0.40, 0.22, 0.20, 0.022, 0.54, Y0 + 0.38, pz, 0, 0, 0.16);
    // Top armored blast hood + crisp house-colored faction stripe on outer/top face!
    b.cbox('oliveDark', 0.36, 0.045, 0.18, 0.008, 0.54, Y0 + 0.50, pz, 0, 0, 0.16);
    b.cbox('accent', 0.28, 0.05, 0.10, 0.008, 0.52, Y0 + 0.525, pz + side * 0.02, 0, 0, 0.16);
    b.cbox('accent', 0.28, 0.10, 0.035, 0.006, 0.52, Y0 + 0.38, pz + side * 0.105, 0, 0, 0.16);
    // 2x2 recessed dark missile launch tubes on the front face (+X) with visible silver/amber warhead tips!
    for (const dy of [-0.048, 0.048]) {
      for (const dz of [-0.048, 0.048]) {
        b.cylX('pit', 0.036, 0.08, 10, 0.72, Y0 + 0.41 + dy, pz + dz);
        b.cone('glowAmber', 0.026, 0.06, 8, 0.75, Y0 + 0.41 + dy, pz + dz, 0, 0, -Math.PI / 2);
      }
    }
    // Rear exhaust vent louver
    b.cbox('steelDark', 0.04, 0.15, 0.15, 0.008, 0.34, Y0 + 0.35, pz, 0, 0, 0.16);
  }
  return b;
}

// 17. WALL (25x3 = 75 tiles, 3600x432, 100% OPAQUE, NO mask)
// Exact reverse-mapping of src/structures/Wall.cpp::fixWall()!
function buildWallLookup() {
  const table = new Array(75).fill(null);
  for (let up = 0; up <= 1; up++)
  for (let right = 0; right <= 1; right++)
  for (let down = 0; down <= 1; down++)
  for (let left = 0; left <= 1; left++)
  for (let dUp = 0; dUp <= up; dUp++)
  for (let dRight = 0; dRight <= right; dRight++)
  for (let dDown = 0; dDown <= down; dDown++)
  for (let dLeft = 0; dLeft <= left; dLeft++) {
    let di = 0;
    if (left) di = (di << 1) | dLeft;
    if (down) di = (di << 1) | dDown;
    if (right) di = (di << 1) | dRight;
    if (up) di = (di << 1) | dUp;

    let tile;
    if (left && right && up && down) tile = di === 0 ? 12 : 59 + di;
    else if (!left && right && up && down) tile = di === 0 ? 6 : 31 + di;
    else if (left && !right && up && down) tile = di === 0 ? 10 : 45 + di;
    else if (left && right && !up && down) tile = di === 0 ? 11 : 38 + di;
    else if (left && right && up && !down) tile = di === 0 ? 8 : 52 + di;
    else if (!left && right && !up && down) tile = di === 0 ? 5 : 22 + di;
    else if (left && !right && up && !down) tile = di === 0 ? 7 : 28 + di;
    else if (left && !right && !up && down) tile = di === 0 ? 9 : 25 + di;
    else if (!left && right && up && !down) tile = di === 0 ? 3 : 19 + di;
    else if (left && !right && !up && !down) tile = di === 0 ? 2 : 14 + di;
    else if (!left && right && !up && !down) tile = di === 0 ? 2 : 13 + di;
    else if (!left && !right && up && !down) tile = di === 0 ? 4 : 16 + di;
    else if (!left && !right && !up && down) tile = di === 0 ? 4 : 17 + di;
    else if (left && right && !up && !down) tile = di === 0 ? 2 : 13 + di;
    else if (!left && !right && up && down) tile = di === 0 ? 4 : 16 + di;
    else tile = di === 0 ? 1 : 12 + di;

    if (tile >= 0 && tile < 75 && !table[tile]) {
      table[tile] = { up, right, down, left, dUp, dRight, dDown, dLeft };
    }
  }
  table[2] = { up: 0, right: 1, down: 0, left: 1, dUp: 0, dRight: 0, dDown: 0, dLeft: 0 };
  table[4] = { up: 1, right: 0, down: 1, left: 0, dUp: 0, dRight: 0, dDown: 0, dLeft: 0 };
  table[0] = { rubble: true };
  return table;
}

function buildWallTileMesh(cfg) {
  const b = new Builder({ aoHeight: 0.22 });
  // Seamless edge-to-edge weathered Arrakis rock-concrete slab matching High Res rock terrain
  b.box('sandstoneDark', 2.2, 0.04, 2.2, 0.5, -0.02, 0.5);

  if (!cfg || cfg.rubble) {
    // Fractured gray-sandstone masonry rubble & exposed dark rebar stubs
    for (const [x, z, s, ry] of [
      [0.32, 0.34, 0.18, 0.4], [0.64, 0.40, 0.16, 1.1],
      [0.46, 0.66, 0.20, 2.0], [0.72, 0.70, 0.13, 0.8],
      [0.28, 0.64, 0.12, 1.6],
    ]) {
      b.cbox('concrete', s, s * 0.55, s * 0.85, 0.02, x, 0.045, z, 0.14, ry, 0.10);
    }
    b.beam('steelDark', [0.35, 0.02, 0.42], [0.58, 0.10, 0.54], 0.014, 5);
    b.beam('steelDark', [0.52, 0.02, 0.34], [0.44, 0.11, 0.62], 0.014, 5);
  } else {
    const damaged = (cfg.dUp || cfg.dRight || cfg.dDown || cfg.dLeft);
    const postH = damaged ? 0.30 : 0.38;
    // Heavy beveled gray-sandstone armored concrete wall bastion (NO gold domes!)
    b.cbox('concreteDark', 0.54, 0.06, 0.54, 0.015, 0.5, 0.03, 0.5);
    b.cbox('concrete', 0.48, postH, 0.48, 0.045, 0.5, postH / 2 + 0.02, 0.5);
    // Crisp dark steel expansion/bolt cap ring & recessed top crenelation
    b.cbox('steelDark', 0.44, 0.028, 0.44, 0.01, 0.5, postH + 0.022, 0.5);
    if (!damaged) {
      b.cbox('concrete', 0.34, 0.045, 0.34, 0.018, 0.5, postH + 0.05, 0.5);
      b.cbox('steel', 0.16, 0.022, 0.16, 0.008, 0.5, postH + 0.075, 0.5);
    } else {
      // Cracked/chipped damaged top parapet with exposed dark crater & rebar
      b.cbox('pit', 0.20, 0.05, 0.18, 0.01, 0.52, postH + 0.02, 0.48, 0.08, 0.4, 0.05);
      b.beam('steelDark', [0.44, postH, 0.46], [0.58, postH + 0.08, 0.54], 0.012, 5);
    }

    const addArm = (dx, dz, isDestroyed) => {
      const cx = 0.5 + dx * 0.28;
      const cz = 0.5 + dz * 0.28;
      const sx = dx !== 0 ? 0.56 : 0.36;
      const sz = dz !== 0 ? 0.56 : 0.36;
      if (!isDestroyed) {
        b.cbox('concreteDark', sx + 0.04, 0.055, sz + 0.04, 0.01, cx, 0.028, cz);
        b.cbox('concrete', sx, 0.31, sz, 0.035, cx, 0.175, cz);
        // Beveled parapet top rail & crisp masonry joint groove
        b.cbox('steelDark', sx * 0.98, 0.022, sz * 0.98, 0.006, cx, 0.335, cz);
        b.cbox('concrete', dx !== 0 ? 0.52 : 0.22, 0.036, dz !== 0 ? 0.52 : 0.22, 0.012, cx, 0.355, cz);
        // Side armor seam channel
        b.box('steelDark', dx !== 0 ? 0.52 : 0.38, 0.022, dz !== 0 ? 0.52 : 0.38, cx, 0.17, cz);
      } else {
        // Broken jagged concrete wall stub + rubble chunks pointing toward destroyed neighbor
        const scx = 0.5 + dx * 0.21;
        const scz = 0.5 + dz * 0.21;
        b.cbox('concrete', dx !== 0 ? 0.26 : 0.30, 0.16, dz !== 0 ? 0.26 : 0.30, 0.025, scx, 0.09, scz);
        b.cbox('concreteDark', 0.14, 0.09, 0.13, 0.02, 0.5 + dx * 0.38, 0.05, 0.5 + dz * 0.38, 0.18, 0.6, 0.12);
        b.beam('steelDark', [scx, 0.12, scz], [0.5 + dx * 0.36, 0.10, 0.5 + dz * 0.36], 0.012, 5);
      }
    };
    if (cfg.up) addArm(0, -1, cfg.dUp);
    if (cfg.right) addArm(1, 0, cfg.dRight);
    if (cfg.down) addArm(0, 1, cfg.dDown);
    if (cfg.left) addArm(-1, 0, cfg.dLeft);
  }
  return instantiateBuilder(b).root;
}

// ---------------------------------------------------------------------------
// Construction Scaffolding Frames 0 & 1 (Clean Concrete, Steel Girders & Subtle House Stripe)
// ---------------------------------------------------------------------------
function makeConstructionFrame(w, h, stage) {
  const b = new Builder({ aoHeight: 0.25 });
  b.foundation(w, h, 'concrete', 'concreteDark', true);
  const Y0 = 0.11;

  if (stage === 0) {
    const gx = Math.max(2, w);
    const gz = Math.max(2, h);
    for (let i = 0; i < gx; i++) {
      const x = 0.22 + (i / Math.max(1, gx - 1)) * (w - 0.44);
      b.beam('steelDark', [x, Y0 + 0.02, 0.18], [x, Y0 + 0.02, h - 0.18], 0.020, 5);
    }
    for (let j = 0; j < gz; j++) {
      const z = 0.22 + (j / Math.max(1, gz - 1)) * (h - 0.44);
      b.beam('steelDark', [0.18, Y0 + 0.02, z], [w - 0.18, Y0 + 0.02, z], 0.020, 5);
    }
    for (const [cx, cz] of [[0.22, 0.22], [w - 0.22, 0.22], [0.22, h - 0.22], [w - 0.22, h - 0.22]]) {
      b.cbox('metal', 0.06, 0.22, 0.06, 0.008, cx, Y0 + 0.11, cz);
      b.cbox('hazard', 0.072, 0.04, 0.072, 0.005, cx, Y0 + 0.04, cz);
    }
    b.cbox('steelLight', Math.min(0.46, w * 0.34), 0.12, Math.min(0.36, h * 0.28), 0.015, w * 0.35, Y0 + 0.07, h * 0.45);
    b.cbox('sandstone', Math.min(0.34, w * 0.26), 0.10, Math.min(0.28, h * 0.24), 0.012, w * 0.65, Y0 + 0.06, h * 0.62);
    b.cbox('accent', Math.min(0.30, w * 0.22), 0.03, Math.min(0.10, h * 0.10), 0.006, w * 0.65, Y0 + 0.12, h * 0.62);
    b.sphere('glowAmber', 0.026, 0.22, Y0 + 0.24, h - 0.22, 6, 4);
  } else {
    const bw = w - 0.36;
    const bh = h - 0.36;
    b.cbox('concrete', bw * 0.86, 0.14, bh * 0.86, 0.02, w / 2, Y0 + 0.07, h / 2);
    b.cbox('steel', bw * 0.72, 0.20, bh * 0.42, 0.025, w / 2, Y0 + 0.17, h * 0.38);
    b.cbox('accent', bw * 0.66, 0.036, 0.10, 0.008, w / 2, Y0 + 0.28, h * 0.38);
    b.cbox('sandstone', bw * 0.38, 0.15, bh * 0.30, 0.02, w * 0.36, Y0 + 0.15, h * 0.70);
    b.cbox('steelDark', bw * 0.28, 0.11, bh * 0.24, 0.015, w * 0.68, Y0 + 0.13, h * 0.70);
    const sh = 0.46;
    const corners = [[0.20, 0.20], [w - 0.20, 0.20], [w - 0.20, h - 0.20], [0.20, h - 0.20]];
    for (const [cx, cz] of corners) b.beam('metal', [cx, Y0, cz], [cx, Y0 + sh, cz], 0.022, 5);
    for (let k = 0; k < 4; k++) {
      const [ax, az] = corners[k];
      const [bx, bz] = corners[(k + 1) % 4];
      b.beam('metal', [ax, Y0 + sh, az], [bx, Y0 + sh, bz], 0.016, 5);
      b.beam('hazard', [ax, Y0 + sh * 0.55, az], [bx, Y0 + sh * 0.55, bz], 0.013, 4);
      b.beam('steelDark', [ax, Y0 + 0.06, az], [bx, Y0 + sh, bz], 0.009, 4);
    }
    b.beam('craneYellow', [0.20, Y0 + sh, h / 2], [w - 0.20, Y0 + sh, h / 2], 0.018, 5);
    b.sphere('glowAmber', 0.032, w - 0.20, Y0 + sh + 0.03, h - 0.20, 6, 4);
    b.sphere('glowCyan', 0.028, 0.20, Y0 + sh + 0.03, 0.20, 6, 4);
  }
  return instantiateBuilder(b).root;
}

// ---------------------------------------------------------------------------
// Shared WebGL Renderer + Bright Sunlit Arrakis Daylight Rig
// ---------------------------------------------------------------------------
const MAX_CELL = 864;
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
glRenderer.toneMappingExposure = 1.10;
MAX_ANISO = Math.min(16, glRenderer.capabilities.getMaxAnisotropy() || 8);
let curGlW = MAX_CELL, curGlH = MAX_CELL;

const pmrem = new THREE.PMREMGenerator(glRenderer);
const envTex = pmrem.fromScene(new RoomEnvironment(), 0.04).texture;

function createBaseScene() {
  const scene = new THREE.Scene();
  scene.environment = envTex;
  scene.environmentIntensity = 0.42;

  // Bright warm sunlit Arrakis daylight from top-left (-X, +Y, -Z) casting crisp sculptural shadows!
  const sun = new THREE.DirectionalLight(0xfff3dc, 3.65);
  sun.position.set(-7.5, 9.8, -5.0);
  sun.castShadow = true;
  sun.shadow.mapSize.set(2048, 2048);
  sun.shadow.bias = -0.0003;
  sun.shadow.normalBias = 0.010;
  Object.assign(sun.shadow.camera, {
    left: -3.8, right: 3.8, top: 3.8, bottom: -3.8, near: 0.5, far: 30,
  });
  scene.add(sun);

  const fill = new THREE.DirectionalLight(0x8db7e8, 0.42);
  fill.position.set(5.5, 5.0, 6.2);
  scene.add(fill);

  const rim = new THREE.DirectionalLight(0xffedc8, 0.62);
  rim.position.set(4.5, 8.5, -7.5);
  scene.add(rim);

  const hemi = new THREE.HemisphereLight(0xb2ccf0, 0x866844, 0.36);
  scene.add(hemi);

  return { scene, sun, fill, rim, hemi };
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

function makeStructureCamera(tw, th, pitchDeg = 60, extraHeadroom = 0.0) {
  const halfW = (tw / 2) * (1.01 + extraHeadroom * 0.34);
  const halfH = (th / 2) * (1.01 + extraHeadroom * 0.34);
  const targetX = tw / 2;
  const targetZ = th / 2;
  const targetY = 0.24 + extraHeadroom * 0.60;
  return makeOrthoCamera(halfW, halfH, pitchDeg, targetX, targetY, targetZ);
}

// ---------------------------------------------------------------------------
// Crisp 144px/tile Post-Process & 2-Pass Render (Base RGBA + Gray8 Mask)
// ---------------------------------------------------------------------------
function postProcessCell(baseCanvas, maskCanvas, opts = {}) {
  const { sharpen = 0.30, cleanAlpha = true, forceOpaque = false } = opts;
  const w = baseCanvas.width, h = baseCanvas.height;
  const bctx = baseCanvas.getContext('2d', { willReadFrequently: true });
  const img = bctx.getImageData(0, 0, w, h);
  const d = img.data;

  if (forceOpaque) {
    for (let i = 3; i < d.length; i += 4) d[i] = 255;
  } else if (cleanAlpha) {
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
        const u = Math.min(255, Math.round((md[i] * 255) / ba));
        md[i] = md[i + 1] = md[i + 2] = u; md[i + 3] = 255;
      }
    }
    mctx.putImageData(mImg, 0, 0);
  }
}

function renderCellPair(scene, camera, cellW, cellH, rootObj, wantMask, opaqueBgColor = null, postOpts = null) {
  const SS = 2;
  const rw = cellW * SS, rh = cellH * SS;
  if (rw !== curGlW || rh !== curGlH) {
    glRenderer.setSize(rw, rh, false);
    curGlW = rw; curGlH = rh;
  }

  glRenderer.toneMapping = THREE.ACESFilmicToneMapping;
  if (opaqueBgColor !== null) glRenderer.setClearColor(opaqueBgColor, 1);
  else glRenderer.setClearColor(0x000000, 0);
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

// Helper for adding unmasked emissive meshes in animation callbacks
function addEmissive(group, geo, matKey, emissiveScale, px, py, pz, rx = 0, ry = 0, rz = 0) {
  const mat = getMat(matKey, { emissiveScale });
  const m = new THREE.Mesh(geo, mat);
  m.position.set(px, py, pz);
  m.rotation.set(rx, ry, rz);
  m.userData.baseMat = mat;
  m.userData.isHouseMask = false;
  group.add(m);
  return m;
}

// ---------------------------------------------------------------------------
// ALL 16 HOUSE-COLORED STRUCTURE SPECS (Exact Dimensions & Frame Semantics)
// ---------------------------------------------------------------------------
const STRUCT_SPECS = [
  {
    stem: 'palace', build: buildPalace, tw: 3, th: 3, frames: 4, pitch: 61, headroom: 0.19, yCompress: 0.88,
    animate: (f, root, parts, extra) => {
      extra.clear();
      const Y0 = 0.11;
      const scale = f === 3 ? 1.5 : 0.9;
      // Twin entrance braziers
      addEmissive(extra, new THREE.SphereGeometry(f === 3 ? 0.075 : 0.050, 10, 8), 'glowAmber', scale, 1.18, Y0 + 0.26, 2.52);
      addEmissive(extra, new THREE.SphereGeometry(f === 3 ? 0.075 : 0.050, 10, 8), 'glowAmber', scale, 1.82, Y0 + 0.26, 2.52);
      if (f === 3) {
        // Warm illuminated colonnade lantern windows & apex dome gleam
        for (let i = 0; i < 6; i++) {
          const a = (i / 6) * Math.PI + 0.26;
          addEmissive(extra, new THREE.SphereGeometry(0.038, 8, 6), 'glowAmber', 1.3,
            1.50 + Math.cos(a) * 0.84, Y0 + 0.58, 1.30 + Math.sin(a) * 0.84);
        }
        addEmissive(extra, new THREE.SphereGeometry(0.060, 10, 8), 'glowAmber', 1.4, 1.50, Y0 + 1.79, 1.30);
      }
    },
  },
  {
    stem: 'construction_yard', build: buildConstructionYard, tw: 2, th: 2, frames: 4, pitch: 60, headroom: 0.08,
    animate: (f, root, parts, extra) => {
      extra.clear();
      if (parts.crane) parts.crane.rotation.y = f === 3 ? 0.22 : 0.0;
      const Y0 = 0.11;
      if (f === 3) {
        // Active electric cyan welding flash on fabrication jig + amber beacon
        addEmissive(extra, new THREE.SphereGeometry(0.060, 10, 8), 'glowCyan', 1.4, 1.02, Y0 + 0.34, 1.38);
        addEmissive(extra, new THREE.SphereGeometry(0.036, 8, 6), 'glowAmber', 1.4, 0.36, Y0 + 0.48, 1.62);
      }
    },
  },
  {
    stem: 'windtrap', build: buildWindtrap, tw: 2, th: 2, frames: 4, pitch: 60, headroom: 0.05,
    animate: (f, root, parts, extra) => {
      extra.clear();
      const Y0 = 0.11;
      const cowls = [[0.54, 0.54], [1.44, 0.84], [1.02, 1.48]];
      const intensity = f === 3 ? 1.65 : 0.72;
      const rad = f === 3 ? 0.165 : 0.125;
      for (const [cx, cz] of cowls) {
        const mx = cx + 0.10, mz = cz + 0.10;
        addEmissive(extra, new THREE.CylinderGeometry(rad, rad * 1.08, 0.15, 16), 'glowCyan', intensity, mx, Y0 + 0.18, mz);
        addEmissive(extra, new THREE.TorusGeometry(rad * 1.28, 0.026, 6, 18), 'glowCyan', intensity * 1.1, mx, Y0 + 0.13, mz, Math.PI / 2, 0, 0);
      }
    },
  },
  {
    stem: 'refinery', build: buildRefinery, tw: 3, th: 2, frames: 10, pitch: 60, headroom: 0.06,
    animate: (f, root, parts, extra) => {
      extra.clear();
      const Y0 = 0.11;
      addEmissive(extra, new THREE.SphereGeometry(0.036, 8, 6), f % 2 === 0 ? 'glowGreen' : 'glowAmber', 1.3, 1.46, Y0 + 0.53, 0.22);
      if (f >= 4 && f <= 7) {
        const step = f - 4;
        for (let i = 0; i < 4; i++) {
          const lit = (i === step);
          const bz = 0.36 + i * 0.42;
          addEmissive(extra, new THREE.SphereGeometry(lit ? 0.052 : 0.026, 10, 8), lit ? 'glowAmber' : 'glowGreen', lit ? 1.6 : 0.9, 2.04, Y0 + 0.22, bz);
          addEmissive(extra, new THREE.SphereGeometry(lit ? 0.052 : 0.026, 10, 8), lit ? 'glowAmber' : 'glowGreen', lit ? 1.6 : 0.9, 2.90, Y0 + 0.22, bz);
        }
      }
      if (f >= 8) {
        const harv = instantiateBuilder(buildDockedHarvester()).root;
        harv.position.set(2.47, Y0 + 0.06, 1.04);
        extra.add(harv);
        // Active offloading melange chute + green status lamp
        addEmissive(extra, new THREE.CylinderGeometry(0.048, 0.068, 0.30, 10), 'spice', 1.4, 2.26, Y0 + 0.38, 0.90, 0, 0, Math.PI / 2);
        addEmissive(extra, new THREE.SphereGeometry(f === 9 ? 0.072 : 0.052, 10, 8), 'glowAmber', f === 9 ? 1.5 : 1.0, 2.16, Y0 + 0.38, 0.90);
        addEmissive(extra, new THREE.SphereGeometry(0.044, 8, 6), 'glowGreen', 1.4, 2.06, Y0 + 0.54, 0.94);
      }
    },
  },
  {
    stem: 'heavy_factory', build: buildHeavyFactory, tw: 3, th: 2, frames: 8, pitch: 60, headroom: 0.08,
    animate: (f, root, parts, extra) => {
      extra.clear();
      const Y0 = 0.11;
      if (f === 3) {
        addEmissive(extra, new THREE.SphereGeometry(0.040, 8, 6), 'glowAmber', 1.4, 1.48, Y0 + 0.66, 0.94);
      }
      if (f >= 4) {
        const idx = f - 4;
        const intense = idx % 2 === 0 ? 1.3 : 1.7;
        // Open glowing molten-amber assembly bay doorway
        addEmissive(extra, new THREE.BoxGeometry(0.06, 0.28, 0.50), 'glowAmber', intense, 1.44, Y0 + 0.18, 1.38);
        // Crisp electric-cyan welding arc flashes (never giant white circles!)
        addEmissive(extra, new THREE.SphereGeometry(idx % 2 === 0 ? 0.058 : 0.042, 10, 8), 'glowCyan', intense, 1.72 + idx * 0.22, Y0 + 0.12, 1.24 + (idx % 2) * 0.24);
        addEmissive(extra, new THREE.SphereGeometry(0.036, 8, 6), 'glowAmber', intense, 1.94 + (3 - idx) * 0.16, Y0 + 0.14, 1.50 - (idx % 2) * 0.20);
        // Warm amber heat glow BELOW the cross-bars inside upper-left turbine vent!
        addEmissive(extra, new THREE.CylinderGeometry(0.14, 0.14, 0.02, 14), 'glowAmber', 1.1, 0.56, Y0 + 0.665, 0.52);
      }
    },
  },
  {
    stem: 'light_factory', build: buildLightFactory, tw: 2, th: 2, frames: 6, pitch: 60, headroom: 0.05,
    animate: (f, root, parts, extra) => {
      extra.clear();
      const Y0 = 0.11;
      if (f === 3) {
        addEmissive(extra, new THREE.SphereGeometry(0.034, 8, 6), 'glowAmber', 1.3, 0.88, Y0 + 0.42, 1.08);
      }
      if (f >= 4) {
        addEmissive(extra, new THREE.BoxGeometry(0.06, 0.24, 0.38), 'glowAmber', f === 5 ? 1.7 : 1.3, 0.92, Y0 + 0.15, 1.36);
        addEmissive(extra, new THREE.SphereGeometry(f === 5 ? 0.055 : 0.038, 10, 8), 'glowCyan', 1.5, 1.18, Y0 + 0.11, 1.36);
      }
    },
  },
  {
    stem: 'hightech_factory', build: buildHighTechFactory, tw: 3, th: 2, frames: 8, pitch: 60, headroom: 0.07,
    animate: (f, root, parts, extra) => {
      extra.clear();
      const Y0 = 0.11;
      if (f >= 4) {
        const idx = f - 4;
        const pulse = idx % 2 === 0 ? 1.15 : 1.55;
        // Vivid electric-cyan aerospace assembly ring (preserves radial spoke detail!)
        addEmissive(extra, new THREE.TorusGeometry(0.30, 0.026, 8, 24), 'glowCyan', pulse, 1.52, Y0 + 0.15, 1.38, Math.PI / 2, 0, 0);
        addEmissive(extra, new THREE.CylinderGeometry(0.095, 0.095, 0.15, 14), 'glowCyan', pulse * 1.1, 1.52, Y0 + 0.14, 1.38);
        const beacons = [[2.10, 0.22], [2.82, 0.22], [2.82, 1.78], [2.10, 1.78]];
        for (let i = 0; i < 4; i++) {
          const lit = (i === idx || i === (idx + 2) % 4);
          addEmissive(extra, new THREE.SphereGeometry(lit ? 0.052 : 0.030, 8, 6), lit ? 'glowCyan' : 'glowAmber', lit ? 1.6 : 0.9, beacons[i][0], Y0 + 0.30, beacons[i][1]);
        }
      }
    },
  },
  {
    stem: 'repair_yard', build: buildRepairYard, tw: 3, th: 2, frames: 10, pitch: 60, headroom: 0.06,
    animate: (f, root, parts, extra) => {
      extra.clear();
      const Y0 = 0.11;
      let gxOff = 0.0;
      if (f >= 6) {
        const step = f - 6;
        gxOff = -0.34 + step * 0.24;
      }
      if (parts.gantry) parts.gantry.position.x = 1.96 + gxOff;
      if (f >= 6) {
        const idx = f - 6;
        const gx = 1.96 + gxOff;
        addEmissive(extra, new THREE.SphereGeometry(idx % 2 === 0 ? 0.062 : 0.042, 10, 8), 'glowCyan', 1.6, gx, Y0 + 0.18, 1.04);
        addEmissive(extra, new THREE.SphereGeometry(idx % 2 === 1 ? 0.062 : 0.042, 10, 8), 'glowCyan', 1.6, gx, Y0 + 0.18, 1.44);
        addEmissive(extra, new THREE.SphereGeometry(0.044, 8, 6), 'glowAmber', 1.5, gx, Y0 + 0.66, 0.66);
        addEmissive(extra, new THREE.SphereGeometry(0.044, 8, 6), 'glowAmber', 1.5, gx, Y0 + 0.66, 1.82);
      } else if (f % 2 === 1) {
        addEmissive(extra, new THREE.SphereGeometry(0.036, 8, 6), 'glowAmber', 1.3, 1.96, Y0 + 0.66, 0.66);
      }
    },
  },
  {
    stem: 'starport', build: buildStarport, tw: 3, th: 3, frames: 10, pitch: 61, headroom: 0.17, yCompress: 0.88,
    animate: (f, root, parts, extra) => {
      extra.clear();
      const Y0 = 0.11;
      if (parts.beacon) parts.beacon.rotation.y = (f - 2) * (Math.PI / 4);
      const corners = [[1.44, 1.44], [2.80, 1.44], [2.80, 2.80], [1.44, 2.80]];
      const activeIdx = (f - 2) % 4;
      for (let i = 0; i < 4; i++) {
        const lit = (f >= 4) && (i === activeIdx || i === (activeIdx + 2) % 4);
        addEmissive(extra, new THREE.SphereGeometry(lit ? 0.062 : 0.036, 10, 8),
          lit ? (f >= 8 ? 'glowCyan' : 'glowAmber') : 'glowAmber',
          lit ? 1.6 : 0.8, corners[i][0], Y0 + 0.34, corners[i][1]);
      }
      if (f >= 4) {
        addEmissive(extra, new THREE.TorusGeometry(0.24, 0.024, 6, 20), f >= 8 ? 'glowCyan' : 'glowAmber',
          f % 2 === 0 ? 1.5 : 1.0, 2.12, Y0 + 0.14, 2.12, Math.PI / 2, 0, 0);
      }
    },
  },
  {
    stem: 'barracks', build: buildBarracks, tw: 2, th: 2, frames: 4, pitch: 60, headroom: 0.04,
    animate: (f, root, parts, extra) => {
      extra.clear();
      const Y0 = 0.11;
      if (f === 3) {
        addEmissive(extra, new THREE.BoxGeometry(0.18, 0.04, 0.05), 'glowAmber', 1.4, 1.00, Y0 + 0.10, 0.66);
        addEmissive(extra, new THREE.BoxGeometry(0.18, 0.04, 0.05), 'glowAmber', 1.4, 1.00, Y0 + 0.10, 1.34);
      }
    },
  },
  {
    stem: 'wor', build: buildWOR, tw: 2, th: 2, frames: 4, pitch: 60, headroom: 0.06,
    animate: (f, root, parts, extra) => {
      extra.clear();
      const Y0 = 0.11;
      if (f === 3) {
        for (const [cx, cz] of [[0.40, 0.40], [1.60, 0.40], [0.40, 1.60], [1.60, 1.60]]) {
          addEmissive(extra, new THREE.SphereGeometry(0.034, 8, 6), 'glowRed', 1.5, cx, Y0 + 0.62, cz);
        }
        addEmissive(extra, new THREE.SphereGeometry(0.042, 8, 6), 'glowAmber', 1.4, 1.00, Y0 + 0.20, 1.00);
      }
    },
  },
  {
    stem: 'radar', build: buildRadar, tw: 2, th: 2, frames: 6, pitch: 60, headroom: 0.16, yCompress: 0.88,
    animate: (f, root, parts) => {
      if (parts.dish) {
        parts.dish.rotation.y = -Math.PI / 4 + (f - 2) * (Math.PI / 2);
      }
    },
  },
  {
    stem: 'silo', build: buildSilo, tw: 2, th: 2, frames: 4, pitch: 60, headroom: 0.05,
    animate: (f, root, parts, extra) => {
      extra.clear();
      const Y0 = 0.11;
      if (f === 3) {
        for (const [vx, vz] of [[0.64, 0.64], [1.26, 1.32]]) {
          // Brimming full 3D granular melange spice mound seated cleanly above the pit cylinder!
          const sb = new Builder({ aoHeight: 0.12 });
          sb.cyl('spice', 0.385, 0.39, 0.04, 24, vx, Y0 + 0.445, vz);
          sb.cone('spice', 0.385, 0.16, 24, vx, Y0 + 0.535, vz);
          sb.torus('spice', 0.23, 0.036, vx, Y0 + 0.465, vz, Math.PI / 2, 0, 0, 20, 6);
          const spiceRoot = instantiateBuilder(sb).root;
          extra.add(spiceRoot);
          addEmissive(extra, new THREE.TorusGeometry(0.375, 0.015, 6, 22), 'glowAmber', 0.85, vx, Y0 + 0.455, vz, Math.PI / 2, 0, 0);
        }
      }
    },
  },
  {
    stem: 'ix', build: buildIX, tw: 2, th: 2, frames: 4, pitch: 60, headroom: 0.08,
    animate: (f, root, parts, extra) => {
      extra.clear();
      const Y0 = 0.11;
      if (f === 3) {
        // Vivid electric turquoise-cyan Ixian reactor energy surge (never blown-out white!)
        addEmissive(extra, new THREE.TorusGeometry(0.28, 0.026, 8, 24), 'glowCyan', 1.45, 1.42, Y0 + 0.21, 1.38, Math.PI / 2, 0, 0);
        addEmissive(extra, new THREE.SphereGeometry(0.115, 14, 10), 'glowCyan', 1.65, 1.42, Y0 + 0.23, 1.38);
        addEmissive(extra, new THREE.SphereGeometry(0.042, 8, 6), 'glowCyan', 1.5, 0.98, Y0 + 0.25, 1.18);
        addEmissive(extra, new THREE.SphereGeometry(0.042, 8, 6), 'glowCyan', 1.5, 0.98, Y0 + 0.25, 1.46);
      }
    },
  },
  {
    stem: 'gun_turret', build: buildGunTurret, tw: 1, th: 1, frames: 10, pitch: 60, headroom: 0.10,
    animate: (f, root, parts) => {
      if (parts.turret) parts.turret.rotation.y = Math.PI / 2 - (f - 2) * (Math.PI / 4);
    },
  },
  {
    stem: 'rocket_turret', build: buildRocketTurret, tw: 1, th: 1, frames: 10, pitch: 60, headroom: 0.10,
    animate: (f, root, parts) => {
      if (parts.turret) parts.turret.rotation.y = Math.PI / 2 - (f - 2) * (Math.PI / 4);
    },
  },
];

function computeMaskCoverage(baseCanvas, maskCanvas, frameIdx, numFrames) {
  const cw = baseCanvas.width / numFrames;
  const ch = baseCanvas.height;
  const bd = baseCanvas.getContext('2d', { willReadFrequently: true }).getImageData(frameIdx * cw, 0, cw, ch).data;
  const md = maskCanvas.getContext('2d', { willReadFrequently: true }).getImageData(frameIdx * cw, 0, cw, ch).data;
  let opaque = 0, masked = 0;
  for (let i = 0; i < bd.length; i += 4) {
    if (bd[i + 3] > 128) {
      opaque++;
      if (md[i] > 128) masked++;
    }
  }
  return opaque > 0 ? (masked / opaque) * 100 : 0;
}

async function renderStructures() {
  const { scene } = createBaseScene();
  for (const spec of STRUCT_SPECS) {
    setStatus('Structure: ' + spec.stem);
    const cellW = spec.tw * TILE_PX;
    const cellH = spec.th * TILE_PX;
    const baseSheet = document.createElement('canvas');
    baseSheet.width = spec.frames * cellW;
    baseSheet.height = cellH;
    const bctx = baseSheet.getContext('2d', { willReadFrequently: true });

    const maskSheet = document.createElement('canvas');
    maskSheet.width = baseSheet.width;
    maskSheet.height = baseSheet.height;
    const mctx = maskSheet.getContext('2d', { willReadFrequently: true });

    const zStretch = 1.07;
    const cam = makeStructureCamera(spec.tw, spec.th * zStretch, spec.pitch, spec.headroom);
    const structPostOpts = { sharpen: 0.30, cleanAlpha: true };

    // Build stages 0 & 1
    for (const stage of [0, 1]) {
      const buildRoot = makeConstructionFrame(spec.tw, spec.th, stage);
      buildRoot.scale.set(1, 1, zStretch);
      scene.add(buildRoot);
      const { baseCanvas, maskCanvas } = renderCellPair(scene, cam, cellW, cellH, buildRoot, true, null, structPostOpts);
      bctx.drawImage(baseCanvas, stage * cellW, 0);
      mctx.drawImage(maskCanvas, stage * cellW, 0);
      scene.remove(buildRoot);
    }

    // Complete & animated frames 2..N-1
    const inst = instantiateBuilder(spec.build());
    const extraGroup = new THREE.Group();
    inst.root.add(extraGroup);
    inst.root.scale.set(1, spec.yCompress ?? 1, zStretch);
    scene.add(inst.root);

    for (let f = 2; f < spec.frames; f++) {
      if (spec.animate) spec.animate(f, inst.root, inst.parts, extraGroup);
      const { baseCanvas, maskCanvas } = renderCellPair(scene, cam, cellW, cellH, inst.root, true, null, structPostOpts);
      bctx.drawImage(baseCanvas, f * cellW, 0);
      mctx.drawImage(maskCanvas, f * cellW, 0);
    }

    scene.remove(inst.root);
    const cov = computeMaskCoverage(baseSheet, maskSheet, Math.min(2, spec.frames - 1), spec.frames);
    console.log('[BLDG] MASK_PCT ' + spec.stem + ': ' + cov.toFixed(1) + '%');
    await saveSheetPair(spec.stem, baseSheet, maskSheet);
  }
}

async function renderWall() {
  setStatus('Structure: wall (75 tiles)');
  const { scene } = createBaseScene();
  const table = buildWallLookup();
  const cellW = TILE_PX, cellH = TILE_PX;
  const cols = 25, rows = 3;
  const sheet = document.createElement('canvas');
  sheet.width = cols * cellW;
  sheet.height = rows * cellH;
  const ctx = sheet.getContext('2d', { willReadFrequently: true });

  const pitch = 76;
  const zStretch = 1 / Math.sin((pitch * Math.PI) / 180);
  const cam = makeOrthoCamera(0.5, 0.5, pitch, 0.5, 0.14, 0.5 * zStretch);

  const wallPostOpts = { sharpen: 0.30, cleanAlpha: false, forceOpaque: true };
  for (let idx = 0; idx < 75; idx++) {
    const mesh = buildWallTileMesh(table[idx]);
    mesh.scale.set(1, 1, zStretch);
    scene.add(mesh);
    const { baseCanvas } = renderCellPair(scene, cam, cellW, cellH, mesh, false, 0x7a7366, wallPostOpts);
    ctx.drawImage(baseCanvas, (idx % cols) * cellW, Math.floor(idx / cols) * cellH);
    scene.remove(mesh);
  }
  await saveSheetPair('wall', sheet, null);
}

// ---------------------------------------------------------------------------
// VISUAL VERIFICATION CONTACT SHEET (ALL 17 BUILDINGS AT 1:1 144px/TILE ON REAL ROCK!)
// ---------------------------------------------------------------------------
function tintPreview(baseCanvas, maskCanvas, rgb) {
  const out = document.createElement('canvas');
  out.width = baseCanvas.width;
  out.height = baseCanvas.height;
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
      tr += (255 - tr) * sp;
      tg += (255 - tg) * sp;
      tb += (255 - tb) * sp;
    }
    bd[i]     = Math.max(0, Math.min(255, Math.round(bd[i] * (1 - t) + tr * t)));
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
  ctx.beginPath();
  ctx.rect(rx, ry, rw, rh);
  ctx.clip();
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
    ctx.fillStyle = fallbackHex;
    ctx.fillRect(rx, ry, rw, rh);
  }
  ctx.restore();
}

async function renderContactSheet() {
  setStatus('Building 1:1 144px/tile Authentic Dune II Buildings contact sheet...');
  const terrainImg = await loadImage('/terrain.png');
  const ROCK_COL = 8, ROCK_ROW = 1;

  const ATREIDES  = [36, 118, 242];
  const HARKONNEN = [224, 36, 28];
  const ORDOS     = [28, 196, 94];

  const W = 2560, H = 1920;
  const c = document.createElement('canvas');
  c.width = W; c.height = H;
  const ctx = c.getContext('2d', { willReadFrequently: true });
  fillTerrainRect(ctx, terrainImg, ROCK_COL, ROCK_ROW, 0, 0, W, H, '#85735e');

  const drawLabel = (text, x, y) => {
    ctx.fillStyle = 'rgba(14,12,10,0.88)';
    ctx.fillRect(x - 3, y - 14, text.length * 7.8 + 10, 18);
    ctx.fillStyle = '#fff6e0';
    ctx.font = 'bold 13px monospace';
    ctx.fillText(text, x + 2, y - 1);
  };

  drawLabel('AUTHENTIC DUNE II HIGH-RES BUILDINGS (144 px/tile, 1:1 NATIVE) — ATREIDES / HARKONNEN / ORDOS ACCENTS OVER ROCK', 18, 24);

  const drawFrame = (stem, frame, rgb, x, y, label) => {
    const e = renderedSheets.get(stem);
    const t = tintPreview(e.base, e.mask, rgb);
    const spec = STRUCT_SPECS.find(s => s.stem === stem);
    const cw = t.width / spec.frames, ch = t.height;
    ctx.drawImage(t, frame * cw, 0, cw, ch, x, y, cw, ch);
    drawLabel(label, x, y + ch + 18);
    return cw;
  };

  // Row 1 (y = 44): Palace (Atreides), Palace (Harkonnen), Starport (Ordos), Construction Yard (Atreides), Windtrap[2] & Windtrap[3] (Harkonnen)
  let x = 18, y = 44;
  x += drawFrame('palace', 2, ATREIDES, x, y, 'palace[2] Atreides (432x432)') + 18;
  x += drawFrame('palace', 3, HARKONNEN, x, y, 'palace[3] Harkonnen (432x432)') + 18;
  x += drawFrame('starport', 5, ORDOS, x, y, 'starport[5] Ordos (432x432)') + 18;
  x += drawFrame('construction_yard', 2, ATREIDES, x, y, 'construction_yard[2] Atr') + 18;
  x += drawFrame('windtrap', 2, HARKONNEN, x, y, 'windtrap[2] idle Hark') + 18;
  x += drawFrame('windtrap', 3, ORDOS, x, y, 'windtrap[3] pulse Ord') + 18;

  // Row 2 (y = 516): Heavy Factory[2], Heavy Factory[5] active, Refinery[2] idle, Refinery[8] docked, HighTech[5] active
  x = 18; y = 516;
  x += drawFrame('heavy_factory', 2, HARKONNEN, x, y, 'heavy_factory[2] Hark') + 18;
  x += drawFrame('heavy_factory', 5, ATREIDES, x, y, 'heavy_factory[5] active Atr') + 18;
  x += drawFrame('refinery', 2, ATREIDES, x, y, 'refinery[2] idle Atr') + 18;
  x += drawFrame('refinery', 8, HARKONNEN, x, y, 'refinery[8] docked Hark') + 18;
  x += drawFrame('hightech_factory', 5, ATREIDES, x, y, 'hightech_factory[5] Atr') + 18;

  // Row 3 (y = 846): Repair Yard[7] active crane, Light Factory[4], Barracks[2], WOR[2], Radar[2] & [4], Silo[2] empty & [3] FULL, IX[3]
  x = 18; y = 846;
  x += drawFrame('repair_yard', 7, ORDOS, x, y, 'repair_yard[7] active Ord') + 18;
  x += drawFrame('light_factory', 4, ATREIDES, x, y, 'light_factory[4] Atr') + 18;
  x += drawFrame('barracks', 2, ATREIDES, x, y, 'barracks[2] Atr') + 18;
  x += drawFrame('wor', 2, HARKONNEN, x, y, 'wor[2] Hark') + 18;
  x += drawFrame('radar', 2, ORDOS, x, y, 'radar[2] Ord') + 18;
  x += drawFrame('radar', 4, ATREIDES, x, y, 'radar[4] rot Atr') + 18;
  x += drawFrame('ix', 3, ORDOS, x, y, 'ix[3] glow Ord') + 18;

  // Row 4 (y = 1176): Silo[2] empty, Silo[3] full spice, Construction Yard[3], Turrets (4 angles each!), Build stages 0 & 1
  x = 18; y = 1176;
  x += drawFrame('silo', 2, ATREIDES, x, y, 'silo[2] empty Atr') + 18;
  x += drawFrame('silo', 3, HARKONNEN, x, y, 'silo[3] FULL spice Hark') + 18;
  x += drawFrame('construction_yard', 3, HARKONNEN, x, y, 'construction_yard[3] Hark') + 18;

  // Gun Turret & Rocket Turret (4 angles each: N, E, S, W = frames 2, 4, 6, 8)
  const gt = tintPreview(renderedSheets.get('gun_turret').base, renderedSheets.get('gun_turret').mask, ATREIDES);
  const rt = tintPreview(renderedSheets.get('rocket_turret').base, renderedSheets.get('rocket_turret').mask, HARKONNEN);
  const rtOrd = tintPreview(renderedSheets.get('rocket_turret').base, renderedSheets.get('rocket_turret').mask, ORDOS);
  for (let k = 0; k < 4; k++) {
    ctx.drawImage(gt, (2 + k * 2) * 144, 0, 144, 144, x + k * 148, y, 144, 144);
    ctx.drawImage(rt, (2 + k * 2) * 144, 0, 144, 144, x + k * 148, y + 148, 144, 144);
  }
  drawLabel('gun_turret (N/E/S/W, Atreides) & rocket_turret (N/E/S/W, Harkonnen)', x, y + 306);
  // Extra Rocket Turret SE & NW in Ordos
  ctx.drawImage(rtOrd, 5 * 144, 0, 144, 144, x + 604, y, 144, 144);
  ctx.drawImage(rtOrd, 9 * 144, 0, 144, 144, x + 604, y + 148, 144, 144);
  drawLabel('rocket_turret SE/NW Ord', x + 604, y + 306);

  // Build stages 0 & 1 (Construction Yard)
  const cyT = tintPreview(renderedSheets.get('construction_yard').base, renderedSheets.get('construction_yard').mask, ATREIDES);
  ctx.drawImage(cyT, 0, 0, 576, 288, x + 780, y, 576, 288);
  drawLabel('build stages 0 & 1 (288x288 each)', x + 780, y + 306);

  // Row 5 (y = 1520): Wall tiles (row 0 intact 0..12 + row 1 damaged samples 25..31)
  const wallImg = renderedSheets.get('wall').base;
  ctx.drawImage(wallImg, 0, 0, 13 * 144, 144, 18, 1520, 13 * 144, 144);
  drawLabel('wall row 0: rubble(0) + intact tiles 1..12 (144x144 opaque)', 18, 1682);
  ctx.drawImage(wallImg, 0, 144, 10 * 144, 144, 18, 1712, 10 * 144, 144);
  drawLabel('wall row 1: damaged tiles 25..34 (144x144 opaque)', 18, 1874);

  await uploadSheet('__contact_sheet__.png', c, false);
}

// ---------------------------------------------------------------------------
// Main Pipeline
// ---------------------------------------------------------------------------
try {
  await renderStructures();
  await renderWall();
  await renderContactSheet();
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
    const rel = url.pathname.slice('/three/'.length);
    serveStaticFile(res, path.join(THREE_DIR, rel));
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
          : path.join(OUT_DIR, path.basename(file));
        fs.writeFileSync(target, png);
        if (file !== '__contact_sheet__.png') {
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
console.log(`Rendering Authentic Dune II High Res Buildings via headless Chrome at ${pageUrl}`);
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
    if (line.includes('CONSOLE') || line.includes('ERROR') || line.includes('BLDG')) {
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
  console.log(`\nDone! Generated ${uploadedFiles.length} building files (${(totalBytes / (1024 * 1024)).toFixed(2)} MB total).`);
  console.log(`Contact sheet: ${CONTACT_SHEET}`);
} catch (err) {
  console.error('\nRender failed:', err);
  exitCode = 1;
} finally {
  chrome.kill('SIGTERM');
  server.close();
}
process.exit(exitCode);

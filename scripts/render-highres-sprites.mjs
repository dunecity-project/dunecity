#!/usr/bin/env node
/**
 * Render True-HD High Res (144 px/tile, 3x linear / 9x pixels over 48 px/tile,
 * 81x pixels over Classic 16 px/tile) 3D sprites and house-color masks for
 * DuneCity using procedural Three.js models from crocone/dune-arrakis
 * (GPL-2.0-or-later) via headless Chrome (Metal/WebGL).
 *
 * Usage:
 *   node scripts/render-highres-sprites.mjs \
 *     [--da-dir /path/to/dune-arrakis] \
 *     [--three-dir /path/to/node_modules/three] \
 *     [--out-dir imported_sprites/highres] \
 *     [--contact-sheet /private/tmp/dunecity-work/highres-hd-sprites/contact_sheet.png]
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
const WORK_TMP = '/private/tmp/dunecity-work/highres-hd-sprites';

function firstExisting(candidates) {
  for (const p of candidates) {
    if (p && fs.existsSync(p)) return p;
  }
  return null;
}

const DA_DIR = firstExisting([
  args['da-dir'],
  path.join(WORK_TMP, 'da'),
  path.join(PREV_WORK_TMP, 'da'),
  path.join(SCRATCH_BASE, 'da'),
]);
const THREE_DIR = firstExisting([
  args['three-dir'],
  path.join(WORK_TMP, 'node_modules/three'),
  path.join(PREV_WORK_TMP, 'node_modules/three'),
  path.join(SCRATCH_BASE, 'demo/node_modules/three'),
  path.join(DA_DIR || '', 'node_modules/three'),
]);
const OUT_DIR = path.resolve(args['out-dir'] || path.join(REPO_ROOT, 'imported_sprites/highres'));
const CONTACT_SHEET = args['contact-sheet']
  ? path.resolve(args['contact-sheet'])
  : path.join(WORK_TMP, 'contact_sheet.png');
const CLOSEUP_SHEET = path.join(path.dirname(CONTACT_SHEET), 'closeup_vehicles.png');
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
// Minimal fast lossless PNG encoder (RGBA8 & Gray8) with Paeth row filtering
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
  // channels: 4 = RGBA (colorType 6), 1 = Grayscale (colorType 0)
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
  ihdr[8] = 8; // bit depth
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
// Browser renderer HTML + JS module (served to headless Chrome)
// ---------------------------------------------------------------------------
const RENDERER_HTML = `<!doctype html>
<html>
<head>
<meta charset="utf-8">
<title>HighRes Sprite Renderer</title>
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
import { UNIT_DEFS } from '/da/src/render/models/units.js';
import { STRUCT_DEFS } from '/da/src/render/models/structures.js';

const logEl = document.getElementById('status');
function setStatus(msg) {
  logEl.textContent = msg;
  console.log('[RENDER]', msg);
}

// ---------------------------------------------------------------------------
// High-Resolution 512x512 Procedural PBR Texture Sets (Map + Normal + Roughness)
// Replaces dune-arrakis's softer 128-256px textures with crisp bolted steel
// armor plating, high-frequency machined metal, raised steel tank track cleats,
// weathered diagonal hazard stripes, and sharp aggregate concrete / sandstone!
// ---------------------------------------------------------------------------
const HD_SCALE = 3; // 144 px/tile (3x linear over 48 px/tile)

let MAX_ANISO = 8;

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
      // 3x3 Sobel kernel for ultra-crisp, artifact-free bevel normals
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
        // Subtle sunlit top-left specular crescent on bolt dome
        const rim = (dx + dy < 0) ? 1.14 : 0.94;
        A[idx] = Math.min(1.0, A[idx] * (0.98 + 0.14 * k) * rim);
        R[idx] = Math.max(0.28, R[idx] * 0.68);
      } else {
        // Dark machined countersink seat ring around bolt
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

  // Fine directional brushed-metal micro-grain (anisotropic horizontal streaks)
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

  // Asymmetric armored steel panel grid sized so seams & rivets read razor-sharp at 144px/tile,
  // with NO repeating dark vent boxes that would polka-dot large building roofs!
  const xs = [0, 128, 256, 368];
  const ys = [0, 112, 240, 384];

  // Crisp 5px dark beveled seam + 3px sunlit raised edge bevel!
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
      // Bright chamfered metallic edge highlight next to groove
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

  // Per-plate subtle height step, slight metallic tone variation, and precision corner/edge rivets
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
      // Corner & perimeter rivets spaced crisply every 36px
      const pad = 12;
      const step = 36;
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

  // Subtle architectural sub-seams (clean thin panel lines & flush bolted hatch without dark polka-dots)
  const fillRect = (x0, y0, w, h, dh, da, dr) => {
    for (let y = y0; y < y0 + h; y++) {
      const row = wrapIdx(y, n) * n;
      for (let x = x0; x < x0 + w; x++) {
        const i = row + wrapIdx(x, n);
        H[i] += dh;
        A[i] = Math.max(0, Math.min(1, A[i] * da));
        R[i] = Math.max(0.2, Math.min(1, R[i] * dr));
      }
    }
  };
  // Flush recessed service hatch frame (outline groove only, not a dark blob!)
  fillRect(28, 136, 76, 3, -0.26, 0.64, 1.15);
  fillRect(28, 209, 76, 3, -0.26, 0.64, 1.15);
  fillRect(28, 136, 3, 76, -0.26, 0.64, 1.15);
  fillRect(101, 136, 3, 76, -0.26, 0.64, 1.15);
  fillRect(31, 139, 70, 70, +0.08, 1.03, 0.90);
  for (const [bx, by] of [[39, 147], [93, 147], [39, 201], [93, 201]]) {
    stampBolt(H, A, R, n, bx, by, 4.2);
  }
  if (!isAccent) {
    // Subtle machined stiffening ribs on steel armor only (no dark repeating dots on roofs!)
    for (let k = 0; k < 4; k++) {
      fillRect(152, 28 + k * 16, 82, 3, -0.18, 0.72, 1.12);
      fillRect(152, 31 + k * 16, 82, 2, +0.12, 1.08, 0.82);
    }
  }

  // Crisp bare-metal edge-wear micro-scratches along panel seams & surfaces
  const scratchCount = isAccent ? 65 : 110;
  for (let k = 0; k < scratchCount; k++) {
    let x = rng() * n, y = rng() * n;
    const a = rng() * Math.PI * 2;
    const len = 10 + rng() * 38;
    const thickness = rng() < 0.35 ? 2 : 1;
    for (let s = 0; s < len; s++) {
      x += Math.cos(a); y += Math.sin(a);
      const ix = wrapIdx(Math.round(x), n);
      const iy = wrapIdx(Math.round(y), n);
      for (let dt = 0; dt < thickness; dt++) {
        const i = wrapIdx(iy + dt, n) * n + ix;
        H[i] -= 0.05;
        A[i] = Math.min(1.0, A[i] * (isAccent ? 1.10 : 1.20));
        R[i] = Math.max(0.24, R[i] * 0.52);
      }
    }
  }

  // Subtle vertical oil/weathering streaks (light and clean, never muddy!)
  for (let k = 0; k < (isAccent ? 14 : 24); k++) {
    const x = Math.floor(rng() * n);
    const y0 = Math.floor(rng() * n);
    const len = 24 + rng() * 68;
    const w = 2 + Math.floor(rng() * 3);
    for (let s = 0; s < len; s++) {
      const f = 1 - s / len;
      const row = wrapIdx(y0 + s, n) * n;
      for (let dx = 0; dx < w; dx++) {
        const i = row + wrapIdx(x + dx, n);
        A[i] *= 1 - (isAccent ? 0.12 : 0.20) * f;
        R[i] = Math.min(1.0, R[i] + 0.08 * f);
      }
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

  // Fine CNC-machined / brushed steel bands along X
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
  // Machined collar seams & bolt flanges
  for (const y0 of [0, 256]) {
    for (let x = 0; x < n; x++) {
      for (let w = 0; w < 4; w++) {
        const i = wrapIdx(y0 + w, n) * n + x;
        H[i] -= 0.32;
        A[i] *= 0.56;
        R[i] = 0.92;
      }
      for (let w = 4; w < 7; w++) {
        const i = wrapIdx(y0 + w, n) * n + x;
        H[i] += 0.10;
        A[i] = Math.min(1.0, A[i] * 1.12);
        R[i] = 0.32;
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
  // 512x512 heavy steel tank track links: 8 crisp links across X (64px/link)
  // Dark shadowed gaps between links + bright sunlit metallic grouser cleats!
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
        // Deep dark shadowed gap between track links
        h = 0.02;
        a = 0.16;
        r = 0.96;
      } else if (px < 20) {
        // Sloped leading shoulder of cleat
        const t = (px - 12) / 8;
        h = 0.28 + t * 0.62;
        a = 0.34 + t * 0.30;
        r = 0.72 - t * 0.24;
      } else if (px < 42) {
        // Bold raised sunlit steel grouser cleat crown!
        h = 0.94;
        a = 0.68;
        r = 0.42;
        // Extra crisp specular highlight on the cleat's leading & trailing steel ridges
        if (px < 25 || px >= 38) {
          h = 1.0;
          a = 0.84;
          r = 0.32;
        }
        // Center guide-horn recess notch across cleat width
        if (isCenterNotch) {
          h = 0.32;
          a = 0.24;
          r = 0.90;
        }
      } else if (px < 50) {
        // Trailing chamfer bevel
        const t = (px - 42) / 8;
        h = 0.90 - t * 0.56;
        a = 0.56 - t * 0.26;
        r = 0.52 + t * 0.30;
      } else {
        // Lower track shoe flat pad
        h = 0.34;
        a = 0.30;
        r = 0.86;
        if (isEdgePin) {
          h = 0.54;
          a = 0.48;
          r = 0.62;
        }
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

  // Crisp 2x2 poured concrete expansion joints with beveled sunlit edges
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

  // Formwork tie-rod holes along slab edges
  for (const sy of [0, 256]) {
    for (const sx of [0, 256]) {
      for (const [dx, dy] of [[32, 32], [224, 32], [32, 224], [224, 224], [128, 32], [128, 224]]) {
        const cx = sx + dx, cy = sy + dy;
        for (let oy = -5; oy <= 5; oy++) {
          for (let ox = -5; ox <= 5; ox++) {
            const dist = Math.hypot(ox, oy);
            if (dist > 4.5) continue;
            const i = wrapIdx(cy + oy, n) * n + wrapIdx(cx + ox, n);
            H[i] -= 0.30 * (1 - dist / 4.5);
            A[i] *= 0.65;
          }
        }
      }
    }
  }

  // Crisp hairline stress cracks
  for (let c = 0; c < 14; c++) {
    let x = rng() * n, y = rng() * n;
    let a = rng() * Math.PI * 2;
    const len = 50 + rng() * 110;
    for (let s = 0; s < len; s++) {
      a += (rng() - 0.5) * 0.55;
      x += Math.cos(a); y += Math.sin(a);
      for (let w = 0; w < 2; w++) {
        const i = wrapIdx(Math.round(y) + w, n) * n + wrapIdx(Math.round(x), n);
        H[i] -= 0.34;
        A[i] *= 0.64;
      }
    }
  }

  // Aggregate pits
  for (let k = 0; k < 500; k++) {
    const cx = Math.floor(rng() * n), cy = Math.floor(rng() * n);
    const rad = 1.8 + rng() * 2.5;
    const ri = Math.ceil(rad);
    for (let dy = -ri; dy <= ri; dy++) {
      for (let dx = -ri; dx <= ri; dx++) {
        const dist = Math.hypot(dx, dy);
        if (dist > rad) continue;
        const i = wrapIdx(cy + dy, n) * n + wrapIdx(cx + dx, n);
        H[i] -= 0.24 * (1 - dist / rad);
        A[i] *= 0.84;
      }
    }
  }

  return {
    map: buildGrayTex(A, n, true, [1.0, 0.982, 0.945]),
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
    H[i] = 0.5 + (fine[i] - 0.5) * 0.26 + (big[i] - 0.5) * 0.12 + grain * 0.5;
    A[i] = 0.80 + big[i] * 0.18 + grain;
    R[i] = 0.84 + fine[i] * 0.16;
  }

  // Crisp dressed sandstone ashlar courses: 8 rows x 4 blocks per 512px
  for (let row = 0; row < 8; row++) {
    const y0 = row * 64;
    const off = (row % 2) * 64;
    for (let b = 0; b < 4; b++) {
      const bx = b * 128 + off;
      const shade = 0.90 + rng() * 0.18;
      const dh = (rng() - 0.5) * 0.10;
      for (let y = y0 + 5; y < y0 + 64; y++) {
        const rIdx = wrapIdx(y, n) * n;
        const topBevel = (y < y0 + 8) ? 1.10 : 1.0;
        for (let x = bx + 5; x < bx + 128; x++) {
          const i = rIdx + wrapIdx(x, n);
          const leftBevel = (x < bx + 8) ? 1.07 : 1.0;
          A[i] = Math.min(1, A[i] * shade * topBevel * leftBevel);
          H[i] += dh + (topBevel > 1 || leftBevel > 1 ? 0.08 : 0);
        }
      }
      // Vertical mortar groove (5px)
      for (let y = y0; y < y0 + 64; y++) {
        const rIdx = wrapIdx(y, n) * n;
        for (let w = 0; w < 5; w++) {
          const i = rIdx + wrapIdx(bx + w, n);
          H[i] -= 0.48;
          A[i] *= 0.48;
          R[i] = 0.98;
        }
      }
    }
    // Horizontal mortar groove (5px)
    for (let x = 0; x < n; x++) {
      for (let w = 0; w < 5; w++) {
        const i = wrapIdx(y0 + w, n) * n + x;
        H[i] -= 0.48;
        A[i] *= 0.48;
        R[i] = 0.98;
      }
    }
  }

  // Erosion pits
  for (let k = 0; k < 360; k++) {
    const cx = Math.floor(rng() * n), cy = Math.floor(rng() * n);
    const rad = 2.0 + rng() * 3.5;
    const ri = Math.ceil(rad);
    for (let dy = -ri; dy <= ri; dy++) {
      for (let dx = -ri; dx <= ri; dx++) {
        const dist = Math.hypot(dx, dy);
        if (dist > rad) continue;
        const i = wrapIdx(cy + dy, n) * n + wrapIdx(cx + dx, n);
        H[i] -= 0.28 * (1 - dist / rad);
        A[i] *= 0.86;
      }
    }
  }

  return {
    map: buildGrayTex(A, n, true, [1.0, 0.965, 0.91]),
    normalMap: buildNormalTex(H, n, 3.4),
    roughnessMap: buildGrayTex(R, n, false),
  };
}

function buildHDHazardSet() {
  // Crisp weathered diagonal industrial amber/black safety stripes on metal!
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
      // Subtle metallic scratch wear
      const chip = grit[i] > 0.78;
      let cr, cg, cb;
      if (chip) {
        cr = 175 * g; cg = 180 * g; cb = 186 * g;
        R[i] = 0.34;
        H[i] = 0.44;
      } else if (stripe) {
        cr = 236 * g; cg = 172 * g; cb = 28 * g;
        R[i] = 0.52;
        H[i] = 0.54;
      } else {
        cr = 38 * g; cg = 42 * g; cb = 48 * g;
        R[i] = 0.68;
        H[i] = 0.49;
      }
      const o = i * 4;
      d[o]     = Math.min(255, Math.round(cr));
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
    case 'sandstone':     s = buildHDSandstoneSet();    break;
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
// Material overrides: BRIGHT SUNLIT MILITARY STEEL & ALUMINUM (not dark charcoal,
// not washed-out pastel!) + calibrated neutral house-paint base for Pass 1,
// and flat unlit white/black for Pass 2 mask.
// ---------------------------------------------------------------------------
const neutralMatCache = new Map();

const MASK_WHITE = new THREE.MeshBasicMaterial({
  color: 0xffffff,
  side: THREE.DoubleSide,
  toneMapped: false,
});
const MASK_BLACK = new THREE.MeshBasicMaterial({
  color: 0x000000,
  side: THREE.DoubleSide,
  toneMapped: false,
});

function getNeutralMaterial(key, extra = {}) {
  const ck = key + ':' + (extra.emissiveScale ?? 1) + ':' + (extra.tint || '');
  if (neutralMatCache.has(ck)) return neutralMatCache.get(ck);

  const src = getMaterial(key, 1);
  const m = src.clone();
  // Remove dune-arrakis's built-in envMap so scene.environment + environmentIntensity govern IBL
  m.envMap = null;
  m.envMapIntensity = 0.68;

  switch (key) {
    case 'accent':
      // Calibrated clean white metallic paint with crisp 512x512 bolted armor seams!
      // Target: sunlit faces ~0.72..0.90 lum, shaded faces ~0.42..0.58 lum so
      // C++ tintHighResHouseSurface produces vivid, bright sunlit metallic house colors!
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
      // Bright sunlit military steel armor (#78828d) with crisp rivets & beveled panel seams
      m.color = new THREE.Color(0x78828d);
      m.metalness = 0.72;
      m.roughness = 0.34;
      m.envMapIntensity = 0.92;
      applyHDTex(m, 'plating', 1.30);
      break;
    case 'hullLight':
      // Bright sunlit brushed aluminum / light armor steel (#8c96a2 — crisp without blowing out angled roofs!)
      m.color = new THREE.Color(0x8c96a2);
      m.metalness = 0.54;
      m.roughness = 0.44;
      m.envMapIntensity = 0.70;
      applyHDTex(m, 'plating', 1.26);
      break;
    case 'trim':
      // Sunlit burnished military brass/gold trim (#cfa24a)
      m.color = new THREE.Color(0xcfa24a);
      m.metalness = 0.84;
      m.roughness = 0.26;
      m.envMapIntensity = 1.05;
      applyHDTex(m, 'metal', 0.85);
      break;
    case 'dark':
      // Crisp dark gunmetal recesses, mantlets, vents, grates (#343940 — not pitch black!)
      m.color = new THREE.Color(0x343940);
      m.metalness = 0.66;
      m.roughness = 0.42;
      m.envMapIntensity = 0.62;
      applyHDTex(m, 'plating', 1.25);
      break;
    case 'metal':
    case 'metal2':
      // Bright machined forged steel barrels, struts, cranes, wheels (#b4bdc7)
      m.color = new THREE.Color(0xb4bdc7);
      m.metalness = 0.88;
      m.roughness = 0.24;
      m.envMapIntensity = 1.15;
      applyHDTex(m, 'metal', 0.95);
      break;
    case 'chrome':
      m.color = new THREE.Color(0xd2dae2);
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
      // High-res steel track links: dark #2a2d32 shadow troughs + bright #5c636b sunlit steel cleats!
      m.color = new THREE.Color(0x98a1ab);
      m.metalness = 0.52;
      m.roughness = 0.68;
      m.envMapIntensity = 0.55;
      applyHDTex(m, 'tread', 1.48);
      break;
    case 'rubber':
      m.color = new THREE.Color(0x22252a);
      m.metalness = 0.08;
      m.roughness = 0.86;
      m.envMapIntensity = 0.28;
      break;
    case 'hazard':
      // Crisp diagonal black/amber industrial hazard stripes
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
    case 'concrete':
      m.color = new THREE.Color(0x9c9385);
      m.roughness = 0.86;
      m.envMapIntensity = 0.34;
      applyHDTex(m, 'concrete', 1.28);
      break;
    case 'concreteDark':
      m.color = new THREE.Color(0x686055);
      m.roughness = 0.90;
      m.envMapIntensity = 0.28;
      applyHDTex(m, 'concrete', 1.28);
      break;
    case 'sandstone':
      m.color = new THREE.Color(0xc29a6a);
      m.roughness = 0.84;
      m.envMapIntensity = 0.32;
      applyHDTex(m, 'sandstone', 1.30);
      break;
    case 'worm':
      m.color = new THREE.Color(0x967554);
      m.roughness = 0.72;
      m.metalness = 0.06;
      m.envMapIntensity = 0.44;
      applyHDTex(m, 'worm', 1.25);
      break;
    case 'membrane':
      m.color = new THREE.Color(0xdce2e8);
      m.metalness = 0.22;
      m.roughness = 0.28;
      m.opacity = 0.84;
      m.envMapIntensity = 0.82;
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

  if (extra.tint) {
    m.color = new THREE.Color(extra.tint);
  }
  neutralMatCache.set(ck, m);
  return m;
}

const templateCache = new Map();
function buildTemplate(kind, name, style, extraFn = null) {
  const key = kind + ':' + name + ':' + style + (extraFn ? ':x' : '');
  if (templateCache.has(key)) return templateCache.get(key);
  const defs = kind === 'unit' ? UNIT_DEFS : STRUCT_DEFS;
  const fn = defs[name];
  if (!fn) throw new Error('Missing model def: ' + kind + ':' + name);
  const b = new Builder({ style, aoHeight: kind === 'unit' ? 0.16 : 0.30 });
  fn(b, style);
  if (extraFn) extraFn(b, style);
  const t = b.build();

  // Balanced baked vertex-color AO: gives shaded flanks sculptural 3D depth (~0.45-0.58)
  // while keeping sunlit tops bright & clean (~0.75-0.88).
  const aoGamma = kind === 'unit' ? 1.28 : 1.22;
  for (const pdef of Object.values(t)) {
    for (const { mat, geo } of pdef.meshes) {
      if (NO_AO.has(mat)) continue;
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

/**
 * Instantiate a dune-arrakis model with customizable material remapping
 * (so specific parts can be mapped to 'accent' for clear house readability)
 * and house-mask tagging.
 */
function instantiateModel(kind, name, opts = {}) {
  const style = opts.style || 'atreides';
  const t = buildTemplate(kind, name, style, opts.extraFn || null);
  const remapPartMat = opts.remapPartMat || null; // (partName, matName) => newMatName
  const extraHouseMats = new Set(opts.houseMats || []);
  extraHouseMats.add('accent');
  extraHouseMats.add('accentGlow');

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
      mesh.userData.isHouseMask = extraHouseMats.has(matName);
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
// Shared WebGL renderer + BRIGHT SUNLIT Arrakis lighting setup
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
glRenderer.toneMappingExposure = 1.08;
MAX_ANISO = Math.min(16, glRenderer.capabilities.getMaxAnisotropy() || 8);
let curGlW = MAX_CELL, curGlH = MAX_CELL;

const pmrem = new THREE.PMREMGenerator(glRenderer);
const envTex = pmrem.fromScene(new RoomEnvironment(), 0.04).texture;

function createBaseScene() {
  const scene = new THREE.Scene();
  scene.environment = envTex;
  // Crisp sunlit studio/desert IBL: bright metallic highlights without washing out shaded sides
  scene.environmentIntensity = 0.38;

  // Strong bright warm Arrakis sunlight from top-left (-X, +Y, -Z) casting crisp shadows
  const sun = new THREE.DirectionalLight(0xfff2da, 3.60);
  sun.position.set(-7.5, 9.8, -5.0);
  sun.castShadow = true;
  sun.shadow.mapSize.set(2048, 2048);
  sun.shadow.bias = -0.0003;
  sun.shadow.normalBias = 0.010;
  Object.assign(sun.shadow.camera, {
    left: -3.5, right: 3.5, top: 3.5, bottom: -3.5, near: 0.5, far: 30,
  });
  scene.add(sun);

  // Clean cool desert-sky fill from opposite side so shaded faces sit around 0.44..0.58
  const fill = new THREE.DirectionalLight(0x88b2e2, 0.34);
  fill.position.set(5.5, 4.8, 6.0);
  scene.add(fill);

  // Crisp top-back rim light to highlight top bevels, gun barrels, hatches, and armor seams
  const rim = new THREE.DirectionalLight(0xffebc8, 0.58);
  rim.position.set(4.5, 8.5, -7.5);
  scene.add(rim);

  // Balanced Arrakis hemisphere bounce (crisp sunlit top vs sculptural shaded sides)
  const hemi = new THREE.HemisphereLight(0xaac6ec, 0x7d6240, 0.30);
  scene.add(hemi);

  return { scene, sun, fill, rim, hemi };
}

// ---------------------------------------------------------------------------
// Post-processing for True-HD 144px/tile sprites:
// NO thick cartoon black outline! Only clean anti-aliased edge cleanup,
// alpha-unpremultiplied halo-free mask edges, and mild high-res micro-sharpening.
// ---------------------------------------------------------------------------
function postProcessCell(baseCanvas, maskCanvas, opts = {}) {
  const {
    sharpen = 0.32,         // mild high-res micro-sharpening (0.28..0.35)
    cleanAlpha = true,      // clean tiny <8 alpha dust while keeping smooth AA edges
    forceOpaque = false,    // 100% opaque (wall.png)
  } = opts;

  const w = baseCanvas.width;
  const h = baseCanvas.height;
  const bctx = baseCanvas.getContext('2d', { willReadFrequently: true });
  const img = bctx.getImageData(0, 0, w, h);
  const d = img.data;

  // 1. Gentle alpha-edge cleanup (keeps smooth 2x SSAA anti-aliasing, zeros RGB on alpha=0 for tiny PNGs)
  if (forceOpaque) {
    for (let i = 3; i < d.length; i += 4) d[i] = 255;
  } else if (cleanAlpha) {
    for (let i = 0; i < d.length; i += 4) {
      const a = d[i + 3];
      if (a < 8) {
        d[i] = d[i + 1] = d[i + 2] = d[i + 3] = 0;
      }
    }
  }

  // 2. Mild alpha-aware 3x3 unsharp mask (brings out 144px rivets, seams & tread cleats without ringing)
  if (sharpen > 0) {
    const src = new Uint8ClampedArray(d);
    const kWeights = [1, 2, 1, 2, 4, 2, 1, 2, 1];
    for (let y = 0; y < h; y++) {
      for (let x = 0; x < w; x++) {
        const idx = (y * w + x) * 4;
        const a0 = src[idx + 3];
        if (a0 <= 32) continue;

        let sr = 0, sg = 0, sb = 0, sw = 0;
        let ki = 0;
        for (let dy = -1; dy <= 1; dy++) {
          const ny = y + dy;
          for (let dx = -1; dx <= 1; dx++, ki++) {
            const nx = x + dx;
            if (nx < 0 || nx >= w || ny < 0 || ny >= h) continue;
            const nidx = (ny * w + nx) * 4;
            const na = src[nidx + 3];
            if (na <= 20) continue;
            const wt = kWeights[ki] * (na / 255);
            sr += src[nidx] * wt;
            sg += src[nidx + 1] * wt;
            sb += src[nidx + 2] * wt;
            sw += wt;
          }
        }
        if (sw > 0) {
          const br = sr / sw;
          const bg = sg / sw;
          const bb = sb / sw;
          const amt = sharpen * Math.min(1, (a0 - 32) / 140);
          d[idx]     = Math.max(0, Math.min(255, Math.round(src[idx]     + amt * (src[idx]     - br))));
          d[idx + 1] = Math.max(0, Math.min(255, Math.round(src[idx + 1] + amt * (src[idx + 1] - bg))));
          d[idx + 2] = Math.max(0, Math.min(255, Math.round(src[idx + 2] + amt * (src[idx + 2] - bb))));
        }
      }
    }
  }

  bctx.putImageData(img, 0, 0);

  // 3. Unpremultiply exterior mask edges against base alpha so house-colored silhouettes
  //    have ZERO pale/gray edge halo while interior steel/accent edges stay smoothly anti-aliased!
  if (maskCanvas) {
    const mctx = maskCanvas.getContext('2d', { willReadFrequently: true });
    const mImg = mctx.getImageData(0, 0, w, h);
    const md = mImg.data;
    for (let i = 0; i < d.length; i += 4) {
      const ba = d[i + 3];
      if (ba === 0) {
        md[i] = md[i + 1] = md[i + 2] = 0;
        md[i + 3] = 255;
      } else if (ba < 250 && md[i] > 0) {
        const unpremul = Math.min(255, Math.round((md[i] * 255) / ba));
        md[i] = md[i + 1] = md[i + 2] = unpremul;
        md[i + 3] = 255;
      }
    }
    mctx.putImageData(mImg, 0, 0);
  }
}

// ---------------------------------------------------------------------------
// Helper: render one cell (Pass 1 RGBA + optional Pass 2 grayscale mask)
// with 2x supersampling (1.5x for huge 432x432 cells) + crisp HD post-process!
// ---------------------------------------------------------------------------
function renderCellPair(scene, camera, cellW, cellH, rootObj, wantMask, opaqueBgColor = null, postOpts = null) {
  const SS = (cellW >= 432 && cellH >= 432) ? 2 : 2;
  const rw = cellW * SS;
  const rh = cellH * SS;
  if (rw !== curGlW || rh !== curGlH) {
    glRenderer.setSize(rw, rh, false);
    curGlW = rw;
    curGlH = rh;
  }

  // Pass 1: full color PBR
  glRenderer.toneMapping = THREE.ACESFilmicToneMapping;
  if (opaqueBgColor !== null) {
    glRenderer.setClearColor(opaqueBgColor, 1);
  } else {
    glRenderer.setClearColor(0x000000, 0);
  }
  setMaskPass(rootObj, false);
  glRenderer.render(scene, camera);

  const baseCanvas = document.createElement('canvas');
  baseCanvas.width = cellW;
  baseCanvas.height = cellH;
  const bctx = baseCanvas.getContext('2d', { willReadFrequently: true });
  bctx.imageSmoothingEnabled = true;
  bctx.imageSmoothingQuality = 'high';
  bctx.drawImage(glRenderer.domElement, 0, 0, rw, rh, 0, 0, cellW, cellH);

  let maskCanvas = null;
  if (wantMask) {
    // Pass 2: occlusion-accurate flat white/black mask
    glRenderer.toneMapping = THREE.NoToneMapping;
    glRenderer.setClearColor(0x000000, 1);
    setMaskPass(rootObj, true);
    glRenderer.render(scene, camera);

    maskCanvas = document.createElement('canvas');
    maskCanvas.width = cellW;
    maskCanvas.height = cellH;
    const mctx = maskCanvas.getContext('2d', { willReadFrequently: true });
    mctx.imageSmoothingEnabled = true;
    mctx.imageSmoothingQuality = 'high';
    mctx.drawImage(glRenderer.domElement, 0, 0, rw, rh, 0, 0, cellW, cellH);
    setMaskPass(rootObj, false);
  }

  if (postOpts) {
    postProcessCell(baseCanvas, maskCanvas, postOpts);
  } else if (maskCanvas) {
    postProcessCell(baseCanvas, maskCanvas, { sharpen: 0, cleanAlpha: true });
  }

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
// Upload raw RGBA / Gray8 pixels directly to Node server -> optimal PNG
// ---------------------------------------------------------------------------
async function uploadSheet(filename, canvas, isGrayMask = false) {
  const ctx = canvas.getContext('2d', { willReadFrequently: true });
  const { width, height, data } = ctx.getImageData(0, 0, canvas.width, canvas.height);
  let payload;
  if (isGrayMask) {
    payload = new Uint8Array(width * height);
    for (let i = 0, p = 0; i < data.length; i += 4, p++) {
      payload[p] = data[i]; // R channel (R=G=B)
    }
  } else {
    // Zero RGB on fully transparent pixels for optimal lossless PNG compression
    for (let i = 0; i < data.length; i += 4) {
      if (data[i + 3] === 0) {
        data[i] = data[i + 1] = data[i + 2] = 0;
      }
    }
    payload = new Uint8Array(data.buffer, data.byteOffset, data.byteLength);
  }
  const url = '/upload?file=' + encodeURIComponent(filename)
    + '&w=' + width + '&h=' + height + '&ch=' + (isGrayMask ? 1 : 4);
  const resp = await fetch(url, { method: 'POST', body: payload });
  if (!resp.ok) throw new Error('Upload failed for ' + filename + ': ' + resp.status);
}

// Store rendered canvases in memory for building the visual contact sheet!
const renderedSheets = new Map();

async function saveSheetPair(stem, baseCanvas, maskCanvas) {
  renderedSheets.set(stem, { base: baseCanvas, mask: maskCanvas });
  await uploadSheet(stem + '.png', baseCanvas, false);
  if (maskCanvas) {
    await uploadSheet(stem + '_mask.png', maskCanvas, true);
  }
}

// ---------------------------------------------------------------------------
// Construction scaffolding helper for structure build frames 0 & 1
// ---------------------------------------------------------------------------
function makeConstructionFrame(w, h, stage, st) {
  const b = new Builder({ style: st, aoHeight: 0.25 });
  // Concrete foundation matching bkit.foundation(b, w, h)
  b.cbox('concrete', w - 0.04, 0.12, h - 0.04, 0.025, w / 2, 0, h / 2);
  const t = 0.03;
  b.box('concreteDark', w - 0.08, 0.014, t, w / 2, 0.063, 0.05);
  b.box('concreteDark', w - 0.08, 0.014, t, w / 2, 0.063, h - 0.05);
  b.box('concreteDark', t, 0.014, h - 0.14, 0.05, 0.063, h / 2);
  b.box('concreteDark', t, 0.014, h - 0.14, w - 0.05, 0.063, h / 2);
  for (const [x, z] of [[0.14, 0.14], [w - 0.14, 0.14], [0.14, h - 0.14], [w - 0.14, h - 0.14]]) {
    b.box('hazard', 0.09, 0.005, 0.02, x, 0.064, z);
    b.box('hazard', 0.02, 0.005, 0.09, x, 0.064, z);
  }

  const Y0 = 0.06;
  if (stage === 0) {
    // Stage 0: laid steel grid, corner rebar pylons, material crates, hazard markers
    const gx = Math.max(2, w);
    const gz = Math.max(2, h);
    for (let i = 0; i < gx; i++) {
      const x = 0.22 + (i / Math.max(1, gx - 1)) * (w - 0.44);
      b.beam('dark', [x, Y0 + 0.02, 0.18], [x, Y0 + 0.02, h - 0.18], 0.018, 5);
    }
    for (let j = 0; j < gz; j++) {
      const z = 0.22 + (j / Math.max(1, gz - 1)) * (h - 0.44);
      b.beam('dark', [0.18, Y0 + 0.02, z], [w - 0.18, Y0 + 0.02, z], 0.018, 5);
    }
    // Corner vertical steel girders
    for (const [cx, cz] of [[0.22, 0.22], [w - 0.22, 0.22], [0.22, h - 0.22], [w - 0.22, h - 0.22]]) {
      b.cbox('metal', 0.055, 0.22, 0.055, 0.008, cx, Y0 + 0.11, cz);
      b.cbox('hazard', 0.065, 0.035, 0.065, 0.004, cx, Y0 + 0.04, cz);
    }
    // Stacked armor plates & house-colored prefab module crate
    b.cbox('hullLight', Math.min(0.45, w * 0.35), 0.12, Math.min(0.35, h * 0.3), 0.015, w * 0.35, Y0 + 0.06, h * 0.45);
    b.cbox('accent', Math.min(0.32, w * 0.26), 0.09, Math.min(0.26, h * 0.24), 0.01, w * 0.65, Y0 + 0.045, h * 0.6);
    b.sphere('glowAmber', 0.022, 0.22, Y0 + 0.24, h - 0.22, 6, 4);
  } else {
    // Stage 1: half-built concrete core, exposed steel truss girders, machinery & scaffolding
    const bw = w - 0.36;
    const bh = h - 0.36;
    // Lower poured concrete/steel walls (open interior bay so it looks actively under construction)
    b.cbox('concrete', bw * 0.86, 0.14, bh * 0.86, 0.02, w / 2, Y0 + 0.07, h / 2);
    b.cbox('hull', bw * 0.72, 0.18, bh * 0.42, 0.025, w / 2, Y0 + 0.16, h * 0.38);
    // Crisp house-colored trim stripe along the half-built wall (not a giant flat roof!)
    b.cbox('accent', bw * 0.75, 0.032, 0.12, 0.008, w / 2, Y0 + 0.26, h * 0.38);
    b.cbox('hullLight', bw * 0.38, 0.14, bh * 0.30, 0.02, w * 0.36, Y0 + 0.14, h * 0.70);
    b.cbox('dark', bw * 0.28, 0.10, bh * 0.24, 0.015, w * 0.68, Y0 + 0.12, h * 0.70);
    // Steel scaffolding cage + cross-bracing
    const sh = 0.46;
    const corners = [[0.2, 0.2], [w - 0.2, 0.2], [w - 0.2, h - 0.2], [0.2, h - 0.2]];
    for (const [cx, cz] of corners) {
      b.beam('metal', [cx, Y0, cz], [cx, Y0 + sh, cz], 0.02, 5);
    }
    for (let k = 0; k < 4; k++) {
      const [ax, az] = corners[k];
      const [bx, bz] = corners[(k + 1) % 4];
      b.beam('metal', [ax, Y0 + sh, az], [bx, Y0 + sh, bz], 0.015, 5);
      b.beam('hazard', [ax, Y0 + sh * 0.55, az], [bx, Y0 + sh * 0.55, bz], 0.012, 4);
      b.beam('dark', [ax, Y0 + 0.06, az], [bx, Y0 + sh, bz], 0.009, 4);
    }
    // Overhead steel girder truss
    b.beam('trim', [0.2, Y0 + sh, h / 2], [w - 0.2, Y0 + sh, h / 2], 0.016, 5);
    b.sphere('glowAmber', 0.03, w - 0.2, Y0 + sh + 0.03, h - 0.2, 6, 4);
    b.sphere('glowCyan', 0.028, 0.2, Y0 + sh + 0.03, 0.2, 6, 4);
  }

  const tpl = b.build();
  const root = new THREE.Group();
  for (const { mat: matName, geo } of tpl.body.meshes) {
    const mat = getNeutralMaterial(matName);
    const mesh = new THREE.Mesh(geo, mat);
    mesh.castShadow = true;
    mesh.receiveShadow = true;
    mesh.userData.baseMat = mat;
    mesh.userData.matName = matName;
    mesh.userData.isHouseMask = (matName === 'accent' || matName === 'accentGlow');
    root.add(mesh);
  }
  return root;
}

// ---------------------------------------------------------------------------
// 1. RENDER ALL 21 HOUSE-COLORED UNITS (including split tank hulls + turrets)
// ---------------------------------------------------------------------------
// Consistent pixels-per-world-unit for tanks and their turrets at 144 px/tile (3x 48 px/tile)!
const TANK_PPU = 52 * HD_SCALE;       // tank_base/gun (144px), launcher/sonic/deviator_gun (162px)
const SIEGE_PPU = 44 * HD_SCALE;      // siegetank_base/gun (144px) — full unclipped twin muzzle brakes!
const DEV_PPU = 46 * HD_SCALE;        // devastator_base/gun (180px) — full unclipped twin plasma cannons!

function makeSplitFilter(mode) {
  // mode: 'base' hides turret+barrel; 'gun' hides body
  return (root, parts) => {
    if (mode === 'base') {
      if (parts.turret) parts.turret.visible = false;
      if (parts.barrel) parts.barrel.visible = false;
    } else if (mode === 'gun') {
      // Hide direct body meshes on root, keep turret + barrel visible!
      for (const child of root.children) {
        if (child.isMesh) child.visible = false;
      }
      if (parts.turret) {
        // Recenter turret ring pivot to (0, top, 0) so independent hull+turret
        // rotations stay dead-center on the tank's turret ring!
        parts.turret.position.x = 0;
        parts.turret.position.z = 0;
      }
    }
  };
}

const UNIT_SPECS = [
  // Split tracked tanks (hull + turret share EXACT PPU and 3D origin!)
  {
    stem: 'tank_base', model: 'tank', style: 'atreides',
    cols: 8, rows: 1, cellW: 48 * HD_SCALE, cellH: 48 * HD_SCALE, ppu: TANK_PPU, split: 'base',
  },
  {
    stem: 'tank_gun', model: 'tank', style: 'atreides',
    cols: 8, rows: 1, cellW: 48 * HD_SCALE, cellH: 48 * HD_SCALE, ppu: TANK_PPU, split: 'gun',
  },
  {
    stem: 'siegetank_base', model: 'siegeTank', style: 'atreides',
    cols: 8, rows: 1, cellW: 48 * HD_SCALE, cellH: 48 * HD_SCALE, ppu: SIEGE_PPU, split: 'base',
  },
  {
    stem: 'siegetank_gun', model: 'siegeTank', style: 'atreides',
    cols: 8, rows: 1, cellW: 48 * HD_SCALE, cellH: 48 * HD_SCALE, ppu: SIEGE_PPU, split: 'gun',
  },
  {
    stem: 'devastator_base', model: 'devastator', style: 'harkonnen',
    cols: 8, rows: 1, cellW: 60 * HD_SCALE, cellH: 60 * HD_SCALE, ppu: DEV_PPU, split: 'base',
    // Boost top armor visibility for house tinting on the massive Devastator
    extraFn: (b) => {
      b.part('body');
      b.cbox('accent', 0.24, 0.025, 0.38, 0.006, 0.22, 0.415, 0);
      b.cbox('accent', 0.34, 0.025, 0.34, 0.006, -0.27, 0.495, 0);
    },
  },
  {
    stem: 'devastator_gun', model: 'devastator', style: 'harkonnen',
    cols: 8, rows: 1, cellW: 60 * HD_SCALE, cellH: 60 * HD_SCALE, ppu: DEV_PPU, split: 'gun',
    extraFn: (b) => {
      b.part('turret');
      b.cbox('accent', 0.22, 0.022, 0.24, 0.006, -0.02, 0.545, 0);
    },
  },
  {
    stem: 'launcher_gun', model: 'launcher', style: 'atreides',
    cols: 8, rows: 1, cellW: 54 * HD_SCALE, cellH: 54 * HD_SCALE, ppu: TANK_PPU, split: 'gun',
    // Make launcher pod casing house-colored so it reads crisply on top of tank_base
    remapPartMat: (part, mat) => (part === 'turret' && mat === 'hull') ? 'accent' : mat,
  },
  {
    stem: 'sonictank_gun', model: 'sonicTank', style: 'atreides',
    cols: 8, rows: 1, cellW: 54 * HD_SCALE, cellH: 54 * HD_SCALE, ppu: TANK_PPU, split: 'gun',
    // Make sonic turret housing & yoke arms house-colored while dish stays chrome/cyan
    remapPartMat: (part, mat) => (part === 'turret' && mat === 'hull') ? 'accent' : mat,
  },
  {
    stem: 'deviator_gun', model: 'deviator', style: 'ordos',
    cols: 8, rows: 1, cellW: 54 * HD_SCALE, cellH: 54 * HD_SCALE, ppu: TANK_PPU, split: 'gun',
    remapPartMat: (part, mat) => (part === 'turret' && mat === 'hull') ? 'accent' : mat,
  },

  // Light wheeled vehicles
  {
    stem: 'quad', model: 'quad', style: 'atreides',
    cols: 8, rows: 1, cellW: 48 * HD_SCALE, cellH: 48 * HD_SCALE, ppu: 70 * HD_SCALE,
  },
  {
    stem: 'trike', model: 'trike', style: 'atreides',
    cols: 8, rows: 1, cellW: 48 * HD_SCALE, cellH: 48 * HD_SCALE, ppu: 71 * HD_SCALE,
  },

  // Heavy support vehicles
  {
    stem: 'harvester', model: 'harvester', style: 'atreides',
    cols: 8, rows: 1, cellW: 66 * HD_SCALE, cellH: 66 * HD_SCALE, ppu: 56 * HD_SCALE,
  },
  {
    stem: 'mcv', model: 'mcv', style: 'atreides',
    cols: 8, rows: 1, cellW: 66 * HD_SCALE, cellH: 66 * HD_SCALE, ppu: 56 * HD_SCALE,
  },

  // Air units
  {
    stem: 'carryall', model: 'carryall', style: 'atreides',
    cols: 8, rows: 2, cellW: 72 * HD_SCALE, cellH: 72 * HD_SCALE, ppu: 54 * HD_SCALE, yOffset: -0.02,
    onRow: (row, root, parts, extraGroup) => {
      extraGroup.clear();
      if (row === 1) {
        // Carrying cargo: glowing cyan tractor clamp + bright orange thruster flare
        const clamp = new THREE.Mesh(
          new THREE.TorusGeometry(0.11, 0.02, 8, 18),
          getNeutralMaterial('glowCyan', { emissiveScale: 1.5 }),
        );
        clamp.rotation.x = Math.PI / 2;
        clamp.position.set(0, -0.22, 0);
        clamp.userData.isHouseMask = false;
        clamp.userData.baseMat = clamp.material;
        extraGroup.add(clamp);

        for (const z of [-0.58, 0.58]) {
          const flare = new THREE.Mesh(
            new THREE.ConeGeometry(0.042, 0.16, 10),
            getNeutralMaterial('glowAmber', { emissiveScale: 2.0 }),
          );
          flare.rotation.z = Math.PI / 2;
          flare.position.set(-0.24, 0.04, z);
          flare.userData.isHouseMask = false;
          flare.userData.baseMat = flare.material;
          extraGroup.add(flare);
        }
        for (const z of [-0.12, 0.12]) {
          const flare = new THREE.Mesh(
            new THREE.ConeGeometry(0.048, 0.18, 10),
            getNeutralMaterial('glowAmber', { emissiveScale: 2.0 }),
          );
          flare.rotation.z = Math.PI / 2;
          flare.position.set(-0.52, -0.02, z);
          flare.userData.isHouseMask = false;
          flare.userData.baseMat = flare.material;
          extraGroup.add(flare);
        }
      }
    },
  },
  {
    stem: 'frigate', model: 'frigate', style: 'atreides',
    cols: 8, rows: 1, cellW: 72 * HD_SCALE, cellH: 72 * HD_SCALE, ppu: 31 * HD_SCALE, yOffset: 0.0,
  },
  {
    stem: 'ornithopter', model: 'ornithopter', style: 'atreides',
    cols: 8, rows: 3, cellW: 48 * HD_SCALE, cellH: 48 * HD_SCALE, ppu: 40 * HD_SCALE, yOffset: 0.02,
    // Bold house-colored wing root & fuselage accents so ornithopters read crisply over desert sand
    remapPartMat: (part, mat) => {
      if (part === 'body' && mat === 'hull') return 'dark';
      if ((part === 'wingL' || part === 'wingR') && mat === 'trim') return 'accent';
      return mat;
    },
    extraFn: (b) => {
      b.part('body');
      b.cbox('accent', 0.28, 0.022, 0.09, 0.004, -0.02, 0.056, 0);
    },
    onRow: (row, root, parts) => {
      const flapAngles = [0.42, 0.0, -0.38];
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
    const inst = instantiateModel('unit', spec.model, {
      style: spec.style,
      remapPartMat: spec.remapPartMat,
      extraFn: spec.extraFn,
    });
    const extraGroup = new THREE.Group();
    inst.root.add(extraGroup);
    if (spec.split) {
      makeSplitFilter(spec.split)(inst.root, inst.parts);
    }
    holder.add(inst.root);
    scene.add(holder);

    const halfW = (spec.cellW / 2) / spec.ppu;
    const halfH = (spec.cellH / 2) / spec.ppu;
    const targetY = spec.yOffset ?? 0.14;
    const cam = makeOrthoCamera(halfW, halfH, 58, 0, targetY, 0);

    const unitPostOpts = { sharpen: 0.34, cleanAlpha: true };

    for (let row = 0; row < spec.rows; row++) {
      if (spec.onRow) spec.onRow(row, inst.root, inst.parts, extraGroup);
      for (let col = 0; col < spec.cols; col++) {
        // ANGLETYPE: 0=RIGHT (+X), 1=RIGHTUP, 2=UP (-Z), 3=LEFTUP, 4=LEFT (-X), 5=LEFTDOWN, 6=DOWN (+Z), 7=RIGHTDOWN
        holder.rotation.y = col * (Math.PI / 4);
        const { baseCanvas, maskCanvas } = renderCellPair(scene, cam, spec.cellW, spec.cellH, holder, true, null, unitPostOpts);
        bctx.drawImage(baseCanvas, col * spec.cellW, row * spec.cellH);
        mctx.drawImage(maskCanvas, col * spec.cellW, row * spec.cellH);
      }
    }

    scene.remove(holder);
    await saveSheetPair(spec.stem, baseSheet, maskSheet);
  }
}

// ---------------------------------------------------------------------------
// 2. RENDER INFANTRY (single 4x3 + 3-man squads 4x4)
// ---------------------------------------------------------------------------
const INFANTRY_SPECS = [
  { stem: 'soldier',  model: 'soldier',  style: 'atreides', cols: 4, rows: 3, cellW: 30 * HD_SCALE, cellH: 30 * HD_SCALE, ppu: 102 * HD_SCALE, squad: false },
  { stem: 'trooper',  model: 'trooper',  style: 'atreides', cols: 4, rows: 3, cellW: 30 * HD_SCALE, cellH: 30 * HD_SCALE, ppu: 96 * HD_SCALE,  squad: false },
  {
    stem: 'saboteur', model: 'saboteur', style: 'ordos', cols: 4, rows: 3, cellW: 30 * HD_SCALE, cellH: 30 * HD_SCALE, ppu: 102 * HD_SCALE, squad: false,
    // Add crisp house-colored hood crest & shoulder cape so team color reads clearly
    extraFn: (b) => {
      b.cbox('accent', 0.04, 0.02, 0.095, 0.004, 0.005, 0.15, 0);
      b.hemi('accent', 0.036, 0.024, 0.168, 0, 10);
    },
  },
  { stem: 'infantry', model: 'soldier',  style: 'atreides', cols: 4, rows: 4, cellW: 42 * HD_SCALE, cellH: 42 * HD_SCALE, ppu: 80 * HD_SCALE,  squad: true },
  { stem: 'troopers', model: 'trooper',  style: 'atreides', cols: 4, rows: 4, cellW: 42 * HD_SCALE, cellH: 42 * HD_SCALE, ppu: 76 * HD_SCALE,  squad: true },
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
    // Squad triangle offsets matching classic/MD 3-trooper formation
    const offsets = spec.squad
      ? [[-0.10, -0.09], [0.10, -0.09], [0.0, 0.11]]
      : [[0, 0]];

    for (const [ox, oz] of offsets) {
      const sub = new THREE.Group();
      const inst = instantiateModel('unit', spec.model, {
        style: spec.style,
        extraFn: spec.extraFn,
        // Make helmet top + chest armor house-colored on soldier/trooper so tiny 30px sprites read super clearly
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

    // InfantryBase.cpp: col 0=RIGHT, col 1=UP, col 2=LEFT, col 3=DOWN
    const dirAngles = [0, Math.PI / 2, Math.PI, (3 * Math.PI) / 2];

    const infPostOpts = { sharpen: 0.34, cleanAlpha: true };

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
        const { baseCanvas, maskCanvas } = renderCellPair(scene, cam, spec.cellW, spec.cellH, holder, true, null, infPostOpts);
        bctx.drawImage(baseCanvas, col * spec.cellW, row * spec.cellH);
        mctx.drawImage(maskCanvas, col * spec.cellW, row * spec.cellH);
      }
    }

    scene.remove(holder);
    await saveSheetPair(spec.stem, baseSheet, maskSheet);
  }
}

// ---------------------------------------------------------------------------
// 3. RENDER ALL 16 HOUSE-COLORED STRUCTURES + TURRETS
// ---------------------------------------------------------------------------
// Structure camera framing: fit a WxH tile footprint cleanly into W*48 x H*48 px
// with zero top-spire clipping and clean grounded foundation edges.
function makeStructureCamera(tw, th, pitchDeg = 60, extraHeadroom = 0.0) {
  // Foundation spans [0..tw] in X and [0..th] in Z.
  // In screen space at pitchDeg:
  //   screenWidth = tw
  //   foundationHeight = th * sin(pitch)
  //   maxRoofRiseAboveBack = maxY * cos(pitch)
  // We slightly scale Z of the structure by zStretch so the footprint fills
  // the tile grid cleanly while leaving headroom for tall towers!
  const halfW = (tw / 2) * (1.01 + extraHeadroom * 0.35);
  const halfH = (th / 2) * (1.01 + extraHeadroom * 0.35);
  const targetX = tw / 2;
  const targetZ = th / 2;
  const targetY = 0.24 + extraHeadroom * 0.65;
  return makeOrthoCamera(halfW, halfH, pitchDeg, targetX, targetY, targetZ);
}

const STRUCT_SPECS = [
  {
    stem: 'construction_yard', model: 'constructionYard', style: 'atreides',
    tw: 2, th: 2, frames: 4, pitch: 60, headroom: 0.06,
    animate: (f, root, parts, extra) => {
      if (parts.crane) parts.crane.rotation.y = f === 3 ? 0.28 : 0.0;
    },
  },
  {
    stem: 'windtrap', model: 'windtrap', style: 'atreides',
    tw: 2, th: 2, frames: 4, pitch: 60, headroom: 0.14,
    animate: (f, root, parts, extra) => {
      if (parts.rotor) parts.rotor.rotation.y = f === 3 ? Math.PI / 6 : 0;
      extra.clear();
      if (f === 3) {
        // Pulsing cyan turbine core glow for animated windtrap cycle
        const glow = new THREE.Mesh(
          new THREE.CylinderGeometry(0.24, 0.24, 0.03, 20),
          getNeutralMaterial('glowCyan', { emissiveScale: 2.2 }),
        );
        glow.position.set(1.0, 1.25, 1.0);
        glow.userData.isHouseMask = false;
        glow.userData.baseMat = glow.material;
        extra.add(glow);
      }
    },
  },
  {
    stem: 'refinery', model: 'refinery', style: 'atreides',
    tw: 3, th: 2, frames: 10, pitch: 60, headroom: 0.05,
    animate: (f, root, parts, extra) => {
      extra.clear();
      // Frames 4..7: sequential flashing amber docking lights on pad
      if (f >= 4 && f <= 7) {
        const idx = f - 4;
        for (let i = 0; i < 4; i++) {
          const lit = (i === idx || i === (idx + 1) % 4);
          const orb = new THREE.Mesh(
            new THREE.SphereGeometry(lit ? 0.055 : 0.025, 10, 8),
            getNeutralMaterial(lit ? 'glowAmber' : 'glowRed', { emissiveScale: lit ? 2.4 : 0.9 }),
          );
          orb.position.set(2.4, 0.12, 0.4 + i * 0.4);
          orb.userData.isHouseMask = false;
          orb.userData.baseMat = orb.material;
          extra.add(orb);
        }
      }
      // Frames 8..9: Harvester docked on pad unloading spice!
      if (f >= 8) {
        const harv = instantiateModel('unit', 'harvester', { style: 'atreides' });
        harv.root.scale.setScalar(0.92);
        // Face south (+Z) on the refinery pad (x=2.4, z=1.05)
        harv.root.rotation.y = -Math.PI / 2;
        harv.root.position.set(2.4, 0.10, 1.04);
        extra.add(harv.root);

        // Unloading spice stream / bay pulse
        const pulse = new THREE.Mesh(
          new THREE.SphereGeometry(f === 9 ? 0.11 : 0.075, 10, 8),
          getNeutralMaterial('glowAmber', { emissiveScale: f === 9 ? 2.4 : 1.5 }),
        );
        pulse.position.set(2.02, 0.56, 0.90);
        pulse.userData.isHouseMask = false;
        pulse.userData.baseMat = pulse.material;
        extra.add(pulse);
      }
    },
  },
  {
    stem: 'barracks', model: 'barracks', style: 'atreides',
    tw: 2, th: 2, frames: 4, pitch: 60, headroom: 0.04,
    animate: (f, root, parts, extra) => {
      extra.clear();
      if (f === 3) {
        const light = new THREE.Mesh(
          new THREE.BoxGeometry(0.24, 0.04, 0.04),
          getNeutralMaterial('glowAmber', { emissiveScale: 2.2 }),
        );
        light.position.set(1.0, 0.34, 1.68);
        light.userData.isHouseMask = false;
        light.userData.baseMat = light.material;
        extra.add(light);
      }
    },
  },
  {
    stem: 'wor', model: 'wor', style: 'harkonnen',
    tw: 2, th: 2, frames: 4, pitch: 62, headroom: 0.26, yCompress: 0.84,
    animate: (f, root, parts, extra) => {
      extra.clear();
      if (f === 3) {
        const beacon = new THREE.Mesh(
          new THREE.SphereGeometry(0.055, 10, 8),
          getNeutralMaterial('glowRed', { emissiveScale: 2.5 }),
        );
        beacon.position.set(1.0, 1.72, 1.0);
        beacon.userData.isHouseMask = false;
        beacon.userData.baseMat = beacon.material;
        extra.add(beacon);
      }
    },
  },
  {
    // Verified: Radar.cpp uses numImagesX=6 (frames 0-1 build, 2-5 rotating dish)
    stem: 'radar', model: 'radar', style: 'atreides',
    tw: 2, th: 2, frames: 6, pitch: 62, headroom: 0.26, yCompress: 0.82,
    animate: (f, root, parts) => {
      if (parts.dish) {
        parts.dish.rotation.y = (f - 2) * (Math.PI / 2);
      }
    },
  },
  {
    stem: 'light_factory', model: 'lightFactory', style: 'atreides',
    tw: 2, th: 2, frames: 6, pitch: 60, headroom: 0.04,
    // Give vaulted hangar ribs + roof stripe crisp house-color accents
    remapPartMat: (part, mat) => mat === 'trim' ? 'accent' : mat,
    extraFn: (b) => {
      b.cbox('accent', 1.48, 0.04, 0.24, 0.008, 1.0, 0.57, 0.95);
    },
    animate: (f, root, parts, extra) => {
      extra.clear();
      if (f >= 4) {
        // Lit active production bay doorway + sparks
        const bay = new THREE.Mesh(
          new THREE.BoxGeometry(0.04, 0.30, 0.56),
          getNeutralMaterial(f === 5 ? 'glowWhite' : 'glowAmber', { emissiveScale: 2.2 }),
        );
        bay.position.set(1.84, 0.22, 0.95);
        bay.userData.isHouseMask = false;
        bay.userData.baseMat = bay.material;
        extra.add(bay);
      }
    },
  },
  {
    stem: 'silo', model: 'silo', style: 'atreides',
    tw: 2, th: 2, frames: 4, pitch: 60, headroom: 0.04,
    animate: (f, root, parts, extra) => {
      extra.clear();
      if (f === 3) {
        for (const [x, z] of [[0.52, 0.52], [1.48, 0.52], [0.52, 1.48], [1.48, 1.48]]) {
          const cap = new THREE.Mesh(
            new THREE.SphereGeometry(0.055, 8, 6),
            getNeutralMaterial('glowAmber', { emissiveScale: 2.2 }),
          );
          cap.position.set(x, 0.72, z);
          cap.userData.isHouseMask = false;
          cap.userData.baseMat = cap.material;
          extra.add(cap);
        }
      }
    },
  },
  {
    stem: 'heavy_factory', model: 'heavyFactory', style: 'atreides',
    tw: 3, th: 2, frames: 8, pitch: 60, headroom: 0.08,
    animate: (f, root, parts, extra) => {
      extra.clear();
      if (parts.crane) {
        parts.crane.rotation.y = f >= 4 ? (f - 4) * 0.24 : (f === 3 ? 0.06 : 0);
      }
      if (f >= 4) {
        const intensity = f % 2 === 0 ? 2.0 : 2.8;
        const bay = new THREE.Mesh(
          new THREE.BoxGeometry(0.04, 0.36, 0.62),
          getNeutralMaterial('glowAmber', { emissiveScale: intensity }),
        );
        bay.position.set(2.55, 0.26, 1.0);
        bay.userData.isHouseMask = false;
        bay.userData.baseMat = bay.material;
        extra.add(bay);

        const spark = new THREE.Mesh(
          new THREE.SphereGeometry(0.06, 8, 6),
          getNeutralMaterial('glowCyan', { emissiveScale: intensity }),
        );
        spark.position.set(2.70, 0.14, 0.75 + (f - 4) * 0.16);
        spark.userData.isHouseMask = false;
        spark.userData.baseMat = spark.material;
        extra.add(spark);
      }
    },
  },
  {
    stem: 'hightech_factory', model: 'highTechFactory', style: 'atreides',
    tw: 3, th: 2, frames: 8, pitch: 60, headroom: 0.12,
    // Give vaulted roof ribs + dorsal stripe house-color accents
    remapPartMat: (part, mat) => mat === 'trim' ? 'accent' : mat,
    extraFn: (b) => {
      b.cbox('accent', 1.85, 0.045, 0.28, 0.008, 1.15, 0.97, 1.0);
    },
    animate: (f, root, parts, extra) => {
      extra.clear();
      if (f >= 4) {
        const pulse = (f % 2 === 0) ? 1.8 : 2.6;
        const ring = new THREE.Mesh(
          new THREE.TorusGeometry(0.28, 0.025, 6, 24),
          getNeutralMaterial('glowCyan', { emissiveScale: pulse }),
        );
        ring.rotation.x = Math.PI / 2;
        ring.position.set(2.58, 0.14, 0.50);
        ring.userData.isHouseMask = false;
        ring.userData.baseMat = ring.material;
        extra.add(ring);

        const bay = new THREE.Mesh(
          new THREE.BoxGeometry(0.04, 0.34, 0.66),
          getNeutralMaterial('glowCyan', { emissiveScale: pulse }),
        );
        bay.position.set(2.19, 0.28, 1.0);
        bay.userData.isHouseMask = false;
        bay.userData.baseMat = bay.material;
        extra.add(bay);
      }
    },
  },
  {
    stem: 'ix', model: 'ix', style: 'atreides',
    tw: 2, th: 2, frames: 4, pitch: 60, headroom: 0.16,
    animate: (f, root, parts, extra) => {
      if (parts.orb) {
        parts.orb.rotation.y = f === 3 ? Math.PI / 4 : 0;
        parts.orb.rotation.x = f === 3 ? 0.22 : 0;
      }
      extra.clear();
      if (f === 3) {
        const aura = new THREE.Mesh(
          new THREE.SphereGeometry(0.24, 14, 10),
          getNeutralMaterial('glowCyan', { emissiveScale: 2.2 }),
        );
        aura.position.set(1.0, 1.05, 1.0);
        aura.userData.isHouseMask = false;
        aura.userData.baseMat = aura.material;
        extra.add(aura);
      }
    },
  },
  {
    stem: 'palace', model: 'palace', style: 'atreides',
    tw: 3, th: 3, frames: 4, pitch: 62, headroom: 0.22, yCompress: 0.85,
    animate: (f, root, parts, extra) => {
      extra.clear();
      if (f === 3) {
        const orb = new THREE.Mesh(
          new THREE.SphereGeometry(0.08, 10, 8),
          getNeutralMaterial('glowAmber', { emissiveScale: 2.4 }),
        );
        orb.position.set(1.5, 1.94, 1.5);
        orb.userData.isHouseMask = false;
        orb.userData.baseMat = orb.material;
        extra.add(orb);
      }
    },
  },
  {
    stem: 'repair_yard', model: 'repairYard', style: 'atreides',
    tw: 3, th: 2, frames: 10, pitch: 60, headroom: 0.05,
    animate: (f, root, parts, extra) => {
      extra.clear();
      if (f >= 6) {
        // Active repair arcs & glowing welding heads
        const idx = f - 6;
        for (const z of [0.58, 1.42]) {
          const arc = new THREE.Mesh(
            new THREE.SphereGeometry(idx % 2 === 0 ? 0.075 : 0.045, 10, 8),
            getNeutralMaterial('glowCyan', { emissiveScale: idx % 2 === 0 ? 2.8 : 1.6 }),
          );
          arc.position.set(1.85 + (idx - 1.5) * 0.08, 0.30, z);
          arc.userData.isHouseMask = false;
          arc.userData.baseMat = arc.material;
          extra.add(arc);
        }
        const ring = new THREE.Mesh(
          new THREE.TorusGeometry(0.62, 0.028, 6, 28),
          getNeutralMaterial('glowAmber', { emissiveScale: idx % 2 === 0 ? 2.4 : 1.4 }),
        );
        ring.rotation.x = Math.PI / 2;
        ring.position.set(1.85, 0.13, 1.0);
        ring.userData.isHouseMask = false;
        ring.userData.baseMat = ring.material;
        extra.add(ring);
      }
    },
  },
  {
    stem: 'starport', model: 'starport', style: 'atreides',
    tw: 3, th: 3, frames: 10, pitch: 62, headroom: 0.16, yCompress: 0.88,
    animate: (f, root, parts, extra) => {
      extra.clear();
      if (parts.beacon) {
        parts.beacon.rotation.y = (f - 2) * (Math.PI / 4);
      }
      if (f >= 4) {
        // Illuminated landing pad perimeter beacons
        const activeRing = new THREE.Mesh(
          new THREE.TorusGeometry(0.46, 0.024, 6, 28),
          getNeutralMaterial(f >= 8 ? 'glowCyan' : 'glowAmber', { emissiveScale: (f % 2 === 0) ? 2.4 : 1.5 }),
        );
        activeRing.rotation.x = Math.PI / 2;
        activeRing.position.set(1.65, 0.17, 1.5);
        activeRing.userData.isHouseMask = false;
        activeRing.userData.baseMat = activeRing.material;
        extra.add(activeRing);
      }
    },
  },
  {
    // GunTurret.cpp: frame = ((10 - drawnAngle) % 8) + 2 -> f=2 UP, 3 NE, 4 E, 5 SE, 6 S, 7 SW, 8 W, 9 NW
    stem: 'gun_turret', model: 'gunTurret', style: 'atreides',
    tw: 1, th: 1, frames: 10, pitch: 60, headroom: 0.04,
    // Make turret dome house-colored so turrets clearly show faction ownership
    remapPartMat: (part, mat) => (part === 'turret' && mat === 'hull') ? 'accent' : mat,
    animate: (f, root, parts) => {
      if (parts.turret) {
        parts.turret.rotation.y = Math.PI / 2 - (f - 2) * (Math.PI / 4);
      }
    },
  },
  {
    // RocketTurret.cpp: same ((10 - drawnAngle) % 8) + 2 mapping
    stem: 'rocket_turret', model: 'rocketTurret', style: 'atreides',
    tw: 1, th: 1, frames: 10, pitch: 60, headroom: 0.08,
    remapPartMat: (part, mat) => (part === 'turret' && mat === 'hullLight') ? 'accent' : mat,
    animate: (f, root, parts) => {
      if (parts.turret) {
        parts.turret.rotation.y = Math.PI / 2 - (f - 2) * (Math.PI / 4);
      }
    },
  },
];

async function renderStructures() {
  const { scene } = createBaseScene();
  for (const spec of STRUCT_SPECS) {
    setStatus('Structure: ' + spec.stem);
    const cellW = spec.tw * 48 * HD_SCALE;
    const cellH = spec.th * 48 * HD_SCALE;
    const baseSheet = document.createElement('canvas');
    baseSheet.width = spec.frames * cellW;
    baseSheet.height = cellH;
    const bctx = baseSheet.getContext('2d', { willReadFrequently: true });

    const maskSheet = document.createElement('canvas');
    maskSheet.width = baseSheet.width;
    maskSheet.height = baseSheet.height;
    const mctx = maskSheet.getContext('2d', { willReadFrequently: true });

    // Mild Z stretch so the tile foundation fills its pixel grid crisply at 60° pitch
    const zStretch = 1.08;
    const cam = makeStructureCamera(spec.tw, spec.th * zStretch, spec.pitch, spec.headroom);

    const structPostOpts = { sharpen: 0.30, cleanAlpha: true };

    // Build frames 0 and 1
    for (const stage of [0, 1]) {
      const buildRoot = makeConstructionFrame(spec.tw, spec.th, stage, spec.style);
      buildRoot.scale.set(1, 1, zStretch);
      scene.add(buildRoot);
      const { baseCanvas, maskCanvas } = renderCellPair(scene, cam, cellW, cellH, buildRoot, true, null, structPostOpts);
      bctx.drawImage(baseCanvas, stage * cellW, 0);
      mctx.drawImage(maskCanvas, stage * cellW, 0);
      scene.remove(buildRoot);
    }

    // Complete / animated frames 2..N-1
    const inst = instantiateModel('struct', spec.model, {
      style: spec.style,
      remapPartMat: spec.remapPartMat,
      extraFn: spec.extraFn,
    });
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
    await saveSheetPair(spec.stem, baseSheet, maskSheet);
  }
}

// ---------------------------------------------------------------------------
// 4. RENDER WALLS (25x3 = 75 tiles, 1200x144, OPAQUE cells, NO mask)
// Exact reverse-mapping of src/structures/Wall.cpp::fixWall()!
// ---------------------------------------------------------------------------
function buildWallLookup() {
  const table = new Array(75).fill(null);
  // Wall_Standalone=1..Wall_Full=12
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
  // Ensure tile 2 is full LeftRight, tile 4 is full UpDown
  table[2] = { up: 0, right: 1, down: 0, left: 1, dUp: 0, dRight: 0, dDown: 0, dLeft: 0 };
  table[4] = { up: 1, right: 0, down: 1, left: 0, dUp: 0, dRight: 0, dDown: 0, dLeft: 0 };
  table[0] = { rubble: true };
  return table;
}

function buildWallTileMesh(cfg) {
  const b = new Builder({ style: 'atreides', aoHeight: 0.20 });
  // Seamless full-tile warm concrete slab (ObjPic_Wall uses SDL_BLENDMODE_NONE, so
  // uniform edge-to-edge surface eliminates horizontal stripes between adjacent tiles!)
  b.box('concrete', 2.2, 0.04, 2.2, 0.5, -0.02, 0.5);

  if (!cfg || cfg.rubble) {
    // Crumbled masonry rubble
    for (const [x, z, s] of [[0.32, 0.35, 0.16], [0.64, 0.42, 0.14], [0.48, 0.68, 0.18], [0.72, 0.72, 0.11]]) {
      b.cbox('concreteDark', s, s * 0.65, s * 0.9, 0.02, x, 0.05, z, 0.15, x * 2, 0.1);
    }
  } else {
    // Central armored concrete post
    const damaged = (cfg.dUp || cfg.dRight || cfg.dDown || cfg.dLeft);
    const postH = damaged ? 0.32 : 0.38;
    b.cbox('hullLight', 0.46, postH, 0.46, 0.03, 0.5, postH / 2 + 0.01, 0.5);
    b.cbox('concreteDark', 0.52, 0.05, 0.52, 0.01, 0.5, 0.035, 0.5);
    b.cbox('trim', 0.48, 0.028, 0.48, 0.008, 0.5, postH + 0.015, 0.5);
    if (!damaged) {
      b.hemi('hullLight', 0.10, 0.5, postH + 0.03, 0.5, 12, 0.75);
    } else {
      b.cbox('dark', 0.16, 0.04, 0.16, 0.01, 0.5, postH + 0.02, 0.5);
    }

    const addArm = (dx, dz, isDestroyed) => {
      const cx = 0.5 + dx * 0.28;
      const cz = 0.5 + dz * 0.28;
      const sx = dx !== 0 ? 0.56 : 0.34;
      const sz = dz !== 0 ? 0.56 : 0.34;
      if (!isDestroyed) {
        b.cbox('hullLight', sx, 0.30, sz, 0.026, cx, 0.16, cz);
        b.cbox('concreteDark', sx + 0.03, 0.045, sz + 0.03, 0.008, cx, 0.032, cz);
        b.cbox('trim', sx + 0.01, 0.024, sz + 0.01, 0.006, cx, 0.315, cz);
        b.box('dark', dx !== 0 ? 0.50 : 0.36, 0.016, dz !== 0 ? 0.50 : 0.36, cx, 0.15, cz);
      } else {
        // Broken masonry stub + rubble chunks pointing toward the destroyed neighbor
        const scx = 0.5 + dx * 0.22;
        const scz = 0.5 + dz * 0.22;
        b.cbox('concreteDark', dx !== 0 ? 0.26 : 0.28, 0.13, dz !== 0 ? 0.26 : 0.28, 0.02, scx, 0.075, scz);
        b.cbox('hullLight', 0.12, 0.08, 0.12, 0.02, 0.5 + dx * 0.36, 0.05, 0.5 + dz * 0.36, 0.2, 0.5, 0.1);
      }
    };
    if (cfg.up) addArm(0, -1, cfg.dUp);
    if (cfg.right) addArm(1, 0, cfg.dRight);
    if (cfg.down) addArm(0, 1, cfg.dDown);
    if (cfg.left) addArm(-1, 0, cfg.dLeft);
  }

  const tpl = b.build();
  const root = new THREE.Group();
  for (const { mat: matName, geo } of tpl.body.meshes) {
    const mat = getNeutralMaterial(matName);
    const mesh = new THREE.Mesh(geo, mat);
    mesh.castShadow = true;
    mesh.receiveShadow = true;
    mesh.userData.baseMat = mat;
    mesh.userData.isHouseMask = false;
    root.add(mesh);
  }
  return root;
}

async function renderWall() {
  setStatus('Structure: wall (75 tiles)');
  const { scene } = createBaseScene();
  const table = buildWallLookup();
  const cellW = 48 * HD_SCALE, cellH = 48 * HD_SCALE;
  const cols = 25, rows = 3;
  const sheet = document.createElement('canvas');
  sheet.width = cols * cellW;
  sheet.height = rows * cellH;
  const ctx = sheet.getContext('2d', { willReadFrequently: true });

  // Steep top-down pitch (76°) centered on wall mid-height so N/S/E/W arms tile seamlessly!
  const pitch = 76;
  const zStretch = 1 / Math.sin((pitch * Math.PI) / 180);
  const cam = makeOrthoCamera(0.5, 0.5, pitch, 0.5, 0.14, 0.5 * zStretch);

  const wallPostOpts = { sharpen: 0.30, cleanAlpha: false, forceOpaque: true };
  for (let idx = 0; idx < 75; idx++) {
    const mesh = buildWallTileMesh(table[idx]);
    mesh.scale.set(1, 1, zStretch);
    scene.add(mesh);
    const { baseCanvas } = renderCellPair(scene, cam, cellW, cellH, mesh, false, 0x938a7c, wallPostOpts);
    const col = idx % cols;
    const row = Math.floor(idx / cols);
    ctx.drawImage(baseCanvas, col * cellW, row * cellH);
    scene.remove(mesh);
  }

  await saveSheetPair('wall', sheet, null);
}

// ---------------------------------------------------------------------------
// 5. RENDER SANDWORM (1x9 vertical strip, 216x1944)
// ---------------------------------------------------------------------------
async function renderSandworm() {
  setStatus('Unit: sandworm');
  const { scene } = createBaseScene();
  const cellW = 72 * HD_SCALE, cellH = 72 * HD_SCALE, rows = 9;
  const sheet = document.createElement('canvas');
  sheet.width = cellW;
  sheet.height = rows * cellH;
  const ctx = sheet.getContext('2d', { willReadFrequently: true });

  // Symmetric emerge -> open maw -> submerge curve across frames 0..8
  const openness = [0.08, 0.34, 0.62, 0.86, 1.0, 0.86, 0.62, 0.34, 0.08];
  const cam = makeOrthoCamera(0.76, 0.76, 62, 0, 0.16, 0);

  for (let r = 0; r < rows; r++) {
    const k = openness[r];
    const holder = new THREE.Group();

    // Granular sunlit Arrakis sand vortex collar (textured to match desert dunes!)
    const sandSet = getHDTexSet('concrete');
    const sandMat = new THREE.MeshStandardMaterial({
      color: 0xc99c62,
      emissive: 0x3b2610,
      emissiveIntensity: 0.14,
      map: sandSet.map,
      normalMap: sandSet.normalMap,
      normalScale: new THREE.Vector2(1.4, 1.4),
      roughnessMap: sandSet.roughnessMap,
      roughness: 0.94,
      metalness: 0.0,
    });
    const ringRadius = 0.26 + k * 0.27;
    const sandRing = new THREE.Mesh(
      new THREE.TorusGeometry(ringRadius, 0.095 + k * 0.04, 12, 28),
      sandMat,
    );
    sandRing.rotation.x = Math.PI / 2;
    sandRing.position.y = 0.04;
    sandRing.scale.set(1, 1, 0.52);
    sandRing.userData.baseMat = sandMat;
    holder.add(sandRing);

    // Extra sunlit sand chunks thrown outward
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
      const inst = instantiateModel('unit', 'sandworm', { style: 'atreides' });
      // Rotate sandworm head so its +X mouth points straight UP (+Y) toward camera!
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
    const { baseCanvas } = renderCellPair(scene, cam, cellW, cellH, holder, false, null, {
      sharpen: 0.30, cleanAlpha: true,
    });
    ctx.drawImage(baseCanvas, 0, r * cellH);
    scene.remove(holder);
  }

  await saveSheetPair('sandworm', sheet, null);
}

// ---------------------------------------------------------------------------
// 6. RENDER 3D ROCKETS (16x1 = 1440x90 each, angles col * PI/8)
// ---------------------------------------------------------------------------
function makeRocketMesh(variant) {
  // variant: 'small' | 'medium' | 'large', faces +X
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

  const steel = getNeutralMaterial('hullLight');
  const dark = getNeutralMaterial('dark');
  const band = getNeutralMaterial(cfg.band, { emissiveScale: 1.5 });
  const flameOuter = new THREE.MeshBasicMaterial({ color: 0xff6a14, transparent: true, opacity: 0.88, toneMapped: false });
  const flameCore = new THREE.MeshBasicMaterial({ color: 0xfff3a8, toneMapped: false });

  // Fuselage
  add(new THREE.CylinderGeometry(cfg.bodyR, cfg.bodyR * 0.95, cfg.bodyLen, 12), steel, 0.06, 0, 0, -Math.PI / 2);
  // Warhead band
  add(new THREE.CylinderGeometry(cfg.bodyR * 1.04, cfg.bodyR * 1.04, cfg.bodyLen * 0.22, 12), band, 0.06 + cfg.bodyLen * 0.3, 0, 0, -Math.PI / 2);
  // Nose cone (+X)
  add(new THREE.ConeGeometry(cfg.bodyR, cfg.noseLen, 12), variant === 'large' ? band : steel, 0.06 + cfg.bodyLen / 2 + cfg.noseLen / 2, 0, 0, -Math.PI / 2);
  // Tail fins
  for (let i = 0; i < 4; i++) {
    const fin = new THREE.Mesh(new THREE.BoxGeometry(0.11, cfg.bodyR * 2.4, 0.014), dark);
    fin.position.set(0.06 - cfg.bodyLen * 0.36, 0, 0);
    fin.rotation.x = (i * Math.PI) / 4;
    fin.userData.baseMat = dark;
    g.add(fin);
  }
  // Glowing multi-layered exhaust flame trailing -X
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
  // Pure top-down ortho so all 16 flight angles are symmetric and crisp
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
      // Bullet.cpp: col 0 = RIGHT (+X), col 4 = UP (-Z), col 8 = LEFT (-X), col 12 = DOWN (+Z)
      holder.rotation.y = col * (Math.PI / 8);
      const { baseCanvas } = renderCellPair(scene, cam, cellW, cellH, holder, false, null, {
        sharpen: 0.32, cleanAlpha: true,
      });
      ctx.drawImage(baseCanvas, col * cellW, 0);
    }

    scene.remove(holder);
    await saveSheetPair(stem, sheet, null);
  }
}

// ---------------------------------------------------------------------------
// 7. PROCEDURAL VOLUMETRIC EXPLOSIONS, GAS HIT, AND SMOKE (high-res 2D canvas)
// ---------------------------------------------------------------------------
function seededRng(seed) {
  let a = seed >>> 0;
  return () => {
    a = (a + 0x6d2b79f5) | 0;
    let t = Math.imul(a ^ (a >>> 15), 1 | a);
    t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
  };
}

function drawRadialPuff(ctx, x, y, r, stops) {
  const g = ctx.createRadialGradient(x, y, 0, x, y, r);
  for (const [t, color] of stops) g.addColorStop(t, color);
  ctx.fillStyle = g;
  ctx.beginPath();
  ctx.arc(x, y, r, 0, Math.PI * 2);
  ctx.fill();
}

function drawExplosionFrame(ctx, cx, cy, R, frameIdx, numFrames, kind, seed) {
  const rng = seededRng(seed + frameIdx * 997);
  const t = numFrames > 1 ? frameIdx / (numFrames - 1) : 0.5; // 0..1

  ctx.save();
  // Clip safely within cell radius so sprites never bleed into neighbor cells
  ctx.beginPath();
  ctx.arc(cx, cy, R * 0.96, 0, Math.PI * 2);
  ctx.clip();

  // Keep all radial puffs comfortably inside the cell so there is never a clipped edge
  const safeR = R * 0.86;

  if (kind === 'fire') {
    // 1. Expanding outer shockwave ring on early-mid frames
    if (t >= 0.15 && t <= 0.65) {
      const sr = safeR * (0.32 + t * 0.78);
      const alpha = (1 - Math.abs(t - 0.35) * 2.5) * 0.55;
      if (alpha > 0.02) {
        ctx.strokeStyle = 'rgba(255, 220, 150, ' + alpha.toFixed(3) + ')';
        ctx.lineWidth = Math.max(1.5, R * 0.055);
        ctx.beginPath();
        ctx.arc(cx, cy, sr, 0, Math.PI * 2);
        ctx.stroke();
      }
    }

    // 2. Dark convective smoke billows (stronger on later frames, safely inside cell)
    const smokeCount = Math.round(7 + R * 0.16);
    const smokeAlpha = Math.sin(Math.min(1, t * 1.15) * Math.PI) * 0.72 + t * 0.18;
    for (let i = 0; i < smokeCount; i++) {
      const ang = (i / smokeCount) * Math.PI * 2 + rng() * 0.7;
      const dist = safeR * (0.10 + t * 0.34) * (0.5 + rng() * 0.6);
      const pr = safeR * (0.22 + t * 0.18) * (0.65 + rng() * 0.45);
      const px = cx + Math.cos(ang) * dist;
      const py = cy + Math.sin(ang) * dist - t * safeR * 0.06;
      const a = Math.max(0, smokeAlpha * (1 - t * 0.55) * (0.65 + rng() * 0.35));
      const shade = Math.round(42 + rng() * 36);
      drawRadialPuff(ctx, px, py, pr, [
        [0, 'rgba(' + (shade + 18) + ',' + (shade + 10) + ',' + shade + ',' + a.toFixed(3) + ')'],
        [0.55, 'rgba(' + shade + ',' + Math.round(shade * 0.9) + ',' + Math.round(shade * 0.85) + ',' + (a * 0.6).toFixed(3) + ')'],
        [1, 'rgba(25,22,20,0)'],
      ]);
    }

    // 3. Fiery fireball lobes (peak around t=0.25..0.5, fade out by t=1.0)
    const fireLife = Math.max(0, 1 - t * 1.02);
    if (fireLife > 0.02) {
      const lobeCount = Math.round(8 + R * 0.14);
      for (let i = 0; i < lobeCount; i++) {
        const ang = (i / lobeCount) * Math.PI * 2 + rng() * 0.6;
        const dist = R * (0.04 + t * 0.34) * (0.35 + rng() * 0.8);
        const pr = R * (0.28 + Math.sin(t * Math.PI) * 0.22) * (0.65 + rng() * 0.55);
        const px = cx + Math.cos(ang) * dist;
        const py = cy + Math.sin(ang) * dist;
        const a = Math.min(1, fireLife * 1.15);
        drawRadialPuff(ctx, px, py, pr, [
          [0, 'rgba(255,248,200,' + a.toFixed(3) + ')'],
          [0.32, 'rgba(255,165,36,' + (a * 0.92).toFixed(3) + ')'],
          [0.68, 'rgba(218,58,14,' + (a * 0.62).toFixed(3) + ')'],
          [1, 'rgba(120,20,5,0)'],
        ]);
      }

      // 4. Incandescent white-hot core flash on early frames
      const coreA = Math.max(0, 1 - t * 1.45);
      if (coreA > 0.02) {
        drawRadialPuff(ctx, cx, cy, R * (0.34 + t * 0.28), [
          [0, 'rgba(255,255,245,' + coreA.toFixed(3) + ')'],
          [0.4, 'rgba(255,232,140,' + (coreA * 0.85).toFixed(3) + ')'],
          [0.8, 'rgba(255,130,25,' + (coreA * 0.35).toFixed(3) + ')'],
          [1, 'rgba(255,90,0,0)'],
        ]);
      }
    }

    // 5. Flying incandescent sparks & crisp radial debris streaks
    const sparkCount = Math.round(10 + R * 0.22);
    for (let i = 0; i < sparkCount; i++) {
      const ang = rng() * Math.PI * 2;
      const dist = R * (0.20 + t * 0.64) * (0.55 + rng() * 0.45);
      const sx = cx + Math.cos(ang) * dist;
      const sy = cy + Math.sin(ang) * dist;
      const tailLen = R * (0.04 + (1 - t) * 0.08) * (0.5 + rng() * 0.7);
      const tx = sx - Math.cos(ang) * tailLen;
      const ty = sy - Math.sin(ang) * tailLen;
      const sa = Math.max(0, (1 - t * 0.85) * (0.65 + rng() * 0.35));
      ctx.strokeStyle = 'rgba(255,210,110,' + (sa * 0.78).toFixed(3) + ')';
      ctx.lineWidth = Math.max(1.2, R * 0.016 * (1 - t * 0.4));
      ctx.lineCap = 'round';
      ctx.beginPath();
      ctx.moveTo(tx, ty);
      ctx.lineTo(sx, sy);
      ctx.stroke();

      const sr = Math.max(1.4, R * 0.026 * (1 - t * 0.45));
      drawRadialPuff(ctx, sx, sy, sr * 2.2, [
        [0, 'rgba(255,252,225,' + sa.toFixed(3) + ')'],
        [0.45, 'rgba(255,155,35,' + (sa * 0.65).toFixed(3) + ')'],
        [1, 'rgba(255,80,0,0)'],
      ]);
    }
  } else if (kind === 'spice') {
    // Spice bloom eruption: rich melange orange-cinnamon geyser & shimmering cloud
    const puffCount = 12;
    for (let i = 0; i < puffCount; i++) {
      const ang = (i / puffCount) * Math.PI * 2 + rng() * 0.5;
      const dist = R * (0.14 + t * 0.45) * (0.5 + rng() * 0.6);
      const pr = R * (0.28 + t * 0.24) * (0.7 + rng() * 0.45);
      const a = (1 - t * 0.32) * (0.65 + rng() * 0.3);
      drawRadialPuff(ctx, cx + Math.cos(ang) * dist, cy + Math.sin(ang) * dist, pr, [
        [0, 'rgba(255,186,86,' + a.toFixed(3) + ')'],
        [0.45, 'rgba(218,96,24,' + (a * 0.82).toFixed(3) + ')'],
        [0.82, 'rgba(145,52,12,' + (a * 0.4).toFixed(3) + ')'],
        [1, 'rgba(90,30,8,0)'],
      ]);
    }
    drawRadialPuff(ctx, cx, cy, R * (0.36 + (1 - t) * 0.16), [
      [0, 'rgba(255,236,170,' + (0.95 - t * 0.45).toFixed(3) + ')'],
      [0.5, 'rgba(235,122,34,' + (0.7 - t * 0.3).toFixed(3) + ')'],
      [1, 'rgba(180,70,12,0)'],
    ]);
  } else if (kind === 'gas') {
    // Deviator toxic emerald-chartreuse nerve gas cloud
    const puffCount = 10;
    const life = Math.sin(Math.min(1, t * 0.85 + 0.15) * Math.PI);
    for (let i = 0; i < puffCount; i++) {
      const ang = (i / puffCount) * Math.PI * 2 + rng() * 0.6;
      const dist = R * (0.10 + t * 0.40) * (0.5 + rng() * 0.6);
      const pr = R * (0.26 + t * 0.22) * (0.7 + rng() * 0.45);
      const a = Math.max(0.12, life * 0.78 * (0.7 + rng() * 0.3));
      drawRadialPuff(ctx, cx + Math.cos(ang) * dist, cy + Math.sin(ang) * dist, pr, [
        [0, 'rgba(190,255,115,' + a.toFixed(3) + ')'],
        [0.45, 'rgba(72,216,74,' + (a * 0.82).toFixed(3) + ')'],
        [0.82, 'rgba(26,120,42,' + (a * 0.38).toFixed(3) + ')'],
        [1, 'rgba(15,70,25,0)'],
      ]);
    }
  } else if (kind === 'smoke') {
    // Soft volumetric rising smoke puffs (3 frames, increasingly dispersed)
    const puffCount = 7;
    const baseA = 0.62 - t * 0.18;
    for (let i = 0; i < puffCount; i++) {
      const ang = (i / puffCount) * Math.PI * 2 + rng() * 0.8;
      const dist = R * (0.10 + t * 0.26) * (0.4 + rng() * 0.75);
      const pr = R * (0.30 + t * 0.16) * (0.7 + rng() * 0.45);
      const shade = Math.round(78 + rng() * 44 + (1 - t) * 18);
      const a = baseA * (0.65 + rng() * 0.35);
      drawRadialPuff(ctx, cx + Math.cos(ang) * dist, cy + Math.sin(ang) * dist - t * R * 0.08, pr, [
        [0, 'rgba(' + (shade + 24) + ',' + (shade + 22) + ',' + (shade + 20) + ',' + a.toFixed(3) + ')'],
        [0.55, 'rgba(' + shade + ',' + shade + ',' + (shade + 2) + ',' + (a * 0.58).toFixed(3) + ')'],
        [1, 'rgba(40,40,42,0)'],
      ]);
    }
  }
  ctx.restore();
}

async function renderEffects() {
  const FX_SPECS = [
    { stem: 'explosion_small',      frames: 5, size: 48  * HD_SCALE, kind: 'fire',  seed: 101 },
    { stem: 'explosion_medium1',    frames: 5, size: 60  * HD_SCALE, kind: 'fire',  seed: 202 },
    { stem: 'explosion_medium2',    frames: 5, size: 60  * HD_SCALE, kind: 'fire',  seed: 303 },
    { stem: 'explosion_large1',     frames: 5, size: 108 * HD_SCALE, kind: 'fire',  seed: 404 },
    { stem: 'explosion_large2',     frames: 5, size: 108 * HD_SCALE, kind: 'fire',  seed: 505 },
    { stem: 'explosion_spicebloom', frames: 3, size: 72  * HD_SCALE, kind: 'spice', seed: 606 },
    { stem: 'hit_gas',              frames: 5, size: 48  * HD_SCALE, kind: 'gas',   seed: 707 },
    { stem: 'smoke',                frames: 3, size: 48  * HD_SCALE, kind: 'smoke', seed: 808 },
  ];

  for (const spec of FX_SPECS) {
    setStatus('Effect: ' + spec.stem);
    const sheet = document.createElement('canvas');
    sheet.width = spec.frames * spec.size;
    sheet.height = spec.size;
    const ctx = sheet.getContext('2d', { willReadFrequently: true });
    for (let f = 0; f < spec.frames; f++) {
      drawExplosionFrame(ctx, f * spec.size + spec.size / 2, spec.size / 2, spec.size / 2, f, spec.frames, spec.kind, spec.seed);
    }
    await saveSheetPair(spec.stem, sheet, null);
  }
}

// ---------------------------------------------------------------------------
// 8. VISUAL CONTACT SHEET (1:1 NATIVE 144px/tile) + CLOSEUP VEHICLE SHEET
//    EXACT bright sunlit C++ house tint formula:
//      Harkonnen (224,36,28), Atreides (36,118,242), Ordos (28,196,94)
//      pow(lum, 1.06), litScale = 1.12, spec > 0.92 * 0.25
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
    // EXACT bright sunlit C++ formula from GFXManager.cpp::tintHighResHouseSurface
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

function logMaskLumStats(stems) {
  for (const stem of stems) {
    const entry = renderedSheets.get(stem);
    if (!entry || !entry.mask) continue;
    const bd = entry.base.getContext('2d', { willReadFrequently: true }).getImageData(0, 0, entry.base.width, entry.base.height).data;
    const md = entry.mask.getContext('2d', { willReadFrequently: true }).getImageData(0, 0, entry.mask.width, entry.mask.height).data;
    const lums = [];
    for (let i = 0; i < bd.length; i += 4) {
      if (bd[i + 3] > 200 && md[i] > 200) {
        lums.push((0.299 * bd[i] + 0.587 * bd[i + 1] + 0.114 * bd[i + 2]) / 255);
      }
    }
    if (lums.length) {
      lums.sort((a, b) => a - b);
      const p10 = lums[Math.floor(lums.length * 0.10)].toFixed(2);
      const p50 = lums[Math.floor(lums.length * 0.50)].toFixed(2);
      const p90 = lums[Math.floor(lums.length * 0.90)].toFixed(2);
      const p99 = lums[Math.floor(lums.length * 0.99)].toFixed(2);
      console.log('[RENDER] MASK_LUM ' + stem + ': p10=' + p10 + ' p50=' + p50 + ' p90=' + p90 + ' p99=' + p99);
    }
  }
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
    // Dynamically support either 48px or 144px terrain.png (11x8 tiles)
    const srcTile = Math.round(terrainImg.width / 11);
    const dstTile = 144;
    const sx = tileCol * srcTile;
    const sy = tileRow * srcTile;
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
  setStatus('Building 1:1 native 144px/tile HD contact sheet...');
  logMaskLumStats(['tank_base', 'tank_gun', 'siegetank_base', 'devastator_base', 'quad', 'harvester', 'construction_yard', 'heavy_factory']);

  const terrainImg = await loadImage('/terrain.png');
  const SAND_COL = 3, SAND_ROW = 0;
  const ROCK_COL = 8, ROCK_ROW = 1;

  // EXACT bright sunlit C++ house colors
  const ATREIDES  = [36, 118, 242];
  const HARKONNEN = [224, 36, 28];
  const ORDOS     = [28, 196, 94];

  const drawLabel = (ctx, text, x, y) => {
    ctx.fillStyle = 'rgba(14,12,10,0.86)';
    ctx.fillRect(x - 3, y - 14, text.length * 7.8 + 10, 18);
    ctx.fillStyle = '#fff6e0';
    ctx.font = 'bold 13px monospace';
    ctx.fillText(text, x + 2, y - 1);
  };

  // Helper to composite a single tinted vehicle cell (base + optional turret) at 1:1 native px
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

  // --- A. Full 1:1 Native 144px/tile Contact Sheet (2560 x 2380) ---
  const W = 2560, H = 2380;
  const c = document.createElement('canvas');
  c.width = W; c.height = H;
  const ctx = c.getContext('2d', { willReadFrequently: true });

  // Section 1: 1:1 NATIVE 144-216px VEHICLES ON SUNLIT SAND (Row 1) & ROCK (Row 2)
  fillTerrainRect(ctx, terrainImg, SAND_COL, SAND_ROW, 0, 0, W, 560, '#d2aa70');
  fillTerrainRect(ctx, terrainImg, ROCK_COL, ROCK_ROW, 0, 560, W, H - 560, '#85735e');
  drawLabel(ctx, '1:1 NATIVE 144px/TILE TRUE-HD VEHICLES — BRIGHT SUNLIT STEEL + EXACT C++ HOUSE TINT (SAND & ROCK)', 16, 24);

  const vRow1 = [
    ['Tank (Hark)',     'tank_base',       'tank_gun',       HARKONNEN, 7, 0],
    ['Tank (Atr)',      'tank_base',       'tank_gun',       ATREIDES,  7, 7],
    ['Siege (Hark)',    'siegetank_base',  'siegetank_gun',  HARKONNEN, 7, 0],
    ['Siege (Atr)',     'siegetank_base',  'siegetank_gun',  ATREIDES,  1, 1],
    ['Devast (Hark)',   'devastator_base', 'devastator_gun', HARKONNEN, 7, 7],
    ['Launcher (Atr)',  'tank_base',       'launcher_gun',   ATREIDES,  7, 7],
    ['Sonic (Atr)',     'tank_base',       'sonictank_gun',  ATREIDES,  7, 7],
    ['Deviator (Ord)',  'tank_base',       'deviator_gun',   ORDOS,     1, 1],
    ['Quad (Hark)',     'quad',            null,             HARKONNEN, 7, 0],
    ['Trike (Ord)',     'trike',           null,             ORDOS,     7, 0],
    ['Harvester (Atr)', 'harvester',       null,             ATREIDES,  7, 0],
    ['MCV (Ord)',       'mcv',             null,             ORDOS,     7, 0],
  ];
  let vx = 18;
  for (const [lbl, bs, gs, rgb, ang, gang] of vRow1) {
    const slotW = (bs === 'harvester' || bs === 'mcv') ? 222 : (bs === 'devastator_base' ? 204 : 186);
    drawVehicle(ctx, bs, gs, rgb, ang, gang, vx + slotW / 2, 148);
    drawLabel(ctx, lbl, vx + 8, 258);
    vx += slotW + 10;
  }

  // Row 1B: Air units + 8-angle Tank strip on sand
  const airItems = [
    ['Carryall (Atr)',    'carryall',    null, ATREIDES,  1, 0, 0],
    ['Carryall Cargo',    'carryall',    null, HARKONNEN, 7, 0, 1],
    ['Ornithopter (Hrk)', 'ornithopter', null, HARKONNEN, 1, 0, 0],
    ['Ornithopter (Atr)', 'ornithopter', null, ATREIDES,  7, 0, 2],
    ['Frigate (Hark)',    'frigate',     null, HARKONNEN, 7, 0, 0],
  ];
  vx = 18;
  for (const [lbl, bs, gs, rgb, ang, gang, row] of airItems) {
    const slotW = bs === 'ornithopter' ? 164 : 230;
    drawVehicle(ctx, bs, gs, rgb, ang, gang, vx + slotW / 2, 405, row);
    drawLabel(ctx, lbl, vx + 8, 534);
    vx += slotW + 12;
  }
  // 8-angle Tank Harkonnen strip right beside Air units
  drawLabel(ctx, 'Tank 8 Angles (144x144 native)', vx + 16, 304);
  for (let a = 0; a < 8; a++) {
    drawVehicle(ctx, 'tank_base', 'tank_gun', HARKONNEN, a, (a + 1) % 8, vx + 86 + a * 156, 412);
  }

  // Row 2 (on Rock): key vehicles on rock + Infantry + Sandworm + Rockets
  const rockVehicles = [
    ['Tank (Hark)',     'tank_base',       'tank_gun',       HARKONNEN, 7, 0],
    ['Siege (Atr)',     'siegetank_base',  'siegetank_gun',  ATREIDES,  7, 7],
    ['Devast (Hark)',   'devastator_base', 'devastator_gun', HARKONNEN, 7, 0],
    ['Harvester (Hrk)', 'harvester',       null,             HARKONNEN, 7, 0],
    ['MCV (Atr)',       'mcv',             null,             ATREIDES,  7, 0],
    ['Quad (Ord)',      'quad',            null,             ORDOS,     1, 0],
  ];
  vx = 18;
  for (const [lbl, bs, gs, rgb, ang, gang] of rockVehicles) {
    const slotW = (bs === 'harvester' || bs === 'mcv') ? 216 : (bs === 'devastator_base' ? 196 : 168);
    drawVehicle(ctx, bs, gs, rgb, ang, gang, vx + slotW / 2, 686);
    drawLabel(ctx, lbl, vx + 8, 804);
    vx += slotW + 8;
  }

  // Infantry 1:1 native (90x90 & 126x126) right next to rock vehicles
  const infItems = [
    ['soldier',  ATREIDES,  90],
    ['trooper',  HARKONNEN, 90],
    ['saboteur', ORDOS,     90],
    ['infantry', ATREIDES,  126],
    ['troopers', HARKONNEN, 126],
  ];
  vx += 16;
  for (const [stem, rgb, sz] of infItems) {
    const e = renderedSheets.get(stem);
    const t = tintPreview(e.base, e.mask, rgb);
    // Draw directions 0 & 3 at 1:1 native
    ctx.drawImage(t, 0, 0, sz, sz, vx, 610, sz, sz);
    ctx.drawImage(t, 3 * sz, sz, sz, sz, vx, 610 + sz + 4, sz, sz);
    drawLabel(ctx, stem, vx, 804);
    vx += sz + 14;
  }
  // Sandworm peak frame + large rocket + explosion sample
  const worm = renderedSheets.get('sandworm').base;
  ctx.drawImage(worm, 0, 4 * 216, 216, 216, vx + 8, 580, 216, 216);
  drawLabel(ctx, 'sandworm[4] (216)', vx + 16, 804);
  vx += 238;
  const expL = renderedSheets.get('explosion_large1').base;
  ctx.drawImage(expL, 1 * 324, 0, 324, 324, vx, 560, 250, 250);
  drawLabel(ctx, 'explosion_large1', vx + 10, 804);

  // Section 2: 1:1 NATIVE 144px/TILE STRUCTURES ON ROCK!
  const ySt = 840;
  fillTerrainRect(ctx, terrainImg, ROCK_COL, ROCK_ROW, 0, ySt, W, H - ySt, '#85735e');
  drawLabel(ctx, '1:1 NATIVE 144px/TILE STRUCTURES (288x288, 432x288, 432x432) — HARKONNEN RED / ATREIDES BLUE / ORDOS GREEN', 16, ySt + 24);

  const bldRow1 = [
    ['construction_yard', 2, HARKONNEN],
    ['windtrap',          3, HARKONNEN],
    ['heavy_factory',     5, HARKONNEN],
    ['refinery',          8, ATREIDES],
    ['hightech_factory',  5, ATREIDES],
    ['radar',             3, ORDOS],
    ['ix',                3, ORDOS],
  ];
  let bx = 18, by = ySt + 44;
  for (const [stem, frame, rgb] of bldRow1) {
    const e = renderedSheets.get(stem);
    const t = tintPreview(e.base, e.mask, rgb);
    const frames = STRUCT_SPECS.find(s => s.stem === stem).frames;
    const cw = t.width / frames, ch = t.height;
    ctx.drawImage(t, frame * cw, 0, cw, ch, bx, by, cw, ch);
    drawLabel(ctx, stem + '[' + frame + '] ' + cw + 'x' + ch, bx, by + ch + 18);
    bx += cw + 18;
  }

  const bldRow2 = [
    ['palace',        2, HARKONNEN],
    ['palace',        2, ATREIDES],
    ['starport',      5, ORDOS],
    ['repair_yard',   7, ATREIDES],
    ['barracks',      2, ATREIDES],
    ['wor',           2, HARKONNEN],
  ];
  bx = 18; by = ySt + 372;
  for (const [stem, frame, rgb] of bldRow2) {
    const e = renderedSheets.get(stem);
    const t = tintPreview(e.base, e.mask, rgb);
    const frames = STRUCT_SPECS.find(s => s.stem === stem).frames;
    const cw = t.width / frames, ch = t.height;
    ctx.drawImage(t, frame * cw, 0, cw, ch, bx, by, cw, ch);
    drawLabel(ctx, stem + '[' + frame + '] ' + cw + 'x' + ch, bx, by + ch + 18);
    bx += cw + 18;
  }

  // Row 3: Turrets + Walls + Light Factory + Silo + Build stages + Effects strip
  const yRow3 = ySt + 850;
  const gt = tintPreview(renderedSheets.get('gun_turret').base, renderedSheets.get('gun_turret').mask, ATREIDES);
  const rt = tintPreview(renderedSheets.get('rocket_turret').base, renderedSheets.get('rocket_turret').mask, HARKONNEN);
  // Draw 4 turret angles each at 1:1 native 144x144
  for (let k = 0; k < 4; k++) {
    ctx.drawImage(gt, (2 + k * 2) * 144, 0, 144, 144, 18 + k * 148, yRow3, 144, 144);
    ctx.drawImage(rt, (2 + k * 2) * 144, 0, 144, 144, 626 + k * 148, yRow3, 144, 144);
  }
  drawLabel(ctx, 'gun_turret (144x144 native, Atreides)', 18, yRow3 + 162);
  drawLabel(ctx, 'rocket_turret (144x144 native, Harkonnen)', 626, yRow3 + 162);

  // Light Factory & Silo 1:1 native (288x288)
  for (const [idx, [stem, frame, rgb]] of [[0, ['light_factory', 4, ORDOS]], [1, ['silo', 2, ATREIDES]]]) {
    const e = renderedSheets.get(stem);
    const t = tintPreview(e.base, e.mask, rgb);
    const frames = STRUCT_SPECS.find(s => s.stem === stem).frames;
    const cw = t.width / frames, ch = t.height;
    ctx.drawImage(t, frame * cw, 0, cw, ch, 1240 + idx * 308, yRow3, cw, ch);
    drawLabel(ctx, stem + '[' + frame + ']', 1240 + idx * 308, yRow3 + ch + 18);
  }

  // Wall sample tiles (0..6) at 1:1 native 144x144
  const wallImg = renderedSheets.get('wall').base;
  ctx.drawImage(wallImg, 0, 0, 7 * 144, 144, 18, yRow3 + 186, 7 * 144, 144);
  drawLabel(ctx, 'wall tiles 0..6 (144x144 opaque)', 18, yRow3 + 348);

  // Rockets + Explosion + Spicebloom + Gas + Smoke
  ctx.drawImage(renderedSheets.get('bullet_large_rocket').base, 0, 0, 8 * 90, 90, 1820, yRow3 + 10, 8 * 90, 90);
  drawLabel(ctx, 'bullet_large_rocket (90x90)', 1820, yRow3 + 114);
  ctx.drawImage(renderedSheets.get('explosion_spicebloom').base, 0, 0, 3 * 216, 216, 1820, yRow3 + 126, 3 * 216, 216);
  ctx.drawImage(renderedSheets.get('hit_gas').base, 2 * 144, 0, 144, 144, 1050, yRow3 + 186, 144, 144);
  ctx.drawImage(renderedSheets.get('smoke').base, 0, 0, 3 * 144, 144, 1210, yRow3 + 186, 3 * 144, 144);
  drawLabel(ctx, 'hit_gas + smoke (144x144)', 1050, yRow3 + 348);

  // Construction yard build stages 0 & 1
  const cyT = tintPreview(renderedSheets.get('construction_yard').base, renderedSheets.get('construction_yard').mask, HARKONNEN);
  ctx.drawImage(cyT, 0, 0, 576, 288, 18, yRow3 + 370, 576, 288);
  drawLabel(ctx, 'construction_yard build stages 0 & 1 (288x288 each)', 18, yRow3 + 676);

  await uploadSheet('__contact_sheet__.png', c, false);

  // --- B. Tight 1:1 Native Pixel Close-Up Sheet (1280 x 960) for crisp visual inspection ---
  const cw2 = 1280, ch2 = 960;
  const c2 = document.createElement('canvas');
  c2.width = cw2; c2.height = ch2;
  const ctx2 = c2.getContext('2d', { willReadFrequently: true });
  fillTerrainRect(ctx2, terrainImg, SAND_COL, SAND_ROW, 0, 0, cw2, 460, '#d2aa70');
  fillTerrainRect(ctx2, terrainImg, ROCK_COL, ROCK_ROW, 0, 460, cw2, 500, '#85735e');
  drawLabel(ctx2, '1:1 NATIVE PIXEL INSPECTION — VEHICLES ON SAND (TOP) & STRUCTURES ON ROCK (BOTTOM)', 16, 22);

  const closeVeh = [
    ['Tank (Hark)',    'tank_base',       'tank_gun',       HARKONNEN, 7, 0, 100, 125],
    ['Tank (Atr)',     'tank_base',       'tank_gun',       ATREIDES,  1, 1, 275, 125],
    ['Siege (Hark)',   'siegetank_base',  'siegetank_gun',  HARKONNEN, 7, 0, 450, 125],
    ['Devast (Hark)',  'devastator_base', 'devastator_gun', HARKONNEN, 7, 7, 645, 125],
    ['Sonic (Atr)',    'tank_base',       'sonictank_gun',  ATREIDES,  7, 7, 845, 125],
    ['Deviator (Ord)', 'tank_base',       'deviator_gun',   ORDOS,     1, 1, 1025, 125],
    ['Quad (Hark)',    'quad',            null,             HARKONNEN, 7, 0, 1190, 125],
    ['Harvester',      'harvester',       null,             ATREIDES,  7, 0, 125, 340],
    ['MCV (Ordos)',    'mcv',             null,             ORDOS,     7, 0, 345, 340],
    ['Carryall',       'carryall',        null,             ATREIDES,  1, 0, 585, 340],
    ['Frigate',        'frigate',         null,             HARKONNEN, 7, 0, 825, 340],
    ['Ornithopter',    'ornithopter',     null,             HARKONNEN, 1, 0, 1025, 340],
    ['Trike',          'trike',           null,             ORDOS,     7, 0, 1190, 340],
  ];
  for (const [lbl, bs, gs, rgb, ang, gang, cx, cy] of closeVeh) {
    drawVehicle(ctx2, bs, gs, rgb, ang, gang, cx, cy);
    drawLabel(ctx2, lbl, cx - 52, cy + 98);
  }

  // Bottom half: Heavy Factory (432x288), Construction Yard (288x288), Palace (432x432) at 1:1 native!
  const hfE = renderedSheets.get('heavy_factory');
  const hfT = tintPreview(hfE.base, hfE.mask, HARKONNEN);
  ctx2.drawImage(hfT, 5 * 432, 0, 432, 288, 20, 490, 432, 288);
  drawLabel(ctx2, 'heavy_factory[5] (432x288)', 20, 798);

  const cyE = renderedSheets.get('construction_yard');
  const cyT2 = tintPreview(cyE.base, cyE.mask, ATREIDES);
  ctx2.drawImage(cyT2, 2 * 288, 0, 288, 288, 476, 490, 288, 288);
  drawLabel(ctx2, 'construction_yard[2] (288x288)', 476, 798);

  const palE = renderedSheets.get('palace');
  const palT = tintPreview(palE.base, palE.mask, HARKONNEN);
  ctx2.drawImage(palT, 2 * 432, 0, 432, 432, 792, 480, 432, 432);
  drawLabel(ctx2, 'palace[2] (432x432)', 792, 934);

  // Turrets + infantry at bottom left
  ctx2.drawImage(gt, 4 * 144, 0, 144, 144, 20, 812, 144, 144);
  ctx2.drawImage(rt, 4 * 144, 0, 144, 144, 174, 812, 144, 144);
  const trpE = renderedSheets.get('troopers');
  const trpT = tintPreview(trpE.base, trpE.mask, HARKONNEN);
  ctx2.drawImage(trpT, 0, 0, 126, 126, 338, 820, 126, 126);
  const infE = renderedSheets.get('infantry');
  const infT = tintPreview(infE.base, infE.mask, ATREIDES);
  ctx2.drawImage(infT, 0, 0, 126, 126, 476, 820, 126, 126);

  await uploadSheet('__closeup_sheet__.png', c2, false);
}

// ---------------------------------------------------------------------------
// Main pipeline
// ---------------------------------------------------------------------------
try {
  await renderUnits();
  await renderInfantry();
  await renderStructures();
  await renderWall();
  await renderSandworm();
  await renderRockets();
  await renderEffects();
  await renderContactSheet();
  setStatus('ALL DONE');
  await fetch('/done', { method: 'POST' });
} catch (err) {
  console.error('[RENDER ERROR]', err);
  await fetch('/error', { method: 'POST', body: String(err && err.stack || err) });
}
`;

// ---------------------------------------------------------------------------
// Local HTTP Server + Headless Chrome orchestrator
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
  if (url.pathname.startsWith('/da/')) {
    const rel = url.pathname.slice('/da/'.length);
    serveStaticFile(res, path.join(DA_DIR, rel));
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
          : file === '__closeup_sheet__.png'
            ? CLOSEUP_SHEET
            : path.join(OUT_DIR, path.basename(file));
        fs.writeFileSync(target, png);
        if (file !== '__contact_sheet__.png' && file !== '__closeup_sheet__.png') {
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
console.log(`Rendering High Res sprites via headless Chrome at ${pageUrl}`);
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
  console.log(`Contact sheet: ${CONTACT_SHEET}`);
} catch (err) {
  console.error('\nRender failed:', err);
  exitCode = 1;
} finally {
  chrome.kill('SIGTERM');
  server.close();
}
process.exit(exitCode);

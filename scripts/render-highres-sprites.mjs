#!/usr/bin/env node
/**
 * Render High Res (48 px/tile, zoom-2 native) 3D sprites and house-color masks
 * for DuneCity using procedural Three.js models from crocone/dune-arrakis
 * (GPL-2.0-or-later) via headless Chrome (Metal/WebGL).
 *
 * Usage:
 *   node scripts/render-highres-sprites.mjs \
 *     [--da-dir /path/to/dune-arrakis] \
 *     [--three-dir /path/to/node_modules/three] \
 *     [--out-dir imported_sprites/highres] \
 *     [--contact-sheet /private/tmp/dunecity-work/highres-sprites/contact_sheet.png]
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
const WORK_TMP = '/private/tmp/dunecity-work/highres-sprites';

function firstExisting(candidates) {
  for (const p of candidates) {
    if (p && fs.existsSync(p)) return p;
  }
  return null;
}

const DA_DIR = firstExisting([
  args['da-dir'],
  path.join(WORK_TMP, 'da'),
  path.join(SCRATCH_BASE, 'da'),
]);
const THREE_DIR = firstExisting([
  args['three-dir'],
  path.join(WORK_TMP, 'node_modules/three'),
  path.join(SCRATCH_BASE, 'demo/node_modules/three'),
  path.join(DA_DIR || '', 'node_modules/three'),
]);
const OUT_DIR = path.resolve(args['out-dir'] || path.join(REPO_ROOT, 'imported_sprites/highres'));
const CONTACT_SHEET = args['contact-sheet']
  ? path.resolve(args['contact-sheet'])
  : path.join(WORK_TMP, 'contact_sheet.png');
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
// Material overrides: rich dark gunmetal military steel + calibrated white
// house-paint base for Pass 1, and flat unlit white/black for Pass 2 mask.
// IMPORTANT: clear src.envMap so scene.environment + scene.environmentIntensity
// actually govern IBL instead of dune-arrakis's bright built-in sky envMap!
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

function boostNormal(m, scale) {
  if (m.normalMap) {
    m.normalScale = new THREE.Vector2(scale, scale);
  }
}

function getNeutralMaterial(key, extra = {}) {
  const ck = key + ':' + (extra.emissiveScale ?? 1) + ':' + (extra.tint || '');
  if (neutralMatCache.has(ck)) return neutralMatCache.get(ck);

  // Clone from dune-arrakis base material (house 1 = atreides base textures/normals)
  const src = getMaterial(key, 1);
  const m = src.clone();
  // Remove per-material bright desert envMap so scene.environmentIntensity controls reflection level
  m.envMap = null;
  m.envMapIntensity = 0.55;

  // High-contrast, dark gunmetal military palette — never pale or pastelly!
  switch (key) {
    case 'accent':
      // Calibrated mid-bright white albedo with crisp plating seams/rivets!
      // Lit top faces land around ~0.78-0.88 lum and shaded sides ~0.35-0.50 lum
      // so C++ tintHighResHouseSurface produces deep, saturated house paint with 3D form.
      m.color = new THREE.Color(0xd8d8d8);
      m.metalness = 0.28;
      m.roughness = 0.44;
      m.envMapIntensity = 0.42;
      boostNormal(m, 1.30);
      break;
    case 'accentGlow':
      m.color = new THREE.Color(0xe6e6e6);
      m.emissive = new THREE.Color(0xe6e6e6);
      m.emissiveIntensity = 0.95 * (extra.emissiveScale ?? 1);
      break;
    case 'hull':
      // Deep charcoal military gunmetal armor with crisp metallic specular edge
      m.color = new THREE.Color(0x474e58);
      m.metalness = 0.70;
      m.roughness = 0.36;
      m.envMapIntensity = 0.86;
      boostNormal(m, 1.42);
      break;
    case 'hullLight':
      // Weathered medium military steel (never milky/white plastic, even on angled roofs!)
      m.color = new THREE.Color(0x5f6772);
      m.metalness = 0.50;
      m.roughness = 0.48;
      m.envMapIntensity = 0.58;
      boostNormal(m, 1.38);
      break;
    case 'trim':
      // Burnished military brass/bronze trim
      m.color = new THREE.Color(0xb88b3a);
      m.metalness = 0.84;
      m.roughness = 0.28;
      m.envMapIntensity = 1.00;
      boostNormal(m, 0.75);
      break;
    case 'dark':
      // Deep dark gunmetal recesses, mantlets, vents, grates
      m.color = new THREE.Color(0x1c2026);
      m.metalness = 0.66;
      m.roughness = 0.44;
      m.envMapIntensity = 0.52;
      boostNormal(m, 1.30);
      break;
    case 'metal':
    case 'metal2':
      // Forged gunmetal barrels, struts, road wheels: dark steel core + crisp bright specular edge
      m.color = new THREE.Color(0x747d89);
      m.metalness = 0.88;
      m.roughness = 0.25;
      m.envMapIntensity = 1.12;
      boostNormal(m, 1.05);
      break;
    case 'chrome':
      m.color = new THREE.Color(0xb2bac4);
      m.metalness = 0.94;
      m.roughness = 0.16;
      m.envMapIntensity = 1.25;
      break;
    case 'brass':
      m.color = new THREE.Color(0xb38636);
      m.metalness = 0.90;
      m.roughness = 0.26;
      m.envMapIntensity = 1.05;
      break;
    case 'tread':
      // Deep dark iron/rubber tank tracks with bold grouser normal contrast
      m.color = new THREE.Color(0x181a1d);
      m.metalness = 0.36;
      m.roughness = 0.76;
      m.envMapIntensity = 0.30;
      boostNormal(m, 1.55);
      break;
    case 'rubber':
      m.color = new THREE.Color(0x121417);
      m.metalness = 0.06;
      m.roughness = 0.88;
      m.envMapIntensity = 0.22;
      break;
    case 'hazard':
      m.color = new THREE.Color(0xd29818);
      m.metalness = 0.28;
      m.roughness = 0.46;
      m.envMapIntensity = 0.45;
      boostNormal(m, 0.95);
      break;
    case 'glass':
      m.color = new THREE.Color(0x0f2436);
      m.metalness = 0.42;
      m.roughness = 0.08;
      m.emissive = new THREE.Color(0x164c6e);
      m.emissiveIntensity = 0.45;
      m.envMapIntensity = 1.25;
      break;
    case 'cloth':
      m.color = new THREE.Color(0x524f45);
      m.roughness = 0.90;
      m.envMapIntensity = 0.25;
      break;
    case 'clothDark':
      m.color = new THREE.Color(0x2b2923);
      m.roughness = 0.92;
      m.envMapIntensity = 0.20;
      break;
    case 'concrete':
      m.color = new THREE.Color(0x7c7468);
      m.roughness = 0.88;
      m.envMapIntensity = 0.28;
      boostNormal(m, 1.30);
      break;
    case 'concreteDark':
      m.color = new THREE.Color(0x4d473e);
      m.roughness = 0.92;
      m.envMapIntensity = 0.22;
      boostNormal(m, 1.30);
      break;
    case 'sandstone':
      m.color = new THREE.Color(0xa17c54);
      m.roughness = 0.86;
      m.envMapIntensity = 0.26;
      boostNormal(m, 1.30);
      break;
    case 'membrane':
      m.color = new THREE.Color(0xd0d6dc);
      m.metalness = 0.20;
      m.roughness = 0.30;
      m.opacity = 0.84;
      m.envMapIntensity = 0.75;
      break;
    case 'rocket':
      m.color = new THREE.Color(0xb0aaa0);
      m.metalness = 0.46;
      m.roughness = 0.36;
      m.envMapIntensity = 0.72;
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

  // Deepen baked vertex-color AO on non-emissive meshes so underside bevels,
  // treads, and panel recesses have rich metallic weight instead of flat pastel gray.
  const aoGamma = kind === 'unit' ? 1.42 : 1.32;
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
// Shared WebGL renderer + Arrakis lighting setup
// ---------------------------------------------------------------------------
const MAX_CELL = 256;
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
glRenderer.toneMappingExposure = 1.04;

const pmrem = new THREE.PMREMGenerator(glRenderer);
const envTex = pmrem.fromScene(new RoomEnvironment(), 0.04).texture;

function createBaseScene() {
  const scene = new THREE.Scene();
  scene.environment = envTex;
  // Cut ambient studio fill way down so dark gunmetal stays rich & contrasty!
  scene.environmentIntensity = 0.26;

  // Strong crisp Arrakis key sun from screen top-left (-X, +Y, -Z) at dramatic raking angle
  const sun = new THREE.DirectionalLight(0xfff0d4, 3.20);
  sun.position.set(-7.5, 9.5, -5.0);
  sun.castShadow = true;
  sun.shadow.mapSize.set(2048, 2048);
  sun.shadow.bias = -0.0004;
  sun.shadow.normalBias = 0.012;
  Object.assign(sun.shadow.camera, {
    left: -3.5, right: 3.5, top: 3.5, bottom: -3.5, near: 0.5, far: 30,
  });
  scene.add(sun);

  // Subtle cool fill from opposite side so shadow faces stay deep gunmetal (never milky)
  const fill = new THREE.DirectionalLight(0x7ca6d8, 0.34);
  fill.position.set(5.5, 4.5, 6.0);
  scene.add(fill);

  // Crisp top-back rim light to catch top bevels, gun barrels, hatches, and armor seams
  const rim = new THREE.DirectionalLight(0xffe6bd, 0.56);
  rim.position.set(4.5, 8.5, -7.5);
  scene.add(rim);

  // Low hemisphere ambient so recessed undersides and treads stay deep & weighty
  const hemi = new THREE.HemisphereLight(0x9ab8dc, 0x664e34, 0.28);
  scene.add(hemi);

  return { scene, sun, fill, rim, hemi };
}

// ---------------------------------------------------------------------------
// Post-processing: crisp alpha-aware unsharp mask + razor silhouette contour
// (C&C Remastered / Factorio-style readability against both sand and rock!)
// ---------------------------------------------------------------------------
function postProcessCell(baseCanvas, maskCanvas, opts = {}) {
  const {
    sharpen = 0.54,         // unsharp mask strength (0..1)
    tightenAlpha = true,    // strip fuzzy 2px outer fringe halo
    outlineAlpha = 0,       // 4-neighbor dark armor contour alpha (0 = off)
    outlineDiagAlpha = 0,   // 8-neighbor diagonal dark armor contour alpha
    skipBottomRows = 0,     // skip exterior outline on bottom foundation rows (structures)
  } = opts;

  const w = baseCanvas.width;
  const h = baseCanvas.height;
  const bctx = baseCanvas.getContext('2d', { willReadFrequently: true });
  const img = bctx.getImageData(0, 0, w, h);
  const d = img.data;

  // 1. Tighten outer alpha fringe (eliminates soft fuzzy 2px semi-transparent halo)
  if (tightenAlpha) {
    for (let i = 0; i < d.length; i += 4) {
      const a = d[i + 3];
      if (a < 22) {
        d[i] = d[i + 1] = d[i + 2] = d[i + 3] = 0;
      } else if (a < 235) {
        d[i + 3] = Math.max(0, Math.min(255, Math.round((a - 16) * 1.15)));
      }
    }
  }

  // 2. Alpha-aware 3x3 unsharp mask (radius 1px, only blending over opaque/semi-opaque pixels
  //    so transparent background never bleeds fringes into the sharpening kernel!)
  if (sharpen > 0) {
    const src = new Uint8ClampedArray(d);
    const kWeights = [1, 2, 1, 2, 4, 2, 1, 2, 1];
    for (let y = 0; y < h; y++) {
      for (let x = 0; x < w; x++) {
        const idx = (y * w + x) * 4;
        const a0 = src[idx + 3];
        if (a0 <= 40) continue;

        let sr = 0, sg = 0, sb = 0, sw = 0;
        let ki = 0;
        for (let dy = -1; dy <= 1; dy++) {
          const ny = y + dy;
          for (let dx = -1; dx <= 1; dx++, ki++) {
            const nx = x + dx;
            if (nx < 0 || nx >= w || ny < 0 || ny >= h) continue;
            const nidx = (ny * w + nx) * 4;
            const na = src[nidx + 3];
            if (na <= 24) continue;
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
          // Boost local micro-contrast on gun barrels, treads, armor seams & rivets
          const amt = sharpen * Math.min(1, (a0 - 40) / 140);
          d[idx]     = Math.max(0, Math.min(255, Math.round(src[idx]     + amt * (src[idx]     - br))));
          d[idx + 1] = Math.max(0, Math.min(255, Math.round(src[idx + 1] + amt * (src[idx + 1] - bg))));
          d[idx + 2] = Math.max(0, Math.min(255, Math.round(src[idx + 2] + amt * (src[idx + 2] - bb))));
        }
      }
    }
  }

  // 3. Crisp dark armor-edge silhouette contour around vehicles/infantry/turrets
  const outlineMaskClear = outlineAlpha > 0 ? new Uint8Array(w * h) : null;
  if (outlineAlpha > 0) {
    const src = new Uint8ClampedArray(d);
    const maxY = h - skipBottomRows;
    const OR = 18, OG = 16, OB = 14;
    for (let y = 0; y < maxY; y++) {
      for (let x = 0; x < w; x++) {
        const idx = (y * w + x) * 4;
        const a0 = src[idx + 3];
        if (a0 >= 160) continue;

        let maxOrth = 0;
        let maxDiag = 0;
        if (x > 0)     maxOrth = Math.max(maxOrth, src[idx - 4 + 3]);
        if (x < w - 1) maxOrth = Math.max(maxOrth, src[idx + 4 + 3]);
        if (y > 0)     maxOrth = Math.max(maxOrth, src[idx - w * 4 + 3]);
        if (y < h - 1) maxOrth = Math.max(maxOrth, src[idx + w * 4 + 3]);

        if (outlineDiagAlpha > 0 && maxOrth < 160) {
          if (x > 0 && y > 0)         maxDiag = Math.max(maxDiag, src[idx - w * 4 - 4 + 3]);
          if (x < w - 1 && y > 0)     maxDiag = Math.max(maxDiag, src[idx - w * 4 + 4 + 3]);
          if (x > 0 && y < h - 1)     maxDiag = Math.max(maxDiag, src[idx + w * 4 - 4 + 3]);
          if (x < w - 1 && y < h - 1) maxDiag = Math.max(maxDiag, src[idx + w * 4 + 4 + 3]);
        }

        let ca = 0;
        if (maxOrth >= 160) {
          ca = Math.round(outlineAlpha * Math.min(1, (maxOrth - 140) / 80));
        } else if (outlineDiagAlpha > 0 && maxDiag >= 165) {
          ca = Math.round(outlineDiagAlpha * Math.min(1, (maxDiag - 145) / 80));
        }
        if (ca <= 0) continue;

        // Composite existing semi-transparent edge pixel OVER the dark contour pixel
        const fa = a0 / 255;
        const ba = ca / 255;
        const outA = fa + ba * (1 - fa);
        if (outA > 0) {
          const fr = src[idx], fg = src[idx + 1], fb = src[idx + 2];
          d[idx]     = Math.round((fr * fa + OR * ba * (1 - fa)) / outA);
          d[idx + 1] = Math.round((fg * fa + OG * ba * (1 - fa)) / outA);
          d[idx + 2] = Math.round((fb * fa + OB * ba * (1 - fa)) / outA);
          d[idx + 3] = Math.max(0, Math.min(255, Math.round(outA * 255)));
          if (a0 < 80) outlineMaskClear[y * w + x] = 1;
        }
      }
    }
  }

  bctx.putImageData(img, 0, 0);

  // Keep house mask clean: zero out mask where base alpha is 0 or newly added dark contour
  if (maskCanvas) {
    const mctx = maskCanvas.getContext('2d', { willReadFrequently: true });
    const mImg = mctx.getImageData(0, 0, w, h);
    const md = mImg.data;
    for (let p = 0, i = 0; i < d.length; p++, i += 4) {
      if (d[i + 3] === 0 || (outlineMaskClear && outlineMaskClear[p])) {
        md[i] = md[i + 1] = md[i + 2] = 0;
        md[i + 3] = 255;
      }
    }
    mctx.putImageData(mImg, 0, 0);
  }
}

// ---------------------------------------------------------------------------
// Helper: render one cell (Pass 1 RGBA + optional Pass 2 grayscale mask)
// with 2x supersampling + crisp post-processing!
// ---------------------------------------------------------------------------
function renderCellPair(scene, camera, cellW, cellH, rootObj, wantMask, opaqueBgColor = null, postOpts = null) {
  const SS = 2; // 2x supersampling -> super crisp edges & thin barrels/antennas
  const rw = cellW * SS;
  const rh = cellH * SS;
  glRenderer.setSize(rw, rh, false);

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

    // Zero out mask pixels where base alpha is 0 so there is zero color halo
    const bImg = bctx.getImageData(0, 0, cellW, cellH);
    const mImg = mctx.getImageData(0, 0, cellW, cellH);
    for (let i = 0; i < bImg.data.length; i += 4) {
      if (bImg.data[i + 3] === 0) {
        mImg.data[i] = mImg.data[i + 1] = mImg.data[i + 2] = 0;
        mImg.data[i + 3] = 255;
      }
    }
    mctx.putImageData(mImg, 0, 0);
    setMaskPass(rootObj, false);
  }

  if (postOpts) {
    postProcessCell(baseCanvas, maskCanvas, postOpts);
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
  const ctx = canvas.getContext('2d');
  const { width, height, data } = ctx.getImageData(0, 0, canvas.width, canvas.height);
  let payload;
  if (isGrayMask) {
    payload = new Uint8Array(width * height);
    for (let i = 0, p = 0; i < data.length; i += 4, p++) {
      payload[p] = data[i]; // R channel (R=G=B)
    }
  } else {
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
// Consistent pixels-per-world-unit for tanks and their turrets!
// Sized to fill each cell boldly while guaranteeing >=1px margin around gun muzzles + contour!
const TANK_PPU = 52;       // tank_base (48px), tank_gun (48px), launcher/sonic/deviator_gun (54px)
const SIEGE_PPU = 44;      // siegetank_base/gun (48px) — full unclipped twin muzzle brakes!
const DEV_PPU = 46;        // devastator_base/gun (60px) — full unclipped twin plasma cannons!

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
    cols: 8, rows: 1, cellW: 48, cellH: 48, ppu: TANK_PPU, split: 'base',
  },
  {
    stem: 'tank_gun', model: 'tank', style: 'atreides',
    cols: 8, rows: 1, cellW: 48, cellH: 48, ppu: TANK_PPU, split: 'gun',
  },
  {
    stem: 'siegetank_base', model: 'siegeTank', style: 'atreides',
    cols: 8, rows: 1, cellW: 48, cellH: 48, ppu: SIEGE_PPU, split: 'base',
  },
  {
    stem: 'siegetank_gun', model: 'siegeTank', style: 'atreides',
    cols: 8, rows: 1, cellW: 48, cellH: 48, ppu: SIEGE_PPU, split: 'gun',
  },
  {
    stem: 'devastator_base', model: 'devastator', style: 'harkonnen',
    cols: 8, rows: 1, cellW: 60, cellH: 60, ppu: DEV_PPU, split: 'base',
    // Boost top armor visibility for house tinting on the massive Devastator
    extraFn: (b) => {
      b.part('body');
      b.cbox('accent', 0.24, 0.025, 0.38, 0.006, 0.22, 0.415, 0);
      b.cbox('accent', 0.34, 0.025, 0.34, 0.006, -0.27, 0.495, 0);
    },
  },
  {
    stem: 'devastator_gun', model: 'devastator', style: 'harkonnen',
    cols: 8, rows: 1, cellW: 60, cellH: 60, ppu: DEV_PPU, split: 'gun',
    extraFn: (b) => {
      b.part('turret');
      b.cbox('accent', 0.22, 0.022, 0.24, 0.006, -0.02, 0.545, 0);
    },
  },
  {
    stem: 'launcher_gun', model: 'launcher', style: 'atreides',
    cols: 8, rows: 1, cellW: 54, cellH: 54, ppu: TANK_PPU, split: 'gun',
    // Make launcher pod casing house-colored so it reads crisply on top of tank_base
    remapPartMat: (part, mat) => (part === 'turret' && mat === 'hull') ? 'accent' : mat,
  },
  {
    stem: 'sonictank_gun', model: 'sonicTank', style: 'atreides',
    cols: 8, rows: 1, cellW: 54, cellH: 54, ppu: TANK_PPU, split: 'gun',
    // Make sonic turret housing & yoke arms house-colored while dish stays chrome/cyan
    remapPartMat: (part, mat) => (part === 'turret' && mat === 'hull') ? 'accent' : mat,
  },
  {
    stem: 'deviator_gun', model: 'deviator', style: 'ordos',
    cols: 8, rows: 1, cellW: 54, cellH: 54, ppu: TANK_PPU, split: 'gun',
    remapPartMat: (part, mat) => (part === 'turret' && mat === 'hull') ? 'accent' : mat,
  },

  // Light wheeled vehicles
  {
    stem: 'quad', model: 'quad', style: 'atreides',
    cols: 8, rows: 1, cellW: 48, cellH: 48, ppu: 70,
  },
  {
    stem: 'trike', model: 'trike', style: 'atreides',
    cols: 8, rows: 1, cellW: 48, cellH: 48, ppu: 71,
  },

  // Heavy support vehicles
  {
    stem: 'harvester', model: 'harvester', style: 'atreides',
    cols: 8, rows: 1, cellW: 66, cellH: 66, ppu: 56,
  },
  {
    stem: 'mcv', model: 'mcv', style: 'atreides',
    cols: 8, rows: 1, cellW: 66, cellH: 66, ppu: 56,
  },

  // Air units
  {
    stem: 'carryall', model: 'carryall', style: 'atreides',
    cols: 8, rows: 2, cellW: 72, cellH: 72, ppu: 54, yOffset: -0.02,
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
    cols: 8, rows: 1, cellW: 72, cellH: 72, ppu: 31, yOffset: 0.0,
  },
  {
    stem: 'ornithopter', model: 'ornithopter', style: 'atreides',
    cols: 8, rows: 3, cellW: 48, cellH: 48, ppu: 40, yOffset: 0.02,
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

    const unitPostOpts = spec.split === 'gun'
      ? { sharpen: 0.56, tightenAlpha: true, outlineAlpha: 132, outlineDiagAlpha: 54 }
      : { sharpen: 0.56, tightenAlpha: true, outlineAlpha: 152, outlineDiagAlpha: 72 };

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
  { stem: 'soldier',  model: 'soldier',  style: 'atreides', cols: 4, rows: 3, cellW: 30, cellH: 30, ppu: 102, squad: false },
  { stem: 'trooper',  model: 'trooper',  style: 'atreides', cols: 4, rows: 3, cellW: 30, cellH: 30, ppu: 96,  squad: false },
  {
    stem: 'saboteur', model: 'saboteur', style: 'ordos', cols: 4, rows: 3, cellW: 30, cellH: 30, ppu: 102, squad: false,
    // Add crisp house-colored hood crest & shoulder cape so team color reads clearly
    extraFn: (b) => {
      b.cbox('accent', 0.04, 0.02, 0.095, 0.004, 0.005, 0.15, 0);
      b.hemi('accent', 0.036, 0.024, 0.168, 0, 10);
    },
  },
  { stem: 'infantry', model: 'soldier',  style: 'atreides', cols: 4, rows: 4, cellW: 42, cellH: 42, ppu: 80,  squad: true },
  { stem: 'troopers', model: 'trooper',  style: 'atreides', cols: 4, rows: 4, cellW: 42, cellH: 42, ppu: 76,  squad: true },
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

    const infPostOpts = { sharpen: 0.54, tightenAlpha: true, outlineAlpha: 148, outlineDiagAlpha: 64 };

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
    const cellW = spec.tw * 48;
    const cellH = spec.th * 48;
    const baseSheet = document.createElement('canvas');
    baseSheet.width = spec.frames * cellW;
    baseSheet.height = cellH;
    const bctx = baseSheet.getContext('2d');

    const maskSheet = document.createElement('canvas');
    maskSheet.width = baseSheet.width;
    maskSheet.height = baseSheet.height;
    const mctx = maskSheet.getContext('2d');

    // Mild Z stretch so the tile foundation fills its pixel grid crisply at 60° pitch
    const zStretch = 1.08;
    const cam = makeStructureCamera(spec.tw, spec.th * zStretch, spec.pitch, spec.headroom);

    const structPostOpts = { sharpen: 0.44, tightenAlpha: true, outlineAlpha: 72, outlineDiagAlpha: 0, skipBottomRows: 3 };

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
  const cellW = 48, cellH = 48;
  const cols = 25, rows = 3;
  const sheet = document.createElement('canvas');
  sheet.width = cols * cellW;
  sheet.height = rows * cellH;
  const ctx = sheet.getContext('2d', { willReadFrequently: true });

  // Steep top-down pitch (76°) centered on wall mid-height so N/S/E/W arms tile seamlessly!
  const pitch = 76;
  const zStretch = 1 / Math.sin((pitch * Math.PI) / 180);
  const cam = makeOrthoCamera(0.5, 0.5, pitch, 0.5, 0.14, 0.5 * zStretch);

  const wallPostOpts = { sharpen: 0.42, tightenAlpha: false, outlineAlpha: 0 };
  for (let idx = 0; idx < 75; idx++) {
    const mesh = buildWallTileMesh(table[idx]);
    mesh.scale.set(1, 1, zStretch);
    scene.add(mesh);
    const { baseCanvas } = renderCellPair(scene, cam, cellW, cellH, mesh, false, 0x6f675b, wallPostOpts);
    const col = idx % cols;
    const row = Math.floor(idx / cols);
    ctx.drawImage(baseCanvas, col * cellW, row * cellH);
    scene.remove(mesh);
  }

  await saveSheetPair('wall', sheet, null);
}

// ---------------------------------------------------------------------------
// 5. RENDER SANDWORM (1x9 vertical strip, 72x648)
// ---------------------------------------------------------------------------
async function renderSandworm() {
  setStatus('Unit: sandworm');
  const { scene } = createBaseScene();
  const cellW = 72, cellH = 72, rows = 9;
  const sheet = document.createElement('canvas');
  sheet.width = cellW;
  sheet.height = rows * cellH;
  const ctx = sheet.getContext('2d');

  // Symmetric emerge -> open maw -> submerge curve across frames 0..8
  const openness = [0.08, 0.34, 0.62, 0.86, 1.0, 0.86, 0.62, 0.34, 0.08];
  const cam = makeOrthoCamera(0.76, 0.76, 62, 0, 0.16, 0);

  for (let r = 0; r < rows; r++) {
    const k = openness[r];
    const holder = new THREE.Group();

    // Warm sunlit Arrakis sand vortex collar (matching desert dunes instead of dark rock)
    const sandMat = new THREE.MeshStandardMaterial({
      color: 0xe2b678,
      emissive: 0x5c3e18,
      emissiveIntensity: 0.35,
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
      sharpen: 0.42, tightenAlpha: true, outlineAlpha: 0,
    });
    ctx.drawImage(baseCanvas, 0, r * cellH);
    scene.remove(holder);
  }

  await saveSheetPair('sandworm', sheet, null);
}

// ---------------------------------------------------------------------------
// 6. RENDER 3D ROCKETS (16x1 = 480x30 each, angles col * PI/8)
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
  const cellW = 30, cellH = 30, cols = 16;
  // Pure top-down ortho so all 16 flight angles are symmetric and crisp
  const cam = makeOrthoCamera(0.46, 0.46, 78, 0, 0, 0);

  for (const [stem, variant] of variants) {
    setStatus('Rocket: ' + stem);
    const sheet = document.createElement('canvas');
    sheet.width = cols * cellW;
    sheet.height = cellH;
    const ctx = sheet.getContext('2d');

    const holder = new THREE.Group();
    holder.add(makeRocketMesh(variant));
    scene.add(holder);

    for (let col = 0; col < cols; col++) {
      // Bullet.cpp: col 0 = RIGHT (+X), col 4 = UP (-Z), col 8 = LEFT (-X), col 12 = DOWN (+Z)
      holder.rotation.y = col * (Math.PI / 8);
      const { baseCanvas } = renderCellPair(scene, cam, cellW, cellH, holder, false, null, {
        sharpen: 0.48, tightenAlpha: true, outlineAlpha: 96, outlineDiagAlpha: 36,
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

    // 5. Flying incandescent sparks/embers
    const sparkCount = Math.round(6 + R * 0.2);
    for (let i = 0; i < sparkCount; i++) {
      const ang = rng() * Math.PI * 2;
      const dist = R * (0.2 + t * 0.68) * (0.6 + rng() * 0.45);
      const sx = cx + Math.cos(ang) * dist;
      const sy = cy + Math.sin(ang) * dist;
      const sr = Math.max(1.0, R * 0.032 * (1 - t * 0.5));
      const sa = Math.max(0, (1 - t * 0.85) * (0.6 + rng() * 0.4));
      drawRadialPuff(ctx, sx, sy, sr * 2.2, [
        [0, 'rgba(255,250,210,' + sa.toFixed(3) + ')'],
        [0.5, 'rgba(255,150,30,' + (sa * 0.65).toFixed(3) + ')'],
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
    { stem: 'explosion_small',      frames: 5, size: 48,  kind: 'fire',  seed: 101 },
    { stem: 'explosion_medium1',    frames: 5, size: 60,  kind: 'fire',  seed: 202 },
    { stem: 'explosion_medium2',    frames: 5, size: 60,  kind: 'fire',  seed: 303 },
    { stem: 'explosion_large1',     frames: 5, size: 108, kind: 'fire',  seed: 404 },
    { stem: 'explosion_large2',     frames: 5, size: 108, kind: 'fire',  seed: 505 },
    { stem: 'explosion_spicebloom', frames: 3, size: 72,  kind: 'spice', seed: 606 },
    { stem: 'hit_gas',              frames: 5, size: 48,  kind: 'gas',   seed: 707 },
    { stem: 'smoke',                frames: 3, size: 48,  kind: 'smoke', seed: 808 },
  ];

  for (const spec of FX_SPECS) {
    setStatus('Effect: ' + spec.stem);
    const sheet = document.createElement('canvas');
    sheet.width = spec.frames * spec.size;
    sheet.height = spec.size;
    const ctx = sheet.getContext('2d');
    for (let f = 0; f < spec.frames; f++) {
      drawExplosionFrame(ctx, f * spec.size + spec.size / 2, spec.size / 2, spec.size / 2, f, spec.frames, spec.kind, spec.seed);
    }
    await saveSheetPair(spec.stem, sheet, null);
  }
}

// ---------------------------------------------------------------------------
// 8. VISUAL CONTACT SHEET — EXACT match to C++ GFXManager::tintHighResHouseSurface
//    composited on REAL High Res sand + rock (imported_sprites/highres/terrain.png)
//    at BOTH 1:1 native zoom-2 AND 2:1 zoomed-in nearest-neighbor!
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
    // EXACT C++ formula from GFXManager.cpp::tintHighResHouseSurface
    const shapedLum = Math.pow(Math.max(0, Math.min(1, lum)), 1.18);
    const litScale = 1.14;
    let tr = hr * shapedLum * litScale;
    let tg = hg * shapedLum * litScale;
    let tb = hb * shapedLum * litScale;
    if (lum > 0.93) {
      const sp = ((lum - 0.93) / 0.07) * 0.24;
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

function fillTerrainRect(ctx, terrainImg, sx, sy, rx, ry, rw, rh, fallbackHex) {
  ctx.save();
  ctx.beginPath();
  ctx.rect(rx, ry, rw, rh);
  ctx.clip();
  if (terrainImg) {
    for (let y = ry; y < ry + rh; y += 48) {
      for (let x = rx; x < rx + rw; x += 48) {
        ctx.drawImage(terrainImg, sx, sy, 48, 48, x, y, 48, 48);
      }
    }
  } else {
    ctx.fillStyle = fallbackHex;
    ctx.fillRect(rx, ry, rw, rh);
  }
  ctx.restore();
}

async function renderContactSheet() {
  setStatus('Building visual contact sheet...');
  logMaskLumStats(['tank_base', 'tank_gun', 'siegetank_base', 'devastator_base', 'quad', 'harvester', 'construction_yard']);

  const terrainImg = await loadImage('/terrain.png');
  // In imported_sprites/highres/terrain.png (48x48 grid):
  //   Flat sand tile: col 3, row 0 -> (144, 0)
  //   Solid rock tile: col 8, row 1 -> (384, 48)
  const SAND_SX = 144, SAND_SY = 0;
  const ROCK_SX = 384, ROCK_SY = 48;

  const W = 1660, H = 1780;
  const c = document.createElement('canvas');
  c.width = W; c.height = H;
  const ctx = c.getContext('2d', { willReadFrequently: true });

  // Fill top half left=sand, right=rock, plus alternating sand/rock stripes for 2x showcase
  fillTerrainRect(ctx, terrainImg, SAND_SX, SAND_SY, 0, 0, W, H, '#c89e64');

  // Subtle tile grid lines every 48px
  const drawGrid = (x0, y0, gw, gh) => {
    ctx.strokeStyle = 'rgba(20,14,8,0.14)';
    ctx.lineWidth = 1;
    for (let x = x0; x <= x0 + gw; x += 48) { ctx.beginPath(); ctx.moveTo(x, y0); ctx.lineTo(x, y0 + gh); ctx.stroke(); }
    for (let y = y0; y <= y0 + gh; y += 48) { ctx.beginPath(); ctx.moveTo(x0, y); ctx.lineTo(x0 + gw, y); ctx.stroke(); }
  };

  // EXACT updated C++ house colors from GFXManager.cpp::highResHouseColor
  const ATREIDES  = [24, 88, 218];
  const HARKONNEN = [202, 24, 20];
  const ORDOS     = [20, 168, 78];

  const drawLabel = (text, x, y) => {
    ctx.fillStyle = 'rgba(14,12,10,0.88)';
    ctx.fillRect(x - 2, y - 12, text.length * 6.7 + 8, 15);
    ctx.fillStyle = '#fff5dc';
    ctx.font = 'bold 11px monospace';
    ctx.fillText(text, x + 2, y - 1);
  };

  // Section 1: 1:1 native zoom-2 angle strips (left 4 angles on REAL SAND, right 4 angles on REAL ROCK!)
  // Paint rock backdrop behind angles 4..7 in both left and right columns
  fillTerrainRect(ctx, terrainImg, ROCK_SX, ROCK_SY, 16 + 160 + 4 * 62, 28, 4 * 68 + 16, 445, '#7c6a56');
  fillTerrainRect(ctx, terrainImg, ROCK_SX, ROCK_SY, 820 + 160 + 4 * 62, 28, 4 * 76 + 16, 445, '#7c6a56');
  drawGrid(0, 0, W, 476);

  drawLabel('1:1 NATIVE ZOOM-2 UNITS — ANGLES 0..3 ON REAL SAND | ANGLES 4..7 ON REAL ROCK (EXACT C++ TINT FORMULA)', 16, 20);
  const anglePairs = [
    ['tank (Harkonnen)',      'tank_base',       'tank_gun',       HARKONNEN, 48],
    ['siegetank (Atreides)',  'siegetank_base',  'siegetank_gun',  ATREIDES,  48],
    ['devastator (Hark)',     'devastator_base', 'devastator_gun', HARKONNEN, 60],
    ['launcher (Atreides)',   'tank_base',       'launcher_gun',   ATREIDES,  54],
    ['sonictank (Atreides)',  'tank_base',       'sonictank_gun',  ATREIDES,  54],
    ['deviator (Ordos)',      'tank_base',       'deviator_gun',   ORDOS,     54],
    ['harvester (Harkonnen)', 'harvester',       null,             HARKONNEN, 66],
    ['mcv (Ordos)',           'mcv',             null,             ORDOS,     66],
    ['quad (Harkonnen)',      'quad',            null,             HARKONNEN, 48],
    ['trike (Ordos)',         'trike',           null,             ORDOS,     48],
    ['carryall (Atreides)',   'carryall',        null,             ATREIDES,  72],
    ['ornithopter (Atreides)','ornithopter',     null,             ATREIDES,  48],
    ['frigate (Harkonnen)',   'frigate',         null,             HARKONNEN, 72],
  ];

  let y = 32;
  for (let i = 0; i < anglePairs.length; i++) {
    const [label, baseStem, gunStem, rgb, rowH] = anglePairs[i];
    const colOff = i < 7 ? 16 : 820;
    if (i === 7) y = 32;
    const bEntry = renderedSheets.get(baseStem);
    const gEntry = gunStem ? renderedSheets.get(gunStem) : null;
    const bTint = tintPreview(bEntry.base, bEntry.mask, rgb);
    const gTint = gEntry ? tintPreview(gEntry.base, gEntry.mask, rgb) : null;

    drawLabel(label, colOff, y + 14);
    const bCellW = bTint.width / 8;
    const bCellH = bTint.height / (baseStem === 'carryall' ? 2 : baseStem === 'ornithopter' ? 3 : 1);
    const gCellW = gTint ? gTint.width / 8 : 0;
    const gCellH = gTint ? gTint.height : 0;
    const step = Math.max(bCellW, gCellW) + 4;

    for (let a = 0; a < 8; a++) {
      const cx = colOff + 160 + a * step + step / 2;
      const cy = y + rowH / 2 + 2;
      ctx.drawImage(bTint, a * bCellW, 0, bCellW, bCellH, cx - bCellW / 2, cy - bCellH / 2, bCellW, bCellH);
      if (gTint) {
        const ga = (a + (a % 2)) % 8;
        ctx.drawImage(gTint, ga * gCellW, 0, gCellW, gCellH, cx - gCellW / 2, cy - gCellH / 2, gCellW, gCellH);
      }
    }
    y += rowH + 8;
  }

  // Section 1B: 2:1 ZOOMED-IN NEAREST-NEIGHBOR VEHICLE SHOWCASE (SAND vs ROCK!)
  const yZoom = 486;
  fillTerrainRect(ctx, terrainImg, SAND_SX, SAND_SY, 0, yZoom, W, 196, '#c89e64');
  fillTerrainRect(ctx, terrainImg, ROCK_SX, ROCK_SY, 0, yZoom + 196, W, 196, '#7c6a56');
  drawLabel('2:1 ZOOMED-IN VEHICLE CRISPNESS CHECK (NEAREST-NEIGHBOR) — ROW 1: REAL SAND | ROW 2: REAL ROCK', 16, yZoom + 18);

  const zoomItems = [
    ['tank',       'tank_base',       'tank_gun',       HARKONNEN, 0, 1],
    ['tank B',     'tank_base',       'tank_gun',       ATREIDES,  7, 7],
    ['siege',      'siegetank_base',  'siegetank_gun',  HARKONNEN, 7, 0],
    ['devast',     'devastator_base', 'devastator_gun', HARKONNEN, 7, 7],
    ['launch',     'tank_base',       'launcher_gun',   ATREIDES,  1, 1],
    ['sonic',      'tank_base',       'sonictank_gun',  ATREIDES,  7, 7],
    ['deviat',     'tank_base',       'deviator_gun',   ORDOS,     1, 1],
    ['quad',       'quad',            null,             HARKONNEN, 7, 0],
    ['trike',      'trike',           null,             ORDOS,     7, 0],
    ['harv',       'harvester',       null,             ATREIDES,  7, 0],
    ['mcv',        'mcv',             null,             ORDOS,     7, 0],
    ['carry',      'carryall',        null,             ATREIDES,  1, 0],
    ['orni',       'ornithopter',     null,             HARKONNEN, 1, 0],
    ['frig',       'frigate',         null,             HARKONNEN, 7, 0],
  ];

  ctx.save();
  ctx.imageSmoothingEnabled = false;
  for (let pass = 0; pass < 2; pass++) {
    const rowTop = yZoom + 30 + pass * 196;
    let zx = 16;
    for (const [shortLabel, baseStem, gunStem, rgb, ang, gunAng] of zoomItems) {
      const bEntry = renderedSheets.get(baseStem);
      const gEntry = gunStem ? renderedSheets.get(gunStem) : null;
      const bTint = tintPreview(bEntry.base, bEntry.mask, rgb);
      const gTint = gEntry ? tintPreview(gEntry.base, gEntry.mask, rgb) : null;
      const bCellW = bTint.width / 8;
      const bCellH = bTint.height / (baseStem === 'carryall' ? 2 : baseStem === 'ornithopter' ? 3 : 1);
      const gCellW = gTint ? gTint.width / 8 : 0;
      const gCellH = gTint ? gTint.height : 0;
      const boxW = Math.max(bCellW, gCellW) * 2;
      const cx = zx + boxW / 2;
      const cy = rowTop + 76;
      ctx.drawImage(bTint, ang * bCellW, 0, bCellW, bCellH,
        Math.round(cx - bCellW), Math.round(cy - bCellH), bCellW * 2, bCellH * 2);
      if (gTint) {
        ctx.drawImage(gTint, gunAng * gCellW, 0, gCellW, gCellH,
          Math.round(cx - gCellW), Math.round(cy - gCellH), gCellW * 2, gCellH * 2);
      }
      if (pass === 0) drawLabel(shortLabel, zx + 4, rowTop + 158);
      zx += Math.max(106, boxW + 4);
    }
  }
  ctx.restore();

  // Section 2: Infantry + Sandworm + Rockets + Effects
  const yFx = 892;
  drawLabel('INFANTRY (4 DIRS: R, U, L, D) + 2x INFANTRY + SANDWORM + ROCKETS + EXPLOSIONS / SMOKE / GAS', 16, yFx);
  let xInf = 16;
  for (const [stem, rgb] of [['soldier', ATREIDES], ['trooper', HARKONNEN], ['saboteur', ORDOS], ['infantry', ATREIDES], ['troopers', HARKONNEN]]) {
    const e = renderedSheets.get(stem);
    const t = tintPreview(e.base, e.mask, rgb);
    ctx.drawImage(t, xInf, yFx + 12);
    drawLabel(stem, xInf, yFx + 10 + t.height + 14);
    xInf += t.width + 16;
  }
  // Sandworm peak frames 0..4
  const worm = renderedSheets.get('sandworm').base;
  for (let k = 0; k < 5; k++) {
    ctx.drawImage(worm, 0, k * 72, 72, 72, xInf + k * 74, yFx + 16, 72, 72);
  }
  drawLabel('sandworm (frames 0..4)', xInf, yFx + 102);

  // Rockets + explosions row
  const yExp = yFx + 112;
  ctx.drawImage(renderedSheets.get('bullet_large_rocket').base, xInf, yExp);
  ctx.drawImage(renderedSheets.get('explosion_large1').base, 16, yExp + 76);
  ctx.drawImage(renderedSheets.get('explosion_medium1').base, 570, yExp + 98);
  ctx.drawImage(renderedSheets.get('explosion_spicebloom').base, 885, yExp + 92);
  ctx.drawImage(renderedSheets.get('hit_gas').base, 1110, yExp + 106);
  ctx.drawImage(renderedSheets.get('smoke').base, 1360, yExp + 106);

  // Section 3: Structures across all 3 houses on REAL ROCK backdrop + Turrets + Walls
  const ySt = 1210;
  fillTerrainRect(ctx, terrainImg, ROCK_SX, ROCK_SY, 0, ySt - 14, W, H - (ySt - 14), '#7c6a56');
  drawGrid(0, ySt - 14, W, H - (ySt - 14));
  drawLabel('STRUCTURES ON REAL ROCK (3 HOUSES: ATREIDES BLUE, HARKONNEN RED, ORDOS GREEN) + TURRET ANGLES + WALLS', 16, ySt);

  const bldRow1 = [
    ['construction_yard', 2, HARKONNEN],
    ['windtrap', 3, HARKONNEN],
    ['refinery', 2, ATREIDES],
    ['refinery', 8, HARKONNEN],
    ['barracks', 2, ATREIDES],
    ['wor', 2, HARKONNEN],
    ['radar', 2, ORDOS],
    ['radar', 3, ORDOS],
    ['silo', 2, ATREIDES],
    ['ix', 3, ORDOS],
  ];
  let bx = 16, by = ySt + 12;
  for (const [stem, frame, rgb] of bldRow1) {
    const e = renderedSheets.get(stem);
    const t = tintPreview(e.base, e.mask, rgb);
    const frames = STRUCT_SPECS.find(s => s.stem === stem).frames;
    const cw = t.width / frames, ch = t.height;
    ctx.drawImage(t, frame * cw, 0, cw, ch, bx, by, cw, ch);
    drawLabel(stem + '[' + frame + ']', bx, by + ch + 14);
    bx += cw + 12;
  }

  const bldRow2 = [
    ['light_factory', 4, ORDOS],
    ['heavy_factory', 5, HARKONNEN],
    ['hightech_factory', 5, ATREIDES],
    ['repair_yard', 7, ATREIDES],
    ['palace', 2, ATREIDES],
    ['palace', 2, HARKONNEN],
    ['starport', 5, ORDOS],
  ];
  bx = 16; by = ySt + 142;
  for (const [stem, frame, rgb] of bldRow2) {
    const e = renderedSheets.get(stem);
    const t = tintPreview(e.base, e.mask, rgb);
    const frames = STRUCT_SPECS.find(s => s.stem === stem).frames;
    const cw = t.width / frames, ch = t.height;
    ctx.drawImage(t, frame * cw, 0, cw, ch, bx, by, cw, ch);
    drawLabel(stem + '[' + frame + ']', bx, by + ch + 14);
    bx += cw + 12;
  }

  // Gun Turret & Rocket Turret full strips + build frames + Wall sample
  const yTur = ySt + 318;
  const gt = tintPreview(renderedSheets.get('gun_turret').base, renderedSheets.get('gun_turret').mask, ATREIDES);
  const rt = tintPreview(renderedSheets.get('rocket_turret').base, renderedSheets.get('rocket_turret').mask, HARKONNEN);
  ctx.drawImage(gt, 16, yTur);
  drawLabel('gun_turret (0-1 build, 2=N,3=NE,4=E,5=SE,6=S,7=SW,8=W,9=NW)', 16, yTur + 62);
  ctx.drawImage(rt, 520, yTur);
  drawLabel('rocket_turret (0-1 build, 2..9 angles)', 520, yTur + 62);

  // Wall sample tiles 0..12
  const wallImg = renderedSheets.get('wall').base;
  ctx.drawImage(wallImg, 0, 0, 13 * 48, 48, 16, yTur + 82, 13 * 48, 48);
  drawLabel('wall (tiles 0..12)', 16, yTur + 144);
  // Build stages 0 & 1 of Construction Yard
  const cySheet = tintPreview(renderedSheets.get('construction_yard').base, renderedSheets.get('construction_yard').mask, ATREIDES);
  ctx.drawImage(cySheet, 0, 0, 192, 96, 680, yTur + 72, 192, 96);
  drawLabel('build frames [0,1]', 680, yTur + 182);

  await uploadSheet('__contact_sheet__.png', c, false);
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

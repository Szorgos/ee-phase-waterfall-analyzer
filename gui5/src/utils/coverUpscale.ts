/**
 * Borítókép-felskálázás a felületen (WebGL, offline, új függőség nélkül).
 *
 * Az AMD FidelityFX Super Resolution 1 két lépését követi (az eredeti algoritmus MIT-licencű):
 *  1. EASU: élirány-követő, 12 mintás Lanczos-közelítés, a gyűrűződést a 2×2 szomszéd min/max értékére vágja;
 *  2. RCAS: kontrasztfüggő élesítés, ami nem lép túl a szomszédos képpontok tartományán.
 *
 * Új részletet nem talál ki: a kis felbontású képet kevésbé homályossá és kockássá teszi. Ha a WebGL nem elérhető vagy
 * hibázik, lépésenkénti 2D nagyítás a tartalék, és az eredmény `retry` jelzést kap: a hiba lehet átmeneti (pl. a
 * grafikus meghajtó újraindult), ezért nem ragadhat be. Ha a kép nem olvasható (más eredetű kép CORS nélkül), a
 * felület az eredeti képet mutatja.
 */

/** A felskálázott kép rövidebb oldalának célmérete (px). */
export const UPSCALE_TARGET_SHORT = 1024;
/** Ennél nagyobb kép már nem kerül felskálázásra (a cél 3/4-e). */
export const UPSCALE_MIN_GAIN = 0.75;
/** A kimenet hosszabb oldala legfeljebb ennyi lehet (széles videóképnél). */
export const UPSCALE_MAX_LONG = 2048;

export interface UpscalePlan {
  outW: number;
  outH: number;
}

/**
 * Eldönti, kell-e felskálázni, és mekkorára. Nem kell, ha a kép rövidebb oldala eléri a célméret 3/4-ét,
 * vagy ha a méret érvénytelen. A képarány megmarad.
 */
export function planUpscale(w: number, h: number): UpscalePlan | null {
  if (!Number.isFinite(w) || !Number.isFinite(h) || w < 2 || h < 2) return null;
  const short = Math.min(w, h);
  if (short >= UPSCALE_TARGET_SHORT * UPSCALE_MIN_GAIN) return null;
  let scale = UPSCALE_TARGET_SHORT / short;
  const long = Math.max(w, h);
  if (long * scale > UPSCALE_MAX_LONG) scale = UPSCALE_MAX_LONG / long;
  if (scale <= 1.05) return null;
  return { outW: Math.round(w * scale), outH: Math.round(h * scale) };
}

export interface CropRect {
  x: number;
  y: number;
  w: number;
  h: number;
}

/** Az oldalsávok legalább ekkora képaránynál jönnek szóba. */
export const PILLARBOX_MIN_AR = 1.2;

function bandStats(rgba: Uint8ClampedArray, w: number, x0: number, x1: number, y0: number, y1: number) {
  let n = 0;
  const sum = [0, 0, 0];
  const sq = [0, 0, 0];
  for (let y = y0; y < y1; y++) {
    for (let x = x0; x < x1; x++) {
      const i = (y * w + x) * 4;
      for (let c = 0; c < 3; c++) {
        const v = rgba[i + c]!;
        sum[c]! += v;
        sq[c]! += v * v;
      }
      n++;
    }
  }
  const mean = sum.map((s) => s / Math.max(1, n));
  const sd = Math.max(...sq.map((s, c) => Math.sqrt(Math.max(0, s / Math.max(1, n) - mean[c]! * mean[c]!))));
  return { n, mean, sd };
}

/**
 * Egyszínű oldalsávok felismerése (pl. YouTube „Topic”-videó: 16:9-es keretben négyzetes borító).
 * Akkor ad kivágást (a középső h×h négyzetet), ha a kép elég széles, mindkét oldalsáv majdnem egyszínű
 * (JPEG-zajt tűrő szórással), a két sáv színe közel azonos, és a középső rész érdemben eltér tőlük.
 * Egyébként `null`: a valódi széles képet (videókocka, színátmenet) nem vágja.
 */
export function detectPillarbox(rgba: Uint8ClampedArray, w: number, h: number): CropRect | null {
  if (w < 4 || h < 4 || rgba.length < w * h * 4 || w / h < PILLARBOX_MIN_AR) return null;
  const side = Math.floor((w - h) / 2);
  if (side < 2) return null;
  // A sáv és a borító határán lévő 1-2 oszlopot kihagyjuk (élsimítás, JPEG-átmenet).
  const margin = Math.min(2, Math.floor(side / 4));
  const left = bandStats(rgba, w, 0, side - margin, 0, h);
  const right = bandStats(rgba, w, w - side + margin, w, 0, h);
  const SD_MAX = 6;
  if (left.sd > SD_MAX || right.sd > SD_MAX) return null;
  const colorDiff = (a: number[], b: number[]) => Math.max(...a.map((v, c) => Math.abs(v - b[c]!)));
  if (colorDiff(left.mean, right.mean) > 12) return null;
  const cx = side;
  const center = bandStats(rgba, w, cx + margin, cx + h - margin, 0, h);
  const bandMean = left.mean.map((v, c) => (v + right.mean[c]!) / 2);
  if (center.sd < 12 && colorDiff(center.mean, bandMean) < 16) return null;
  return { x: cx, y: 0, w: h, h };
}

const VERT = `
attribute vec2 aPos;
varying vec2 vUv;
void main() {
  vUv = aPos * 0.5 + 0.5;
  gl_Position = vec4(aPos, 0.0, 1.0);
}`;

const PRECISION = `
#ifdef GL_FRAGMENT_PRECISION_HIGH
precision highp float;
#else
precision mediump float;
#endif
`;

// EASU: a bemenet képpontközéppontjain mintavételez (NEAREST), az eredmény a kimenet egy képpontja.
const FRAG_EASU = `${PRECISION}
uniform sampler2D uTex;
uniform vec2 uIn;
uniform vec2 uOut;
varying vec2 vUv;

vec3 tapC(vec2 p) { return texture2D(uTex, (p + 0.5) / uIn).rgb; }
float luma(vec3 c) { return c.g + 0.5 * (c.r + c.b); }

void easuSet(inout vec2 dir, inout float len, float w, float lA, float lB, float lC, float lD, float lE) {
  float dc = lD - lC;
  float cb = lC - lB;
  float mx = max(abs(dc), abs(cb));
  float rx = mx > 0.0 ? 1.0 / mx : 0.0;
  float dirX = lD - lB;
  dir.x += dirX * w;
  float lx = clamp(abs(dirX) * rx, 0.0, 1.0);
  len += lx * lx * w;
  float ec = lE - lC;
  float ca = lC - lA;
  float my = max(abs(ec), abs(ca));
  float ry = my > 0.0 ? 1.0 / my : 0.0;
  float dirY = lE - lA;
  dir.y += dirY * w;
  float ly = clamp(abs(dirY) * ry, 0.0, 1.0);
  len += ly * ly * w;
}

void easuTap(inout vec3 aC, inout float aW, vec2 off, vec2 dir, vec2 len2, float lob, float clp, vec3 c) {
  vec2 v = vec2(dot(off, dir), dot(off, vec2(-dir.y, dir.x))) * len2;
  float d2 = min(dot(v, v), clp);
  float wB = 0.4 * d2 - 1.0;
  float wA = lob * d2 - 1.0;
  wB *= wB;
  wA *= wA;
  wB = 1.5625 * wB - 0.5625;
  float w = wB * wA;
  aC += c * w;
  aW += w;
}

void main() {
  vec2 pp = (floor(vUv * uOut) + 0.5) * (uIn / uOut) - 0.5;
  vec2 fp = floor(pp);
  pp -= fp;
  vec3 b = tapC(fp + vec2(0.0, -1.0));
  vec3 c = tapC(fp + vec2(1.0, -1.0));
  vec3 e = tapC(fp + vec2(-1.0, 0.0));
  vec3 f = tapC(fp);
  vec3 g = tapC(fp + vec2(1.0, 0.0));
  vec3 h = tapC(fp + vec2(2.0, 0.0));
  vec3 i = tapC(fp + vec2(-1.0, 1.0));
  vec3 j = tapC(fp + vec2(0.0, 1.0));
  vec3 k = tapC(fp + vec2(1.0, 1.0));
  vec3 l = tapC(fp + vec2(2.0, 1.0));
  vec3 n = tapC(fp + vec2(0.0, 2.0));
  vec3 o = tapC(fp + vec2(1.0, 2.0));
  float bL = luma(b), cL = luma(c), eL = luma(e), fL = luma(f), gL = luma(g), hL = luma(h);
  float iL = luma(i), jL = luma(j), kL = luma(k), lL = luma(l), nL = luma(n), oL = luma(o);

  vec2 dir = vec2(0.0);
  float len = 0.0;
  easuSet(dir, len, (1.0 - pp.x) * (1.0 - pp.y), bL, eL, fL, gL, jL);
  easuSet(dir, len, pp.x * (1.0 - pp.y), cL, fL, gL, hL, kL);
  easuSet(dir, len, (1.0 - pp.x) * pp.y, fL, iL, jL, kL, nL);
  easuSet(dir, len, pp.x * pp.y, gL, jL, kL, lL, oL);

  float dr = dot(dir, dir);
  bool zro = dr < 1.0 / 32768.0;
  dir = zro ? vec2(1.0, 0.0) : dir * inversesqrt(dr);
  len = 0.5 * len;
  len *= len;
  float stretch = dot(dir, dir) / max(abs(dir.x), abs(dir.y));
  vec2 len2 = vec2(1.0 + (stretch - 1.0) * len, 1.0 - 0.5 * len);
  float lob = 0.5 + (0.21 - 0.5) * len;
  float clp = 1.0 / lob;

  vec3 aC = vec3(0.0);
  float aW = 0.0;
  easuTap(aC, aW, vec2(0.0, -1.0) - pp, dir, len2, lob, clp, b);
  easuTap(aC, aW, vec2(1.0, -1.0) - pp, dir, len2, lob, clp, c);
  easuTap(aC, aW, vec2(-1.0, 1.0) - pp, dir, len2, lob, clp, i);
  easuTap(aC, aW, vec2(0.0, 1.0) - pp, dir, len2, lob, clp, j);
  easuTap(aC, aW, vec2(0.0, 0.0) - pp, dir, len2, lob, clp, f);
  easuTap(aC, aW, vec2(-1.0, 0.0) - pp, dir, len2, lob, clp, e);
  easuTap(aC, aW, vec2(1.0, 1.0) - pp, dir, len2, lob, clp, k);
  easuTap(aC, aW, vec2(2.0, 1.0) - pp, dir, len2, lob, clp, l);
  easuTap(aC, aW, vec2(2.0, 0.0) - pp, dir, len2, lob, clp, h);
  easuTap(aC, aW, vec2(1.0, 0.0) - pp, dir, len2, lob, clp, g);
  easuTap(aC, aW, vec2(1.0, 2.0) - pp, dir, len2, lob, clp, o);
  easuTap(aC, aW, vec2(0.0, 2.0) - pp, dir, len2, lob, clp, n);

  vec3 mn = min(min(f, g), min(j, k));
  vec3 mx = max(max(f, g), max(j, k));
  vec3 outC = aW > 0.0 ? aC / aW : f;
  gl_FragColor = vec4(clamp(outC, mn, mx), 1.0);
}`;

// RCAS: a már felskálázott képet élesíti, a szomszédok tartományán belül maradva.
const FRAG_RCAS = `${PRECISION}
uniform sampler2D uTex;
uniform vec2 uOut;
uniform float uSharp;
varying vec2 vUv;

vec3 tapO(vec2 p) { return texture2D(uTex, (clamp(p, vec2(0.0), uOut - 1.0) + 0.5) / uOut).rgb; }

void main() {
  // A köztes kép sorai felülről lefelé állnak (mint a bemeneté), a vászon viszont alulról felfelé tárolódik,
  // ezért itt az y-t megfordítjuk; így a kiolvasott kép álló helyzetű.
  vec2 p = floor(vec2(vUv.x, 1.0 - vUv.y) * uOut);
  vec3 b = tapO(p + vec2(0.0, -1.0));
  vec3 d = tapO(p + vec2(-1.0, 0.0));
  vec3 e = tapO(p);
  vec3 f = tapO(p + vec2(1.0, 0.0));
  vec3 h = tapO(p + vec2(0.0, 1.0));
  vec3 mn4 = min(min(b, d), min(f, h));
  vec3 mx4 = max(max(b, d), max(f, h));
  vec3 hitMin = min(mn4, e) / (4.0 * mx4 + 1e-4);
  vec3 hitMax = (1.0 - max(mx4, e)) / (4.0 * mn4 - 4.0 - 1e-4);
  vec3 lobeRGB = max(-hitMin, hitMax);
  float lobe = max(-0.1875, min(max(lobeRGB.r, max(lobeRGB.g, lobeRGB.b)), 0.0)) * uSharp;
  vec3 c = (lobe * (b + d + f + h) + e) / (4.0 * lobe + 1.0);
  gl_FragColor = vec4(clamp(c, 0.0, 1.0), 1.0);
}`;

function compile(gl: WebGLRenderingContext, type: number, src: string): WebGLShader {
  const sh = gl.createShader(type);
  if (!sh) throw new Error("shader");
  gl.shaderSource(sh, src);
  gl.compileShader(sh);
  if (!gl.getShaderParameter(sh, gl.COMPILE_STATUS)) throw new Error(gl.getShaderInfoLog(sh) || "compile");
  return sh;
}

function program(gl: WebGLRenderingContext, frag: string): WebGLProgram {
  const p = gl.createProgram();
  if (!p) throw new Error("program");
  gl.attachShader(p, compile(gl, gl.VERTEX_SHADER, VERT));
  gl.attachShader(p, compile(gl, gl.FRAGMENT_SHADER, frag));
  gl.bindAttribLocation(p, 0, "aPos");
  gl.linkProgram(p);
  if (!gl.getProgramParameter(p, gl.LINK_STATUS)) throw new Error(gl.getProgramInfoLog(p) || "link");
  return p;
}

function makeTexture(gl: WebGLRenderingContext): WebGLTexture {
  const t = gl.createTexture();
  if (!t) throw new Error("texture");
  gl.bindTexture(gl.TEXTURE_2D, t);
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.NEAREST);
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.NEAREST);
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
  return t;
}

/** Egy már betöltött kép felskálázása; az eredmény JPEG adat-URL, vagy `null`, ha nem sikerült. */
export function upscaleImageElement(img: HTMLImageElement | HTMLCanvasElement, plan: UpscalePlan, sharpStops = 0.25): string | null {
  const canvas = document.createElement("canvas");
  canvas.width = plan.outW;
  canvas.height = plan.outH;
  const gl = canvas.getContext("webgl", { premultipliedAlpha: false, preserveDrawingBuffer: true, antialias: false });
  if (!gl) return null;
  try {
    const maxTex = gl.getParameter(gl.MAX_TEXTURE_SIZE) as number;
    if (plan.outW > maxTex || plan.outH > maxTex) return null;

    const quad = gl.createBuffer();
    gl.bindBuffer(gl.ARRAY_BUFFER, quad);
    gl.bufferData(gl.ARRAY_BUFFER, new Float32Array([-1, -1, 1, -1, -1, 1, 1, 1]), gl.STATIC_DRAW);
    gl.enableVertexAttribArray(0);
    gl.vertexAttribPointer(0, 2, gl.FLOAT, false, 0, 0);

    // UNPACK_FLIP_Y nélkül a textúra 0. sora a kép teteje; az EASU így a köztes képet is felülről lefelé írja.
    const src = makeTexture(gl);
    gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE, img); // más eredetű képnél itt dob

    const mid = makeTexture(gl);
    gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, plan.outW, plan.outH, 0, gl.RGBA, gl.UNSIGNED_BYTE, null);
    const fb = gl.createFramebuffer();
    gl.bindFramebuffer(gl.FRAMEBUFFER, fb);
    gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, mid, 0);
    if (gl.checkFramebufferStatus(gl.FRAMEBUFFER) !== gl.FRAMEBUFFER_COMPLETE) return null;

    const pE = program(gl, FRAG_EASU);
    gl.useProgram(pE);
    gl.viewport(0, 0, plan.outW, plan.outH);
    gl.activeTexture(gl.TEXTURE0);
    gl.bindTexture(gl.TEXTURE_2D, src);
    gl.uniform1i(gl.getUniformLocation(pE, "uTex"), 0);
    const [inW, inH] = img instanceof HTMLImageElement ? [img.naturalWidth, img.naturalHeight] : [img.width, img.height];
    gl.uniform2f(gl.getUniformLocation(pE, "uIn"), inW, inH);
    gl.uniform2f(gl.getUniformLocation(pE, "uOut"), plan.outW, plan.outH);
    gl.drawArrays(gl.TRIANGLE_STRIP, 0, 4);

    // A második lépés a vászonra rajzol (a sorrend megfordítása a shaderben van).
    const pR = program(gl, FRAG_RCAS);
    gl.bindFramebuffer(gl.FRAMEBUFFER, null);
    gl.useProgram(pR);
    gl.bindTexture(gl.TEXTURE_2D, mid);
    gl.uniform1i(gl.getUniformLocation(pR, "uTex"), 0);
    gl.uniform2f(gl.getUniformLocation(pR, "uOut"), plan.outW, plan.outH);
    gl.uniform1f(gl.getUniformLocation(pR, "uSharp"), Math.pow(2, -sharpStops));
    gl.drawArrays(gl.TRIANGLE_STRIP, 0, 4);

    if (gl.getError() !== gl.NO_ERROR || gl.isContextLost()) return null;
    return canvasToJpeg(canvas);
  } catch {
    return null;
  } finally {
    gl.getExtension("WEBGL_lose_context")?.loseContext();
  }
}

function canvasToJpeg(c: HTMLCanvasElement): string | null {
  try {
    const url = c.toDataURL("image/jpeg", 0.92);
    return url.startsWith("data:image/") ? url : null; // üres vagy túl nagy vászonnál „data:,” jön
  } catch {
    return null;
  }
}

/**
 * Tartalék WebGL nélkül: legfeljebb kétszeres lépésekben, jó minőségű simítással nagyít. Élesít nem, de a böngésző
 * egylépéses nagyításánál simább, kevésbé kockás képet ad. `null`: a kép nem olvasható.
 */
export function upscaleStepwise(img: HTMLImageElement | HTMLCanvasElement, plan: UpscalePlan): string | null {
  let cur: HTMLImageElement | HTMLCanvasElement = img;
  let [w, h] = img instanceof HTMLImageElement ? [img.naturalWidth, img.naturalHeight] : [img.width, img.height];
  try {
    while (w < plan.outW || h < plan.outH) {
      w = Math.min(plan.outW, w * 2);
      h = Math.min(plan.outH, h * 2);
      const c = document.createElement("canvas");
      c.width = w;
      c.height = h;
      const ctx = c.getContext("2d");
      if (!ctx) return null;
      ctx.imageSmoothingEnabled = true;
      ctx.imageSmoothingQuality = "high";
      ctx.drawImage(cur, 0, 0, w, h);
      cur = c;
    }
    return cur instanceof HTMLCanvasElement ? canvasToJpeg(cur) : null;
  } catch {
    return null;
  }
}

/**
 * Ha a képnek egyszínű oldalsávjai vannak, a középső négyzetet egy vászonra vágja. A pixelek 2D vászonnal
 * olvashatók ki; ez más eredetű, CORS nélküli képnél kivételt dob, ilyenkor nincs kivágás (`null`).
 */
function cropPillarbox(img: HTMLImageElement): HTMLCanvasElement | null {
  const w = img.naturalWidth;
  const h = img.naturalHeight;
  if (!w || !h || w / h < PILLARBOX_MIN_AR) return null;
  try {
    const c = document.createElement("canvas");
    c.width = w;
    c.height = h;
    const ctx = c.getContext("2d", { willReadFrequently: true });
    if (!ctx) return null;
    ctx.drawImage(img, 0, 0);
    const rect = detectPillarbox(ctx.getImageData(0, 0, w, h).data, w, h);
    if (!rect) return null;
    const out = document.createElement("canvas");
    out.width = rect.w;
    out.height = rect.h;
    const octx = out.getContext("2d");
    if (!octx) return null;
    octx.drawImage(c, rect.x, rect.y, rect.w, rect.h, 0, 0, rect.w, rect.h);
    return out;
  } catch {
    return null;
  }
}

export interface UpscaledCover {
  /** A mutatandó kép; `null`: az eredeti marad (nem kell nagyítani, vagy nem lehet). */
  url: string | null;
  /** Hiba miatt nem a teljes felskálázás eredménye (tartalék vagy semmi): érdemes később újrapróbálni. */
  retry: boolean;
}

const cache = new Map<string, Promise<UpscaledCover>>();
/** A legutóbbi tartalék-kép: az újrapróbálás csak a WebGL-t ismétli, a 2D nagyítást nem. */
let lastSoft: { src: string; url: string | null } | null = null;
const CACHE_MAX = 8;
/** Hiba után ennyi idővel próbálkozik újra a nézet (ms), amíg ugyanaz a borító látszik. */
export const UPSCALE_RETRY_MS: readonly number[] = [3000, 15000, 60000];

/**
 * A borító forrásából felskálázott változatot ad. Csak a végleges eredmény marad a gyorsítótárban: hiba után a következő
 * kérés újrapróbálja. Más eredetű képet `crossOrigin = "anonymous"`-szal tölt; ha a kiszolgáló nem engedi, nincs kép.
 */
export function upscaleCover(src: string): Promise<UpscaledCover> {
  const hit = cache.get(src);
  if (hit) {
    cache.delete(src);
    cache.set(src, hit);
    return hit;
  }
  const job = new Promise<UpscaledCover>((resolve) => {
    if (typeof document === "undefined") return resolve({ url: null, retry: false });
    const img = new Image();
    if (!src.startsWith("data:") && !src.startsWith("blob:")) img.crossOrigin = "anonymous";
    img.onload = () => {
      const crop = cropPillarbox(img);
      const source = crop ?? img;
      const plan = crop ? planUpscale(crop.width, crop.height) : planUpscale(img.naturalWidth, img.naturalHeight);
      if (!plan) return resolve({ url: crop ? canvasToJpeg(crop) : null, retry: false });
      const sharp = upscaleImageElement(source, plan);
      if (sharp) return resolve({ url: sharp, retry: false });
      if (lastSoft?.src !== src) lastSoft = { src, url: upscaleStepwise(source, plan) ?? (crop ? canvasToJpeg(crop) : null) };
      resolve({ url: lastSoft.url, retry: true });
    };
    img.onerror = () => resolve({ url: null, retry: true });
    img.src = src;
  });
  cache.set(src, job);
  void job.then((r) => {
    if (r.retry && cache.get(src) === job) cache.delete(src);
  });
  while (cache.size > CACHE_MAX) {
    const oldest = cache.keys().next().value;
    if (oldest === undefined) break;
    cache.delete(oldest);
  }
  return job;
}

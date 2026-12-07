/**
 * Borítókép-felskálázás a felületen (WebGL, offline, új függőség nélkül).
 *
 * Az AMD FidelityFX Super Resolution 1 két lépését követi (az eredeti algoritmus MIT-licencű):
 *  1. EASU: élirány-követő, 12 mintás Lanczos-közelítés, a gyűrűződést a 2×2 szomszéd min/max értékére vágja;
 *  2. RCAS: kontrasztfüggő élesítés, ami nem lép túl a szomszédos képpontok tartományán.
 *
 * Új részletet nem talál ki: a kis felbontású képet kevésbé homályossá és kockássá teszi. Ha nincs WebGL,
 * a kép nem olvasható (más eredetű kép CORS nélkül) vagy bármi hiba történik, `null` jön vissza, és a felület
 * az eredeti képet mutatja.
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
export function upscaleImageElement(img: HTMLImageElement, plan: UpscalePlan, sharpStops = 0.25): string | null {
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
    gl.uniform2f(gl.getUniformLocation(pE, "uIn"), img.naturalWidth, img.naturalHeight);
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

    if (gl.getError() !== gl.NO_ERROR) return null;
    return canvas.toDataURL("image/jpeg", 0.92);
  } catch {
    return null;
  } finally {
    gl.getExtension("WEBGL_lose_context")?.loseContext();
  }
}

const cache = new Map<string, Promise<string | null>>();
const CACHE_MAX = 8;

/**
 * A borító forrásából felskálázott változatot ad (gyorsítótárazva), vagy `null`-t, ha nem kell vagy nem lehet.
 * Más eredetű képet `crossOrigin = "anonymous"`-szal tölt; ha a kiszolgáló nem engedi, `null` jön vissza.
 */
export function upscaleCover(src: string): Promise<string | null> {
  const hit = cache.get(src);
  if (hit) {
    cache.delete(src);
    cache.set(src, hit);
    return hit;
  }
  const job = new Promise<string | null>((resolve) => {
    if (typeof document === "undefined") return resolve(null);
    const img = new Image();
    if (!src.startsWith("data:") && !src.startsWith("blob:")) img.crossOrigin = "anonymous";
    img.onload = () => {
      const plan = planUpscale(img.naturalWidth, img.naturalHeight);
      resolve(plan ? upscaleImageElement(img, plan) : null);
    };
    img.onerror = () => resolve(null);
    img.src = src;
  });
  cache.set(src, job);
  while (cache.size > CACHE_MAX) {
    const oldest = cache.keys().next().value;
    if (oldest === undefined) break;
    cache.delete(oldest);
  }
  return job;
}

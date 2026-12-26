/**
 * A `roomRays.ts` sugárkövetése videokártyán (WebGL2). Ugyanazok a lapok, ugyanaz a véletlen sorozat, ugyanaz az eredmény.
 * Egy képpont egy sugár; egy visszaverődés egy rajzolás. Az energia pontonként, összeadó keveréssel gyűlik az idő
 * szerinti eloszlásba és a falfoltokba. Nagy sugárszámnál több körben fut.
 *
 * Ha a videokártya vagy a böngésző nem tudja, `createRayGpu` null-t ad, és a hívó a processzoros változatot használja.
 */
import { EARLY_SEC, MAX_BOUNCES, RAY_BANDS, RAY_BIN, RAY_BINS, rayDirection, SOURCE_RADIUS, type RayRun, type RayScene } from "@/dsp/roomRays";

const B = RAY_BANDS.length;
const SIDE = 512;
/** Egy kör sugarainak száma. */
export const RAY_ROUND = SIDE * SIDE;
/** Eddig a visszaverődésig lehet korai a hang; a foltok gyűjtése itt véget ér. */
const EARLY_BOUNCES = 24;
const MAP_W = 256;

const QUAD = `#version 300 es
void main() {
  vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}`;

const STEP = `#version 300 es
precision highp float;
precision highp int;
precision highp sampler2D;
uniform sampler2D uPos, uDir, uE0, uE1, uFaces, uSurfaces;
uniform int uFaceCount, uBoxCount, uBounce, uSide;
uniform uint uFirst, uStride;
uniform float uReach, uFaint;
layout(location = 0) out vec4 oPos;
layout(location = 1) out vec4 oDir;
layout(location = 2) out vec4 oE0;
layout(location = 3) out vec4 oE1;
uint mixIt(uint s) {
  s = ((s >> ((s >> 28u) + 4u)) ^ s) * 277803737u;
  return (s >> 22u) ^ s;
}
float rnd(uint ray, uint k) {
  uint s = ray * 747796405u + uint(uBounce) * 2891336453u + k * 277803737u + 2891336453u;
  s = mixIt(s);
  s = mixIt(s * 747796405u + 2891336453u);
  return float(s >> 8u) / 16777216.0;
}
vec4 row(int x, int y) { return texelFetch(uFaces, ivec2(x, y), 0); }
void main() {
  ivec2 at = ivec2(gl_FragCoord.xy);
  vec4 P = texelFetch(uPos, at, 0);
  vec4 D = texelFetch(uDir, at, 0);
  vec4 e0 = texelFetch(uE0, at, 0);
  vec4 e1 = texelFetch(uE1, at, 0);
  oPos = P; oDir = D; oE0 = vec4(0.0); oE1 = vec4(0.0);
  if (max(e0.x, max(e0.y, max(e0.z, e0.w))) <= 0.0 && max(e1.x, max(e1.y, max(e1.z, e1.w))) <= 0.0) { oPos.w = -1.0; return; }
  vec3 p = P.xyz;
  vec3 d = D.xyz;
  float t = 1e9;
  int surface = -1;
  float patchId = -1.0;
  vec3 n = vec3(0.0);
  for (int i = 0; i < uFaceCount; i++) {
    vec4 q3 = row(3, i);
    float facing = dot(d, q3.xyz);
    if (facing > -1e-9) continue;
    vec4 q0 = row(0, i);
    vec3 o = q0.xyz - p;
    float s = dot(o, q3.xyz) / facing;
    if (s < 0.0 || s >= t) continue;
    vec4 q1 = row(1, i);
    vec4 q2 = row(2, i);
    vec3 h = d * s - o;
    float a = dot(h, q1.xyz);
    float b = dot(h, q2.xyz);
    if (a < -1e-4 || a > q0.w + 1e-4 || b < -1e-4 || b > q1.w + 1e-4 || b < a * q2.w) continue;
    t = s;
    surface = int(q3.w);
    n = q3.xyz;
    vec4 q4 = row(4, i);
    patchId = q4.x + clamp(floor(a / q0.w * q4.y), 0.0, q4.y - 1.0) + q4.y * clamp(floor(b / q1.w * q4.z), 0.0, q4.z - 1.0);
  }
  for (int i = 0; i < uBoxCount; i++) {
    vec4 c = row(0, uFaceCount + i);
    vec4 hs = row(1, uFaceCount + i);
    vec4 r = row(2, uFaceCount + i);
    vec3 q = p - c.xyz;
    vec3 l = vec3(q.x * r.x + q.y * r.y, -q.x * r.y + q.y * r.x, q.z);
    vec3 v = vec3(d.x * r.x + d.y * r.y, -d.x * r.y + d.y * r.x, d.z);
    vec3 iv = 1.0 / mix(v, vec3(1e-9), lessThan(abs(v), vec3(1e-9)));
    vec3 lo = -abs(iv) * hs.xyz - l * iv;
    vec3 hi = abs(iv) * hs.xyz - l * iv;
    float near = max(lo.x, max(lo.y, lo.z));
    if (near < 0.0 || near >= min(hi.x, min(hi.y, hi.z)) || near >= t) continue;
    t = near;
    surface = int(c.w);
    patchId = -1.0;
    if (near == lo.z) n = vec3(0.0, 0.0, -sign(v.z));
    else if (near == lo.x) n = -sign(v.x) * vec3(r.x, r.y, 0.0);
    else n = -sign(v.y) * vec3(-r.y, r.x, 0.0);
  }
  if (surface < 0) { oPos.w = -2.0; return; }
  float path = P.w + t;
  if (uBounce == 0) oDir.w = patchId;
  e0 *= 1.0 - texelFetch(uSurfaces, ivec2(0, surface), 0);
  e1 *= 1.0 - texelFetch(uSurfaces, ivec2(1, surface), 0);
  float left = max(max(max(e0.x, e0.y), max(e0.z, e0.w)), max(max(e1.x, e1.y), max(e1.z, e1.w)));
  oPos = vec4(p + d * t + n * 1e-4, path);
  if (path <= uReach && left >= uFaint) { oE0 = e0; oE1 = e1; }
  uint ray = uFirst + uint(at.y * uSide + at.x) * uStride;
  vec3 next;
  if (rnd(ray, 0u) < texelFetch(uSurfaces, ivec2(2, surface), 0).x) {
    float cz = 2.0 * rnd(ray, 1u) - 1.0;
    float a = 6.283185307179586 * rnd(ray, 2u);
    float r = sqrt(max(0.0, 1.0 - cz * cz));
    next = n + vec3(r * cos(a), r * sin(a), cz);
  } else next = d - 2.0 * dot(d, n) * n;
  oDir.xyz = next / max(1e-9, length(next));
}`;

/** Egy sugár hozzájárulása egy hangfalhoz: az időbeli eloszlásba (`uMap` = 0) vagy a foltjába (1). */
const SPLAT = `#version 300 es
precision highp float;
precision highp int;
precision highp sampler2D;
uniform sampler2D uPos, uDir, uE0, uE1, uNext;
uniform vec3 uSource;
uniform vec4 uAir0, uAir1;
uniform float uRadius, uBinPath, uEarlyPath;
uniform int uSide, uMap;
uniform vec2 uSize;
flat out vec4 v0;
flat out vec4 v1;
void main() {
  ivec2 at = ivec2(gl_VertexID % uSide, gl_VertexID / uSide);
  gl_PointSize = 1.0;
  gl_Position = vec4(2.0, 2.0, 0.0, 1.0);
  v0 = vec4(0.0); v1 = vec4(0.0);
  vec4 P = texelFetch(uPos, at, 0);
  float end = texelFetch(uNext, at, 0).w;
  if (P.w < 0.0 || end < 0.0) return;
  vec4 D = texelFetch(uDir, at, 0);
  vec3 s = uSource - P.xyz;
  float mid = dot(s, D.xyz);
  float h2 = uRadius * uRadius - (dot(s, s) - mid * mid);
  if (h2 <= 0.0) return;
  float h = sqrt(h2);
  float chord = min(end - P.w, mid + h) - max(0.0, mid - h);
  if (chord <= 0.0) return;
  float d = P.w + mid;
  float cell;
  if (uMap == 0) cell = floor(d / uBinPath);
  else {
    if (D.w < 0.0 || d > uEarlyPath) return;
    cell = D.w;
  }
  if (cell < 0.0 || cell >= uSize.x * uSize.y) return;
  gl_Position = vec4((mod(cell, uSize.x) + 0.5) / uSize.x * 2.0 - 1.0, (floor(cell / uSize.x) + 0.5) / uSize.y * 2.0 - 1.0, 0.0, 1.0);
  v0 = texelFetch(uE0, at, 0) * chord * exp(-uAir0 * d);
  v1 = texelFetch(uE1, at, 0) * chord * exp(-uAir1 * d);
}`;

const SPLAT_OUT = `#version 300 es
precision highp float;
flat in vec4 v0;
flat in vec4 v1;
layout(location = 0) out vec4 o0;
layout(location = 1) out vec4 o1;
void main() { o0 = v0; o1 = v1; }`;

export interface RayGpu {
  readonly name: string;
  /** Legalább ennyi sugár, egész körökre kerekítve; `progress`: 0–1. */
  run(scene: RayScene, rays: number, stop?: () => boolean, progress?: (done: number) => void): Promise<RayRun>;
  dispose(): void;
}

export function createRayGpu(canvas: HTMLCanvasElement | OffscreenCanvas): RayGpu | null {
  const gl = canvas.getContext("webgl2", { antialias: false, depth: false, powerPreference: "high-performance", failIfMajorPerformanceCaveat: true }) as WebGL2RenderingContext | null;
  if (!gl) return null;
  const lose = () => gl.getExtension("WEBGL_lose_context")?.loseContext();
  const build = (vert: string, frag: string): WebGLProgram | null => {
    const p = gl.createProgram();
    if (!p) return null;
    for (const [type, text] of [
      [gl.VERTEX_SHADER, vert],
      [gl.FRAGMENT_SHADER, frag],
    ] as const) {
      const s = gl.createShader(type);
      if (!s) return null;
      gl.shaderSource(s, text);
      gl.compileShader(s);
      gl.attachShader(p, s);
      gl.deleteShader(s);
    }
    gl.linkProgram(p);
    return gl.getProgramParameter(p, gl.LINK_STATUS) ? p : null;
  };
  const able = gl.getExtension("EXT_color_buffer_float") && gl.getExtension("EXT_float_blend") && (gl.getParameter(gl.MAX_VERTEX_TEXTURE_IMAGE_UNITS) as number) >= 5;
  const step = able ? build(QUAD, STEP) : null;
  const splat = step ? build(SPLAT, SPLAT_OUT) : null;
  if (!step || !splat) {
    lose();
    return null;
  }
  const info = gl.getExtension("WEBGL_debug_renderer_info");
  const vao = gl.createVertexArray();

  const run: RayGpu["run"] = async (scene, wanted, stop = () => false, progress) => {
    const rounds = Math.max(1, Math.round(wanted / RAY_ROUND));
    const rays = rounds * RAY_ROUND;
    const made: WebGLTexture[] = [];
    const frames: WebGLFramebuffer[] = [];
    const texture = (w: number, h: number, data: Float32Array | null) => {
      const t = gl.createTexture()!;
      made.push(t);
      gl.bindTexture(gl.TEXTURE_2D, t);
      gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA32F, w, h, 0, gl.RGBA, gl.FLOAT, data);
      for (const [k, v] of [
        [gl.TEXTURE_MIN_FILTER, gl.NEAREST],
        [gl.TEXTURE_MAG_FILTER, gl.NEAREST],
        [gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE],
        [gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE],
      ] as const)
        gl.texParameteri(gl.TEXTURE_2D, k, v);
      return t;
    };
    const frame = (list: WebGLTexture[]) => {
      const f = gl.createFramebuffer()!;
      frames.push(f);
      gl.bindFramebuffer(gl.FRAMEBUFFER, f);
      list.forEach((t, i) => gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0 + i, gl.TEXTURE_2D, t, 0));
      gl.drawBuffers(list.map((_, i) => gl.COLOR_ATTACHMENT0 + i));
      if (gl.checkFramebufferStatus(gl.FRAMEBUFFER) !== gl.FRAMEBUFFER_COMPLETE) throw new Error("ray_gpu_target");
      return f;
    };
    try {
      const { faces, boxes } = scene;
      const rowsN = faces.length + boxes.length;
      const table = new Float32Array(rowsN * 5 * 4);
      faces.forEach((f, i) => table.set([...f.o, f.U, ...f.u, f.V, ...f.v, f.rise, ...f.n, f.surface, f.patch0, f.pu, f.pv, 0], i * 20));
      boxes.forEach((b, i) => table.set([b.x, b.y, b.z, b.surface, b.hx, b.hy, b.hz, 0, b.cos, b.sin, 0, 0], (faces.length + i) * 20));
      const count = scene.scatter.length;
      const surf = new Float32Array(count * 3 * 4);
      for (let s = 0; s < count; s++) {
        surf.set(scene.alpha.subarray(s * B, s * B + B), s * 12);
        surf[s * 12 + 8] = scene.scatter[s]!;
      }
      const facesT = texture(5, rowsN, table);
      const surfT = texture(3, count, surf);
      const state = [0, 1].map(() => [0, 1, 2, 3].map(() => texture(SIDE, SIDE, null)));
      const stateTo = state.map(frame);
      const mapH = Math.max(1, Math.ceil(scene.patches / MAP_W));
      const histT = [texture(RAY_BINS, 1, null), texture(RAY_BINS, 1, null)];
      const mapT = [texture(MAP_W, mapH, null), texture(MAP_W, mapH, null)];
      const histTo = frame(histT);
      const mapTo = frame(mapT);
      gl.clearColor(0, 0, 0, 0);
      for (const f of [histTo, mapTo]) {
        gl.bindFramebuffer(gl.FRAMEBUFFER, f);
        gl.clear(gl.COLOR_BUFFER_BIT);
      }
      const l = scene.listener;
      const e = 1 / (rays * (4 / 3) * Math.PI * SOURCE_RADIUS ** 3);
      const pos = new Float32Array(RAY_ROUND * 4);
      const dir = new Float32Array(RAY_ROUND * 4);
      const energy = new Float32Array(RAY_ROUND * 4).fill(e);
      for (let i = 0; i < RAY_ROUND; i++) pos.set([l.x, l.y, l.z, 0], i * 4);
      const fill = (t: WebGLTexture, data: Float32Array) => {
        gl.bindTexture(gl.TEXTURE_2D, t);
        gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, SIDE, SIDE, gl.RGBA, gl.FLOAT, data);
      };
      const u = (p: WebGLProgram, name: string) => gl.getUniformLocation(p, name);
      const bind = (list: WebGLTexture[]) =>
        list.forEach((t, i) => {
          gl.activeTexture(gl.TEXTURE0 + i);
          gl.bindTexture(gl.TEXTURE_2D, t);
        });
      gl.useProgram(step);
      ["uPos", "uDir", "uE0", "uE1", "uFaces", "uSurfaces"].forEach((n, i) => gl.uniform1i(u(step, n), i));
      gl.uniform1i(u(step, "uFaceCount"), faces.length);
      gl.uniform1i(u(step, "uBoxCount"), boxes.length);
      gl.uniform1i(u(step, "uSide"), SIDE);
      gl.uniform1ui(u(step, "uStride"), rounds);
      gl.uniform1f(u(step, "uReach"), RAY_BIN * RAY_BINS * scene.speed);
      gl.uniform1f(u(step, "uFaint"), 1e-7 * e);
      gl.useProgram(splat);
      ["uPos", "uDir", "uE0", "uE1", "uNext"].forEach((n, i) => gl.uniform1i(u(splat, n), i));
      gl.uniform4fv(u(splat, "uAir0"), scene.air.subarray(0, 4));
      gl.uniform4fv(u(splat, "uAir1"), scene.air.subarray(4, 8));
      gl.uniform1f(u(splat, "uRadius"), SOURCE_RADIUS);
      gl.uniform1f(u(splat, "uBinPath"), RAY_BIN * scene.speed);
      gl.uniform1i(u(splat, "uSide"), SIDE);
      const uBounce = u(step, "uBounce");
      const uFirst = u(step, "uFirst");
      const uSource = u(splat, "uSource");
      const uEarly = u(splat, "uEarlyPath");
      const uMap = u(splat, "uMap");
      const uSize = u(splat, "uSize");
      const direct = scene.sources.map((s) => Math.hypot(s.x - l.x, s.y - l.y, s.z - l.z));

      for (let round = 0; round < rounds; round++) {
        for (let i = 0; i < RAY_ROUND; i++) {
          const d = rayDirection(round + i * rounds, rays);
          dir[i * 4] = d[0];
          dir[i * 4 + 1] = d[1];
          dir[i * 4 + 2] = d[2];
          dir[i * 4 + 3] = -1;
        }
        gl.activeTexture(gl.TEXTURE0);
        [pos, dir, energy, energy].forEach((data, i) => fill(state[0]![i]!, data));
        for (let bounce = 0; bounce < MAX_BOUNCES; bounce++) {
          const from = bounce & 1;
          gl.bindVertexArray(vao);
          gl.disable(gl.BLEND);
          gl.useProgram(step);
          gl.uniform1i(uBounce, bounce);
          gl.uniform1ui(uFirst, round);
          bind([...state[from]!, facesT, surfT]);
          gl.bindFramebuffer(gl.FRAMEBUFFER, stateTo[1 - from]!);
          gl.viewport(0, 0, SIDE, SIDE);
          gl.drawArrays(gl.TRIANGLES, 0, 3);
          gl.useProgram(splat);
          bind([...state[from]!, state[1 - from]![0]!]);
          gl.enable(gl.BLEND);
          gl.blendFunc(gl.ONE, gl.ONE);
          for (const [target, w, h, map] of [
            [histTo, RAY_BINS, 1, 0],
            [mapTo, MAP_W, mapH, 1],
          ] as const) {
            if (map && (bounce === 0 || bounce > EARLY_BOUNCES)) continue;
            gl.bindFramebuffer(gl.FRAMEBUFFER, target);
            gl.viewport(0, 0, w, h);
            gl.uniform1i(uMap, map);
            gl.uniform2f(uSize, w, h);
            scene.sources.forEach((s, k) => {
              gl.uniform3f(uSource, s.x, s.y, s.z);
              gl.uniform1f(uEarly, direct[k]! + EARLY_SEC * scene.speed);
              gl.drawArrays(gl.POINTS, 0, RAY_ROUND);
            });
          }
          if (bounce % 12 === 11) {
            gl.flush();
            await new Promise((r) => setTimeout(r, 0));
            if (gl.isContextLost()) throw new Error("ray_gpu_lost");
            if (stop()) throw new Error("rays_stopped");
          }
        }
        // A kártya bevárása körönként, hogy a haladás valós legyen
        gl.bindFramebuffer(gl.FRAMEBUFFER, histTo);
        gl.readBuffer(gl.COLOR_ATTACHMENT0);
        gl.readPixels(0, 0, 1, 1, gl.RGBA, gl.FLOAT, new Float32Array(4));
        progress?.((round + 1) / rounds);
        await new Promise((r) => setTimeout(r, 0));
      }
      const read = (f: WebGLFramebuffer, w: number, h: number, cells: number) => {
        const out = new Float32Array(cells * B);
        const raw = new Float32Array(w * h * 4);
        gl.bindFramebuffer(gl.FRAMEBUFFER, f);
        for (const k of [0, 1]) {
          gl.readBuffer(gl.COLOR_ATTACHMENT0 + k);
          gl.readPixels(0, 0, w, h, gl.RGBA, gl.FLOAT, raw);
          for (let i = 0; i < cells; i++) out.set(raw.subarray(i * 4, i * 4 + 4), i * B + k * 4);
        }
        return out;
      };
      const hist = read(histTo, RAY_BINS, 1, RAY_BINS);
      const map = read(mapTo, MAP_W, mapH, scene.patches);
      if (gl.getError() !== gl.NO_ERROR || gl.isContextLost()) throw new Error("ray_gpu_read");
      return { hist, map, rays, lost: 0 };
    } finally {
      gl.disable(gl.BLEND);
      for (const f of frames) gl.deleteFramebuffer(f);
      for (const t of made) gl.deleteTexture(t);
    }
  };

  return {
    name: info ? String(gl.getParameter(info.UNMASKED_RENDERER_WEBGL)) : "",
    run,
    dispose() {
      gl.deleteProgram(step);
      gl.deleteProgram(splat);
      gl.deleteVertexArray(vao);
      lose();
    },
  };
}

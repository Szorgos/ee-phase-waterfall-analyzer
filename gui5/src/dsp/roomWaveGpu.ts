/**
 * A `roomWave.ts` léptetése videokártyán (WebGL2). Ugyanaz a rács, ugyanazok a csatolások, ugyanaz az eredmény; a
 * háromdimenziós rács szeletei egy képen egymás mellett vannak, egy időlépés egy rajzolás.
 *
 * Ha a videokártya vagy a böngésző nem tudja, `createWaveGpu` null-t ad, és a hívó a processzoros léptetést használja.
 */
import { damping, sourceGain, type CellWeight, type WaveRun } from "@/dsp/roomWave";

/** Ennyi lépés után engedjük szóhoz jutni a felületet. */
const BATCH = 256;
const TRACE_W = 2048;

const VERT = `#version 300 es
void main() {
  vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}`;

const STEP = `#version 300 es
precision highp float;
precision highp int;
precision highp sampler2D;
uniform sampler2D uField, uSide, uUp;
uniform ivec3 uDim;
uniform int uCols;
uniform float uA, uB, uSignal;
uniform ivec2 uSrcAt[8];
uniform float uSrcGain[8];
out vec4 o;
ivec2 at(int i, int j, int k) { return ivec2(i + (k % uCols) * uDim.x, j + (k / uCols) * uDim.y); }
float f(ivec2 q) { return texelFetch(uField, q, 0).r; }
void main() {
  ivec2 q = ivec2(gl_FragCoord.xy);
  vec4 side = texelFetch(uSide, q, 0);
  vec4 up = texelFetch(uUp, q, 0);
  if (up.z < 0.5) { o = vec4(0.0); return; }
  vec2 c = texelFetch(uField, q, 0).rg;
  int k = (q.y / uDim.y) * uCols + q.x / uDim.x;
  float s = 0.0;
  if (side.x > 0.0) s += side.x * (f(q - ivec2(1, 0)) - c.r);
  if (side.y > 0.0) s += side.y * (f(q + ivec2(1, 0)) - c.r);
  if (side.z > 0.0) s += side.z * (f(q - ivec2(0, 1)) - c.r);
  if (side.w > 0.0) s += side.w * (f(q + ivec2(0, 1)) - c.r);
  int i = q.x % uDim.x;
  int j = q.y % uDim.y;
  if (up.x > 0.0) s += up.x * (f(at(i, j, k - 1)) - c.r);
  if (up.y > 0.0) s += up.y * (f(at(i, j, k + 1)) - c.r);
  // up.w: a nyílás vesztesége
  float a = 1.0 / (1.0 / uA + up.w);
  float v = a * (2.0 * c.r + s - (uB - up.w) * c.g);
  for (int n = 0; n < 8; n++) if (q == uSrcAt[n]) v += a * uSrcGain[n] * uSignal;
  o = vec4(v, c.r, 0.0, 1.0);
}`;

const PROBE_VERT = `#version 300 es
uniform vec2 uAt;
void main() { gl_Position = vec4(uAt, 0.0, 1.0); gl_PointSize = 1.0; }`;

const PROBE = `#version 300 es
precision highp float;
precision highp int;
precision highp sampler2D;
uniform sampler2D uField;
uniform ivec2 uMicAt[8];
uniform float uMicWeight[8];
out vec4 o;
void main() {
  float v = 0.0;
  for (int n = 0; n < 8; n++) if (uMicWeight[n] > 0.0) v += uMicWeight[n] * texelFetch(uField, uMicAt[n], 0).r;
  o = vec4(v, 0.0, 0.0, 1.0);
}`;

export interface WaveGpu {
  /** A videokártya neve, ha a böngésző megadja (hibakereséshez). */
  readonly name: string;
  run(run: WaveRun, source: readonly CellWeight[], probes: ReadonlyArray<readonly CellWeight[]>): Promise<Float32Array[]>;
  dispose(): void;
}

function program(gl: WebGL2RenderingContext, vert: string, frag: string): WebGLProgram | null {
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
}

export function createWaveGpu(canvas: HTMLCanvasElement | OffscreenCanvas): WaveGpu | null {
  const gl = canvas.getContext("webgl2", {
    antialias: false,
    depth: false,
    powerPreference: "high-performance",
    failIfMajorPerformanceCaveat: true, // szoftveres rajzolónál a processzoros léptetés gyorsabb
  }) as WebGL2RenderingContext | null;
  if (!gl) return null;
  const step = gl.getExtension("EXT_color_buffer_float") ? program(gl, VERT, STEP) : null;
  const probe = step ? program(gl, PROBE_VERT, PROBE) : null;
  const lose = () => gl.getExtension("WEBGL_lose_context")?.loseContext();
  if (!step || !probe) {
    lose();
    return null;
  }
  const info = gl.getExtension("WEBGL_debug_renderer_info");
  const vao = gl.createVertexArray();
  const u = (p: WebGLProgram, name: string) => gl.getUniformLocation(p, name);

  const run: WaveGpu["run"] = async (w, source, probes) => {
    const g = w.grid;
    // A szeletek elrendezése közel négyzetes képre
    const cols = Math.max(1, Math.min(g.nz, Math.round(Math.sqrt((g.nz * g.ny) / g.nx))));
    const width = cols * g.nx;
    const height = Math.ceil(g.nz / cols) * g.ny;
    const rows = Math.ceil(w.steps / TRACE_W);
    const max = gl.getParameter(gl.MAX_TEXTURE_SIZE) as number;
    if (width > max || height > max || rows * probes.length > max) throw new Error("wave_gpu_size");
    const at = (cell: number): [number, number] => {
      const k = Math.floor(cell / (g.nx * g.ny));
      const r = cell - k * g.nx * g.ny;
      return [(r % g.nx) + (k % cols) * g.nx, Math.floor(r / g.nx) + Math.floor(k / cols) * g.ny];
    };
    const side = new Float32Array(width * height * 4);
    const up = new Float32Array(width * height * 4);
    for (let c = 0; c < g.volume.length; c++) {
      if (!(g.volume[c]! > 0)) continue;
      const [x, y] = at(c);
      const o = (y * width + x) * 4;
      side.set(g.coef.subarray(c * 6, c * 6 + 4), o);
      up.set([g.coef[c * 6 + 4]!, g.coef[c * 6 + 5]!, 1, g.loss[c]!], o);
    }
    const textures: WebGLTexture[] = [];
    const buffers: WebGLFramebuffer[] = [];
    const texture = (internal: number, format: number, tw: number, th: number, data: Float32Array | null) => {
      const t = gl.createTexture()!;
      textures.push(t);
      gl.bindTexture(gl.TEXTURE_2D, t);
      gl.texImage2D(gl.TEXTURE_2D, 0, internal, tw, th, 0, format, gl.FLOAT, data);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.NEAREST);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.NEAREST);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
      return t;
    };
    const target = (t: WebGLTexture) => {
      const f = gl.createFramebuffer()!;
      buffers.push(f);
      gl.bindFramebuffer(gl.FRAMEBUFFER, f);
      gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, t, 0);
      return f;
    };
    try {
      gl.bindVertexArray(vao);
      gl.disable(gl.BLEND);
      const zero = new Float32Array(width * height * 2);
      const field = [0, 1].map(() => texture(gl.RG32F, gl.RG, width, height, zero));
      const fieldTo = field.map(target);
      const sideT = texture(gl.RGBA32F, gl.RGBA, width, height, side);
      const upT = texture(gl.RGBA32F, gl.RGBA, width, height, up);
      const traceH = rows * probes.length;
      const traceTo = target(texture(gl.R32F, gl.RED, TRACE_W, traceH, null));
      if (gl.checkFramebufferStatus(gl.FRAMEBUFFER) !== gl.FRAMEBUFFER_COMPLETE) throw new Error("wave_gpu_target");

      const eight = (list: readonly CellWeight[], value: (c: CellWeight) => number) => {
        const pos = new Int32Array(16).fill(-1);
        const val = new Float32Array(8);
        list.slice(0, 8).forEach((c, i) => {
          pos.set(at(c.cell), i * 2);
          val[i] = value(c);
        });
        return { pos, val };
      };
      const { a, b } = damping(w);
      gl.useProgram(step);
      gl.uniform1i(u(step, "uField"), 0);
      gl.uniform1i(u(step, "uSide"), 1);
      gl.uniform1i(u(step, "uUp"), 2);
      gl.uniform3i(u(step, "uDim"), g.nx, g.ny, g.nz);
      gl.uniform1i(u(step, "uCols"), cols);
      gl.uniform1f(u(step, "uA"), a);
      gl.uniform1f(u(step, "uB"), b);
      const src = eight(source, (c) => sourceGain(g, c));
      gl.uniform2iv(u(step, "uSrcAt"), src.pos);
      gl.uniform1fv(u(step, "uSrcGain"), src.val);
      const uSignal = u(step, "uSignal");
      gl.useProgram(probe);
      gl.uniform1i(u(probe, "uField"), 0);
      const uAt = u(probe, "uAt");
      const uMicAt = u(probe, "uMicAt");
      const uMicWeight = u(probe, "uMicWeight");
      const mics = probes.map((p) => eight(p, (c) => c.weight));

      const bind = () => {
        gl.bindVertexArray(vao);
        gl.activeTexture(gl.TEXTURE1);
        gl.bindTexture(gl.TEXTURE_2D, sideT);
        gl.activeTexture(gl.TEXTURE2);
        gl.bindTexture(gl.TEXTURE_2D, upT);
        gl.activeTexture(gl.TEXTURE0);
      };
      bind();
      for (let n = 0; n < w.steps; n++) {
        gl.useProgram(step);
        gl.uniform1f(uSignal, w.signal[n]!);
        gl.bindTexture(gl.TEXTURE_2D, field[n & 1]!);
        gl.bindFramebuffer(gl.FRAMEBUFFER, fieldTo[1 - (n & 1)]!);
        gl.viewport(0, 0, width, height);
        gl.drawArrays(gl.TRIANGLES, 0, 3);
        gl.useProgram(probe);
        gl.bindTexture(gl.TEXTURE_2D, field[1 - (n & 1)]!);
        gl.bindFramebuffer(gl.FRAMEBUFFER, traceTo);
        gl.viewport(0, 0, TRACE_W, traceH);
        for (let m = 0; m < mics.length; m++) {
          gl.uniform2iv(uMicAt, mics[m]!.pos);
          gl.uniform1fv(uMicWeight, mics[m]!.val);
          gl.uniform2f(uAt, (((n % TRACE_W) + 0.5) / TRACE_W) * 2 - 1, ((m * rows + Math.floor(n / TRACE_W) + 0.5) / traceH) * 2 - 1);
          gl.drawArrays(gl.POINTS, 0, 1);
        }
        if (n % BATCH === BATCH - 1) {
          gl.flush();
          await new Promise((r) => setTimeout(r, 0));
          if (gl.isContextLost()) throw new Error("wave_gpu_lost");
          bind();
        }
      }
      const raw = new Float32Array(TRACE_W * traceH);
      gl.bindFramebuffer(gl.FRAMEBUFFER, traceTo);
      gl.readPixels(0, 0, TRACE_W, traceH, gl.RED, gl.FLOAT, raw);
      if (gl.getError() !== gl.NO_ERROR || gl.isContextLost()) throw new Error("wave_gpu_read");
      return probes.map((_, m) => raw.slice(m * rows * TRACE_W, m * rows * TRACE_W + w.steps));
    } finally {
      for (const f of buffers) gl.deleteFramebuffer(f);
      for (const t of textures) gl.deleteTexture(t);
    }
  };

  return {
    name: info ? String(gl.getParameter(info.UNMASKED_RENDERER_WEBGL)) : "",
    run,
    dispose() {
      gl.deleteProgram(step);
      gl.deleteProgram(probe);
      gl.deleteVertexArray(vao);
      lose();
    },
  };
}

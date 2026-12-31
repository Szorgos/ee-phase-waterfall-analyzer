/**
 * A Fényjáték ragyogása: a vonalak lebegőpontos képbe rajzolódnak, összeadódó fénnyel, majd egy árnyaló a csúcsokat
 * lágyan visszafogja (nem égnek ki fehérre), és elmosott másolatból halvány ragyogást tesz köréjük.
 * Csak WebGL2-n és lebegőpontos rajzcéllal működik; egyébként a `create()` null, és a rajzolók a sima utat használják.
 * A rajzcél képpontonként 4 bájtos (R11F_G11F_B10F, alfa nem kell), ha a meghajtó tudja; különben 8 bájtos (RGBA16F).
 *
 * A simítás nagyobb felbontású rajzolással készül, nem többmintás (MSAA) lebegőpontos rajzcéllal, mert az utóbbi egyes
 * meghajtókon négyzetes foltokat hagyhat. Minden bemenet szűrt: egy hibás (NaN, végtelen, negatív) képpontot az elmosás
 * különben négyzetté kenne szét.
 */
import type { ThreeRuntime } from "@/dsp/threeLoader";

const VERTEX = "varying vec2 vUv; void main() { vUv = uv; gl_Position = vec4(position.xy, 0.0, 1.0); }";
const SAFE = `
float ok1(float v) { return v > 0.0 ? min(v, 60.0) : 0.0; }
vec3 ok(vec3 c) { return vec3(ok1(c.r), ok1(c.g), ok1(c.b)); }`;

/** Kicsinyítés négy mintával; `tone`: a nyers fényből megjeleníthető (0..1) érték. */
const DOWN = `${SAFE}
uniform sampler2D src; uniform vec2 px; uniform float tone; varying vec2 vUv;
void main() {
  vec3 c = ok(texture2D(src, vUv + px * vec2(-1.0, -1.0)).rgb) + ok(texture2D(src, vUv + px * vec2(1.0, -1.0)).rgb)
         + ok(texture2D(src, vUv + px * vec2(-1.0, 1.0)).rgb) + ok(texture2D(src, vUv + px * vec2(1.0, 1.0)).rgb);
  c *= 0.25;
  gl_FragColor = vec4(tone > 0.5 ? sqrt(1.0 - exp(-1.5 * c)) : c, 1.0);
}`;

/**
 * A 15 mintás Gauss-elmosás (szórás: 3 képpont) 9 kiolvasással: a szomszédos mintapárokat a lineáris szűrés egyetlen,
 * a súlyuk arányában eltolt kiolvasással adja. `[eltolás, súly]`, a középső minta súlya 1, mindegyik mindkét irányban.
 */
export function blurTaps(): ReadonlyArray<readonly [number, number]> {
  const w = (i: number) => Math.exp((-0.5 * i * i) / 9);
  const taps: [number, number][] = [1, 3, 5].map((i) => [(i * w(i) + (i + 1) * w(i + 1)) / (w(i) + w(i + 1)), w(i) + w(i + 1)]);
  taps.push([7, w(7)]);
  return taps;
}

const TAPS = blurTaps();
const BLUR = `${SAFE}
uniform sampler2D src; uniform vec2 dir; varying vec2 vUv;
void main() {
  vec3 c = ok(texture2D(src, vUv).rgb);
${TAPS.map(([o, w]) => `  c += (ok(texture2D(src, vUv + dir * ${o.toFixed(8)}).rgb) + ok(texture2D(src, vUv - dir * ${o.toFixed(8)}).rgb)) * ${w.toFixed(8)};`).join("\n")}
  gl_FragColor = vec4(c / ${(1 + 2 * TAPS.reduce((s, [, w]) => s + w, 0)).toFixed(8)}, 1.0);
}`;

const COMPOSE = `${SAFE}
uniform sampler2D src; uniform sampler2D near; uniform sampler2D wide; uniform float glow; uniform vec3 bg; uniform vec2 tap; varying vec2 vUv;
vec3 tone(vec2 d) { return 1.0 - exp(-1.5 * ok(texture2D(src, vUv + tap * d).rgb)); }
void main() {
  vec3 k = 0.25 * (tone(vec2(-1.0, -1.0)) + tone(vec2(1.0, -1.0)) + tone(vec2(-1.0, 1.0)) + tone(vec2(1.0, 1.0)));
  vec3 a = ok(texture2D(near, vUv).rgb); vec3 b = ok(texture2D(wide, vUv).rgb);
  vec3 v = sqrt(clamp(k + glow * 0.75 * (a * a * 0.55 + b * b * 0.5), 0.0, 1.0));
  gl_FragColor = vec4(bg + v * (1.0 - bg), 1.0);
}`;

/** Ennyi képpont fölött a simító túlrajzolás csökken, hogy nagy kijelzőn se akadjon. */
const MAX_PIXELS = 4.2e6;

/** Hányszoros szélességben és magasságban rajzolunk a vászonhoz képest (1..2, de legfeljebb `max`). */
export function superSample(w: number, h: number, max = 2): number {
  return Math.max(1, Math.min(2, max, Math.sqrt(MAX_PIXELS / Math.max(1, w * h))));
}

function makeTarget(T: any, depthBuffer: boolean): any {
  const opts = { minFilter: T.LinearFilter, magFilter: T.LinearFilter, format: T.RGBAFormat, type: T.HalfFloatType };
  return new T.WebGLRenderTarget(4, 4, { ...opts, depthBuffer, stencilBuffer: false });
}

/**
 * A rajzcél képtárhelyét 4 bájtos R11F_G11F_B10F-re cseréli, és kötve hagyja rajzcélnak. A three.js r128 a lebegőpontos
 * RGB rajzcélt RGBA-ra cseréli, ezért a tárhelyet közvetlenül kell lefoglalni; a `setSize` eldobja, utána újra kell.
 * Igaz, ha a tárhely lefoglalódott.
 */
function compactStorage(renderer: any, target: any, width: number, height: number): boolean {
  renderer.setRenderTarget(target);
  const gl = renderer.getContext?.();
  const texture = renderer.properties?.get?.(target.texture)?.__webglTexture;
  if (!gl?.texImage2D || !texture || !renderer.state?.bindTexture) return false;
  renderer.state.bindTexture(gl.TEXTURE_2D, texture);
  gl.texImage2D(gl.TEXTURE_2D, 0, gl.R11F_G11F_B10F, width, height, 0, gl.RGB, gl.HALF_FLOAT, null);
  renderer.state.unbindTexture();
  return true;
}

/** Tényleg használható-e a kisebb rajzcél ezen a meghajtón (próbacéllal); bármi kétely esetén nem. */
export function compactTargetWorks(T: any, renderer: any): boolean {
  let probe: any = null;
  try {
    const gl = renderer.getContext?.();
    if (!gl?.checkFramebufferStatus) return false;
    for (let i = 0; i < 8 && gl.getError() !== gl.NO_ERROR; i++);
    probe = makeTarget(T, true);
    return (
      compactStorage(renderer, probe, 4, 4) &&
      gl.checkFramebufferStatus(gl.FRAMEBUFFER) === gl.FRAMEBUFFER_COMPLETE &&
      gl.getError() === gl.NO_ERROR
    );
  } catch {
    return false;
  } finally {
    if (probe) {
      renderer.setRenderTarget(null);
      probe.dispose();
    }
  }
}

export class VisualGlow {
  private readonly renderer: any;
  private readonly full: any;
  private readonly small: any[];
  private readonly quad: any;
  private readonly quadScene: any;
  private readonly quadCam: any;
  private readonly down: any;
  private readonly blur: any;
  private readonly compose: any;
  private size = "";
  /** A nagyobb felbontásban vékonyabb vonalak fényerő-kiegyenlítése. */
  lineGain = 1;
  /** Igaz, ha a 4 bájtos rajzcél van használatban. */
  readonly compact: boolean;

  static create(THREE: ThreeRuntime, renderer: any, bg: readonly [number, number, number]): VisualGlow | null {
    const T = THREE as any;
    if (!T.WebGLRenderTarget || !T.ShaderMaterial || !T.HalfFloatType || !renderer?.capabilities?.isWebGL2) return null;
    if (!renderer.extensions?.get?.("EXT_color_buffer_float")) return null;
    try {
      return new VisualGlow(T, renderer, bg);
    } catch {
      return null;
    }
  }

  private constructor(T: any, renderer: any, bg: readonly [number, number, number]) {
    this.renderer = renderer;
    this.compact = compactTargetWorks(T, renderer);
    this.full = makeTarget(T, true);
    this.small = [0, 1, 2, 3].map(() => makeTarget(T, false));
    const material = (fragmentShader: string, uniforms: Record<string, unknown>) =>
      new T.ShaderMaterial({ vertexShader: VERTEX, fragmentShader, uniforms, depthTest: false, depthWrite: false });
    this.down = material(DOWN, { src: { value: null }, px: { value: new T.Vector2() }, tone: { value: 1 } });
    this.blur = material(BLUR, { src: { value: null }, dir: { value: new T.Vector2() } });
    this.compose = material(COMPOSE, {
      src: { value: this.full.texture },
      near: { value: this.small[0].texture },
      wide: { value: this.small[2].texture },
      glow: { value: 1 },
      tap: { value: new T.Vector2() },
      bg: { value: new T.Vector3(bg[0], bg[1], bg[2]) },
    });
    this.quad = new T.Mesh(new T.PlaneGeometry(2, 2), this.compose);
    this.quad.frustumCulled = false;
    this.quadScene = new T.Scene();
    this.quadScene.add(this.quad);
    this.quadCam = new T.Camera();
  }

  /** A rajzcélok a vászon tényleges képpontszámát követik. A rajzolás előtt kell hívni, mert a `lineGain` is innen jön. */
  resize(fine: boolean, ssMax = 2): void {
    const canvas = this.renderer.domElement as HTMLCanvasElement;
    const cw = Math.max(16, canvas.width);
    const ch = Math.max(16, canvas.height);
    const ss = fine ? superSample(cw, ch, ssMax) : 1;
    const w = Math.round(cw * ss);
    const h = Math.round(ch * ss);
    const key = `${w}x${h}/${cw}x${ch}`;
    if (key === this.size) return;
    this.size = key;
    this.lineGain = ss;
    this.full.setSize(w, h);
    this.compose.uniforms.tap.value.set(ss > 1 ? 0.25 / cw : 0, ss > 1 ? 0.25 / ch : 0);
    const size = (d: number): [number, number] => [Math.max(4, Math.round(cw / d)), Math.max(4, Math.round(ch / d))];
    this.small[0].setSize(...size(4));
    this.small[1].setSize(...size(4));
    this.small[2].setSize(...size(16));
    this.small[3].setSize(...size(16));
    if (!this.compact) return;
    compactStorage(this.renderer, this.full, w, h);
    this.small.forEach((t, i) => compactStorage(this.renderer, t, ...size(i < 2 ? 4 : 16)));
  }

  /** Egy teljes képet lefedő menet: minden képpontot felülír, ezért törölni előtte nem kell. */
  private pass(material: any, target: any): void {
    this.quad.material = material;
    this.renderer.setRenderTarget(target);
    const auto = this.renderer.autoClear;
    this.renderer.autoClear = false;
    this.renderer.render(this.quadScene, this.quadCam);
    this.renderer.autoClear = auto;
  }

  private blurInto(a: any, b: any): void {
    this.blur.uniforms.src.value = a.texture;
    this.blur.uniforms.dir.value.set(1 / a.width, 0);
    this.pass(this.blur, b);
    this.blur.uniforms.src.value = b.texture;
    this.blur.uniforms.dir.value.set(0, 1 / a.height);
    this.pass(this.blur, a);
  }

  render(scene: any, camera: any, glowOn: boolean): void {
    this.renderer.setRenderTarget(this.full);
    this.renderer.render(scene, camera);
    if (glowOn) {
      this.down.uniforms.src.value = this.full.texture;
      // Minden kis képponthoz a teljes nagy területről vesz mintát, hogy a vékony vonalak ne szikrázzanak
      this.down.uniforms.px.value.set(0.25 / this.small[0].width, 0.25 / this.small[0].height);
      this.down.uniforms.tone.value = 1;
      this.pass(this.down, this.small[0]);
      this.down.uniforms.src.value = this.small[0].texture;
      this.down.uniforms.px.value.set(1 / this.small[0].width, 1 / this.small[0].height);
      this.down.uniforms.tone.value = 0;
      this.pass(this.down, this.small[2]);
      this.blurInto(this.small[0], this.small[1]);
      this.blurInto(this.small[2], this.small[3]);
    }
    this.compose.uniforms.glow.value = glowOn ? 1 : 0;
    this.pass(this.compose, null);
  }

  dispose(): void {
    this.full.dispose();
    for (const t of this.small) t.dispose();
    this.down.dispose();
    this.blur.dispose();
    this.compose.dispose();
    this.quad.geometry.dispose();
  }
}

/**
 * A Látvány nézet fénylése: a vonalak lebegőpontos képbe rajzolódnak, összeadódó fénnyel, majd egy árnyaló a
 * csúcsokat lágyan visszafogja (nem égnek ki fehérre), és elmosott másolatból halvány ragyogást tesz köréjük.
 * Csak WebGL2-n és lebegőpontos rajzcéllal működik; egyébként a `create()` null, és a rajzolók a sima utat használják.
 */
import type { ThreeRuntime } from "@/dsp/threeLoader";

const VERTEX = "varying vec2 vUv; void main() { vUv = uv; gl_Position = vec4(position.xy, 0.0, 1.0); }";

/** Kicsinyítés négy mintával; `tone`: a nyers fényből megjeleníthető (0..1) érték. */
const DOWN = `
uniform sampler2D src; uniform vec2 px; uniform float tone; varying vec2 vUv;
void main() {
  vec3 c = texture2D(src, vUv + px * vec2(-1.0, -1.0)).rgb + texture2D(src, vUv + px * vec2(1.0, -1.0)).rgb
         + texture2D(src, vUv + px * vec2(-1.0, 1.0)).rgb + texture2D(src, vUv + px * vec2(1.0, 1.0)).rgb;
  c *= 0.25;
  gl_FragColor = vec4(tone > 0.5 ? sqrt(1.0 - exp(-1.5 * c)) : c, 1.0);
}`;

const BLUR = `
uniform sampler2D src; uniform vec2 dir; varying vec2 vUv;
void main() {
  vec3 c = vec3(0.0); float sum = 0.0;
  for (int i = -7; i <= 7; i++) {
    float w = exp(-0.5 * float(i * i) / 9.0);
    c += texture2D(src, vUv + dir * float(i)).rgb * w; sum += w;
  }
  gl_FragColor = vec4(c / sum, 1.0);
}`;

const COMPOSE = `
uniform sampler2D src; uniform sampler2D near; uniform sampler2D wide; uniform float glow; uniform vec3 bg; varying vec2 vUv;
void main() {
  vec3 k = 1.0 - exp(-1.5 * texture2D(src, vUv).rgb);
  vec3 a = texture2D(near, vUv).rgb; vec3 b = texture2D(wide, vUv).rgb;
  vec3 v = sqrt(clamp(k + glow * 0.75 * (a * a * 0.55 + b * b * 0.5), 0.0, 1.0));
  gl_FragColor = vec4(bg + v * (1.0 - bg), 1.0);
}`;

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
  private w = 0;
  private h = 0;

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
    const opts = { minFilter: T.LinearFilter, magFilter: T.LinearFilter, format: T.RGBAFormat, type: T.HalfFloatType };
    const FullTarget = T.WebGLMultisampleRenderTarget ?? T.WebGLRenderTarget;
    this.full = new FullTarget(4, 4, { ...opts, depthBuffer: true, stencilBuffer: false });
    if (T.WebGLMultisampleRenderTarget) this.full.samples = 4;
    this.small = [0, 1, 2, 3].map(() => new T.WebGLRenderTarget(4, 4, { ...opts, depthBuffer: false, stencilBuffer: false }));
    const material = (fragmentShader: string, uniforms: Record<string, unknown>) =>
      new T.ShaderMaterial({ vertexShader: VERTEX, fragmentShader, uniforms, depthTest: false, depthWrite: false });
    this.down = material(DOWN, { src: { value: null }, px: { value: new T.Vector2() }, tone: { value: 1 } });
    this.blur = material(BLUR, { src: { value: null }, dir: { value: new T.Vector2() } });
    this.compose = material(COMPOSE, {
      src: { value: this.full.texture },
      near: { value: this.small[0].texture },
      wide: { value: this.small[2].texture },
      glow: { value: 1 },
      bg: { value: new T.Vector3(bg[0], bg[1], bg[2]) },
    });
    this.quad = new T.Mesh(new T.PlaneGeometry(2, 2), this.compose);
    this.quad.frustumCulled = false;
    this.quadScene = new T.Scene();
    this.quadScene.add(this.quad);
    this.quadCam = new T.Camera();
  }

  /** A rajzcélok a vászon tényleges képpontszámát követik. */
  private resize(): void {
    const canvas = this.renderer.domElement as HTMLCanvasElement;
    const w = Math.max(16, canvas.width);
    const h = Math.max(16, canvas.height);
    if (w === this.w && h === this.h) return;
    this.w = w;
    this.h = h;
    this.full.setSize(w, h);
    const size = (d: number): [number, number] => [Math.max(4, Math.round(w / d)), Math.max(4, Math.round(h / d))];
    this.small[0].setSize(...size(4));
    this.small[1].setSize(...size(4));
    this.small[2].setSize(...size(16));
    this.small[3].setSize(...size(16));
  }

  private pass(material: any, target: any): void {
    this.quad.material = material;
    this.renderer.setRenderTarget(target);
    this.renderer.render(this.quadScene, this.quadCam);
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
    this.resize();
    this.renderer.setRenderTarget(this.full);
    this.renderer.render(scene, camera);
    if (glowOn) {
      this.down.uniforms.src.value = this.full.texture;
      this.down.uniforms.px.value.set(1 / this.w, 1 / this.h);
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

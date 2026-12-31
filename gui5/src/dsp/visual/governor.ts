/**
 * A Fényjáték automatikus visszavétele: ha a rajzolás tartósan sokat kér, lépcsőzetesen takarékosabb lesz
 * (előbb a túlrajzolás, utána a képsebesség, legvégül a ragyogás), és csak hosszabb nyugalom után lép vissza.
 * A felhasználó által választott fokozatnál soha nem kér többet. A 4-es fokozatnál csak a túlrajzolás csökkenhet,
 * és csak akadozásnál.
 */
export type QualityLevel = 1 | 2 | 3 | 4;

export interface VisualQuality {
  /** A vászon felbontása ennek a fokozatnak a szabálya szerint (`wfRenderPixelRatio`) */
  canvasLevel: QualityLevel;
  /** A ragyogás rajzcéljának legnagyobb túlrajzolása (szélességben és magasságban) */
  ssMax: number;
  fps: 30 | 60;
  glow: boolean;
}

/** A választott fokozat lépcsői; a 0. maga a választás. */
export function qualitySteps(level: QualityLevel, hasGlow: boolean): VisualQuality[] {
  const base: VisualQuality = { canvasLevel: level, ssMax: level > 2 ? 2 : 1, fps: level > 2 ? 60 : 30, glow: hasGlow && level > 1 };
  const steps = [base];
  const add = (patch: Partial<VisualQuality>) => steps.push({ ...steps[steps.length - 1]!, ...patch });
  if (level === 4) {
    add({ canvasLevel: 3 });
    if (hasGlow) {
      add({ ssMax: 1.25 });
      add({ ssMax: 1 });
    }
    return steps;
  }
  if (level === 3) {
    if (hasGlow) {
      add({ ssMax: 1.25 });
      add({ ssMax: 1 });
    }
    add({ fps: 30 });
  }
  if (base.glow) add({ glow: false });
  return steps;
}

/** Ennyi kirajzolt képkocka egy mérési ablak. */
export const WINDOW_FRAMES = 90;
/** Akadozás: a képkockák átlagos távolsága ennyiszerese a vártnak. */
const STUTTER = 1.3;
/** A videokártya ideje a képkockaidőhöz képest: e fölött sok, ez alatt van tartalék. */
const GPU_HEAVY = 0.65;
const GPU_LIGHT = 0.3;
/** Ennyi egymást követő rossz ablak után lép le. */
const BAD_WINDOWS = 2;
/** Ennyi egymást követő jó ablak után lép vissza, ha a videokártya ideje mérhető, illetve ha nem. */
const GOOD_WINDOWS_TIMED = 8;
const GOOD_WINDOWS_BLIND = 40;
/** Ha a visszalépés után ennyi ablakon belül megint le kell lépni, a következő visszalépés kétszer annyit vár. */
const RELAPSE_WINDOWS = 6;
const MAX_BACKOFF = 16;
const MIN_GPU_SAMPLES = 10;

export class QualityGovernor {
  readonly steps: VisualQuality[];
  step = 0;
  private frames = 0;
  private sumInterval = 0;
  private sumExpected = 0;
  private readonly gpu: number[] = [];
  private bad = 0;
  private good = 0;
  private settle = false;
  private backoff = 1;
  private sinceUp = Number.POSITIVE_INFINITY;

  constructor(readonly level: QualityLevel, hasGlow: boolean) {
    this.steps = qualitySteps(level, hasGlow);
  }

  get quality(): VisualQuality {
    return this.steps[this.step]!;
  }

  /** A félbehagyott mérési ablak eldobása (nézet- vagy méretváltás, megállás). A lépcső megmarad. */
  resetWindow(): void {
    this.frames = 0;
    this.sumInterval = 0;
    this.sumExpected = 0;
    this.gpu.length = 0;
  }

  /**
   * Egy kirajzolt képkocka: az előző óta eltelt idő, az ennyi idő alatt várt érték, és (ha van) a videokártya ideje.
   * Igaz, ha a lépcső megváltozott.
   */
  frame(intervalMs: number, expectedMs: number, gpuMs: number | null = null): boolean {
    this.frames++;
    this.sumInterval += intervalMs;
    this.sumExpected += expectedMs;
    if (gpuMs !== null) this.gpu.push(gpuMs);
    if (this.frames < WINDOW_FRAMES) return false;

    const stutter = this.sumInterval > this.sumExpected * STUTTER;
    const timed = this.gpu.length >= MIN_GPU_SAMPLES;
    const gpu = timed ? this.gpu.sort((a, b) => a - b)[this.gpu.length >> 1]! : 0;
    this.resetWindow();
    this.sinceUp++;
    if (this.settle) {
      // A váltás utáni első ablakban még az átállás is benne lehet
      this.settle = false;
      return false;
    }

    const heavy = timed && this.level !== 4 && gpu > (GPU_HEAVY * 1000) / this.quality.fps;
    // A visszalépéshez a magasabb lépcső képkockaidejéhez képest kell tartalék
    const up = this.steps[this.step - 1];
    const light = !stutter && !heavy && (!timed || !up || gpu < (GPU_LIGHT * 1000) / up.fps);
    this.bad = stutter || heavy ? this.bad + 1 : 0;
    this.good = light ? this.good + 1 : 0;

    if (this.bad >= BAD_WINDOWS && this.step < this.steps.length - 1) {
      if (this.sinceUp <= RELAPSE_WINDOWS) this.backoff = Math.min(MAX_BACKOFF, this.backoff * 2);
      return this.move(1);
    }
    if (this.step > 0 && this.good >= (timed ? GOOD_WINDOWS_TIMED : GOOD_WINDOWS_BLIND) * this.backoff) {
      this.sinceUp = 0;
      return this.move(-1);
    }
    return false;
  }

  private move(dir: 1 | -1): boolean {
    this.step += dir;
    this.bad = 0;
    this.good = 0;
    this.settle = true;
    return true;
  }
}

/**
 * A videokártya rajzolási ideje (`EXT_disjoint_timer_query_webgl2`). Egyszerre egy mérés fut; az eredmény néhány
 * képkockával később olvasható ki. Ahol a böngésző nem adja, a `create()` null, és marad a képkockaidő.
 */
export class GpuTimer {
  private query: WebGLQuery | null = null;
  private running = false;

  static create(gl: unknown): GpuTimer | null {
    const g = gl as WebGL2RenderingContext | null | undefined;
    if (!g?.createQuery || !g.getExtension) return null;
    const ext = g.getExtension("EXT_disjoint_timer_query_webgl2");
    return ext ? new GpuTimer(g, ext.TIME_ELAPSED_EXT, ext.GPU_DISJOINT_EXT) : null;
  }

  private constructor(private readonly gl: WebGL2RenderingContext, private readonly target: number, private readonly disjoint: number) {}

  begin(): void {
    if (this.query) return;
    this.query = this.gl.createQuery();
    if (!this.query) return;
    this.gl.beginQuery(this.target, this.query);
    this.running = true;
  }

  end(): void {
    if (!this.running) return;
    this.running = false;
    this.gl.endQuery(this.target);
  }

  /** Az elkészült mérés ezredmásodpercben, különben null. */
  poll(): number | null {
    const { gl, query } = this;
    if (!query || this.running) return null;
    if (!gl.getQueryParameter(query, gl.QUERY_RESULT_AVAILABLE)) return null;
    const ok = !gl.getParameter(this.disjoint);
    const ns = gl.getQueryParameter(query, gl.QUERY_RESULT) as number;
    gl.deleteQuery(query);
    this.query = null;
    return ok ? ns / 1e6 : null;
  }

  dispose(): void {
    this.end();
    if (this.query) this.gl.deleteQuery(this.query);
    this.query = null;
  }
}

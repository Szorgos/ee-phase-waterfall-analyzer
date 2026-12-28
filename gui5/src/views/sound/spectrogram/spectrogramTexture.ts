// Az élő spektrogram képe. Az oszlopok egy rejtett vászonra kerülnek, mindegyik kétszer, egy pufferhossznyi eltolással: így a
// látható 15 másodperc mindig egyetlen összefüggő részlet, és görgetéskor csak az új oszlopokat kell megrajzolni. A
// puffereket a konstruktor foglalja le, képkockánként nincs foglalás.

import { SG_CAP, SG_COLS, SG_FLOOR_DB, SG_ROWS, type LiveSpectrogram } from "@/dsp/liveSpectrogram";
import { heatColors } from "@/theme/heatRamp";

/** A színskála két vége (dBFS): az alsó végnél halkabb rész a skála alsó, a felsőnél hangosabb a felső színét kapja. */
export const SG_COLOR_DB: readonly [number, number] = [-70, -15];
const LUT_SIZE = 512;

/** A szint (0..1, a motor skáláján) helye a színskálán, 0..1. */
export function colorPos(level: number): number {
  const db = SG_FLOOR_DB * (1 - level);
  return Math.max(0, Math.min(1, (db - SG_COLOR_DB[0]) / (SG_COLOR_DB[1] - SG_COLOR_DB[0])));
}

function parseColor(css: string, out: Uint8ClampedArray, at: number): void {
  const m = /^#([0-9a-f]{2})([0-9a-f]{2})([0-9a-f]{2})$/i.exec(css.trim());
  for (let i = 0; i < 3; i++) out[at + i] = m ? parseInt(m[i + 1]!, 16) : 0;
  out[at + 3] = m ? 255 : 0;
}

export class SpectrogramTexture {
  private readonly canvas: HTMLCanvasElement;
  private readonly ctx: CanvasRenderingContext2D | null;
  private readonly column: ImageData | null;
  private readonly pixels: Uint32Array;
  private readonly lutBytes = new Uint8ClampedArray((LUT_SIZE + 1) * 4);
  /** A szint színe; az utolsó elem a „nincs adat” színe, a rajz háttere. */
  private readonly lut = new Uint32Array(this.lutBytes.buffer);

  constructor() {
    this.canvas = document.createElement("canvas");
    this.canvas.width = 2 * SG_CAP;
    this.canvas.height = SG_ROWS;
    this.ctx = this.canvas.getContext("2d");
    this.column = this.ctx?.createImageData(1, SG_ROWS) ?? null;
    this.pixels = this.column ? new Uint32Array(this.column.data.buffer) : new Uint32Array(SG_ROWS);
  }

  /** `bg`: a rajz háttere (`--surface-0`); a skála világos vagy sötét változatát is ez dönti el. */
  setTheme(bg: string): void {
    const colors = heatColors("tea", { bg }, 256);
    for (let i = 0; i < LUT_SIZE; i++) {
      parseColor(colors[Math.round(colorPos(i / (LUT_SIZE - 1)) * 255)]!, this.lutBytes, i * 4);
    }
    parseColor(bg, this.lutBytes, LUT_SIZE * 4);
  }

  /** A `from`..`to` oszlopok megrajzolása a rejtett vászonra. */
  write(model: LiveSpectrogram, from: number, to: number): void {
    if (!this.ctx || !this.column) return;
    for (let c = Math.max(from, to - SG_CAP + 1); c <= to; c++) {
      const slot = model.slot(c);
      const at = slot * SG_ROWS;
      for (let r = 0; r < SG_ROWS; r++) {
        const v = model.data[at + r]!;
        this.pixels[SG_ROWS - 1 - r] = this.lut[v < 0 ? LUT_SIZE : (v * (LUT_SIZE - 1) + 0.5) | 0]!;
      }
      this.ctx.putImageData(this.column, slot, 0);
      this.ctx.putImageData(this.column, slot + SG_CAP, 0);
    }
  }

  /** A látható részlet: a jobb szél az `edge` (tört) oszlop. */
  draw(ctx: CanvasRenderingContext2D, w: number, h: number, edge: number): void {
    const left = edge - SG_COLS;
    const x = ((left % SG_CAP) + SG_CAP) % SG_CAP;
    ctx.drawImage(this.canvas, x, 0, SG_COLS, SG_ROWS, 0, 0, w, h);
  }
}

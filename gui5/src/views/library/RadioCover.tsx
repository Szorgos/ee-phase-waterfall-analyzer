import { memo, type ReactNode } from "react";
import type { RadioGenre } from "@/store/radioBrowseStore";
import { albumMonogram } from "./AlbumsPane";

/** Műfajonként egy alapszín; az állomás neve ezt kissé eltolja, így egy műfaj együvé tartozik, de nem egyforma. */
const HUE: Record<RadioGenre, number> = {
  jazz: 32,
  klasszikus: 268,
  rock: 4,
  pop: 325,
  elektro: 190,
  chill: 165,
  blues: 222,
  vilag: 96,
  regi: 48,
  hirek: 208,
};

/** Ismételhető álvéletlen a névből: ugyanaz az állomás mindig ugyanazt a borítót kapja. */
function seeded(name: string): () => number {
  let s = 7;
  for (const ch of name) s = ((s * 31 + ch.codePointAt(0)!) % 2147483646) + 1;
  return () => (s = (s * 48271) % 2147483647) / 2147483647;
}

type Tone = (light: number, alpha?: number, shift?: number) => string;

function pattern(genre: RadioGenre, rnd: () => number, c: Tone): ReactNode[] {
  const out: ReactNode[] = [];
  const line = (i: number, d: string, light: number, alpha: number, w: number) =>
    out.push(<path key={i} d={d} fill="none" stroke={c(light, alpha)} strokeWidth={w} />);
  switch (genre) {
    case "jazz":
    case "regi": {
      const x = 120 + rnd() * 14, y = 48 + rnd() * 8;
      for (let i = 0; i < 7; i++)
        out.push(<circle key={i} cx={x} cy={y} r={8 + i * 11} fill="none" stroke={c(62, 0.75 - i * 0.09)} strokeWidth={genre === "regi" ? 1.6 : 3.4 - i * 0.35} />);
      break;
    }
    case "klasszikus":
      for (let i = 0; i < 9; i++)
        line(i, `M-5 ${24 + i * 7} C 45 ${4 + i * 7 + rnd() * 10}, 110 ${54 + i * 5 + rnd() * 10}, 170 ${16 + i * 8}`, 74, 0.62, 1.5);
      break;
    case "rock":
    case "blues":
      for (let i = 0; i < 6; i++) {
        let d = `M-6 ${66 + i * 6}`;
        const step = genre === "rock" ? 13 : 21;
        for (let x = 6, n = 0; x < 178; x += step, n++) d += ` L${x} ${n % 2 === 0 ? 28 + i * 9 + rnd() * 14 : 64 + i * 7}`;
        line(i, d, 60, 0.72 - i * 0.1, genre === "rock" ? 2.6 : 1.8);
      }
      break;
    case "elektro":
      for (let i = 0; i < 27; i++) {
        const n = 8 + Math.abs(Math.sin(i * 0.45 + rnd() * 0.7)) * 56;
        out.push(<rect key={i} x={3 + i * 6} y={84 - n} width={3.8} height={n} rx={1.6} fill={c(50 + n / 3, 0.88, i * 2.4)} />);
      }
      break;
    case "chill":
      for (let i = 0; i < 5; i++)
        out.push(
          <path key={i} fill={c(30 + i * 8, 0.6)} d={`M-5 ${38 + i * 13} Q ${28 + rnd() * 22} ${18 + i * 13}, ${80 + rnd() * 10} ${40 + i * 13} T 172 ${34 + i * 13} V 110 H -5Z`} />
        );
      break;
    case "hirek":
      for (let i = 0; i < 120; i++)
        out.push(<circle key={i} cx={8 + (i % 15) * 10.6} cy={9 + Math.floor(i / 15) * 12} r={1 + rnd() * 3.3} fill={c(70, 0.72)} />);
      break;
    case "pop":
      for (let i = 0; i < 9; i++) out.push(<circle key={i} cx={20 + rnd() * 140} cy={rnd() * 99} r={7 + rnd() * 21} fill={c(48 + rnd() * 24, 0.42, rnd() * 50 - 25)} />);
      break;
    default: {
      const turn = rnd() * 0.4;
      for (let i = 0; i < 13; i++) {
        const a = i * 0.4833 + turn, b = a + 0.24;
        out.push(<path key={i} fill={c(56, 0.4)} d={`M80 50 L${80 + Math.cos(a) * 130} ${50 + Math.sin(a) * 130} A130 130 0 0 1 ${80 + Math.cos(b) * 130} ${50 + Math.sin(b) * 130}Z`} />);
      }
    }
  }
  return out;
}

/** Saját rajzú borító: a műfaj mintája és a név kezdőbetűi. Dísz: a név szövegként alatta áll. Az adók logóját nem használjuk. */
export const RadioCover = memo(function RadioCover({ name, genre }: { name: string; genre: RadioGenre }) {
  const rnd = seeded(name);
  const hue = (HUE[genre] + rnd() * 34 - 17 + 360) % 360;
  const c: Tone = (light, alpha = 1, shift = 0) => `hsl(${Math.round(hue + shift)} 62% ${Math.round(light)}% / ${alpha.toFixed(2)})`;
  return (
    <svg viewBox="0 0 160 99" preserveAspectRatio="xMidYMid slice" aria-hidden="true" focusable="false">
      <rect width="160" height="99" fill={c(15)} />
      {pattern(genre, rnd, c)}
      <rect width="160" height="99" fill={c(9, 0.2)} />
      <text x="12" y="31" fontSize="19" fontWeight="700" fill="white">
        {albumMonogram(name)}
      </text>
    </svg>
  );
});

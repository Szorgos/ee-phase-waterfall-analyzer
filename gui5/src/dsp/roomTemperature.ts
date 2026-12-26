/**
 * A szoba hőmérséklete a számításokhoz. A hang melegben gyorsabb, ezért ugyanannak a szobának a rezonanciái feljebb
 * kerülnek: 15 és 28 °C között kb. 2 %-kal.
 */
import { SPEED_OF_SOUND } from "@/dsp/roomModes";

export const DEFAULT_CELSIUS = 20;
export const CELSIUS_RANGE = [0, 45] as const;
export type TemperatureUnit = "C" | "F" | "K";
export const TEMPERATURE_UNITS: readonly TemperatureUnit[] = ["C", "F", "K"];

/** A hang sebessége száraz levegőben (m/s). */
export const speedOfSound = (celsius: number): number => 331.3 * Math.sqrt(1 + celsius / 273.15);

/** Ennyiszerese a hang sebessége a számítások alapértékének. */
export const speedRatio = (celsius: number): number => speedOfSound(celsius) / SPEED_OF_SOUND;

export const fromCelsius = (c: number, unit: TemperatureUnit): number => (unit === "F" ? (c * 9) / 5 + 32 : unit === "K" ? c + 273.15 : c);
export const toCelsius = (v: number, unit: TemperatureUnit): number => (unit === "F" ? ((v - 32) * 5) / 9 : unit === "K" ? v - 273.15 : v);

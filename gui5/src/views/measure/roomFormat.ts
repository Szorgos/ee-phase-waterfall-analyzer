/** Egy tizedes, a felület nyelve szerinti tizedesjellel (magyarul vessző, angolul pont). */
export const fmtDb = (v: number, lang: string) =>
  v.toLocaleString(lang, { minimumFractionDigits: 1, maximumFractionDigits: 1 });

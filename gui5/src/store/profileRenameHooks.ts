/**
 * Külső tárolók (pl. toolsStore autoProfile) értesítése profil átnevezésekor, körkörös import nélkül.
 */
type RenameHook = (oldName: string, newName: string) => void;

const hooks = new Set<RenameHook>();

export function registerProfileRenameHook(fn: RenameHook): () => void {
  hooks.add(fn);
  return () => {
    hooks.delete(fn);
  };
}

export function notifyProfileRenamed(oldName: string, newName: string): void {
  for (const fn of hooks) fn(oldName, newName);
}

import type { ShellProps } from "@/shell/types";

/**
 * Minimális második keret kizárólag tesztekhez (DESIGN.md 2.1: `shell/test-grid`).
 * Nem kerül a felhasználó elé; egyszerű CSS rácsban jeleníti meg ugyanazokat a slotokat,
 * így bizonyítja, hogy a nézetek (src/views/) nem kötődnek az E2 · Inspektor kerethez.
 */
export function TestGridShell({
  navItems,
  activeView,
  onSelectView,
  slots,
  topRight,
  banners,
  overlays,
  playerBar,
  mainNavAriaLabel,
}: ShellProps) {
  return (
    <div
      data-shell="test-grid"
      data-testid="shell-test-grid"
      style={{
        display: "grid",
        gridTemplateRows: "auto auto 1fr auto",
        minHeight: "100vh",
      }}
    >
      <header data-slot="header" style={{ display: "flex", justifyContent: "space-between", gap: 8 }}>
        <nav aria-label={mainNavAriaLabel} role="tablist">
          {navItems.map((item) => (
            <button
              key={item.id}
              type="button"
              role="tab"
              aria-selected={item.id === activeView}
              onClick={() => onSelectView(item.id)}
              data-testid={`test-grid-tab-${item.id}`}
            >
              {item.label}
            </button>
          ))}
        </nav>
        <div data-slot="topRight">{topRight}</div>
      </header>

      {banners ? <div data-slot="banners">{banners}</div> : null}

      <main
        data-slot="workspace"
        style={{
          display: "grid",
          gridTemplateColumns: slots.inspector ? "1fr 320px" : "1fr",
          minWidth: 0,
        }}
      >
        <section data-slot="stage" style={{ minWidth: 0 }}>
          {slots.toolbar ? <div data-slot="toolbar">{slots.toolbar}</div> : null}
          <div>{slots.stage}</div>
        </section>
        {slots.inspector ? (
          <aside data-slot="inspector" style={{ minWidth: 0 }}>
            {slots.inspector}
          </aside>
        ) : null}
      </main>

      <footer data-slot="playerBar">{playerBar}</footer>
      {overlays}
    </div>
  );
}

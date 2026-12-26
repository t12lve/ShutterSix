// The only door to the program. In a plain browser (tests, macOS preview) a pretend game answers instead.

const tauri = window.__TAURI__;

export async function connect() {
  if (!tauri) return (await import("./mock.js")).default();
  return {
    call: (name, args) => tauri.core.invoke(name, args),
    on: (name, fn) => tauri.event.listen(name, (e) => fn(e.payload)),
  };
}

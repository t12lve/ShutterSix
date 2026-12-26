// A pretend program and a pretend game, for a plain browser: ?mock=connected | offline | busy | old

export default async function mock() {
  const mode = new URLSearchParams(location.search).get("mock") || "offline";
  const get = (f) => fetch(`data/${f}.json`).then((r) => r.json());
  const [poses, faces, people, presets, hands] = await Promise.all(["poses", "faces", "people", "presets", "hands"].map(get));
  const ids = (l) => l.map((x) => x.id);
  const next = mode !== "old";
  const extra = next ? { marks: [], right_hand: "none", left_hand: "none" } : {};
  const state = {
    version: next ? "0.11.0" : "0.10.0", pipe_active: true,
    camera: { active: true }, time: { paused: false },
    player: { valid: true, model: "lucia", pose: "none", face: "none", ...extra },
    cast: mode === "connected" ? [{ index: 0, model: "jason", pose: "arms_crossed", face: "smirk", ...extra }, { index: 1, model: "dj", pose: "none", face: "none", ...extra }] : [],
  };
  const abilities = {
    poses: ids(poses.poses.filter((p) => next || !p.later)), faces: ids(faces.faces), ped_models: ids(people.people), marks: next ? ids(faces.marks) : null,
    hand_items: next ? ["none", ...ids(hands.hand_items)] : null, add_ped_model: next,
  };
  let link = mode === "offline" ? "offline" : mode === "busy" ? "busy" : "connected";
  const seen = () => ({ link, state: link === "offline" ? null : structuredClone(state), abilities: link === "offline" ? { poses: [], faces: [], ped_models: [], marks: null, hand_items: null, add_ped_model: false } : abilities });
  const heard = {}, tell = () => heard.link?.(seen());
  const history = [];
  const fail = (code, detail = "") => { throw { code, detail }; };
  const online = () => { if (link !== "connected") fail(link); history.push(structuredClone(state)); };
  const actor = (n) => (n < 0 ? state.player : state.cast[n]);
  const wait = (ms) => new Promise((r) => setTimeout(r, ms));
  let mine = JSON.parse(sessionStorage.mine || "[]");
  const keep = () => { sessionStorage.mine = JSON.stringify(mine); };
  const doing = {
    boot: () => ({ version: "0.1.0", platform: "windows", folder: "C:\\Users\\you\\AppData\\Roaming\\ShutterSix Companion", tray: true, presets: structuredClone(mine), favourites: ["preset:rain", "person:dj", "pose:yoga"], settings: { language: "", always_on_top: false, close_to_tray: true, tray_told: false }, aside: null, seen: seen() }),
    apply: async ({ mix, actor: n }) => {
      online(); (window.mockSent ||= []).push(structuredClone({ mix, actor: n })); await wait(120);
      const who = actor(n), notes = [];
      Object.assign(who, Object.fromEntries(Object.entries(mix.act || {}).filter(([k]) => k !== "name" && k !== "look")));
      if (mix.cast) { if (n < 0) state.cast = mix.cast.people.map((p, index) => ({ index, model: p.model === "partner" ? "jason" : p.model, pose: p.pose, face: p.face, ...extra })); else notes.push({ code: "cast_kept", detail: "" }); }
      if (mix.act?.pose && poses.poses.find((p) => p.id === mix.act.pose)?.wall) notes.push({ code: "needs_wall", detail: "" });
      tell(); return { done: Object.keys(mix), notes };
    },
    undo: () => { if (link !== "connected") fail(link); const old = history.pop(); if (!old) fail("nothing_to_undo"); Object.assign(state, old); tell(); return { done: [], notes: window.mockNotes || [] }; },
    act: async ({ action }) => {
      online(); await wait(action.do === "capture" ? 500 : 60);
      if (action.do === "freecam") state.camera.active = action.on;
      if (action.do === "timestop") state.time.paused = action.on;
      if (action.do === "add_person") state.cast.push({ index: state.cast.length, model: action.model, pose: "none", face: "none", ...extra });
      if (action.do === "remove_person") state.cast.splice(action.actor, 1);
      if (action.do === "clear_cast") state.cast = [];
      tell(); return action.do === "capture" ? { files: ["C:\\Pictures\\ShutterSix\\0001.png"] } : {};
    },
    preview: async () => {
      if (link !== "connected") fail(link);
      const { picture } = await import("./art.js");
      const p = presets.find((x) => x.id === "street_neon").layers;
      return new Blob([picture({ shot: p.shot[0], act: p.act[0], light: p.light[0] }, 640, 360).replace("<svg", '<svg xmlns="http://www.w3.org/2000/svg" width="640" height="360"')], { type: "image/svg+xml" });
    },
    from_game: ({ name }) => { if (link !== "connected") fail(link); const p = structuredClone(presets[7]); return { ...p, id: "mine-" + Date.now(), name, layers: Object.fromEntries(Object.entries(p.layers).map(([k, v]) => [k, v.slice(0, 1)])) }; },
    save_preset: ({ preset }) => { const p = { ...preset, id: preset.id || "mine-" + Date.now() }; const at = mine.findIndex((x) => x.id === p.id); if (at < 0) mine.push(p); else mine[at] = p; keep(); return p; },
    delete_preset: ({ id }) => { const at = mine.findIndex((x) => x.id === id); if (at < 0) return null; const [p] = mine.splice(at, 1); keep(); return [at, p]; },
    put_back: ({ at, preset }) => { mine.splice(at, 0, preset); keep(); },
    favourite: () => {}, settings: () => {}, close_choice: () => {},
    import_presets: () => null, export_presets: () => "C:\\preset.s6preset.json",
  };
  /** For the tests: the game starts or stops. mockSent = what the page asked, mockNotes = what the next undo says. */
  window.mockLink = (now) => { link = now; tell(); };
  window.mockEvent = (name, payload) => heard[name]?.(payload);
  return { call: async (name, args = {}) => doing[name](args), on: (name, fn) => { heard[name] = fn; } };
}

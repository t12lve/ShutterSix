import { WORDS } from "./words.js";
import * as M from "./mix.js";
import { connect } from "./bridge.js";
import { loadArt, dressAs, picture, poseTile, faceTile, planTile, dayStrip } from "./art.js";

const $ = (id) => document.getElementById(id);
const PLAYER = -1;
const FOCALS = [12, 14, 16, 20, 24, 28, 35, 40, 50, 65, 85, 105, 135, 200];
const STOPS = [1.2, 1.4, 1.8, 2, 2.8, 4, 5.6, 8, 11, 16, null];
const WEATHERS = ["game", "sun", "clouds", "overcast", "mist", "fog", "drizzle", "rain", "thunder", "hurricane"];
const FORMATS = ["native", "4:5", "2:3", "1:1", "21:9", "4k", "6k", "8k"];
const SCREENS = ["presets", "people", "acting", "framing", "settings"];
/** The set for the drawings of a shot: the blue of its layer, a lamp in front. */
const PLAIN = { stage: [{ preset: "plain_wall", hue: 217, saturation: 0.5, brightness: 0.86 }], lamps: [{ role: "Key", azimuth_deg: 0, elevation_deg: 20, distance_m: 2, intensity: 6000 }] };
const START = {
  shot: { focal_mm: 50, distance_m: 2.5, azimuth_deg: -15, elevation_deg: 0, aim: "chest", aperture: 2.8 },
  light: { hour: 17.5, weather: "sun", stage: [], lamps: [], lut: "" },
};

let bridge, data, words;
const S = {
  screen: "presets", query: "", filter: "all", part: { acting: "ready", framing: "shot", people: "tried" }, group: "story", more: 60,
  mix: M.empty(), target: PLAYER, mine: [], fav: new Set(), settings: {}, boot: {}, seen: { link: "offline", state: null, abilities: {} },
  busy: "", image: "", undone: [], power: 0,
};

const t = (key, v = {}) => (words[key] ?? key).replace(/\{(\w+)\}/g, (_, k) => v[k] ?? "");
const esc = (s) => String(s ?? "").replace(/[&<>"']/g, (c) => `&#${c.charCodeAt(0)};`);
const lang = () => S.settings.language;
const say = (text) => (text == null ? "" : typeof text === "string" ? text : text[lang()] ?? text.en);
const num = (v, digits = 1) => Number(v).toLocaleString(lang(), { maximumFractionDigits: digits });
const online = () => S.seen.link === "connected" || S.seen.link === "busy";
const can = (key) => !!S.seen.abilities?.[key];
const tidyId = (id) => id.replace(/_/g, " ").replace(/^./, (c) => c.toUpperCase());

const ICON = {
  search: '<svg width="18" height="18" viewBox="0 0 18 18" aria-hidden="true"><path fill="none" stroke="currentColor" stroke-width="2.4" d="M12.2 12.2L17 17M7.5 2a5.5 5.5 0 1 1 0 11a5.5 5.5 0 0 1 0-11z"/></svg>',
  close: '<svg width="14" height="14" viewBox="0 0 14 14" aria-hidden="true"><path stroke="currentColor" stroke-width="2.4" d="M1 1l12 12M13 1L1 13"/></svg>',
  star: '<svg width="20" height="20" viewBox="0 0 20 20" aria-hidden="true"><path fill="none" stroke="currentColor" stroke-width="1.8" d="M10 2l2.5 5.3 5.7.7-4.2 4 1.1 5.8L10 15l-5.1 2.8L6 12 1.800 8l5.700-.7z"/></svg>',
  starred: '<svg width="20" height="20" viewBox="0 0 20 20" aria-hidden="true"><path fill="currentColor" d="M10 1l2.800 5.800 6.400.8-4.700 4.400 1.200 6.500L10 15.400l-5.700 3.100 1.200-6.500L.8 7.600l6.400-.8z"/></svg>',
  more: '<svg width="20" height="4" viewBox="0 0 20 4" aria-hidden="true"><path fill="currentColor" d="M0 0h4v4H0zM8 0h4v4H8zM16 0h4v4h-4z"/></svg>',
  open: '<svg width="20" height="22" viewBox="0 0 20 22" aria-hidden="true"><path fill="currentColor" d="M2 10h16v12H2z"/><path fill="none" stroke="currentColor" stroke-width="2.600" d="M5.500 10V6a4.500 4.500 0 0 1 8.700-1.500"/></svg>',
  shut: '<svg width="20" height="22" viewBox="0 0 20 22" aria-hidden="true"><path fill="currentColor" d="M2 10h16v12H2z"/><path fill="none" stroke="currentColor" stroke-width="2.600" d="M5.500 11V6.500a4.500 4.500 0 0 1 9 0V11"/></svg>',
};

// ---------------------------------------------------------------- names

const presetOf = (id) => S.all.get(id);
const personName = (id) => {
  if (!id) return "?";
  if (id === "partner") return S.seen.state?.player?.model === "lucia" ? "Jason" : "Lucia";
  const known = data.person.get(id);
  return known ? say(known) : data.models.get(id) ?? tidyId(id);
};
const itemName = (id) => say(data.items.find((a) => a.id === id)) || tidyId(id);
const poseName = (id) => say(data.pose.get(id)) || tidyId(id || "none");
const faceName = (id) => say(data.face.get(id)) || tidyId(id || "none");

function nameOf(layer, v) {
  if (v.name) return say(v.name);
  if (layer === "act") {
    if (v.pose && v.pose !== "none") return poseName(v.pose);
    return v.face && v.face !== "none" ? faceName(v.face) : poseName("none");
  }
  if (layer === "cast") return v.people.length === 1 ? personName(v.people[0].model) : t(v.people.length ? "people_n" : "nobody", { n: v.people.length });
  return t("mine_values");
}
const aroundWord = (a) => (Math.abs(a) < 20 ? t("in_front") : Math.abs(a) > 150 ? t("behind") : t(a > 0 ? "on_right" : "on_left"));
function detail(layer, v) {
  if (layer === "shot") return `${num(v.focal_mm, 0)} mm, ${v.aperture ? "f/" + num(v.aperture) : t("all_sharp")}, ${t("metres", { n: num(v.distance_m) })}`;
  if (layer === "cast") return v.people.length ? [...new Set(v.people.map((p) => personName(p.model)))].join(", ") : t("nobody");
  if (layer === "act") {
    const held = [v.right_hand, v.left_hand].filter((h) => h && h !== "none").map(itemName);
    const hands = held.length === 2 && held[0] === held[1] ? [t("two_of", { name: held[0] })] : held;
    const pose = v.pose && poseName(v.pose), same = pose === nameOf("act", v);
    return [!same && pose, v.face && (same || v.face !== "none") && faceName(v.face), ...hands, ...(v.marks || []).map((m) => say(data.faces.marks.find((x) => x.id === m)))].filter(Boolean).join(", ");
  }
  const n = v.lamps?.length;
  const hour = v.hour == null ? "" : clock(v.hour);
  return [v.stage?.length ? "" : hour, v.weather && v.weather !== "game" && !v.stage?.length ? t("w_" + v.weather) : "", n == null ? "" : n > 1 ? t("lamps_n", { n }) : t(n ? "lamp_1" : "no_lamps")].filter(Boolean).join(", ");
}
const clock = (h) => { const m = Math.round((h % 24) * 60); const hh = Math.floor(m / 60), mm = String(m % 60).padStart(2, "0"); return lang() === "fr" ? `${hh} h ${mm}` : `${hh}:${mm}`; };

/** Marks, frozen poses, things in hands and models by name: only when the catalogue of the mod names them. */
const hasPose = (id) => !data.pose.get(id)?.later || S.seen.abilities.poses.includes(id);
function lacks(layer, v) {
  const people = layer === "cast" ? v.people : layer === "act" ? [v] : [];
  return people.some((p) => (p.marks?.length && !can("marks")) || !hasPose(p.pose) || ([p.right_hand, p.left_hand].some((h) => h && h !== "none") && !can("hand_items")) || (data.models.has(p.model) && !can("add_ped_model")));
}

/** A set of walls stays 3 m around the person: a real wall that is nearer shows in it. From above, a roof hides everything. */
const WALLS = ["black_box", "obsidian_box", "real_box", "colour_box", "studio_cove", "light_wall", "led_wall", "plain_wall", "cylinder", "tunnel", "dome"];
const place = ({ shot, light }) => [light?.stage?.some((p) => WALLS.includes(p.preset)) && t("needs_room"), shot?.elevation_deg > 60 && t("needs_sky")].filter(Boolean).join(" ");

// ---------------------------------------------------------------- pieces of page

const star = (key, name) => `<button class="tool star" data-do="fav" data-key="${esc(key)}" aria-pressed="${S.fav.has(key)}" aria-label="${esc(t(S.fav.has(key) ? "favourite_off" : "favourite_on", { name }))}">${S.fav.has(key) ? ICON.starred : ICON.star}</button>`;
const attrs = (d) => Object.entries(d).map(([k, v]) => ` data-${k}="${esc(v)}"`).join("");
function tile({ art = "", name, sub = "", on = false, off = false, key = "", cls = "", go }) {
  return `<div class="tile ${cls}${on ? " on" : ""}${off ? " off" : ""}"><button class="go" ${off ? "disabled" : ""}${attrs(go)}${key ? ` data-fav="${esc(key)}"` : ""} aria-pressed="${on}" aria-label="${esc(name + (sub ? ", " + sub : ""))}"></button>${art ? `<div class="art">${art}</div>` : ""}<div class="name"><span>${esc(name)}${sub ? `<span class="sub">${esc(sub)}</span>` : ""}</span></div>${key ? star(key, name) : ""}</div>`;
}
const tabs = (list, now, act, cls = "") => `<div class="tabs ${cls}" role="group">${list.map(([id, name]) => `<button data-do="${act}" data-id="${id}" aria-pressed="${id === now}">${esc(name)}</button>`).join("")}</div>`;
const empty = (title, help, more = "") => `<div class="empty"><h2>${esc(title)}</h2><p class="hint">${esc(help)}</p>${more}</div>`;
const nothing = () => empty(t("empty_search", { query: S.query }), t("empty_search_help"));
const first = (layers) => Object.fromEntries(Object.entries(layers).map(([k, v]) => [k, v[0]]));
const drawn = new Map();
/** Drawings do not change: keep them. */
const once = (key, draw) => { if (!drawn.has(key)) drawn.set(key, draw()); return drawn.get(key); };

function presetCard(p, own) {
  const name = say(p.name), parts = first(p.layers);
  const on = M.LAYERS.every((l) => S.mix.locked[l] || !p.layers[l]?.length || S.mix.picked[l]?.preset === p.id) && M.LAYERS.some((l) => S.mix.picked[l]?.preset === p.id);
  const newer = Object.entries(parts).some(([l, v]) => v && lacks(l, v));
  return `<article class="card${on ? " on" : ""}"><button class="go" data-do="preset" data-id="${esc(p.id)}" data-fav="preset:${esc(p.id)}" aria-label="${esc(name)}"></button>
<div class="art">${once("p" + p.id + JSON.stringify(own ? p.layers : ""), () => picture(parts))}</div>${newer ? `<span class="flag">${esc(t("needs_newer"))}</span>` : ""}
<div class="name">${esc(name)}</div>${star("preset:" + p.id, name)}<button class="tool more" data-do="menu" data-id="${esc(p.id)}" aria-haspopup="menu" aria-label="${esc(t("more", { name }))}">${ICON.more}</button>
${p.note || place(parts) ? `<p class="note">${esc(say(p.note))}${place(parts) ? ` <b>${esc(place(parts))}</b>` : ""}</p>` : ""}</article>`;
}

// ---------------------------------------------------------------- screens

function presetsScreen() {
  const kinds = ["all", "favourites", "mine", "portrait", "studio", "outdoors", "group", "action"];
  let list = [...S.mine.map((p) => [p, true]), ...data.presets.map((p) => [p, false])];
  if (S.filter === "favourites") list = list.filter(([p]) => S.fav.has("preset:" + p.id));
  else if (S.filter === "mine") list = list.filter(([, own]) => own);
  else if (S.filter !== "all") list = list.filter(([p]) => p.tags?.includes(S.filter));
  const before = list.length;
  if (S.query) list = list.filter(([p]) => M.matches(S.query, say(p.name), say(p.note), ...(p.tags || []).map((x) => words[x] || x), ...M.LAYERS.flatMap((l) => (p.layers[l] || []).map((v) => say(v.name)))));
  const none = S.query && before ? nothing() : S.filter === "favourites" ? empty(t("empty_fav"), t("empty_fav_help")) : empty(t("empty_mine"), t("empty_mine_help"));
  return `<div class="tools">${tabs(kinds.map((k) => [k, t(k)]), S.filter, "filter")}<div class="end">${S.filter === "mine" ? `${S.mine.length ? `<button class="btn" data-do="export-all">${esc(t("export_all"))}</button>` : ""}<button class="btn" data-do="import">${esc(t("import"))}</button>` : ""}<button class="btn main" data-do="from-game">${esc(t("from_game"))}</button></div></div>
${list.length ? `<div class="grid">${list.map(([p, own]) => presetCard(p, own)).join("")}</div>` : none}`;
}

function sceneStrip() {
  const s = S.seen.state;
  if (!online() || !s) return `<p class="hint">${esc(t("offline_scene"))} <button class="btn" data-do="help">${esc(t("how"))}</button></p>`;
  const seat = (n, model, pose) => `<button class="seat" data-do="target" data-id="${n}" aria-pressed="${S.target === n}">${n < 0 ? "" : `<b>${n + 1}</b>`}<span>${esc(personName(model))}<small>${esc(n < 0 ? t("player") : pose === "none" || !pose ? "" : poseName(pose))}</small></span></button>`;
  const cast = s.cast || [];
  const who = S.target;
  const step = (id, r, a, turn) => `<button class="btn" data-do="move" data-r="${r}" data-a="${a}" data-turn="${turn}">${esc(t(id))}</button>`;
  return `<div class="scene">${seat(PLAYER, s.player?.model, s.player?.pose)}${cast.map((c, i) => seat(i, c.model, c.pose)).join("")}</div>
${cast.length ? "" : `<p class="hint">${esc(t("alone"))}</p>`}
<div class="move">${who >= 0 && cast[who] ? step("left", -0.25, 0, 0) + step("right", 0.25, 0, 0) + step("closer", 0, -0.25, 0) + step("further", 0, 0.25, 0) + step("turn_left", 0, 0, 20) + step("turn_right", 0, 0, -20) : ""}<button class="btn" data-do="face-camera">${esc(t("face_camera"))}</button>${who >= 0 && cast[who] ? `<button class="btn" data-do="remove">${esc(t("remove"))}</button>` : ""}${cast.length ? `<button class="btn" data-do="remove-all">${esc(t("remove_all"))}</button>` : ""}</div>`;
}

function peopleScreen() {
  const part = S.part.people;
  const parts = [["tried", t("tried")], ["favourites", t("favourites")], ["groups", t("ready_groups")], ["untried", t("untried")]];
  const full = (S.seen.state?.cast?.length || 0) >= 8;
  const person = (id, name) => {
    return tile({ cls: "cast", name, key: "person:" + id, off: full || (data.models.has(id) && !can("add_ped_model")), go: { do: "add", id } });
  };
  let body = "";
  if (part === "groups") {
    const all = data.presets.flatMap((p) => p.layers.cast.map((c, i) => ({ c, i, p }))).filter(({ c }) => c.people.length && (!S.query || M.matches(S.query, say(c.name), ...c.people.map((x) => personName(x.model)))));
    body = all.length ? `<p class="hint">${esc(t("plan_help"))}</p><div class="grid plan">${all.map(({ c, i, p }) => tile({ cls: "cast plan", art: once(`plan${p.id}${i}`, () => planTile(c.people)), name: say(c.name), sub: c.people.map((x) => personName(x.model)).join(", "), on: isPicked("cast", p.id, i), go: { do: "variant", layer: "cast", id: p.id, index: i } })).join("")}</div>` : nothing();
  } else if (part === "untried") {
    const groups = ["story", "street", "nightlife", "beach_sport", "business", "jobs", "police_rescue", "ambient", "animals", "other"];
    let list = data.characters.filter((c) => (S.query ? M.matches(S.query, c[1], c[2], c[0]) : c[3] === S.group));
    const total = list.length;
    list = list.slice(0, S.more);
    body = `<p class="hint">${esc(t("untried_help", { n: num(data.characters.length) }))}${can("add_ped_model") ? "" : " " + esc(t("untried_locked"))}${S.group === "story" && !S.query ? " " + esc(t("untried_story")) : ""}</p>
<div class="group">${tabs(groups.map((g) => [g, t("u_" + g)]), S.query ? "" : S.group, "group", "cast")}</div>
<section>${list.length ? `<div class="grid rows">${list.map((c) => person(c[0], (lang() === "fr" && c[2]) || c[1])).join("")}</div>${total > list.length ? `<p class="empty"><button class="btn" data-do="more">${esc(t("show_more", { n: total - list.length }))}</button></p>` : ""}` : nothing()}</section>`;
  } else {
    const fits = (p) => (part !== "favourites" || S.fav.has("person:" + p.id)) && (!S.query || M.matches(S.query, p.fr, p.en));
    const groups = ["lead", "city", "street", "night", "sport", "work"].map((g) => [g, data.people.filter((p) => p.group === g && fits(p))]).filter(([, l]) => l.length);
    const others = part === "favourites" ? data.characters.filter((c) => S.fav.has("person:" + c[0]) && (!S.query || M.matches(S.query, c[1], c[2]))) : [];
    body = groups.map(([g, l]) => `<section><header><h2>${esc(t("g_" + g))}</h2></header><div class="grid rows">${l.map((p) => person(p.id, say(p))).join("")}</div></section>`).join("")
      + (others.length ? `<section><header><h2>${esc(t("untried"))}</h2></header><div class="grid rows">${others.map((c) => person(c[0], (lang() === "fr" && c[2]) || c[1])).join("")}</div></section>` : "");
    if (!body) body = S.query ? nothing() : empty(t("empty_fav"), t("empty_fav_help"));
  }
  return `<section class="cast" id="scene"><header><h2>${esc(t("in_scene"))}</h2></header><div id="strip">${sceneStrip()}</div></section>
<section><div class="tools">${tabs(parts, part, "part", "cast")}</div>${full ? `<p class="hint">${esc(t("scene_full"))}</p>` : ""}${body}</section>`;
}

function actingScreen() {
  const parts = [["ready", t("ready")], ["poses", t("poses")], ["faces", t("faces")]];
  if (can("marks")) parts.push(["marks", t("marks")]);
  if (can("hand_items")) parts.push(["hands", t("hands")]);
  if (!parts.some(([id]) => id === S.part.acting)) S.part.acting = "ready";
  const part = S.part.acting, now = current();
  const found = (...x) => !S.query || M.matches(S.query, ...x);
  let body = "";
  if (part === "ready") {
    const all = data.presets.flatMap((p) => p.layers.act.map((a, i) => ({ a, i, p }))).filter(({ a, p }) => found(say(a.name), poseName(a.pose), faceName(a.face), say(p.name)));
    body = all.length ? `<div class="grid small">${all.map(({ a, i, p }) => tile({ cls: "act", art: once(`act${p.id}${i}`, () => (a.pose === "none" ? faceTile(a.face, a.marks || [], 160, 150) : poseTile(a, 160, 150))), name: say(a.name), sub: a.face === "none" || faceName(a.face) === say(a.name) ? "" : faceName(a.face), on: isPicked("act", p.id, i), off: lacks("act", a), go: { do: "variant", layer: "act", id: p.id, index: i } })).join("")}</div>` : nothing();
  } else if (part === "poses") {
    const groups = ["stand", "emote", "frozen", "ground", "wall"].map((g) => [g, data.poses.poses.filter((p) => p.group === g && hasPose(p.id) && found(p.fr, p.en))]).filter(([, l]) => l.length);
    body = groups.map(([g, l]) => `<section><header><h2>${esc(t("p_" + g))}</h2>${g === "wall" ? `<p class="hint">${esc(t("wall_help"))}</p>` : ""}</header><div class="grid small">${l.map((p) => tile({ cls: "act", art: once("pose" + p.id + now.right_hand + now.left_hand, () => poseTile({ pose: p.id, right_hand: now.right_hand, left_hand: now.left_hand }, 160, 150)), name: say(p), key: "pose:" + p.id, on: now.pose === p.id, go: { do: "set-act", key: "pose", id: p.id } })).join("")}</div></section>`).join("") || nothing();
  } else if (part === "faces") {
    const l = data.faces.faces.filter((f) => found(f.fr, f.en));
    body = l.length ? `<div class="grid small">${l.map((f) => tile({ cls: "act", art: once("face" + f.id, () => faceTile(f.id, [], 160, 150)), name: say(f), key: "face:" + f.id, on: now.face === f.id, go: { do: "set-act", key: "face", id: f.id } })).join("")}</div>` : nothing();
  } else if (part === "marks") {
    const has = now.marks || [];
    body = `<p class="hint">${esc(t("marks_help"))}</p><div class="grid small">${tile({ cls: "act", art: once("clean", () => faceTile("none", [], 160, 150)), name: t("clean"), on: !has.length, go: { do: "mark", id: "" } })}${data.faces.marks.filter((m) => found(m.fr, m.en) && S.seen.abilities.marks.includes(m.id)).map((m) => tile({ cls: "act", art: once("mark" + m.id, () => faceTile("none", [m.id], 160, 150)), name: say(m), on: has.includes(m.id), go: { do: "mark", id: m.id } })).join("")}</div>`;
  } else {
    const l = ["none", ...S.seen.abilities.hand_items.filter((a) => a !== "none")];
    body = `<p class="hint">${esc(t("hands_help"))}</p>` + ["right_hand", "left_hand"].map((h) => `<section><header><h2>${esc(t(h))}</h2></header><div class="grid rows">${l.map((a) => tile({ cls: "act", name: a === "none" ? t("nothing") : itemName(a), on: (now[h] || "none") === a, go: { do: "set-act", key: h, id: a } })).join("")}</div></section>`).join("");
  }
  const look = S.mix.picked.act?.value.look;
  return `<div class="tools">${tabs(parts, part, "part", "act")}<div class="end"><button class="btn act" data-do="look" aria-pressed="${!!look}">${esc(t("look"))}</button></div></div>${body}`;
}

/** What the target does now: the game says it, or the mix when there is no game. */
function current() {
  const s = S.seen.state, who = s && (S.target < 0 ? s.player : s.cast?.[S.target]);
  return (online() && who) || S.mix.picked.act?.value || {};
}
const isPicked = (layer, id, index) => S.mix.picked[layer]?.preset === id && S.mix.picked[layer].index === index;
const value = (layer) => S.mix.picked[layer]?.value || START[layer];

const nearest = (list, v) => (v == null ? list.length - 1 : list.reduce((best, x, i) => (x != null && Math.abs(Math.log(x / v)) < Math.abs(Math.log((list[best] ?? 1e9) / v)) ? i : best), 0));
function dial(key, name, min, max, step, now, shown) {
  return `<label class="dial"><span>${esc(name)}</span><output id="o-${key}">${esc(shown)}</output><input type="range" data-dial="${key}" min="${min}" max="${max}" step="${step}" value="${now}"></label>`;
}
const DIALS = {
  focal: { layer: "shot", read: (i) => ({ focal_mm: FOCALS[i] }), text: (i) => `${FOCALS[i]} mm` },
  aperture: { layer: "shot", read: (i) => ({ aperture: STOPS[i] ?? undefined }), text: (i) => (STOPS[i] ? "f/" + num(STOPS[i]) : t("all_sharp")) },
  distance: { layer: "shot", read: (v) => ({ distance_m: Math.round(0.5 * 24 ** v * 20) / 20 }), text: (v) => t("metres", { n: num(Math.round(0.5 * 24 ** v * 20) / 20, 2) }) },
  azimuth: { layer: "shot", read: (v) => ({ azimuth_deg: v }), text: (v) => `${v}°, ${aroundWord(v)}` },
  elevation: { layer: "shot", read: (v) => ({ elevation_deg: v }), text: (v) => (v ? t(v > 0 ? "from_above" : "from_below", { n: Math.abs(v) }) : t("at_eye")) },
  roll: { layer: "shot", read: (v) => ({ roll_deg: v }), text: (v) => (v ? `${v}°` : t("straight")) },
  hour: { layer: "light", read: (v) => ({ hour: v }), text: clock },
  wetness: { layer: "light", read: (v) => ({ wetness: v, puddles: Math.max(0, Math.round((v - 0.1) * 100) / 100) }), text: (v) => Math.round(v * 100) + " %" },
  power: { layer: "light", read: (v) => { S.power = v; const base = S.lampsBase || []; return { lamps: base.map((l) => ({ ...l, intensity: Math.min(50000, Math.round(l.intensity * 2 ** v)) })) }; }, text: (v) => t("stops", { n: (v > 0 ? "+" : "") + num(v) }) },
  strength: { layer: "light", read: (v) => ({ lut_strength: v }), text: (v) => Math.round(v * 100) + " %" },
  grain: { layer: "light", read: (v) => ({ grain: v }), text: (v) => Math.round(v * 400) + " %" },
  vignette: { layer: "light", read: (v) => ({ vignette: v }), text: (v) => Math.round(v * 100) + " %" },
};

const deskArt = () => picture({ shot: value("shot"), act: S.mix.picked.act?.value, cast: S.mix.picked.cast?.value, light: S.part.framing === "light" || S.mix.picked.light ? value("light") : PLAIN }, 640, 360);

function framingScreen() {
  const part = S.part.framing, shot = value("shot"), light = value("light");
  const found = (v, p) => !S.query || M.matches(S.query, say(v.name), say(p.name), v.weather && t("w_" + v.weather));
  const ready = data.presets.flatMap((p) => p.layers[part].map((v, i) => ({ v, i, p }))).filter(({ v, p }) => found(v, p));
  const fig = { act: { face: "none", look: true } };
    const bust = { focal_mm: 85, distance_m: 2.5, azimuth_deg: -12, elevation_deg: 0, aim: "eyes", thirds_y: 0.06 };
  const library = ready.length ? `<div class="grid mid">${ready.map(({ v, i, p }) => tile({ cls: part, art: once(`${part}${p.id}${i}`, () => picture(part === "shot" ? { act: { pose: p.layers.act[0].pose, face: "none" }, shot: v, light: PLAIN } : { ...fig, shot: bust, light: v })), name: say(v.name), sub: part === "shot" ? detail("shot", v) : say(p.name), on: isPicked(part, p.id, i), go: { do: "variant", layer: part, id: p.id, index: i } })).join("")}</div>` : nothing();
  let desk, under = "";
  if (part === "shot") {
    const x = shot.thirds_x || 0;
    desk = `<div class="dials">${dial("focal", t("focal"), 0, FOCALS.length - 1, 1, nearest(FOCALS, shot.focal_mm), `${num(shot.focal_mm, 0)} mm`)}
${dial("aperture", t("aperture"), 0, STOPS.length - 1, 1, nearest(STOPS, shot.aperture), shot.aperture ? "f/" + num(shot.aperture) : t("all_sharp"))}
${dial("distance", t("distance"), 0, 1, 0.005, (Math.log(shot.distance_m / 0.5) / Math.log(24)).toFixed(3), t("metres", { n: num(shot.distance_m, 2) }))}
${dial("azimuth", t("azimuth"), -180, 180, 1, shot.azimuth_deg, DIALS.azimuth.text(Math.round(shot.azimuth_deg)))}
${dial("elevation", t("elevation"), -60, 80, 1, shot.elevation_deg || 0, DIALS.elevation.text(Math.round(shot.elevation_deg || 0)))}
${dial("roll", t("roll"), -45, 45, 1, shot.roll_deg || 0, DIALS.roll.text(Math.round(shot.roll_deg || 0)))}
</div>`;
    under = `<div class="group"><span>${esc(t("place"))}</span>${tabs([["-0.33", t("third_left")], ["0", t("centre")], ["0.33", t("third_right")]], x < -0.12 ? "-0.33" : x > 0.12 ? "0.33" : "0", "third", "shot")}</div>`;
    desk = desk.replace(/<\/div>$/, `<div class="group" title="${esc(t("format_help"))}"><span>${esc(t("format"))}</span>${tabs(FORMATS.map((f) => [f, f === "native" ? t("native") : f.toUpperCase()]), "", "format", "shot formats")}</div></div>`);
  } else {
    const lamps = light.lamps?.length;
    desk = `<div class="dials"><label class="dial"><span>${esc(t("hour"))}</span><output id="o-hour">${esc(light.hour == null ? "" : clock(light.hour))}</output><span class="day">${once("day", dayStrip)}</span><input type="range" data-dial="hour" min="0" max="23.75" step="0.25" value="${light.hour ?? 13}"></label>
${dial("wetness", t("wetness"), 0, 1, 0.05, Math.max(0, light.wetness ?? 0), Math.round(Math.max(0, light.wetness ?? 0) * 100) + " %")}
${lamps ? dial("power", t("lamps_power"), -3, 3, 0.5, S.power, DIALS.power.text(S.power)) : ""}
<div class="group"><span>${esc(t("weather"))}</span>${tabs(WEATHERS.map((w) => [w, t("w_" + w)]), light.weather || "game", "weather", "light even")}</div></div>`;
  }
  const looks = [{ id: "", label: t("no_lut_name"), swatch: ["#17181c", "#c08d6d", "#ffffff"] }, ...data.luts.luts].filter((l) => !S.query || M.matches(S.query, l.label));
  const swatch = (l) => `<svg viewBox="0 0 6 1" preserveAspectRatio="none" width="100%" height="100%" aria-hidden="true">${l.swatch.map((c, i) => `<path fill="${c}" d="M${i * 2} 0h2v1h-2z"/>`).join("")}</svg>`;
  const lower = (light.lut || "").toLowerCase();
  const extra = part === "shot"
    ? ""
    : `<section><header><h2>${esc(t("look_lut"))}</h2></header><div class="dials three">${dial("strength", t("strength"), 0, 1, 0.05, light.lut_strength ?? 1, Math.round((light.lut_strength ?? 1) * 100) + " %")}${dial("grain", t("grain"), 0, 0.25, 0.005, light.grain ?? 0, Math.round((light.grain ?? 0) * 400) + " %")}${dial("vignette", t("vignette"), 0, 1, 0.02, light.vignette ?? 0, Math.round((light.vignette ?? 0) * 100) + " %")}</div><div class="grid luts">${looks.map((l) => tile({ cls: "light", art: swatch(l), name: l.label, on: lower === l.id.toLowerCase(), go: { do: "lut", id: l.id } })).join("")}</div></section>`;
  return `<div class="tools">${tabs([["shot", t("shot")], ["light", t("light")]], part, "part", part)}</div>
<div class="desk ${part}"><div><div class="art" id="desk">${deskArt()}</div>${under}</div>${desk}</div>
<section><header><h2>${esc(t(part === "shot" ? "ready_shots" : "ready_lights"))}</h2></header>${library}</section>${extra}`;
}

function settingsScreen() {
  const check = (key, name) => `<button class="check" role="switch" data-do="setting" data-id="${key}" aria-checked="${!!S.settings[key]}"><i></i>${esc(name)}</button>`;
  const mod = S.seen.state?.version;
  const keys = [["1 2 3 4 5", "k_screens"], [`/  ${t("key_ctrl")} K`, "k_search"], [t("key_arrows"), "k_arrows"], [t("key_enter"), "k_apply"], ["F", "k_fav"], [t("key_menu"), "k_menu"], ["S", "k_shuffle"], [`${t("key_ctrl")} S`, "k_save"], [`${t("key_ctrl")} Z`, "k_undo"]];
  return `<div class="sheet">
<h2>${esc(t("s_language"))}</h2><div>${tabs([["fr", "Français"], ["en", "English"]], lang(), "language")}</div>
<h2>${esc(t("s_window"))}</h2><div>${check("always_on_top", t("s_top"))}${S.boot.tray ? check("close_to_tray", t("s_tray")) : ""}</div>
<h2>${esc(t("s_connect"))}</h2><div><p>${esc(t("link_" + S.seen.link))}</p>${online() ? "" : helpList()}</div>
<h2>${esc(t("s_keys"))}</h2><div><div class="keys">${keys.map(([k, w]) => `<kbd>${esc(k)}</kbd><span>${esc(t(w))}</span>`).join("")}</div></div>
<h2>${esc(t("s_files"))}</h2><div><p>${esc(t("s_folder"))}</p><p class="path hint">${esc(S.boot.folder)}</p></div>
<h2>${esc(t("s_about"))}</h2><div><p>${esc(mod ? t("s_version", { app: S.boot.version, mod }) : t("s_no_mod", { app: S.boot.version }))}</p><p class="hint">${esc(t("s_credit"))}</p></div></div>`;
}
const helpList = () => (S.boot.platform === "windows" ? `<ol><li>${esc(t("help_1"))}</li><li>${esc(t("help_2"))}</li><li>${esc(t("help_3"))}</li></ol><p class="hint">${esc(t("help_ini"))}</p>` : `<p>${esc(t("help_other"))}</p>`);

// ---------------------------------------------------------------- draw

const BODY = { presets: presetsScreen, people: peopleScreen, acting: actingScreen, framing: framingScreen, settings: settingsScreen };

/** Same place, same focus after a new drawing of an area. */
function fill(el, html) {
  const act = document.activeElement, inside = el.contains(act);
  const sign = inside && act.dataset ? JSON.stringify(act.dataset) : "";
  const top = el.scrollTop;
  el.innerHTML = html;
  el.scrollTop = top;
  if (sign) [...el.querySelectorAll("button, input, select")].find((b) => JSON.stringify(b.dataset) === sign)?.focus({ preventScroll: true });
}

function drawTop() {
  fill($("top"), `<div class="mark">SHUTTERSIX</div><nav>${SCREENS.map((s) => `<button data-do="screen" data-id="${s}"${s === S.screen ? ' aria-current="page"' : ""}>${esc(t(s))}</button>`).join("")}</nav>
<label class="find">${ICON.search}<input id="q" type="search" data-id="q" value="${esc(S.query)}" placeholder="${esc(t("search"))}" aria-label="${esc(t("search"))}" autocomplete="off" spellcheck="false" ${S.screen === "settings" ? "disabled" : ""}>${S.query ? `<button data-do="clear" aria-label="${esc(t("search_clear"))}">${ICON.close}</button>` : ""}</label>`);
}
function drawMain() {
  fill($("main"), BODY[S.screen]());
  rove();
}
function drawMix() {
  $("mix").setAttribute("aria-label", t("mix"));
  fill($("mix"), M.LAYERS.map((l) => {
    const c = S.mix.picked[l], kept = !!S.mix.locked[l], from = c?.preset && presetOf(c.preset);
    const list = from ? M.variantsOf(from, l) : [];
    return `<div class="layer ${l}${kept ? " kept" : c ? "" : " bare"}"><div class="text"><small>${esc(t(l))}${kept ? ", " + esc(t("locked").toLowerCase()) : ""}</small><strong>${esc(c ? nameOf(l, c.value) : t("unchanged"))}</strong>${c ? `<small class="more">${esc([detail(l, c.value), place({ [l]: c.value })].filter(Boolean).join(". "))}</small>` : ""}${from && list.length ? `<small class="where">${esc(t("from", { name: say(from.name) }))}</small>` : ""}</div>
<button class="lock" data-do="lock" data-layer="${l}" aria-pressed="${kept}" aria-label="${esc(t("lock_label", { layer: t(l) }))}" title="${esc(t(kept ? "locked" : "lock"))}">${kept ? ICON.shut : ICON.open}</button>
${list.length > 1 ? `<div class="vars">${list.map((v, i) => `<button data-do="variant" data-layer="${l}" data-id="${esc(from.id)}" data-index="${i}" aria-pressed="${c.index === i}" title="${esc(nameOf(l, v))}" aria-label="${esc(t("variant", { letter: "ABCDEF"[i], name: nameOf(l, v) }))}"><b>${"ABCDEF"[i]}</b><span>${esc(nameOf(l, v))}</span></button>`).join("")}</div>` : ""}</div>`;
  }).join("") + `<div class="mixdo"><button data-do="shuffle" title="${esc(t("shuffle_help"))}">${esc(t("shuffle"))}</button><button data-do="save">${esc(t("save"))}</button></div>`);
}
let barHtml = "";
function drawBar() {
  const s = S.seen.state, on = online(), link = S.seen.link;
  const options = [[PLAYER, on && s?.player?.model ? personName(s.player.model) : "Lucia / Jason"], ...(s?.cast || []).map((c, i) => [i, t("target_n", { n: i + 1, name: personName(c.model) })])];
  const toggle = (id, name, now) => `<button class="switch" data-do="${id}" aria-pressed="${!!now}" ${on ? "" : "disabled"}><i></i>${esc(name)}</button>`;
  const html = `<button class="state ${link}" data-do="help"><i></i>${esc(t("link_" + link))}</button>
<label>${esc(t("target"))} <select id="target" data-id="target" ${on ? "" : "disabled"}>${options.map(([n, name]) => `<option value="${n}"${n === S.target ? " selected" : ""}>${esc(name)}</option>`).join("")}</select></label><div class="space"></div>
<button data-do="undo" ${on || S.undone.length ? "" : "disabled"}>${esc(t("undo"))}</button>${toggle("freecam", t("freecam"), s?.camera?.active)}${toggle("timestop", t("timestop"), s?.time?.paused)}
<button class="shot-view" data-do="preview" ${on || S.image ? "" : "disabled"} aria-label="${esc(t("preview"))}">${S.image ? `<img src="${esc(S.image)}" alt="">` : esc(t("preview_get"))}</button>
<button class="take" data-do="capture" ${on && s?.pipe_active !== false && S.busy !== "capture" ? "" : "disabled"}>${esc(t(S.busy === "capture" ? "capturing" : "capture"))}</button>`;
  if (html === barHtml || document.activeElement?.id === "target") return;
  barHtml = html;
  fill($("bar"), html);
}
function draw() { document.documentElement.lang = lang(); drawTop(); drawMain(); drawMix(); drawBar(); }

/** One stop per grid for the Tab key; the arrows do the rest. */
function rove() {
  for (const grid of document.querySelectorAll("#main .grid")) {
    const stops = [...grid.querySelectorAll("button")];
    if (!stops.length) continue;
    const now = grid.querySelector(".on > .go:not(:disabled)") || grid.querySelector(".go:not(:disabled)");
    const holder = grid.contains(document.activeElement) ? document.activeElement.closest(".card, .tile") : now?.parentElement;
    for (const b of stops) b.tabIndex = b.parentElement === holder ? 0 : -1;
  }
}

let toastTimer;
/** `quiet`: the page already shows it. Only a screen reader needs the words. */
function toast(text, { bad = false, action = null, label = "", quiet = false } = {}) {
  const el = $("toast");
  if (!text) { el.hidden = true; return; }
  el.className = quiet ? "quiet" : bad ? "bad" : "";
  el.setAttribute("role", bad ? "alert" : "status");
  el.innerHTML = `<p>${esc(text)}</p>${action ? `<button>${esc(label)}</button>` : ""}`;
  if (action) el.querySelector("button").onclick = () => { el.hidden = true; action(); };
  el.hidden = false;
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => { if (el.matches(":hover, :focus-within")) return toast(text, { bad, action, label }); el.hidden = true; }, action || bad ? 9000 : 3500);
}
const reason = (e) => { const code = e?.code || "other", d = e?.code ? e.detail : String(e?.message || e); return words["e_" + code] ? t("e_" + code, { detail: d }) : t("e_other", { detail: d || code }); };
function failed(e) {
  if (!e?.code) console.error(e);
  toast(reason(e), { bad: true, ...(e?.code === "offline" ? { action: help, label: t("how") } : {}) });
}

// ---------------------------------------------------------------- what the buttons do

const said = (report) => report.notes.map((n) => t("n_" + n.code, { detail: /^(no_models|person_refused)$/.test(n.code) ? personName(n.detail) : n.detail }));
/** The lamps of the mix are the new zero of the power slider. */
const rebase = () => { S.power = 0; S.lampsBase = S.mix.picked.light?.value.lamps; };

let running = false;
const waiting = [];
/** Sends layers to the game. During a send the requests for the same person become one: quick clicks do not queue up. */
async function send(part, done, was, loud = false, actor = S.target) {
  if (!online()) {
    S.undone.push(was); S.unsent = true; drawBar();
    return toast(t("kept_offline"), { action: help, label: t("how") });
  }
  if (running) {
    const last = waiting.at(-1);
    if (last?.[4] === actor) waiting.splice(-1, 1, [M.join(last[0], part), done || last[1], last[2], loud || last[3], actor]);
    else waiting.push([part, done, was, loud, actor]);
    return;
  }
  running = true;
  try {
    const report = await bridge.call("apply", { mix: part, actor });
    S.undone.push(was);
    if (S.undone.length > 20) S.undone.shift();
    const notes = said(report);
    toast([done, ...notes].filter(Boolean).join(" "), { bad: notes.length > 0, quiet: !notes.length && !loud });
    look();
  } catch (e) {
    if (e?.code !== "offline" && e?.code !== "busy") S.undone.push(was); // a part may be done: undo must put it back
    failed(e);
  }
  running = false;
  if (waiting.length) send(...waiting.shift());
}
function use(next, layers, done, quiet = false) {
  const was = S.mix;
  S.mix = next;
  if (layers.includes("light")) rebase();
  drawMain(); drawMix();
  // The card of a preset says what place it needs. A variant or a shuffle has no card.
  const need = quiet ? "" : place(Object.fromEntries(layers.map((l) => [l, next.picked[l]?.value])));
  send(M.resolve(next, layers), [done, need].filter(Boolean).join(" "), was, !!need);
}

/** The picture of the game, small, in the bar. Silent when it does not come. */
let lookTimer;
function look() {
  clearTimeout(lookTimer);
  if (S.seen.state?.pipe_active === false) return;
  lookTimer = setTimeout(() => preview().catch(() => {}), 900);
}
async function preview() {
  const bytes = await bridge.call("preview", {});
  const blob = bytes instanceof Blob ? bytes : new Blob([bytes], { type: "image/jpeg" });
  if (S.image) URL.revokeObjectURL(S.image);
  S.image = URL.createObjectURL(blob);
  drawBar();
}

async function direct(action, done) {
  try {
    const answer = await bridge.call("act", { action });
    if (/person|cast/.test(action.do)) S.undone.push(S.mix); // the program can undo these too: same count on both sides
    if (done) toast(done);
    return answer ?? {};
  } catch (e) { failed(e); return null; }
}

function setAct(part) {
  const next = M.change(S.mix, "act", part);
  const was = S.mix;
  S.mix = next;
  drawMain(); drawMix();
  send({ act: part }, "", was);
}
function setLight(part) {
  const was = S.mix;
  S.mix = M.change({ ...S.mix, picked: { ...S.mix.picked, light: S.mix.picked.light || { value: {} } } }, "light", part);
  drawMain(); drawMix();
  send({ light: part }, "", was);
}

function ask(title, name, ok, preset) {
  const d = $("dialog");
  d.className = "";
  d.innerHTML = `<form method="dialog"><h2>${esc(title)}</h2><input type="text" id="name" maxlength="60" value="${esc(name)}" aria-label="${esc(title)}" autocomplete="off"><p class="hint">${esc(t("name_hint"))}</p><div class="foot"><button class="btn" value="">${esc(t("cancel"))}</button><button class="btn main" value="ok">${esc(ok)}</button></div></form>`;
  const input = d.querySelector("input");
  d.querySelector("form").onkeydown = (e) => { if (e.key === "Enter" && e.target === input) { e.preventDefault(); d.close("ok"); } };
  d.returnValue = "";
  d.showModal();
  input.select();
  return new Promise((done) => { d.onclose = () => done(d.returnValue === "ok" && input.value.trim() ? input.value.trim() : null); });
}
function help() {
  const d = $("dialog");
  d.className = "";
  d.innerHTML = `<h2>${esc(t("help_title"))}</h2>${helpList()}<form method="dialog" class="foot"><button class="btn main">${esc(t("cancel"))}</button></form>`;
  d.onclose = null;
  d.showModal();
}
function closeAsked() {
  const d = $("dialog");
  if (d.open) d.close();
  d.className = "";
  d.innerHTML = `<h2>${esc(t("close_title"))}</h2><p>${esc(t("close_text"))}</p><form method="dialog" class="foot"><button class="btn" value="quit">${esc(t("close_quit"))}</button><button class="btn main" value="tray">${esc(t("close_tray"))}</button></form>`;
  d.returnValue = "";
  d.onclose = () => { if (d.returnValue) { S.settings.tray_told = true; S.settings.close_to_tray = d.returnValue === "tray"; bridge.call("close_choice", { tray: d.returnValue === "tray" }).catch(failed); if (S.screen === "settings") drawMain(); } };
  d.showModal();
}

async function keep(preset, message) {
  try {
    const kept = await bridge.call("save_preset", { preset });
    const at = S.mine.findIndex((p) => p.id === kept.id);
    if (at < 0) S.mine.push(kept); else S.mine[at] = kept;
    S.all.set(kept.id, kept);
    toast(t(message, { name: say(kept.name) }));
    draw();
  } catch (e) { failed(e); }
}

function menu(button) {
  const id = button.dataset.id, own = S.mine.some((p) => p.id === id);
  const el = $("menu"), items = own ? ["m_rename", "m_copy", "m_export", "m_delete"] : ["m_copy", "m_export"];
  el.innerHTML = items.map((i) => `<button role="menuitem" data-do="${i}" data-id="${esc(id)}">${esc(t(i))}</button>`).join("");
  el.hidden = false;
  const r = button.getBoundingClientRect();
  el.style.left = Math.max(8, Math.min(r.right - el.offsetWidth, innerWidth - el.offsetWidth - 8)) + "px";
  el.style.top = (r.bottom + el.offsetHeight > innerHeight - 8 ? r.top - el.offsetHeight : r.bottom) + "px";
  el.querySelector("button").focus();
  menu.from = button;
}
const closeMenu = (back) => { if ($("menu").hidden) return; $("menu").hidden = true; if (back && menu.from?.isConnected) menu.from.focus(); };

async function favourite(key) {
  if (!key) return;
  const on = !S.fav.has(key);
  if (on) S.fav.add(key); else S.fav.delete(key);
  drawMain();
  try { await bridge.call("favourite", { key, on }); } catch (e) { if (on) S.fav.delete(key); else S.fav.add(key); drawMain(); failed(e); }
}
/** Takes the sentences and the names of the people in the language of the settings. */
function speak() {
  words = WORDS[lang()];
  data.models = new Map(data.characters.flatMap((c) => [c[0], ...c[5]].map((m) => [m, (lang() === "fr" && c[2]) || c[1]])));
}
async function setting(change) {
  const was = { ...S.settings };
  Object.assign(S.settings, change);
  try { await bridge.call("settings", { settings: S.settings }); } catch (e) { S.settings = was; failed(e); }
  speak();
  draw();
}
function go(screen) {
  if (screen !== S.screen) { S.screen = screen; S.query = ""; S.more = 60; }
  $("main").scrollTop = 0;
  draw();
}

const DO = {
  screen: (d) => go(d.id),
  clear: () => { S.query = ""; draw(); $("q").focus(); },
  filter: (d) => { S.filter = d.id; $("main").scrollTop = 0; drawMain(); },
  part: (d) => { S.part[S.screen] = d.id; S.more = 60; drawMain(); },
  group: (d) => { S.group = d.id; S.more = 60; if (S.query) { S.query = ""; drawTop(); } drawMain(); },
  more: () => { S.more += 120; drawMain(); },
  fav: (d) => favourite(d.key),
  menu: (d, b) => menu(b),
  help,
  preset: (d) => {
    const p = presetOf(d.id), { mix, changed } = M.choose(S.mix, p);
    if (!changed.length) return toast(t("all_locked"), { bad: true });
    use(mix, changed, t("applied_name", { name: say(p.name) }), true);
  },
  variant: (d) => { const v = M.variantsOf(presetOf(d.id), d.layer)[+d.index]; use(M.pick(S.mix, d.layer, v, d.id, +d.index), [d.layer], t("applied_name", { name: nameOf(d.layer, v) })); },
  lock: (d) => { S.mix = M.toggleLock(S.mix, d.layer); drawMix(); if (S.screen === "presets") drawMain(); },
  shuffle: () => {
    const wall = (v) => data.pose.get(v.pose)?.wall;
    const { mix, changed } = M.shuffle(S.mix, [...data.presets, ...S.mine], (l, v) => !lacks(l, v) && !(l === "act" && (wall(v) || v.marks?.length)));
    if (!changed.length) return toast(t("all_locked"), { bad: true });
    use(mix, changed, t("applied"));
  },
  save: async () => {
    if (!Object.keys(S.mix.picked).length) return S.seen.link === "connected" ? DO["from-game"]() : toast(t("empty_mine_help"));
    const from = [...new Set(M.LAYERS.map((l) => S.mix.picked[l]?.preset).filter(Boolean))].map((id) => say(presetOf(id)?.name)).slice(0, 2);
    const name = await ask(t("name_title"), from.join(" + ").slice(0, 60), t("ok"));
    if (name) keep(M.toPreset(S.mix, "", name), "saved");
  },
  "from-game": async () => {
    try {
      const preset = await bridge.call("from_game", { name: "..." });
      const name = await ask(t("name_title"), "", t("ok"));
      if (name) { S.filter = "mine"; keep({ ...preset, name }, "saved"); }
    } catch (e) { failed(e); }
  },
  import: async () => {
    try {
      const r = await bridge.call("import_presets", {});
      if (!r) return;
      S.mine = r.presets; catalogue();
      const bad = r.bad.map((b) => t("import_bad", { file: b.file, why: reason(b) }));
      const good = r.ids.length ? [t(r.ids.length > 1 ? "imported" : "imported_one", { n: r.ids.length })] : [];
      if (r.ids.length) S.filter = "mine";
      drawMain(); toast([...good, ...bad].join(" "), { bad: bad.length > 0 });
    } catch (e) { failed(e); }
  },
  "export-all": () => save(S.mine.map((p) => p.id), "ShutterSix"),
  m_export: (d) => save([d.id], say(presetOf(d.id).name)),
  m_copy: (d) => { const p = presetOf(d.id); keep({ ...structuredClone(p), id: "", name: t("copy_name", { name: say(p.name) }).slice(0, 60) }, "copied"); },
  m_rename: async (d) => { const p = presetOf(d.id), name = await ask(t("name_title"), say(p.name), t("rename_ok")); if (name) keep({ ...p, name }, "saved"); },
  m_delete: async (d) => {
    try {
      const gone = await bridge.call("delete_preset", { id: d.id });
      if (!gone) return;
      const [at, preset] = gone;
      S.mine.splice(at, 1); drawMain(); drawMix();
      toast(t("deleted", { name: say(preset.name) }), { label: t("put_back"), action: async () => { try { await bridge.call("put_back", { at, preset }); S.mine.splice(at, 0, preset); drawMain(); } catch (e) { failed(e); } } });
    } catch (e) { failed(e); }
  },
  target: (d) => { S.target = +d.id; drawMain(); drawBar(); },
  add: async (d) => { if (await direct({ do: "add_person", model: d.id }, t("added", { name: personName(d.id) }))) look(); },
  remove: async () => { const c = S.seen.state?.cast?.[S.target]; if (c && await direct({ do: "remove_person", actor: S.target }, t("removed", { name: personName(c.model) }))) { S.target = PLAYER; drawMain(); drawBar(); look(); } },
  "remove-all": async () => { S.target = PLAYER; if (await direct({ do: "clear_cast" }, t("removed_all"))) look(); },
  "face-camera": async () => { if (await direct({ do: "face", actor: S.target }, t("applied"))) look(); },
  move: async (d) => { if (await direct({ do: "move", actor: S.target, right_m: +d.r, away_m: +d.a, turn_deg: +d.turn })) look(); },
  "set-act": (d) => setAct({ [d.key]: d.id }),
  mark: (d) => { const has = current().marks || []; setAct({ marks: d.id ? (has.includes(d.id) ? has.filter((m) => m !== d.id) : [...has, d.id]) : [] }); },
  look: () => setAct({ look: !S.mix.picked.act?.value.look }),
  third: (d) => { const v = { ...value("shot"), thirds_x: +d.id }; use(M.change(S.mix, "shot", v), ["shot"], ""); },
  weather: (d) => setLight({ weather: d.id }),
  lut: (d) => setLight({ lut: d.id }),
  format: (d) => direct({ do: "format", preset: d.id }, t("format_done")),
  freecam: () => direct({ do: "freecam", on: !S.seen.state?.camera?.active }),
  timestop: () => direct({ do: "timestop", on: !S.seen.state?.time?.paused }),
  capture: async () => {
    if (S.busy || !online()) return;
    S.busy = "capture"; drawBar();
    if (await direct({ do: "capture" }, t("captured"))) preview().catch(() => {});
    S.busy = ""; drawBar();
  },
  preview: async () => {
    if (S.seen.link === "connected") try { await preview(); } catch (e) { if (!S.image) return failed(e?.code === "refused" ? { code: "no_preview" } : e); }
    if (!S.image) return;
    const d = $("dialog");
    d.className = "wide"; d.onclose = null;
    d.innerHTML = `<img src="${esc(S.image)}" alt="${esc(t("preview"))}"><form method="dialog" class="foot"><button class="btn main">${esc(t("cancel"))}</button></form>`;
    d.showModal();
  },
  undo: async () => {
    if (!online()) {
      if (!S.undone.length) return;
      S.mix = S.undone.pop(); S.unsent = S.undone.length > 0; rebase();
      drawMain(); drawMix(); drawBar();
      return toast(t("undone"));
    }
    try {
      const notes = said(await bridge.call("undo", {})), was = S.undone.pop();
      if (was) { S.mix = was; rebase(); }
      drawMain(); drawMix(); look();
      toast([t("undone"), ...notes].join(" "), { bad: notes.length > 0 });
    } catch (e) { failed(e); }
  },
  language: (d) => { drawn.delete("day"); setting({ language: d.id }); },
  setting: (d) => setting({ [d.id]: !S.settings[d.id] }),
};
async function save(ids, name) { try { if (await bridge.call("export_presets", { ids, name })) toast(t("exported")); } catch (e) { failed(e); } }

// ---------------------------------------------------------------- events

document.addEventListener("click", (e) => {
  const b = e.target.closest("[data-do]");
  if (!$("menu").contains(e.target) && b?.dataset.do !== "menu") closeMenu();
  if (!b || b.disabled) return;
  if (b.closest("#menu")) closeMenu(true);
  DO[b.dataset.do](b.dataset, b);
});
document.addEventListener("contextmenu", (e) => {
  if (e.target.matches("input[type=text], input[type=search], .path")) return;
  e.preventDefault();
  const m = e.target.closest(".card")?.querySelector(".more");
  if (m) menu(m);
});
document.addEventListener("input", (e) => {
  const el = e.target;
  if (el.id === "q") { S.query = el.value.trim(); S.more = 60; drawMain(); if (!!S.query !== !!el.parentElement.querySelector("button")) { const at = el.selectionStart, raw = el.value; drawTop(); $("q").value = raw; $("q").focus(); $("q").setSelectionRange(at, at); } }
  const dial = DIALS[el.dataset.dial];
  if (dial) {
    const v = +el.value;
    $("o-" + el.dataset.dial).textContent = dial.text(v);
    const part = dial.layer === "shot" ? { ...value("shot"), ...dial.read(v) } : dial.read(v);
    if (!S.dragFrom) S.dragFrom = S.mix;
    S.mix = M.change(S.mix, dial.layer, part);
    if ($("desk")) $("desk").innerHTML = deskArt();
  }
});
document.addEventListener("change", (e) => {
  const el = e.target;
  if (el.id === "target") { S.target = +el.value; el.blur(); drawBar(); drawMain(); }
  const dial = DIALS[el.dataset?.dial];
  if (dial) {
    const was = S.dragFrom || S.mix;
    S.dragFrom = null;
    drawMix();
    send(dial.layer === "shot" ? { shot: S.mix.picked.shot.value } : { light: dial.read(+el.value) }, "", was);
  }
});
document.addEventListener("focusin", (e) => { if (e.target.closest?.("#main .grid")) rove(); });

document.addEventListener("keydown", (e) => {
  const el = e.target, typing = el.matches("input[type=text], input[type=search]"), ctrl = e.ctrlKey || e.metaKey;
  if (!$("menu").hidden) {
    const items = [...$("menu").children], at = items.indexOf(document.activeElement);
    if (e.key === "Escape" || e.key === "Tab") { e.preventDefault(); closeMenu(true); }
    if (e.key === "ArrowDown" || e.key === "ArrowUp") { e.preventDefault(); items[(at + (e.key === "ArrowDown" ? 1 : items.length - 1)) % items.length].focus(); }
    return;
  }
  if ($("dialog").open) return;
  if (ctrl && e.key.toLowerCase() === "k" || (e.key === "/" && !typing)) { e.preventDefault(); if (S.screen === "settings") go("presets"); $("q").focus(); $("q").select(); return; }
  if (ctrl && e.key.toLowerCase() === "z" && !typing) { e.preventDefault(); DO.undo(); return; }
  if (ctrl && e.key.toLowerCase() === "s") { e.preventDefault(); DO.save(); return; }
  if (el.id === "q") {
    if (e.key === "Escape") { S.query = ""; draw(); $("main").focus(); }
    if (e.key === "Enter" || e.key === "ArrowDown") { e.preventDefault(); document.querySelector("#main .grid .go:not(:disabled)")?.focus(); }
    return;
  }
  if (typing || ctrl || e.altKey || el.matches("select")) return;
  if (/^[1-5]$/.test(e.key)) return go(SCREENS[e.key - 1]);
  const go1 = el.closest?.(".card, .tile")?.querySelector(".go");
  if (e.key.toLowerCase() === "f" && go1?.dataset.fav) return favourite(go1.dataset.fav);
  if (e.key.toLowerCase() === "s") return DO.shuffle();
  if (e.key === "F10" && e.shiftKey || e.key === "ContextMenu") { const m = el.closest?.(".card")?.querySelector(".more"); if (m) { e.preventDefault(); menu(m); } return; }
  const step = { ArrowRight: [1, 0], ArrowLeft: [-1, 0], ArrowDown: [0, 1], ArrowUp: [0, -1] }[e.key];
  const grid = step && el.closest?.(".grid");
  if (!grid || !go1) return;
  e.preventDefault();
  const all = [...document.querySelectorAll("#main .grid .go:not(:disabled)")], at = all.indexOf(go1), box = go1.getBoundingClientRect();
  let next;
  if (step[0]) next = all[at + step[0]];
  else {
    // The nearest tile of the next line, also in the next section.
    const mid = box.left + box.width / 2;
    const lines = all.map((b) => [b, b.getBoundingClientRect()]).filter(([, r]) => (step[1] > 0 ? r.top > box.bottom - 4 : r.bottom < box.top + 4));
    const near = step[1] > 0 ? Math.min(...lines.map(([, r]) => r.top)) : Math.max(...lines.map(([, r]) => r.top));
    next = lines.filter(([, r]) => Math.abs(r.top - near) < 8).sort((a, b) => Math.abs(a[1].left + a[1].width / 2 - mid) - Math.abs(b[1].left + b[1].width / 2 - mid))[0]?.[0];
  }
  if (next) { next.tabIndex = 0; next.focus({ preventScroll: true }); next.parentElement.scrollIntoView({ block: "nearest" }); }
});

/** Choices made without the game wait for it. */
function offer() {
  S.unsent = false;
  toast(t("back_online"), { label: t("send_mix"), action: () => send(M.resolve(S.mix, M.LAYERS.filter((l) => S.mix.picked[l])), "", S.mix) });
}
function linked(seen) {
  const was = S.seen, had = online();
  S.seen = seen;
  const cast = seen.state?.cast || [];
  if (S.target >= cast.length) S.target = PLAYER;
  dressAs(seen.state?.player?.model);
  drawBar();
  const key = (s) => JSON.stringify([s.state?.player?.model, s.state?.player?.pose, s.state?.player?.face, s.state?.player?.marks, s.state?.player?.right_hand, s.state?.player?.left_hand, (s.state?.cast || []).map((c) => [c.model, c.pose, c.face, c.marks])]);
  if (had !== online() || JSON.stringify(was.abilities) !== JSON.stringify(seen.abilities)) { if (!had && online()) { S.undone = []; if (S.unsent) offer(); } if (!S.dragFrom) drawMain(); drawMix(); }
  else if (key(was) !== key(seen) && !S.dragFrom && (S.screen === "people" || S.screen === "acting")) drawMain();
}

function catalogue() { S.all = new Map([...S.mine, ...data.presets].map((p) => [p.id, p])); }

async function start() {
  bridge = await connect();
  const get = (f) => fetch(`data/${f}.json`).then((r) => r.json());
  const [presets, poses, faces, luts, people, characters, hands] = await Promise.all(["presets", "poses", "faces", "luts", "people", "characters", "hands"].map(get));
  data = {
    presets, poses, faces, luts, items: hands.hand_items, people: people.people, characters: characters.characters,
    pose: new Map(poses.poses.map((p) => [p.id, p])), face: new Map(faces.faces.map((f) => [f.id, f])), person: new Map(people.people.map((p) => [p.id, p])),
  };
  loadArt({ poses, faces, luts, hands });
  const asked = new URLSearchParams(location.search);
  const boot = await bridge.call("boot", { language: (asked.get("lang") || navigator.language).toLowerCase().startsWith("fr") ? "fr" : "en" });
  S.boot = boot; S.mine = boot.presets; S.fav = new Set(boot.favourites); S.settings = boot.settings; S.seen = boot.seen;
  if (!S.settings.language) S.settings.language = asked.get("lang") || "en";
  speak();
  catalogue();
  dressAs(boot.seen.state?.player?.model);
  // For the tests: ?screen=acting&part=poses
  if (SCREENS.includes(asked.get("screen"))) S.screen = asked.get("screen");
  if (asked.get("part")) S.part[S.screen] = asked.get("part");
  draw();
  await bridge.on("link", linked);
  await bridge.on("close-asked", closeAsked);
  if (boot.aside) toast(t("aside_" + boot.aside.why, { path: boot.aside.path }), { bad: true });
}
start().catch((e) => { document.body.textContent = String(e?.stack || e); });

// The four layers of a picture: what is chosen, what is locked, what goes to the game. No page here, only data.

export const LAYERS = ["shot", "cast", "act", "light"];

/** `picked[layer]` = { value, preset, index }: the variant itself and where it comes from. */
export const empty = () => ({ picked: {}, locked: {} });

export const variantsOf = (preset, layer) => preset?.layers?.[layer] || [];

/** An attitude taken whole: hands and marks that it does not name are empty, or those of the attitude before would stay. */
const whole = (layer, value) => (layer === "act" ? { right_hand: "none", left_hand: "none", marks: [], ...value } : value);

/** A click on a preset: every layer that is not locked takes its first variant. */
export function choose(mix, preset) {
  const picked = { ...mix.picked };
  const changed = LAYERS.filter((l) => !mix.locked[l] && variantsOf(preset, l).length);
  for (const l of changed) picked[l] = { value: whole(l, variantsOf(preset, l)[0]), preset: preset.id, index: 0 };
  return { mix: { ...mix, picked }, changed };
}

/** A direct choice on one layer. The person clicked it: a lock does not stop it. */
export function pick(mix, layer, value, preset = null, index = 0) {
  return { ...mix, picked: { ...mix.picked, [layer]: { value: whole(layer, value), preset, index } } };
}

/** A change of some values only. The rest of the layer stays. */
export function change(mix, layer, part) {
  const now = mix.picked[layer];
  const value = { ...now?.value, ...part };
  delete value.name;
  return { ...mix, picked: { ...mix.picked, [layer]: { value, preset: null, index: 0 } } };
}

export const toggleLock = (mix, layer) => ({ ...mix, locked: { ...mix.locked, [layer]: !mix.locked[layer] } });

/** What goes to the game. An absent layer stays as it is there. */
export function resolve(mix, layers = LAYERS) {
  const out = {};
  for (const l of layers) if (mix.picked[l]) out[l] = mix.picked[l].value;
  return out;
}

/** Two requests in a row as one. The game takes act and light value by value. A shot and a cast are whole. */
export function join(a, b) {
  const out = { ...a, ...b };
  for (const l of ["act", "light"]) if (a[l] && b[l]) out[l] = { ...a[l], ...b[l] };
  return out;
}

/** True when someone stands between the camera and the subject, or fills the frame. */
export function hidden(shot, cast) {
  if (!shot || !cast?.people?.length || Math.abs(shot.elevation_deg || 0) > 40) return false;
  const a = (shot.azimuth_deg * Math.PI) / 180, d = shot.distance_m * Math.cos(((shot.elevation_deg || 0) * Math.PI) / 180);
  const cam = [d * Math.sin(a), d * Math.cos(a)], fwd = [-Math.sin(a), -Math.cos(a)], right = [-Math.cos(a), Math.sin(a)];
  const zoom = shot.focal_mm / 18;
  return cast.people.some((p) => {
    const v = [p.right_m - cam[0], p.front_m - cam[1]];
    const z = v[0] * fwd[0] + v[1] * fwd[1], x = v[0] * right[0] + v[1] * right[1];
    if (z <= 0.05 || z >= d - 0.2) return false;
    const at = (x / z) * zoom, half = (0.3 / z) * zoom;
    return Math.abs(at) < half + (0.18 / d) * zoom || (half > 0.45 && Math.abs(at + (shot.thirds_x || 0)) < 1);
  });
}

/** New variants for the layers that are not locked. `fits` refuses what this game cannot show. */
export function shuffle(mix, presets, fits = () => true, random = Math.random) {
  const open = LAYERS.filter((l) => !mix.locked[l]);
  let next = mix;
  for (let turn = 0; turn < 40; turn++) {
    const picked = { ...mix.picked };
    for (const l of open) {
      const all = presets.flatMap((p) => variantsOf(p, l).map((value, index) => ({ value: whole(l, value), preset: p.id, index })))
        .filter((c) => fits(l, c.value) && !(c.preset === mix.picked[l]?.preset && c.index === mix.picked[l]?.index));
      if (all.length) picked[l] = all[Math.floor(random() * all.length)];
    }
    next = { ...mix, picked };
    if (!hidden(picked.shot?.value, picked.cast?.value)) break;
  }
  return { mix: next, changed: open.filter((l) => next.picked[l]) };
}

/** The mix as a preset with one variant of each layer. */
export function toPreset(mix, id, name) {
  const layers = {};
  for (const l of LAYERS) if (mix.picked[l]) layers[l] = [mix.picked[l].value];
  return { schema: 1, id, name, tags: [], layers };
}

/** Letters without accents, for the search. */
export const plain = (s) => s.normalize("NFD").replace(/[\u0300-\u036f]/g, "").toLowerCase();
export const matches = (query, ...texts) => { const all = plain(texts.filter(Boolean).join(" ")); return plain(query).split(/\s+/).every((w) => all.includes(w)); };

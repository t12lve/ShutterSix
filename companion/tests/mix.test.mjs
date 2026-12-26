// node --test tests/
import { test } from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import * as M from "../ui/mix.js";

const presets = JSON.parse(readFileSync(new URL("../ui/data/presets.json", import.meta.url)));
const by = (id) => presets.find((p) => p.id === id);
const dice = (seed) => () => { seed = (seed * 16807) % 2147483647; return seed / 2147483647; };

test("a preset fills the four layers, a locked layer keeps its choice", () => {
  let { mix, changed } = M.choose(M.empty(), by("rembrandt"));
  assert.deepEqual(changed, M.LAYERS);
  mix = M.toggleLock(mix, "light");
  ({ mix, changed } = M.choose(mix, by("rain")));
  assert.deepEqual(changed, ["shot", "cast", "act"]);
  assert.equal(mix.picked.light.preset, "rembrandt");
  assert.equal(mix.picked.shot.preset, "rain");
  assert.equal(M.resolve(mix, changed).light, undefined);
});

test("variants, small changes and the search", () => {
  let { mix } = M.choose(M.empty(), by("gels"));
  mix = M.pick(mix, "act", by("gels").layers.act[1], "gels", 1);
  assert.equal(mix.picked.act.value.pose, "dance_techno");
  const changed = M.change(mix, "shot", { focal_mm: 35 });
  assert.equal(changed.picked.shot.value.focal_mm, 35);
  assert.equal(changed.picked.shot.value.distance_m, mix.picked.shot.value.distance_m);
  assert.equal(changed.picked.shot.preset, null);
  assert.equal(by("gels").layers.shot[0].focal_mm, 85, "the preset itself does not change");
  assert.ok(M.matches("aureole", "Auréole") && M.matches("rue neon", "Rue, néon") && !M.matches("x", "Rue"));
});

test("shuffle: locks hold, nobody hides the subject, what the game cannot do stays out", () => {
  const start = M.toggleLock(M.choose(M.empty(), by("yoga")).mix, "act");
  const fits = (layer, v) => layer !== "light" || !v.stage?.length;
  for (let i = 1; i < 400; i++) {
    const { mix, changed } = M.shuffle(start, presets, fits, dice(i));
    assert.deepEqual(changed, ["shot", "cast", "light"]);
    assert.equal(mix.picked.act.preset, "yoga");
    assert.ok(!mix.picked.light.value.stage.length);
    assert.ok(!M.hidden(mix.picked.shot.value, mix.picked.cast.value));
    assert.notDeepEqual([mix.picked.shot.preset, mix.picked.shot.index], ["yoga", 0]);
  }
  const all = Object.fromEntries(M.LAYERS.map((l) => [l, true]));
  assert.deepEqual(M.shuffle({ ...start, locked: all }, presets).changed, []);
});

test("no built-in preset hides its own subject, whatever the variants", () => {
  for (const p of presets) for (const s of p.layers.shot) for (const c of p.layers.cast) assert.ok(!M.hidden(s, c), `${p.id}: ${s.name.en} with ${c.name.en}`);
});

test("both languages say the same things", async () => {
  const { WORDS } = await import("../ui/words.js");
  assert.deepEqual(Object.keys(WORDS.fr).sort(), Object.keys(WORDS.en).sort());
  for (const [k, v] of Object.entries(WORDS.fr)) {
    const holes = (s) => (s.match(/\{\w+\}/g) || []).sort().join();
    assert.equal(holes(v), holes(WORDS.en[k]), k);
  }
});

test("two requests in a row become one, in the order of the clicks", () => {
  assert.deepEqual(M.join({ act: { pose: "sit", face: "sad" } }, { act: { face: "smile" }, light: { hour: 9 } }), { act: { pose: "sit", face: "smile" }, light: { hour: 9 } });
  // A shot without an aperture is sharp everywhere: nothing of the shot before stays.
  assert.deepEqual(M.join({ shot: { focal_mm: 85, aperture: 2 } }, { shot: { focal_mm: 24 } }), { shot: { focal_mm: 24 } });
});

test("an attitude taken whole says what the hands hold, also when it is nothing", () => {
  const { mix } = M.choose(M.empty(), by("gels"));
  assert.deepEqual([mix.picked.act.value.right_hand, mix.picked.act.value.left_hand, mix.picked.act.value.marks], ["none", "none", []]);
  assert.equal(M.choose(mix, by("dive")).mix.picked.act.value.left_hand, "pistol");
  assert.deepEqual(M.change(M.empty(), "act", { face: "smile" }).picked.act.value, { face: "smile" });
});

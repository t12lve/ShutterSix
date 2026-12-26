// Pictures drawn from the data of a preset: the same camera, the same lamps, the same place in the frame.
// Flat areas only. No picture file, no random part: two presets look alike when their values are alike.

let poses = {}, faces = {}, luts = {}, items = {}, rigs = {};
let serial = 0, shortHair = false;

/** Jason has short hair: the pictures follow the character of the player. */
export const dressAs = (model) => { shortHair = model === "jason"; };

export function loadArt(data) {
  rigs = data.poses.rigs;
  poses = Object.fromEntries(data.poses.poses.map((p) => [p.id, p]));
  faces = Object.fromEntries(data.faces.faces.map((f) => [f.id, f]));
  luts = Object.fromEntries(data.luts.luts.map((l) => [l.id.toLowerCase(), l]));
  items = Object.fromEntries(data.hands.hand_items.map((x) => [x.id, x]));
}

const RAD = Math.PI / 180;
const clamp = (v, lo, hi) => Math.min(hi, Math.max(lo, v));
const lerp = (a, b, t) => a + (b - a) * t;
const sub = (a, b) => [a[0] - b[0], a[1] - b[1], a[2] - b[2]];
const dot = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
const cross = (a, b) => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]];
const unit = (a) => { const n = Math.hypot(...a) || 1; return a.map((x) => x / n); };
const mix = (a, b, t) => a.map((x, i) => lerp(x, b[i], t));
const n1 = (v) => (Math.round(v * 10) / 10).toString();

// ---- colour, 0..1 ----
const hex = (h) => [1, 3, 5].map((i) => parseInt(h.slice(i, i + 2), 16) / 255);
const css = (c) => "#" + c.map((x) => Math.round(clamp(x, 0, 1) * 255).toString(16).padStart(2, "0")).join("");
const luma = (c) => 0.3 * c[0] + 0.59 * c[1] + 0.11 * c[2];
function hsv(h, s, v) {
  const f = (n) => { const k = (n + h / 60) % 6; return v - v * s * Math.max(0, Math.min(k, 4 - k, 1)); };
  return [f(5), f(3), f(1)];
}
export function kelvin(k) {
  const t = k / 100;
  const r = t <= 66 ? 1 : 1.292936 * (t - 60) ** -0.1332047592;
  const g = t <= 66 ? 0.39008157877 * Math.log(t) - 0.63184144378 : 1.1298908609 * (t - 60) ** -0.0755148492;
  const b = t >= 66 ? 1 : t <= 19 ? 0 : 0.54320678911 * Math.log(t - 10) - 1.19625408914;
  return [r, g, b].map((x) => clamp(x, 0, 1));
}
export const lampColour = (l) => l.rgb || mix(kelvin(l.kelvin ?? 5600), [1, 1, 1], 0.25);
/** The three colours of the LUT are what it makes of a shadow, a skin and a light. */
function graded(light) {
  const lut = luts[(light.lut || "").toLowerCase()];
  if (!lut) return (c) => c;
  const [lo, mid, hi] = lut.swatch.map(hex);
  const strength = light.lut_strength ?? 1;
  const grey = Math.max(...mid) - Math.min(...mid) < 0.06;
  return (c) => {
    const y = clamp(luma(c), 0, 1);
    const curve = y < 0.6 ? mix(mix([0, 0, 0], lo, 0.8), mid, y / 0.6) : mix(mid, hi, (y - 0.6) / 0.4);
    return mix(c, curve, (grey ? 1 : 0.3) * strength);
  };
}

// ---- camera ----
function camera(shot, { eye, mid }, w, h) {
  const up = shot.aim === "body" ? mid ?? eye * 0.55 : shot.aim === "chest" ? mid ?? Math.max(0.15, eye - 0.3) : eye;
  const target = [0, 0, up + (shot.aim_up_m || 0)];
  const az = shot.azimuth_deg * RAD, el = (shot.elevation_deg || 0) * RAD;
  const dir = [Math.cos(el) * Math.sin(az), Math.cos(el) * Math.cos(az), Math.sin(el)];
  const pos = target.map((t, i) => t + dir[i] * shot.distance_m);
  const fwd = dir.map((x) => -x);
  const right = unit(cross(fwd, [0, 0, 1]));
  const upv = cross(right, fwd);
  const k = (h / 2) * (shot.focal_mm / 12);
  const cx = w / 2 + ((shot.thirds_x || 0) * w) / 2, cy = h / 2 - ((shot.thirds_y || 0) * h) / 2;
  const bend = shot.fisheye ? shot.fisheye.strength * 0.55 : 0;
  const see = (p) => {
    const d = sub(p, pos);
    const z = Math.max(dot(d, fwd), 0.12);
    let x = dot(d, right) / z, y = dot(d, upv) / z, s = 1 / z;
    if (bend) {
      const q = 1 / (1 + bend * (x * x + y * y));
      x *= q; y *= q; s *= q;
    }
    return { x: cx + x * k, y: cy - y * k, s: s * k, z: dot(d, fwd) };
  };
  const horizon = cy + Math.tan(-el) * k * (bend ? 0.8 : 1);
  return { pos, fwd, right, upv, see, target, horizon, k, cx, cy, bend };
}

// ---- shapes ----
/** Outline of a set of balls, as the camera sees it. One turn direction for all, so that they add up in one path. */
function hull(cam, balls) {
  const pts = [];
  for (const [p, r] of balls) {
    const c = cam.see(p), rr = Math.max(r * c.s, 0.35);
    const n = rr > 14 ? 28 : 16;
    for (let i = 0; i < n; i++) pts.push([c.x + rr * Math.cos((i / n) * 2 * Math.PI), c.y + rr * Math.sin((i / n) * 2 * Math.PI)]);
  }
  pts.sort((a, b) => a[0] - b[0] || a[1] - b[1]);
  const turn = (o, a, b) => (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0]);
  const half = (list) => {
    const out = [];
    for (const p of list) {
      while (out.length > 1 && turn(out[out.length - 2], out[out.length - 1], p) <= 0) out.pop();
      out.push(p);
    }
    out.pop();
    return out;
  };
  const all = [...half(pts), ...half(pts.reverse())];
  return "M" + all.map((p) => n1(p[0]) + " " + n1(p[1])).join("L") + "Z";
}
const depth = (cam, balls) => balls.reduce((s, [p]) => s + dot(sub(p, cam.pos), cam.fwd), 0) / balls.length;

/** Parts of one person, far to near: { d, tone } with tone = skin, top, legs, hair, prop. */
function figure(cam, who, big) {
  const pose = poses[who.pose] || poses.none;
  const J = { ...rigs[pose.rig], ...pose.j };
  const a = (who.turn_deg || 0) * RAD, ca = Math.cos(a), sa = Math.sin(a);
  const at = [who.right_m || 0, who.front_m || 0];
  const put = (p) => [at[0] + p[0] * ca - p[1] * sa, at[1] + p[0] * sa + p[1] * ca, p[2]];
  const j = Object.fromEntries(Object.entries(J).map(([k, p]) => [k, put(p)]));
  const lying = pose.rig === "lie";
  const parts = [];
  const part = (tone, balls, near = 0) => parts.push({ tone, d: hull(cam, balls), z: depth(cam, balls) - near });

  // Trunk
  const across = unit(sub(j.shR, j.shL));
  const side = (p, r) => [p[0] + across[0] * r, p[1] + across[1] * r, p[2] + across[2] * r];
  const waist = mix(j.neck, j.hip, 0.68);
  part("top", [[mix(j.shR, j.neck, 0.12), 0.062], [mix(j.shL, j.neck, 0.12), 0.062], [side(waist, 0.07), 0.075], [side(waist, -0.07), 0.075]]);
  part("top", [[side(waist, 0.07), 0.075], [side(waist, -0.07), 0.075], [side(j.hip, 0.08), 0.09], [side(j.hip, -0.08), 0.09]], 0.07);
  for (const s of ["R", "L"]) {
    const hip = side(j.hip, s === "R" ? 0.09 : -0.09);
    part("legs", [[hip, 0.092], [j["kn" + s], 0.06]]);
    part("legs", [[j["kn" + s], 0.06], [j["fo" + s], 0.042]], 0.01);
    const f = j["fo" + s];
    const toe = lying ? [f[0], f[1] + 0.02, f[2] + 0.13] : [f[0] - sa * 0.14, f[1] + ca * 0.14, f[2] - 0.015];
    part("hair", [[f, 0.045], [toe, 0.036]], 0.02);
    part("top", [[j["sh" + s], 0.062], [j["el" + s], 0.047]], 0.03);
    part("skin", [[j["el" + s], 0.043], [j["ha" + s], 0.03]], 0.04);
    const reach = unit(sub(j["ha" + s], j["el" + s]));
    part("skin", [[j["ha" + s], 0.04], [j["ha" + s].map((x, i) => x + reach[i] * 0.07), 0.028]], 0.05);
  }
  // Head: turns towards the camera when it looks at it, as far as a neck does.
  const head = j.head;
  let yaw = a, tilt = lying ? 90 * RAD : 0;
  if (who.look && !lying) {
    const to = sub(cam.pos, head);
    let d = Math.atan2(-to[0], to[1]) - a;
    d = Math.atan2(Math.sin(d), Math.cos(d));
    yaw = a + clamp(d, -70 * RAD, 70 * RAD);
    tilt = clamp(Math.atan2(to[2], Math.hypot(to[0], to[1])), -0.6, 0.6);
  }
  const cy = Math.cos(yaw), sy = Math.sin(yaw), ct = Math.cos(tilt), st = Math.sin(tilt);
  const onHead = (x, y, z) => {
    const y1 = y * ct - z * st, z1 = y * st + z * ct;
    return [head[0] + x * cy - y1 * sy, head[1] + x * sy + y1 * cy, head[2] + z1];
  };
  part("skin", [[j.neck, 0.052], [onHead(0, -0.02, -0.06), 0.048]], -0.02);
  const facing = dot(unit(sub(onHead(0, 0.1, 0), head)), unit(sub(cam.pos, head)));
  part("skin", [[onHead(0, 0, 0.035), 0.092], [onHead(0, 0.02, -0.058), 0.068]], facing > -0.2 ? 0.1 : 0.02);
  if (Math.abs(facing) < 0.93) part("skin", [[onHead(0, 0.085, 0), 0.016], [onHead(0, 0.1, -0.022), 0.017]], facing > -0.2 ? 0.11 : 0);
  // Hair: over the skull and down the neck, in front of the face only when seen from behind.
  part("hair", [[onHead(0, -0.022, 0.052), 0.1], [onHead(0, -0.05, -0.02), 0.085]], facing > 0.1 ? 0.005 : 0.14);
  const short = who.short ?? (who.model ? /^(man_|jason|bouncer|firefighter|paramedic|dj|police_man)|_m_/.test(who.model) : shortHair);
  part("hair", short ? [[onHead(0, -0.055, 0), 0.08], [onHead(0, -0.05, -0.045), 0.055]] : [[onHead(0, -0.055, 0), 0.085], [onHead(0, -0.075, -0.15), 0.062]], facing > 0.1 ? -0.03 : 0.13);
  part("hair", [[onHead(-0.05, 0.035, 0.1), 0.034], [onHead(0.055, 0.02, 0.1), 0.036], [onHead(0, -0.01, 0.12), 0.05]], facing > 0.1 ? 0.12 : 0.15);
  parts.push(...props(cam, pose.prop, j, who, ca, sa));

  parts.sort((p, q) => q.z - p.z);
  const features = big && facing > 0.25 ? face(cam, onHead, faces[who.face] || faces.none, who.marks || []) : [];
  return { parts, features, d: parts.filter((p) => p.tone !== "prop").map((p) => p.d).join(""), z: depth(cam, [[j.hip, 0]]) };
}

function props(cam, prop, j, who, ca, sa) {
  const out = [];
  const near = (p) => dot(sub(p, cam.pos), cam.fwd) - 0.09;
  const box = (tone, c, w, d, h) => {
    const balls = [];
    for (const x of [-w, w]) for (const y of [-d, d]) for (const z of [-h, h]) balls.push([[c[0] + x * ca - y * sa, c[1] + x * sa + y * ca, c[2] + z], 0.004]);
    out.push({ tone, d: hull(cam, balls), z: near(c) });
  };
  const hand = j.haR, front = (p, y, z = 0) => [p[0] - sa * y, p[1] + ca * y, p[2] + z];
  if (prop === "phone") box("prop", front(hand, 0.03, 0.06), 0.036, 0.006, 0.072);
  if (prop === "camera") {
    const c = front(mix(j.haR, j.haL, 0.5), 0.02, 0.01);
    box("prop", c, 0.075, 0.03, 0.048);
    out.push({ tone: "prop", d: hull(cam, [[front(c, 0.03), 0.034], [front(c, 0.12), 0.036]]), z: near(c) - 0.03 });
  }
  if (prop === "drink") out.push({ tone: "prop", d: hull(cam, [[front(hand, 0.04, 0.02), 0.028], [front(hand, 0.04, 0.12), 0.036]]), z: near(hand) });
  if (prop === "smoke") out.push({ tone: "prop", d: hull(cam, [[front(hand, 0.03, 0.05), 0.006], [front(hand, 0.12, 0.06), 0.006]]), z: near(hand) - 0.05 });
  for (const [key, h, e] of [["right_hand", "haR", "elR"], ["left_hand", "haL", "elL"]]) {
    if (!who[key] || who[key] === "none") continue;
    const p = j[h], r = unit(sub(p, j[e]));
    const along = (t, z = 0) => [p[0] + r[0] * t, p[1] + r[1] * t, p[2] + r[2] * t + z];
    const id = who[key], size = items[id]?.size ?? 0.2, add = (...balls) => out.push({ tone: "prop", d: hull(cam, balls), z: near(p) - 0.05 });
    if (id === "bat") add([along(-0.06), 0.014], [along(0.3), 0.022], [along(size), 0.034]);
    else if (id === "knife") add([along(-0.03), 0.015], [along(0.06), 0.016], [along(size), 0.006]);
    else {
      const back = size > 0.4 ? size * 0.4 : 0;
      add([along(0.02, 0.045), 0.018], [along(size - back, 0.05), 0.013]);
      add([along(0.06, 0.03), 0.016], [along(0.05, -0.04), 0.018]);
      if (back) add([along(0.02, 0.04), 0.018], [along(-back, 0), 0.034]);
    }
  }
  return out;
}

/** Brows, eyes and mouth as lines and areas on the head. */
function face(cam, onHead, f, marks) {
  const skull = (x, z) => 0.012 + 0.094 * Math.sqrt(Math.max(0, 1 - (x / 0.1) ** 2 - (z / 0.15) ** 2));
  const p = (x, z) => { const c = cam.see(onHead(x, skull(x, z), z)); return [c.x, c.y, c.s]; };
  const line = (pts, wide, cls = "ink") => ({
    line: true, cls, wide: Math.max(wide * p(0, 0)[2], 0.5), d: "M" + pts.map(([x, z]) => p(x, z)).map((c) => n1(c[0]) + " " + n1(c[1])).join("L"),
  });
  const area = (pts, cls) => ({ cls, d: "M" + pts.map(([x, z]) => p(x, z)).map((c) => n1(c[0]) + " " + n1(c[1])).join("L") + "Z" });
  const oval = (x, z, rx, rz, cls) => area(Array.from({ length: 18 }, (_, i) => [x + rx * Math.cos((i / 9) * Math.PI), z + rz * Math.sin((i / 9) * Math.PI)]), cls);
  const out = [];
  const has = (m) => marks.includes(m);
  if (has("mud")) out.push(oval(0.05, 0.05, 0.03, 0.02, "dirt"), oval(-0.045, -0.045, 0.024, 0.03, "dirt"), oval(0.02, -0.085, 0.02, 0.012, "dirt"));
  if (has("burnt")) out.push(oval(-0.045, -0.02, 0.03, 0.024, "burn"), oval(0.024, 0.075, 0.034, 0.016, "burn"), oval(0.05, -0.05, 0.018, 0.022, "burn"));
  if (has("black_eye") || has("beaten")) out.push(oval(0.036, 0.008, 0.024, 0.022, "bruise"));
  if (has("beaten")) out.push(oval(-0.045, -0.04, 0.02, 0.016, "bruise"));
  for (const s of [-1, 1]) {
    const x = 0.036 * s, z = 0.012;
    const kind = f.eye === "wink" ? (s > 0 ? "closed" : "open") : f.eye;
    if (kind === "closed") out.push(line([[x - 0.017, z + 0.001], [x - 0.006, z - 0.005], [x + 0.006, z - 0.005], [x + 0.017, z + 0.001]], 0.005));
    else {
      const open = kind === "wide" ? 0.0135 : kind === "narrow" ? 0.0055 : 0.0095;
      out.push(oval(x, z, 0.017, open, "white"), oval(x, z, Math.min(0.0085, open + 0.001), Math.min(0.0085, open), "ink"));
    }
    const inner = f.brow * 0.012;
    out.push(line([[0.017 * s, z + 0.027 + inner], [0.036 * s, z + 0.033 + inner * 0.2], [0.056 * s, z + 0.027 - inner * 0.6]], 0.0065));
  }
  const mz = -0.058, c = f.curve * 0.013, half = f.shape === "pucker" ? 0.011 : f.shape === "round" ? 0.015 : 0.03;
  const arc = (low, k) => Array.from({ length: 9 }, (_, i) => {
    const t = i / 4 - 1;
    return [t * half + (f.side || 0) * 0.006, mz + c * t * t * (f.side ? (t * f.side > 0 ? 1.3 : 0) : 1) - low * Math.sqrt(Math.max(0, 1 - t * t)) * k - (f.side ? 0 : c * 0.35)];
  });
  if (f.shape === "pucker") out.push(oval(0, mz, 0.012, 0.011, "lip"));
  else if (f.shape === "round") out.push(oval(0, mz - 0.006, 0.014, 0.02 * f.open + 0.004, "ink"));
  else if (f.open > 0.05) {
    out.push(area([...arc(0, 0), ...arc(1, 0.024 * f.open + 0.004).reverse()], f.shape === "tongue" ? "ink" : "white"));
    if (f.shape === "tongue") out.push(oval(0, mz - 0.03, 0.013, 0.02, "lip"));
    else out.push(line(arc(0, 0), 0.0035));
  } else out.push(line(arc(0, 0), 0.0055));
  if (has("nosebleed")) out.push(line([[0.006, -0.03], [0.007, -0.05]], 0.006, "blood"));
  if (has("forehead_blood")) out.push(line([[0.03, 0.09], [0.034, 0.05], [0.05, 0.02]], 0.009, "blood"));
  if (has("burnt")) out.push(line([[0.012, -0.049], [0.014, -0.069]], 0.005, "blood")); // the lip is split
  if (has("brow_cut")) out.push(line([[0.03, 0.055], [0.052, 0.045]], 0.006, "blood"));
  if (has("nose_cut")) out.push(line([[-0.01, -0.002], [0.012, 0.004]], 0.006, "blood"));
  if (has("scratches")) for (const i of [0, 1, 2]) out.push(line([[-0.065, -0.012 - i * 0.012], [-0.035, -0.022 - i * 0.012]], 0.0035, "blood"));
  if (has("blood_heavy")) out.push(oval(-0.05, 0.03, 0.022, 0.05, "blood"), line([[-0.05, -0.01], [-0.045, -0.07]], 0.012, "blood"));
  return out;
}

// ---- sky and stage ----
function skyOf(light) {
  const hour = light.hour ?? 13, w = light.weather || "sun";
  const near = (h, wide) => clamp(1 - Math.abs(hour - h) / wide, 0, 1);
  const day = clamp(Math.min((hour - 6.4) / 1.6, (18.4 - hour) / 1.4), 0, 1);
  let sky = mix(hex("#1a2140"), hex("#8cc4ea"), day), ground = mix(hex("#12141f"), hex("#b8ad98"), day);
  const gold = Math.max(near(17.7, 0.9), near(7.2, 0.9));
  sky = mix(sky, hex("#f59a57"), gold * 0.9);
  ground = mix(ground, hex("#8a5a4a"), gold * 0.8);
  sky = mix(sky, hex("#4256a0"), near(18.6, 0.5) * 0.7);
  let ambient = mix([0.2, 0.23, 0.38], [0.92, 0.92, 0.9], day);
  ambient = mix(ambient, [0.95, 0.72, 0.52], gold * 0.6);
  const grey = { clouds: 0.25, overcast: 0.8, mist: 0.6, fog: 0.75, drizzle: 0.6, rain: 0.7, thunder: 0.85, hurricane: 0.9 }[w] || 0;
  const flat = w === "fog" || w === "mist" ? lerp(0.3, 0.82, day) : lerp(0.16, w === "overcast" ? 0.8 : 0.5, day);
  sky = mix(sky, [flat * 0.96, flat * 0.99, flat * 1.04], grey);
  ground = mix(ground, [flat * 0.55, flat * 0.56, flat * 0.6], grey * 0.8);
  return { sky, ground, ambient: mix(ambient, ambient.map((x) => x * 0.8), grey), night: 1 - day, gold, w };
}

const rnd = (n) => { const x = Math.sin(n * 127.1 + 311.7) * 43758.5453; return x - Math.floor(x); };

function backdrop(cam, light, look, w, h) {
  const out = [];
  const rect = (x, y, ww, hh, c) => out.push(`<path fill="${css(look(c))}" d="M${n1(x)} ${n1(y)}h${n1(ww)}v${n1(hh)}h${n1(-ww)}z"/>`);
  const shape = (pts, c) => out.push(`<path fill="${css(look(c))}" d="M${pts.map((p) => { const q = cam.see(p); return n1(q.x) + " " + n1(q.y); }).join("L")}Z"/>`);
  const disc = (x, y, r, c, o = 1) => out.push(`<circle cx="${n1(x)}" cy="${n1(y)}" r="${n1(r)}" fill="${css(look(c))}"${o < 1 ? ` opacity="${o}"` : ""}/>`);
  const s = skyOf(light);
  const piece = (light.stage || [])[0];
  const lamps = (light.lamps || []).filter((l) => !l.on_camera);
  const H = clamp(cam.horizon, -h * 4, h * 5);
  // Behind the subject, square to the camera: that is where the mod puts a piece.
  const away = unit([cam.fwd[0], cam.fwd[1], 0]);
  const at = (r, z, d = 2) => [cam.right[0] * r + away[0] * d, cam.right[1] * r + away[1] * d, z];
  const wall = (x0, x1, z0, z1, c, d) => shape([at(x0, z0, d), at(x1, z0, d), at(x1, z1, d), at(x0, z1, d)], c);
  let ambient = s.ambient, dark = [0.055, 0.058, 0.07], back = null;
  if (!piece) {
    rect(-w, -h * 4, w * 3, H + h * 4, s.sky);
    if (s.gold > 0.25 && s.w !== "overcast") disc(w * (0.5 + 0.28 * (rnd(cam.pos[0] * 3) > 0.5 ? 1 : -1)), H - h * 0.06, h * 0.17, [1, 0.86, 0.55]);
    // The town: blocks along the horizon. They shrink and blur into discs with the aperture.
    const town = mix(s.sky, s.night > 0.5 ? [0.06, 0.07, 0.13] : [0.36, 0.4, 0.5], 0.55);
    const blur = cam.aperture ? clamp((cam.focal / cam.aperture) / 40, 0, 1.1) : 0;
    const step = w / clamp(11 - cam.focal / 14, 4, 10);
    for (let i = -1; i * step < w * 1.6; i++) {
      const tall = h * (0.1 + 0.34 * rnd(i + Math.round(cam.pos[0] * 7))) * clamp(0.6 + cam.focal / 90, 0.7, 1.7);
      rect(i * step - w * 0.2, H - tall, step * (0.62 + 0.4 * rnd(i + 9)), tall + 2, mix(town, s.sky, 0.45 * rnd(i + 4)));
    }
    if (cam.bend) {
      const b = cam.bend * h * 0.45 * Math.sign(H - cam.cy || 1);
      out.push(`<path fill="${css(look(s.ground))}" d="M${n1(-w * 0.1)} ${n1(H - b)}Q${w / 2} ${n1(H + b)} ${n1(w * 1.1)} ${n1(H - b)}V${h * 6}H${n1(-w * 0.1)}z"/>`);
    } else rect(-w, H, w * 3, h * 9, s.ground);
    if (s.night > 0.55 && s.w !== "fog") {
      const glow = lamps.length ? lamps.map(lampColour) : [[1, 0.8, 0.5], [0.5, 0.75, 1]];
      for (let i = 0; i < 16; i++) {
        const r = lerp(h * 0.012, h * 0.1, blur) * (0.6 + 0.7 * rnd(i + 31));
        disc(w * rnd(i * 3 + 2), H - h * (0.03 + 0.34 * rnd(i * 5 + 1)), r, mix(glow[i % glow.length], s.sky, 0.25 + 0.35 * rnd(i)));
      }
    }
    if ((light.wetness ?? -1) > 0.3 && s.night > 0.3) {
      lamps.slice(0, 3).forEach((l, i) => rect(w * (0.12 + 0.3 * i + 0.1 * rnd(i + 5)), H, w * 0.09, h * 4, mix(s.ground, lampColour(l), 0.5)));
    }
  } else {
    const col = hsv(piece.hue ?? 0, piece.saturation ?? 0, clamp(0.12 + 1.0 * (piece.brightness ?? 0.5), 0.05, 1));
    const lit = lamps.length || (light.lamps || []).length ? 1 : 0.8;
    const id = piece.preset;
    ambient = mix(light.dark_world ? [0.12, 0.13, 0.18] : [0.4, 0.42, 0.48], col, 0.18);
    const base = { studio_cove: 1.0, plain_wall: 0.9, real_box: 0.75, colour_box: 0.95, cylinder: 0.9, dome: 0.8 }[id];
    if (id === "black_box" || id === "obsidian_box") {
      rect(-w, -h * 4, w * 3, h * 9, id === "black_box" ? dark : [0.09, 0.08, 0.11]);
      ambient = [0.13, 0.135, 0.17];
    } else if (base) {
      const c = id === "studio_cove" ? mix(col, [0.93, 0.93, 0.92], piece.brightness == null && piece.hue == null ? 1 : 0.45) : col;
      back = c.map((x) => x * base * lit);
      rect(-w, -h * 4, w * 3, h * 9, back);
      if (id === "studio_cove") ambient = [0.72, 0.72, 0.74];
      else {
        const foot = cam.see(at(0, 0)).y;
        if (id === "cylinder") for (const [x, k] of [[-2.2, 0.86], [1.35, 0.86]]) wall(x, x + 0.85, 0, 6, c.map((v) => v * k));
        if (id === "colour_box" || id === "real_box") { wall(-7, -2.1, 0, 6, c.map((v) => v * 0.78)); wall(2.1, 7, 0, 6, c.map((v) => v * 0.86)); }
        rect(-w, foot, w * 3, h * 9, c.map((x) => x * 0.68));
      }
    } else if (id === "tunnel") {
      for (let i = 0; i < 6; i++) { const r = 3.2 - i * 0.55; wall(-r, r, 1.4 - r * 0.62, 1.4 + r * 0.62, i % 2 ? dark : mix(hsv(190, 0.75, 1), hsv(320, 0.7, 1), i / 6), 2 + i * 0.8); }
      ambient = [0.2, 0.34, 0.42];
    } else {
      rect(-w, -h * 4, w * 3, h * 9, dark);
      const glow = hsv(piece.hue ?? 45, piece.saturation ?? 0.05, clamp(0.5 + 0.62 * (piece.brightness ?? 0.6), 0, 1));
      ambient = mix([0.05, 0.05, 0.07], glow, 0.05);
      if (id === "light_wall" || id === "led_wall") {
        wall(-3, 3, 0.02, 3.5, glow);
        rect(-w, cam.see(at(0, 0.02)).y, w * 3, h * 9, mix(dark, glow, 0.28));
        if (id === "led_wall") for (let i = -5; i < 6; i++) wall(i * 0.55 - 0.012, i * 0.55 + 0.012, 0.02, 3.5, mix(glow, dark, 0.35), 1.99);
      } else if (id === "backlight") {
        const p = cam.see(at(0, 1.75, 2.2));
        disc(p.x, p.y, 0.95 * p.s, mix(dark, glow, 0.3)); disc(p.x, p.y, 0.62 * p.s, mix(dark, glow, 0.6)); disc(p.x, p.y, 0.32 * p.s, glow);
      } else if (id === "led_ring") {
        const p = cam.see(at(0, 1.62, 0.9));
        disc(p.x, p.y, 0.62 * p.s, glow); disc(p.x, p.y, 0.5 * p.s, dark);
      } else if (id === "led_square" || id === "led_rectangle") {
        const [a, b] = id === "led_square" ? [0.6, 0.6] : [0.95, 0.55];
        wall(-a, a, 1.6 - b, 1.6 + b, glow, 0.9); wall(-a + 0.1, a - 0.1, 1.7 - b, 1.5 + b, dark, 0.9);
      } else if (id === "light_tubes") {
        for (const [i, x] of [-1.15, -0.62, 0.55, 1.1].entries()) wall(x - 0.045, x + 0.045, 0.3 + 0.2 * (i % 2), 2.7 - 0.2 * (i % 2), glow, 1.2);
      } else {
        // Shadow masks: light with dark bars, on the wall and on the subject.
        const lum = mix(glow, dark, 0.25);
        if (id === "shadow_blinds") for (let i = 0; i < 9; i++) shape([at(-1.5, 0.52 + i * 0.27), at(1.5, 0.78 + i * 0.27), at(1.5, 0.92 + i * 0.27), at(-1.5, 0.66 + i * 0.27)], lum);
        if (id === "shadow_window") for (const x of [0, 1]) for (const z of [0, 1, 2]) shape([at(-0.95 + x * 1, 0.55 + z * 0.72), at(-0.05 + x * 1, 0.75 + z * 0.72), at(-0.05 + x * 1, 1.36 + z * 0.72), at(-0.95 + x * 1, 1.16 + z * 0.72)], lum);
        if (id === "shadow_leaves") {
          const p = cam.see(at(0.2, 1.6)); disc(p.x, p.y, 1.15 * p.s, lum);
          for (let i = 0; i < 11; i++) {
            const a = i * 0.57, q = [0.2 + 0.75 * Math.cos(a), 1.6 + 0.75 * Math.sin(a)], t = [q[0] + 0.55 * Math.cos(a + 0.5), q[1] + 0.55 * Math.sin(a + 0.5)];
            shape([at(q[0], q[1]), at((q[0] + t[0]) / 2 + 0.09, (q[1] + t[1]) / 2), at(...t), at((q[0] + t[0]) / 2 - 0.09, (q[1] + t[1]) / 2)], dark);
          }
        }
        ambient = [0.16, 0.16, 0.2];
      }
    }
  }
  return { svg: out.join(""), sky: s, ambient, piece, wall: back };
}

// ---- the picture ----
const SKIN = [0.86, 0.62, 0.47], HAIR = [0.15, 0.11, 0.12], PROP = [0.95, 0.94, 0.9];
const TOPS = [[0.93, 0.91, 0.86], [0.55, 0.62, 0.72], [0.78, 0.42, 0.36], [0.42, 0.56, 0.5], [0.82, 0.68, 0.4]];
const LEGS = [[0.3, 0.38, 0.55], [0.24, 0.25, 0.3], [0.45, 0.4, 0.36]];

/** `mixture` = { shot, cast, act, light }, each one optional. */
export function picture(mixture, w = 320, h = 180) {
  const id = "a" + ++serial;
  const act = mixture.act || {}, light = mixture.light || {}, people = mixture.cast?.people || [];
  const pose = poses[act.pose] || poses.none;
  const eye = pose.eye;
  const shot = mixture.shot || { focal_mm: 50, distance_m: 2.6, azimuth_deg: -18, elevation_deg: 0, aim: "chest" };
  const cam = camera(shot, pose, w, h);
  cam.focal = shot.focal_mm; cam.aperture = shot.aperture;
  const look = graded(light);
  const scene = backdrop(cam, light, look, w, h);
  const defs = [], out = [scene.svg];

  const head = [0, 0, eye];
  const lamps = (light.lamps || []).map((l) => {
    const az = l.azimuth_deg * RAD, el = (l.elevation_deg || 0) * RAD, d = l.distance_m || 1;
    const pos = l.on_camera ? cam.pos : [head[0] + d * Math.cos(el) * Math.sin(az), head[1] + d * Math.cos(el) * Math.cos(az), head[2] + d * Math.sin(el)];
    const v = unit(sub(pos, head));
    const power = clamp(Math.sqrt(l.intensity / (l.on_camera ? 6 : d * d) / 1500), 0, 1.25);
    return { colour: lampColour(l), power, pos, x: dot(v, cam.right), y: dot(v, cam.upv), to: -dot(v, cam.fwd), flash: l.on_camera };
  }).filter((l) => l.power > 0.12).sort((a, b) => a.power - b.power).slice(-3);
  // The low sun and the shadow masks light the subject too.
  if (!scene.piece && scene.sky.gold > 0.25) lamps.unshift({ colour: [1, 0.72, 0.4], power: 0.9, x: 0.8, y: 0.2, to: -0.55 });
  if (scene.piece?.preset.startsWith("shadow_")) lamps.push({ colour: hsv(scene.piece.hue ?? 45, scene.piece.saturation ?? 0.05, 1), power: 0.95, x: -0.5, y: 0.4, to: 0.76, bars: scene.piece.preset });
  if (!scene.piece && scene.sky.night < 0.4 && scene.sky.gold < 0.25 && scene.sky.w === "sun") lamps.unshift({ colour: [1, 0.97, 0.9], power: 0.55, x: 0.45, y: 0.8, to: 0.3 });

  const all = [{ ...act, main: true, right_m: 0, front_m: 0, n: 0 }, ...people.map((p, i) => ({ ...p, n: i + 1 }))]
    .map((who) => ({ who, f: figure(cam, who, true) })).filter((x) => x.f.z > 0.35).sort((a, b) => b.f.z - a.f.z);
  for (const { who, f } of all) {
    const pale = luma(scene.wall || [0, 0, 0]) > 0.55 && who.main;
    const tone = { skin: SKIN, hair: HAIR, prop: PROP, top: pale ? [0.2, 0.27, 0.42] : TOPS[who.n % TOPS.length], legs: pale ? [0.13, 0.14, 0.19] : LEGS[who.n % LEGS.length] };
    const near = clamp(1.25 - Math.abs(f.z - shot.distance_m) * 0.16, 0.35, 1);
    const expose = (rgb) => { const m = Math.max(...rgb); return m > 1.02 ? rgb.map((c) => (c / m) * 1.02) : rgb; };
    const paint = (raw, mask, rgb = expose(raw)) => `<g${mask ? ` mask="url(#${mask})"` : ""}>` + f.parts.map((p) => `<path fill="${css(look(tone[p.tone].map((c, i) => c * rgb[i])))}" d="${p.d}"/>`).join("") + "</g>";
    const flash = lamps.find((l) => l.flash);
    if (flash && scene.piece && who.main) out.push(`<path fill="#000" opacity=".28" transform="translate(${n1(-0.07 * cam.k / 3)} ${n1(0.05 * cam.k / 3)})" d="${f.d}"/>`);
    if (poses[who.pose]?.rig === "lie" && (shot.elevation_deg || 0) > 20) out.push(`<path fill="#000" opacity=".22" transform="translate(${n1(0.05 * cam.k / f.z)} ${n1(0.04 * cam.k / f.z)})" d="${f.d}"/>`);
    out.push(paint(scene.ambient));
    const sum = [...scene.ambient];
    for (const [i, l] of lamps.entries()) {
      const rgb = sum.map((a, c) => (l.to > 0.72 ? a : scene.ambient[c]) + l.colour[c] * l.power * near);
      if (l.to > 0.72 && !l.bars) { out.push(paint(rgb)); rgb.forEach((v, c) => { sum[c] = v; }); continue; }
      const m = `${id}m${who.n}-${i}`;
      const ly = l.y * 0.35, flat = Math.hypot(l.x, ly) || 1; // mostly sideways: a light from above still cuts the body in two
      const px = f.d && cam.k / Math.max(f.z, 0.3);
      const t = lerp(0.022, 0.2, clamp((l.to + 1) / 1.7, 0, 1)) * px;
      let hole = `<path fill="#000" transform="translate(${n1((-l.x / flat) * t)} ${n1((ly / flat) * t)})" d="${f.d}"/>`;
      if (l.bars) {
        const c = cam.see([0, 0, eye]), u = c.s;
        hole = Array.from({ length: 14 }, (_, k) => {
          if (l.bars === "shadow_blinds") return `<path fill="#000" d="M${n1(c.x - u)} ${n1(c.y + u * (0.13 * k - 0.6 + 0.1))}l${n1(u * 2)} ${n1(-u * 0.18)}v${n1(u * 0.062)}l${n1(-u * 2)} ${n1(u * 0.18)}z"/>`;
          if (l.bars === "shadow_window") return k > 3 ? "" : `<path fill="#000" d="M${n1(c.x - u)} ${n1(c.y + u * (0.5 * k - 0.62))}l${n1(u * 2)} ${n1(-u * 0.12)}v${n1(u * 0.06)}l${n1(-u * 2)} ${n1(u * 0.12)}z${k ? "" : `M${n1(c.x + u * 0.05)} ${n1(c.y - u)}h${n1(u * 0.055)}v${n1(u * 3)}h${n1(-u * 0.055)}z`}"/>`;
          const a = k * 1.7; return `<path fill="#000" transform="translate(${n1(c.x + u * 0.32 * Math.cos(a))} ${n1(c.y + u * (0.09 * k - 0.35))}) rotate(${n1(k * 47)})" d="M0 ${n1(-u * 0.13)}L${n1(u * 0.035)} 0L0 ${n1(u * 0.13)}L${n1(-u * 0.035)} 0Z"/>`;
        }).join("");
      }
      defs.push(`<mask id="${m}" maskUnits="userSpaceOnUse" x="${-w}" y="${-h}" width="${w * 3}" height="${h * 3}"><path fill="#fff" d="${f.d}"/>${hole}</mask>`);
      out.push(paint(rgb, m));
    }
    const seen = Math.max(luma(sum), 0.3);
    const words = { ink: [0.09, 0.07, 0.09], white: [0.97, 0.95, 0.92].map((c) => c * clamp(seen + 0.25, 0.4, 1)), lip: [0.72, 0.24, 0.28], blood: [0.62, 0.08, 0.08], bruise: [0.38, 0.2, 0.42], dirt: [0.34, 0.24, 0.16], burn: [0.55, 0.24, 0.17] };
    if (f.features.length && cam.k / f.z * 0.2 > 9) out.push(marksOf(f.features, (c) => css(look(words[c]))));
  }
  // A lamp that is in the frame shows as a disc.
  for (const l of lamps) {
    if (!l.pos || l.flash || l.to > -0.4) continue;
    const p = cam.see(l.pos);
    if (p.z > 0.4 && p.x > 0 && p.x < w && p.y > 0 && p.y < h) out.splice(1, 0, `<circle cx="${n1(p.x)}" cy="${n1(p.y)}" r="${n1(Math.max(4, 0.14 * p.s))}" fill="${css(look(l.colour))}"/>`);
  }
  if (["rain", "thunder", "drizzle", "hurricane"].includes(light.weather) && !scene.piece) {
    const n = light.weather === "drizzle" ? 26 : 54;
    out.push(`<path stroke="${css(look(mix(scene.sky.sky, [1, 1, 1], 0.45)))}" stroke-width="${n1(h / 190)}" d="${Array.from({ length: n }, (_, i) => `M${n1(w * 1.1 * rnd(i + 0.3))} ${n1(h * 1.2 * rnd(i * 7 + 0.9) - h * 0.15)}l${n1(-h * 0.03)} ${n1(h * 0.13)}`).join("")}"/>`);
  }
  let body = out.join("");
  const roll = shot.roll_deg || 0;
  if (roll) body = `<g transform="rotate(${n1(-roll)} ${w / 2} ${h / 2})">${body}</g>`;
  if (shot.fisheye?.circular) {
    defs.push(`<clipPath id="${id}c"><circle cx="${w / 2}" cy="${h / 2}" r="${h * 0.48}"/></clipPath>`);
    body = `<path fill="#08090b" d="M0 0h${w}v${h}h${-w}z"/><g clip-path="url(#${id}c)">${body}</g>`;
  }
  return `<svg viewBox="0 0 ${w} ${h}" preserveAspectRatio="xMidYMid slice" aria-hidden="true" focusable="false"><defs>${defs.join("")}</defs>${body}</svg>`;
}

const marksOf = (list, colour) => list.map((f) => f.line
  ? `<path fill="none" stroke="${colour(f.cls)}" stroke-width="${n1(f.wide)}" stroke-linecap="round" stroke-linejoin="round" d="${f.d}"/>`
  : `<path fill="${colour(f.cls)}" d="${f.d}"/>`).join("");

/** A pose alone, in the colours of its tile (CSS classes f-top, f-skin...). */
export function poseTile(who, w = 160, h = 160) {
  const pose = poses[who.pose] || poses.none;
  const low = pose.rig === "lie", ground = pose.rig === "sit" || pose.rig === "kneel";
  const shot = low ? { focal_mm: 50, distance_m: 4.1, azimuth_deg: 62, elevation_deg: 24, aim: "body", aim_up_m: 0.12 }
    : ground ? { focal_mm: 50, distance_m: pose.later ? 3.8 : pose.rig === "kneel" ? 3.5 : 3, azimuth_deg: pose.id === "yoga" ? 20 : -38, elevation_deg: 6, aim: "body", aim_up_m: pose.rig === "kneel" ? 0 : 0.02 }
    : { focal_mm: 50, distance_m: 4.6, azimuth_deg: pose.wall ? 48 : /^aim|^point/.test(pose.id) ? -50 : 24, elevation_deg: 4, aim: "body", aim_up_m: pose.mid ? 0 : 0.14 };
  const cam = camera(shot, pose, w, h);
  const f = figure(cam, who, false);
  const wall = pose.wall && pose.id !== "lean_left" ? `<path class="f-wall" d="${hull(cam, [[[-0.7, -0.3, 0], 0], [[0.7, -0.3, 0], 0], [[0.7, -0.3, 2.1], 0], [[-0.7, -0.3, 2.1], 0]])}"/>`
    : pose.wall ? `<path class="f-wall" d="${hull(cam, [[[-0.43, -0.6, 0], 0], [[-0.43, 0.6, 0], 0], [[-0.43, 0.6, 2.1], 0], [[-0.43, -0.6, 2.1], 0]])}"/>` : "";
  return `<svg viewBox="0 0 ${w} ${h}" aria-hidden="true" focusable="false">${wall}${f.parts.map((p) => `<path class="f-${p.tone}" d="${p.d}"/>`).join("")}</svg>`;
}

/** A face alone, same colours. */
export function faceTile(face, marks = [], w = 160, h = 160, { short, plain = false } = {}) {
  const cam = camera({ focal_mm: 135, distance_m: plain ? 3.3 : 2.45, azimuth_deg: -14, elevation_deg: 0, aim: "eyes", aim_up_m: -0.015 }, poses.none, w, h);
  const f = figure(cam, { pose: "none", face, marks, short }, !plain);
  return `<svg viewBox="0 0 ${w} ${h}" aria-hidden="true" focusable="false">${f.parts.map((p) => `<path class="f-${p.tone}" d="${p.d}"/>`).join("")}${f.features.map((x) => `<path class="m-${x.cls}${x.line ? " m-line" : ""}"${x.line ? ` stroke-width="${n1(x.wide)}"` : ""} d="${x.d}"/>`).join("")}</svg>`;
}

/** The colour of the sky for each hour, midnight to midnight. */
export const dayStrip = () => `<svg viewBox="0 0 48 1" preserveAspectRatio="none" aria-hidden="true" shape-rendering="crispEdges">${Array.from({ length: 48 }, (_, i) => `<path fill="${css(skyOf({ hour: i / 2 + 0.25, weather: "sun" }).sky)}" d="M${i} 0h1v1h-1z"/>`).join("")}</svg>`;

/** People seen from above, the subject in the middle, the camera below. */
export function planTile(people, w = 160, h = 110) {
  const far = Math.max(1.4, ...people.map((p) => Math.hypot(p.right_m, p.front_m)));
  const mid = people.length ? (Math.max(0, ...people.map((p) => p.front_m)) + Math.min(0, ...people.map((p) => p.front_m))) / 2 : 0;
  const k = Math.min(h * 0.36 / Math.max(0.7, far * 0.75), 34);
  // From the camera, the right of someone who faces it is on the left.
  const spot = (r, f, turn, cls) => {
    const x = w / 2 - r * k, y = h / 2 + (f - mid) * k;
    return `<g transform="translate(${n1(x)} ${n1(y)}) rotate(${n1(-turn)})" class="${cls}"><circle r="9"/><path d="M-6 9L0 17L6 9Z"/></g>`;
  };
  return `<svg viewBox="0 0 ${w} ${h}" aria-hidden="true" focusable="false">${people.map((p) => spot(p.right_m, p.front_m, p.turn_deg || 0, "f-top")).join("")}${spot(0, 0, 0, "f-main")}</svg>`;
}

/* SPDX-License-Identifier: GPL-3.0-or-later
   Hero optics: the focal and aperture buttons drive the hero photo (WebGL2) and the ShutterSix iris logo (SVG).
   The photo is one capture. Tele crops it, wide extends its background plate, aperture blurs what is off the focus plane.
   Without WebGL2 the plain <img> stays visible. */
window.HeroOptics = (() => {
  const media = new URL("./media/", document.currentScript.src);

  /* ---------- Photo ---------- */
  // ponytail: scale is true to 50 mm from 50 to 300 mm; beyond that range the capture has no more pixels or scene to show.
  const ZOOM = { 12: 0.5, 24: 0.63, 35: 0.8, 50: 1, 85: 1.7, 135: 2.7, 300: 6, 600: 9 };
  const HD_FROM = 1.5;

  const VERT = `#version 300 es
in vec2 a; void main() { gl_Position = vec4(a, 0., 1.); }`;
  const FRAG = `#version 300 es
precision highp float;
uniform sampler2D uImg, uPlate, uMask;
uniform float uRes, uZoom, uBlur, uSharp, uBarrel;
out vec4 o;
const vec2 FACE = vec2(.632, .425);
const vec3 LUMA = vec3(.3, .59, .11);

vec2 hexDisc(int i, int n) {
  float r = sqrt((float(i) + .5) / float(n)), t = float(i) * 2.3999632;
  float a = mod(t, 1.0471976) - .5235988;
  return r * vec2(cos(t), sin(t)) * mix(1., .866 / cos(a), .85);
}
float wallBase(float x) { return .311 + .17 * x; }
// The photo carries its watermark: the scene under it comes from the plate.
float inMark(vec2 q) { return smoothstep(.30, .27, q.x) * smoothstep(.915, .93, q.y); }
vec3 scene(vec2 q, float l) {
  float car = smoothstep(.0, .05, textureLod(uMask, q, 4.).r);
  float outside = 1. - smoothstep(0., .06, q.x) * smoothstep(0., .06, q.y);
  return mix(textureLod(uImg, q, l).rgb, textureLod(uPlate, (q + 1.) * .5, max(0., l - 1.)).rgb, max(max(car, outside), inMark(q)));
}
float cocCar(vec2 q) { return .6 * smoothstep(.52, .05, q.x) + .18 * smoothstep(.82, 1., q.x); }
float cocScene(vec2 q) { return mix(1., .4, clamp((q.y - wallBase(q.x)) * 1.6, 0., 1.)); }

void main() {
  vec2 p = vec2(gl_FragCoord.x, uRes - gl_FragCoord.y) / uRes;
  vec2 r = p * 2. - 1.;
  vec2 b = .5 + .5 * r * (1. - uBarrel * (2. - dot(r, r)));
  float h = .5 / uZoom;
  vec2 q = uZoom < 1. ? 1. - (1. - b) / uZoom : clamp(FACE, h, 1. - h) + (b - .5) / uZoom;
  float texel = 1. / float(textureSize(uImg, 0).x);
  float lod = max(0., log2(1. / (uRes * uZoom) / texel));

  float rc = uBlur * cocCar(q), rs = uBlur * cocScene(q);
  vec4 car = vec4(0.);
  if (rc < texel) { car = vec4(textureLod(uImg, q, lod).rgb, texture(uMask, q).r); car.rgb *= car.a; }
  else {
    float l = max(lod, log2(rc / texel / 5.));
    for (int i = 0; i < 56; i++) {
      vec2 u = q + hexDisc(i, 56) * rc; float m = textureLod(uMask, u, max(0., l - 1.)).r;
      car += vec4(textureLod(uImg, u, l).rgb * m, m);
    }
    car /= 56.;
  }
  vec3 far = vec3(0.);
  if (rs < texel) far = scene(q, lod);
  else {
    float l = max(lod, log2(rs / texel / 6.)), w = 0.;
    for (int i = 0; i < 80; i++) {
      vec3 t = scene(q + hexDisc(i, 80) * rs, l); float k = .2 + 3. * pow(dot(t, LUMA), 4.);
      far += t * k; w += k;
    }
    far /= w;
  }
  vec3 c = far * (1. - car.a) + car.rgb;
  c += (c - textureLod(uImg, q, lod + 1.6).rgb) * uSharp * car.a;
  c += (fract(sin(dot(gl_FragCoord.xy, vec2(12.9898, 78.233))) * 43758.5453) - .5) / 128.;

  // Official watermark, fixed in the frame at every focal length.
  vec3 mark = textureLod(uImg, p, max(0., log2(1. / uRes / texel))).rgb;
  float logo = step(p.x, .0688) * step(.9312, p.y);
  float text = step(.075, p.x) * step(p.x, .268) * step(.945, p.y) * step(p.y, .985) * smoothstep(.5, .78, min(mark.r, min(mark.g, mark.b)));
  o = vec4(mix(c, mark, max(logo, text)), 1.);
}`;

  const photo = document.getElementById("hero-photo");
  const view = document.getElementById("hero-optics");
  let gl = null;
  let uni = null;
  let hdState = "none";
  const now = { zoom: 0, blur: 0, sharp: 0, barrel: 0 };
  let drawn = "";

  function loadImage(name) {
    const img = new Image();
    img.src = new URL(name, media).href;
    return img.decode().then(() => img);
  }

  function upload(unit, img) {
    gl.activeTexture(gl.TEXTURE0 + unit);
    gl.bindTexture(gl.TEXTURE_2D, gl.createTexture());
    gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE, img);
    gl.generateMipmap(gl.TEXTURE_2D);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR_MIPMAP_LINEAR);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
  }

  async function initPhoto() {
    const ctx = view.getContext("webgl2", { alpha: false, antialias: false });
    if (!ctx) return;
    const [plate, mask] = await Promise.all([loadImage("hero-lucia-plate.webp"), loadImage("hero-lucia-mask.webp"), photo.decode()]);
    gl = ctx;
    const prog = gl.createProgram();
    [[gl.VERTEX_SHADER, VERT], [gl.FRAGMENT_SHADER, FRAG]].forEach(([type, src]) => {
      const s = gl.createShader(type);
      gl.shaderSource(s, src);
      gl.compileShader(s);
      gl.attachShader(prog, s);
    });
    gl.linkProgram(prog);
    if (!gl.getProgramParameter(prog, gl.LINK_STATUS)) throw new Error(gl.getProgramInfoLog(prog));
    gl.useProgram(prog);
    gl.bindBuffer(gl.ARRAY_BUFFER, gl.createBuffer());
    gl.bufferData(gl.ARRAY_BUFFER, new Float32Array([-1, -1, 3, -1, -1, 3]), gl.STATIC_DRAW);
    const loc = gl.getAttribLocation(prog, "a");
    gl.enableVertexAttribArray(loc);
    gl.vertexAttribPointer(loc, 2, gl.FLOAT, false, 0, 0);
    upload(0, photo);
    upload(1, plate);
    upload(2, mask);
    uni = {};
    ["uImg", "uPlate", "uMask", "uRes", "uZoom", "uBlur", "uSharp", "uBarrel"].forEach((n) => { uni[n] = gl.getUniformLocation(prog, n); });
    gl.uniform1i(uni.uImg, 0);
    gl.uniform1i(uni.uPlate, 1);
    gl.uniform1i(uni.uMask, 2);
    view.addEventListener("webglcontextlost", () => { uni = null; view.classList.remove("is-live"); });
  }

  function stepPhoto(mm, fstop, ease) {
    if (!uni) return;
    const zoom = Math.log(ZOOM[mm]);
    const open = (1 / fstop - 1 / 8) / (1 / 1.4 - 1 / 8);
    const goal = {
      zoom,
      blur: 0.026 * open * Math.min(2, Math.max(0.5, Math.sqrt(mm / 50))),
      sharp: fstop >= 8 ? 0.45 : 0,
      barrel: mm < 24 ? 0.09 : (mm < 35 ? 0.04 : 0)
    };
    for (const k in goal) {
      now[k] += (goal[k] - now[k]) * ease;
      if (Math.abs(goal[k] - now[k]) < 1e-4) now[k] = goal[k];
    }
    if (hdState === "none" && zoom > Math.log(HD_FROM)) {
      hdState = "loading";
      loadImage("hero-lucia-2160.jpg").then((img) => { if (uni) { upload(0, img); hdState = "ready"; } }, () => {});
    }
    const res = Math.round(view.clientWidth * Math.min(window.devicePixelRatio || 1, 2));
    const key = [res, hdState, now.zoom, now.blur, now.sharp, now.barrel].join();
    if (!res || key === drawn) return;
    drawn = key;
    if (view.width !== res) { view.width = res; view.height = res; }
    gl.viewport(0, 0, res, res);
    gl.uniform1f(uni.uRes, res);
    gl.uniform1f(uni.uZoom, Math.exp(now.zoom));
    gl.uniform1f(uni.uBlur, now.blur);
    gl.uniform1f(uni.uSharp, now.sharp);
    gl.uniform1f(uni.uBarrel, now.barrel);
    gl.drawArrays(gl.TRIANGLES, 0, 3);
    view.classList.add("is-live");
  }

  /* ---------- Iris logo ---------- */
  // Same construction as assets/logo.png: disc radius 141, slit 10, hexagon apothem 48 at f/2.8.
  const APOTHEM = { 1.4: 86, 2.8: 48, 8: 18 };
  const R = 141;
  const SLIT = 5;
  const blade = document.getElementById("iris-blade");
  const blades = document.getElementById("iris-blades");
  const dot = document.getElementById("iris-dot");
  const logo = { a: 0, turn: -150, dot: -225 };
  let nextClick = 0;

  function bladePath(a) {
    const e0 = a + SLIT;
    const e1 = a - SLIT;
    const t = Math.sqrt(R * R - e1 * e1);
    const n = (v) => v.toFixed(2);
    return "M" + n(-e0) + " " + n((e1 - e0 / 2) / 0.8660254) +
      "L" + n(-e0) + " " + n(-Math.sqrt(R * R - e0 * e0)) +
      "A" + R + " " + R + " 0 0 0 " + n(-e1 / 2 - t * 0.8660254) + " " + n(e1 * 0.8660254 - t / 2) + "Z";
  }

  function stepLogo(time, mm, fstop, ease, still) {
    const ring = -45 + Math.log2(mm / 50) * 30;
    logo.a += (APOTHEM[fstop] - logo.a) * ease;
    logo.turn += (0 - logo.turn) * ease;
    logo.dot += (ring - logo.dot) * ease;

    // Every few seconds the shutter fires: blades close, then open again.
    let shut = 0;
    if (!still) {
      if (!nextClick) nextClick = time + 4200;
      const dt = time - nextClick;
      if (dt > 620) nextClick = time + 5200;
      else if (dt > 0) shut = dt < 130 ? dt / 130 : (dt < 190 ? 1 : Math.pow(1 - (dt - 190) / 430, 3));
    }
    const a = logo.a * (1 - shut);
    blade.setAttribute("d", bladePath(a));
    blades.setAttribute("transform", "rotate(" + (logo.turn + (a - 48) * 0.6).toFixed(2) + ")");
    dot.setAttribute("transform", "rotate(" + logo.dot.toFixed(2) + ")");
  }

  // Draw the closed iris before the first paint, so the opening does not flash.
  if (!window.matchMedia("(prefers-reduced-motion: reduce)").matches) stepLogo(0, 50, 2.8, 0, true);
  initPhoto().catch((e) => console.warn("Hero optics: static photo kept.", e));

  return {
    step(time, mm, fstop, still) {
      stepPhoto(mm, fstop, still ? 1 : 0.09);
      stepLogo(time, mm, fstop, still ? 1 : 0.07, still);
    }
  };
})();

#!/usr/bin/env node
import { writeFileSync } from 'node:fs';
import { join, resolve } from 'node:path';
import { DELTA_TIME, INVALID_WEBGPU, decodePng, openPage, run, serve, sleep } from './harness.mjs';

const USAGE = `Checks a rough transmissive shape in the browser build in headless Chrome, where
the render runs on the main thread and compile outcomes arrive after the frame.

  node test/integration/web/transmission.mjs [options] <bin dir>

<bin dir> holds boxrun.html, .js and .wasm, e.g.
.bake/local_env/<env>/wasm32-Emscripten/debug/bin, or under <output_dir>/local_env when
bake3's bake.json sets output_dir; "$(tools/integration.py local-env --env <env>)" prints the
local env folder either way. The page is served on a free localhost port and opened with
test/integration/web/transmission.flecs, which the page preloads from the same server
(?preload=), at a fixed delta of 1/60 s. At frame 30 the scene shows a rough, fully transmissive
glass in front of a bright flat wall, which requests etc/shaders/transmission.wgsl. From frame
120 to 150 a blue cover hides the glass, and at frame 180 the surface goes from half to full
resolution, which makes the snapshot anew.

The check holds the animation frames of the page and runs them one at a time, with a screenshot
after each, and it records in the page in which frame the transmission shader was created, its
compile outcome arrived and its first compute pipeline was created. Every frame from the wall on
must show the wall, the tinted glass or the cover at the center: the wall until the glass is
first drawn, which waits for the pipelines, never black or another color, the glass in every
frame after the cover moves away and through the change of the render size, and the log has
no error, no invalid WebGPU object and no destroyed object used in a submit. Exits 0 on a pass,
1 on a failure and 2 when Chrome or the page cannot start.`;

const SCENE = '/test/integration/web/transmission.flecs';
const TIMEOUT_MS = 90000;
// Frames the check runs: past the last change of the scene at frame 180
const FRAMES = 230;
// How far a channel of the center may be from the color it is classified as
const TOLERANCE = 6;
// The center of the emissive wall and of the cover, as the frames before the glass show them
const WALL = [235, 205, 120];
const COVER = [40, 90, 230];
// The frame of the scene that moves the cover in front of the glass, and the one that changes the
// render size
const HIDE = 120, FULL = 180;

// Runs in the page before its scripts. It holds the callbacks of requestAnimationFrame, which
// drive the main loop of emscripten, until the check runs them with __box.advance(), so each
// screenshot shows one known frame. It counts the frames the canvas renders and records the
// frame (__box.frame, the advances so far) in which the transmission shader module was created,
// its compile outcome arrived and the first compute pipeline with it was created.
const INSTRUMENT = `(() => {
  const raf = window.requestAnimationFrame.bind(window);
  const held = [];
  const box = window.__box = { frame: 0, canvas: 0, drawn: -1, module: -1, compiled: -1,
    pipeline: -1 };
  window.requestAnimationFrame = (cb) => { held.push(cb); return held.length; };
  // Runs the held callbacks in an animation frame of the browser and resolves two animation
  // frames later, once the canvas presented what they rendered
  box.advance = () => new Promise((resolve) => raf((t) => {
    box.frame++;
    for (const cb of held.splice(0)) {
      try { cb(t); } catch (err) { console.error('frame callback failed: ' + err); }
    }
    raf(() => raf(() => resolve({ frame: box.frame, drawn: box.drawn })));
  }));
  if (!window.GPUDevice) return;
  const modules = new WeakSet();
  const createShaderModule = GPUDevice.prototype.createShaderModule;
  GPUDevice.prototype.createShaderModule = function (desc) {
    const module = createShaderModule.call(this, desc);
    if (/transmission\\.wgsl/.test((desc && desc.label) || '')) {
      modules.add(module);
      if (box.module < 0) box.module = box.frame;
      module.getCompilationInfo().then(() => {
        if (box.compiled < 0) box.compiled = box.frame;
      });
    }
    return module;
  };
  for (const name of ['createComputePipeline', 'createComputePipelineAsync']) {
    const create = GPUDevice.prototype[name];
    GPUDevice.prototype[name] = function (desc) {
      if (box.pipeline < 0 && desc && desc.compute && modules.has(desc.compute.module)) {
        box.pipeline = box.frame;
      }
      return create.call(this, desc);
    };
  }
  const getCurrentTexture = GPUCanvasContext.prototype.getCurrentTexture;
  GPUCanvasContext.prototype.getCurrentTexture = function () {
    box.canvas++;
    box.drawn = box.frame;
    return getCurrentTexture.call(this);
  };
})();`;

// The color at the center of the image, where the glass is centered: the mean of its 3x3 pixels
function center(image) {
  const cx = Math.floor(image.width / 2), cy = Math.floor(image.height / 2);
  const sum = [0, 0, 0];
  for (let y = cy - 1; y <= cy + 1; y++) {
    for (let x = cx - 1; x <= cx + 1; x++) {
      image.pixel(x, y).forEach((v, c) => { sum[c] += v; });
    }
  }
  return sum.map((v) => v / 9);
}

const rgb = (c) => (c ? c.map((v) => v.toFixed(0)).join(',') : 'none');

const near = (a, b) => a.every((v, c) => Math.abs(v - b[c]) <= TOLERANCE);

async function main(opts) {
  const server = await serve(opts.dir, [SCENE]);
  let status = 2;
  let page = null;
  try {
    page = await openPage(opts);
    const { send, evaluate, log } = page;
    const shot = async (frame) => {
      const r = await send('Page.captureScreenshot', { format: 'png' });
      const png = Buffer.from(r.result.data, 'base64');
      if (opts.out) writeFileSync(join(opts.out, `transmission_${frame}.png`), png);
      return decodePng(png);
    };
    await send('Page.addScriptToEvaluateOnNewDocument', { source: INSTRUMENT });
    // The viewport of the scene's 640x480 surface, so the canvas shows it unscaled; headless
    // Chrome leaves less than the window size to the page
    await send('Emulation.setDeviceMetricsOverride',
      { width: 640, height: 480, deviceScaleFactor: 1, mobile: false });
    const port = server.address().port;
    const hash = encodeURIComponent(`--delta-time ${DELTA_TIME} ${SCENE}`);
    await send('Page.navigate',
      { url: `http://127.0.0.1:${port}/boxrun.html?preload=${SCENE}#${hash}` });
    for (let i = 0; i < 100 && !(await evaluate('!!(window.Module && Module.FS)')); i++) {
      await sleep(200);
    }
    if (!(await evaluate('!!(window.Module && Module.FS)'))) throw new Error('page did not start');
    if (!(await evaluate('!!(window.__box && window.GPUDevice)'))) {
      throw new Error('the page was not instrumented');
    }

    // One screenshot per frame, each labeled with the frame the canvas rendered last
    const shots = [];
    const deadline = Date.now() + TIMEOUT_MS;
    let box = null;
    while (shots.length < FRAMES && Date.now() < deadline) {
      const step = await evaluate('window.__box.advance()');
      if (!step) throw new Error('the page stopped running frames');
      const image = await shot(step.frame);
      shots.push({ frame: step.frame, drawn: step.drawn, color: center(image) });
      box = await evaluate('({...window.__box})');
    }
    if (!box) throw new Error('no frame ran');

    // The glass is the color the center settles on before the cover moves in. Each frame from
    // the first that shows the wall is the wall, the glass or the cover
    const wall = shots.findIndex((s) => near(s.color, WALL));
    const settled = shots.filter((s) => s.drawn < HIDE - 5);
    const glass = settled.length ? settled[settled.length - 1].color : null;
    const kinds = shots.map((s, i) => {
      if (wall < 0 || i < wall) return '-';
      if (near(s.color, WALL)) return 'W';
      if (near(s.color, COVER)) return 'C';
      return glass && near(s.color, glass) ? 'G' : '?';
    });
    const first = kinds.indexOf('G');
    const covered = kinds.indexOf('C');
    const shown = covered < 0 ? -1 : kinds.indexOf('G', covered);
    const after = shown < 0 ? [] : kinds.slice(shown);
    const resized = shots.length && shots[shots.length - 1].drawn > FULL + 10;
    const problems = [];
    if (wall < 0) problems.push('the wall never showed');
    if (box.module < 0 || box.pipeline < box.module) {
      problems.push('the transmission shader or its compute pipelines were not created');
    }
    if (!glass || near(glass, WALL) || glass[1] > WALL[1] - 20) {
      problems.push('the glass does not lower the green of the wall');
    }
    if (kinds.includes('?')) problems.push('a frame shows neither the wall, the glass nor the cover');
    if (first < 0 || kinds.slice(first).includes('W')) {
      problems.push('the wall shows again after the glass did');
    }
    if (first >= 0 && box.pipeline >= 0 && shots[first].drawn < box.pipeline) {
      problems.push('the glass was drawn before the pipelines of the snapshot existed');
    }
    if (covered < 0) problems.push('the cover never hid the glass');
    if (shown < 0 || after.includes('C') || after.length < 20) {
      problems.push('the glass did not show in every frame after the cover moved away');
    }
    if (!resized) problems.push(`the check stopped before frame ${FULL + 10}`);
    const errors = log.filter((l) => /error/i.test(l));
    const invalid = log.filter((l) => INVALID_WEBGPU.test(l));
    if (errors.length) problems.push(`${errors.length} errors`);
    if (invalid.length) problems.push(`${invalid.length} invalid WebGPU objects`);
    console.log(`frames: ${box.frame}, canvas frames: ${box.canvas}, screenshots: ${shots.length}`);
    console.log(`transmission.wgsl created in frame ${box.module}, compiled after frame ` +
      `${box.compiled}, first compute pipeline created in frame ${box.pipeline}`);
    console.log(`center: wall ${rgb(WALL)}, glass ${rgb(glass)}, cover ${rgb(COVER)}; ` +
      `frames (W wall, G glass, C cover, ? other): ${kinds.join('')}`);
    console.log(`errors: ${errors.length}, invalid WebGPU objects: ${invalid.length}`);
    status = problems.length ? 1 : 0;
    if (status) {
      console.log(`FAIL: ${problems.join('; ')}`);
      console.log(shots.map((s) => `frame ${s.frame} drawn ${s.drawn} center ${rgb(s.color)}`)
        .join('\n'));
      console.log(log.join('\n'));
    }
  } catch (err) {
    if (page) console.log(page.log.join('\n'));
    throw err;
  } finally {
    if (page) await page.close();
    server.close();
  }
  return status;
}

run(USAGE, main);

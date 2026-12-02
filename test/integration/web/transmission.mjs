#!/usr/bin/env node
import { writeFileSync } from 'node:fs';
import { join, resolve } from 'node:path';
import { DELTA_TIME, decodePng, openPage, run, serve, sleep } from './harness.mjs';

const USAGE = `Checks a rough transmissive shape in the browser build in headless Chrome, where
the render runs on the main thread and compile outcomes arrive after the frame.

  node test/integration/web/transmission.mjs [options] <bin dir>

<bin dir> holds boxrun.html, .js and .wasm, e.g.
.bake/local_env/<env>/wasm32-Emscripten/debug/bin, or under <output_dir>/local_env when
bake3's bake.json sets output_dir; "$(tools/integration.py local-env --env <env>)" prints the
local env folder either way. The page is served on a free localhost port and opened with
test/integration/web/transmission.flecs, which the page preloads from the same server
(?preload=), at a fixed delta of 1/60 s. At frame 30 the scene shows a rough, fully transmissive
glass in front of a bright flat wall, which requests etc/shaders/transmission.wgsl.

The check holds the animation frames of the page and runs them one at a time, with a screenshot
after each, and it records in the page in which frame the transmission shader was created, its
compile outcome arrived and its downsample pipeline was created. It passes when frames were
drawn with the glass before that pipeline existed, the center of the glass is never black and
never darker than its steady value (per channel, within a tolerance), the image becomes steady
and the log has no error and no invalid WebGPU object. Exits 0 on a pass, 1 on a failure and 2
when Chrome or the page cannot start.`;

const SCENE = '/test/integration/web/transmission.flecs';
const TIMEOUT_MS = 90000;
const MAX_FRAMES = 400;
// Frames after the pipeline exists whose centers must agree for the image to be steady
const STEADY_FRAMES = 10;
const STEADY_TOLERANCE = 2;
// How much darker than its steady value a channel of the center may be
const TOLERANCE = 6;
// The largest channel of a center at or below this is black
const BLACK = 40;

// Runs in the page before its scripts. It holds the callbacks of requestAnimationFrame, which
// drive the main loop of emscripten, until the check runs them with __box.advance(), so each
// screenshot shows one known frame. It counts the frames the canvas renders and records the
// frame (__box.frame, the advances so far) in which the transmission shader module was created,
// its compile outcome arrived and the first render pipeline with it was created.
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
  const createRenderPipeline = GPUDevice.prototype.createRenderPipeline;
  GPUDevice.prototype.createRenderPipeline = function (desc) {
    if (box.pipeline < 0 && desc && desc.fragment && modules.has(desc.fragment.module)) {
      box.pipeline = box.frame;
    }
    return createRenderPipeline.call(this, desc);
  };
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

async function main(opts) {
  const server = await serve(opts.dir, [SCENE]);
  let status = 2;
  let page = null;
  try {
    page = await openPage(opts);
    const { send, evaluate, waitFor, log } = page;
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
    let box = null, steady = false;
    while (!steady && Date.now() < deadline) {
      const step = await evaluate('window.__box.advance()');
      if (!step) throw new Error('the page stopped running frames');
      const image = await shot(step.frame);
      shots.push({ frame: step.frame, drawn: step.drawn, color: center(image) });
      box = await evaluate('({...window.__box})');
      const after = box.pipeline >= 0 ? shots.filter((s) => s.drawn >= box.pipeline) : [];
      if (after.length >= STEADY_FRAMES) {
        const last = after.slice(-STEADY_FRAMES);
        steady = [0, 1, 2].every((c) => {
          const values = last.map((s) => s.color[c]);
          return Math.max(...values) - Math.min(...values) <= STEADY_TOLERANCE;
        });
      }
      if (step.frame >= MAX_FRAMES) break;
    }
    if (!box) throw new Error('no frame ran');

    // The glass is drawn from the frame that created the transmission shader; the frames drawn
    // before the one that created the downsample pipeline sampled the snapshot without it
    const shape = box.module >= 0 ? shots.filter((s) => s.drawn >= box.module) : [];
    const before = shape.filter((s) => box.pipeline < 0 || s.drawn < box.pipeline);
    const background = shots.filter((s) => s.drawn >= 0 && s.drawn < box.module).pop();
    const target = steady ? shots[shots.length - 1].color : null;
    const darker = target ? shape.filter((s) => s.color.some((v, c) => v < target[c] - TOLERANCE))
      : [];
    const black = shape.filter((s) => Math.max(...s.color) <= BLACK);
    // The glass lowers the green of the wall: a frame before the pipeline that does not show it
    // proves nothing
    const unseen = background ? before.filter((s) => s.color[1] > background.color[1] - 20) : [];
    const errors = log.filter((l) => /error/i.test(l));
    const invalid = log.filter((l) =>
      /Invalid (ShaderModule|RenderPipeline|CommandBuffer|Buffer|BindGroup|Texture)/.test(l));
    console.log(`frames: ${box.frame}, canvas frames: ${box.canvas}, screenshots: ${shots.length}`);
    console.log(`transmission.wgsl created in frame ${box.module}, compiled after frame ` +
      `${box.compiled}, downsample pipeline created in frame ${box.pipeline}`);
    console.log(`frames with the glass before the pipeline: ${before.length}` +
      (before.length ? ` (${before.map((s) => s.drawn).join(', ')})` : '') +
      `, not showing the glass: ${unseen.length}`);
    console.log(`center: wall ${rgb(background && background.color)}, first frame ` +
      `${rgb(shape.length ? shape[0].color : null)}, steady ${rgb(target)}`);
    console.log(`darker than steady: ${darker.length}, black: ${black.length}, steady: ${steady}`);
    console.log(`errors: ${errors.length}, invalid WebGPU objects: ${invalid.length}`);
    status = box.module >= 0 && box.pipeline > box.module && before.length && background &&
      !unseen.length && steady && !darker.length && !black.length && !errors.length &&
      !invalid.length ? 0 : 1;
    if (status) {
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

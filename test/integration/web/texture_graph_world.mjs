#!/usr/bin/env node
import { writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { DELTA_TIME, decodePng, openPage, run, serve, sleep } from './harness.mjs';

const USAGE = `Checks TextureGraph on DomainWorld in the browser build in headless Chrome: the
programs of a graph of ridged noise, a blur and a slope evaluated over a window a million meters
from the origin with an apron, and the GraphFloat (r32float) and GraphFloat4 (rgba32float) images
it stores, which no material may sample with filtering.

  node test/integration/web/texture_graph_world.mjs [options] <bin dir>

<bin dir> holds boxrun.html, .js and .wasm, e.g.
.bake/local_env/<env>/wasm32-Emscripten/debug/bin, or under <output_dir>/local_env when
bake3's bake.json sets output_dir; "$(tools/integration.py local-env --env <env>)" prints the
local env folder either way. The page is served on a free localhost port and opened with
test/integration/web/texture_graph_world.flecs, which the page preloads from the same server
(?preload=), at a fixed delta of 1/60 s. The check takes screenshots until the left quad shows a
red pattern of the noise and the middle and right quads, which name the float images, show the
white default of their layer, and passes when they do and the log has no error and no invalid
WebGPU object. Exits 0 on a pass, 1 on a failure and 2 when Chrome or the page cannot start.`;

const SCENE = '/test/integration/web/texture_graph_world.flecs';
// Files the page preloads: the scene
const PRELOAD = [SCENE];
const TIMEOUT_MS = 90000;
const SHOT_MS = 250;

// Mean color of the 9x9 pixels around a point
function mean(image, cx, cy) {
  const sum = [0, 0, 0];
  for (let y = cy - 4; y <= cy + 4; y++) {
    for (let x = cx - 4; x <= cx + 4; x++) {
      const p = image.pixel(x, y);
      for (let c = 0; c < 3; c++) sum[c] += p[c] / 81;
    }
  }
  return sum.map(Math.round);
}

const white = ([r, g, b]) => Math.min(r, g, b) > 100 && Math.max(r, g, b) - Math.min(r, g, b) < 30;

// The quads, 2.4 of the units of their size 2 apart at a distance of 6 with a vertical field of
// view of 50 degrees: the left one shows a red pattern, its samples over a grid within it differ,
// and the other two show white
function measure(image) {
  const cx = image.width >> 1, cy = image.height >> 1;
  const unit = image.height / (2 * 6 * Math.tan(25 * Math.PI / 180));
  const left = cx - Math.round(2.4 * unit), right = cx + Math.round(2.4 * unit);
  const step = Math.round(0.3 * unit);
  const samples = [];
  for (let y = -2; y <= 2; y++) {
    for (let x = -2; x <= 2; x++) samples.push(mean(image, left + x * step, cy + y * step));
  }
  const reds = samples.map(([r]) => r);
  const colors = {
    pattern_min: Math.min(...reds), pattern_max: Math.max(...reds),
    heights: mean(image, cx, cy), slopes: mean(image, right, cy)
  };
  const ok = samples.every(([r, g, b]) => r > 2 * g && r > 2 * b) &&
    colors.pattern_max - colors.pattern_min > 30 && white(colors.heights) &&
    white(colors.slopes);
  return { colors, ok };
}

async function main(opts) {
  const server = await serve(opts.dir, PRELOAD);
  let status = 2;
  let page = null;
  try {
    page = await openPage(opts);
    const { send, evaluate, waitFor, log } = page;
    let shots = 0;
    const shot = async () => {
      const r = await send('Page.captureScreenshot', { format: 'png' });
      const png = Buffer.from(r.result.data, 'base64');
      if (opts.out) writeFileSync(join(opts.out, `texture_graph_world_${shots}.png`), png);
      shots++;
      return decodePng(png);
    };
    // The viewport of the scene's 640x480 surface, so the canvas shows it unscaled; headless
    // Chrome leaves less than the window size to the page
    await send('Emulation.setDeviceMetricsOverride',
      { width: 640, height: 480, deviceScaleFactor: 1, mobile: false });
    const port = server.address().port;
    const hash = encodeURIComponent(`--delta-time ${DELTA_TIME} ${SCENE}`);
    const preload = PRELOAD.map((f) => `preload=${encodeURIComponent(f)}`).join('&');
    await send('Page.navigate',
      { url: `http://127.0.0.1:${port}/boxrun.html?${preload}#${hash}` });
    for (let i = 0; i < 100 && !(await evaluate('!!(window.Module && Module.FS)')); i++) {
      await sleep(200);
    }
    if (!(await evaluate('!!(window.Module && Module.FS)'))) throw new Error('page did not start');

    // The quads show their images once the graphs are evaluated
    const deadline = Date.now() + TIMEOUT_MS;
    let last = null;
    while (!(last && last.ok) && Date.now() < deadline) {
      last = measure(await shot());
      if (!last.ok) await sleep(SHOT_MS);
    }
    const errors = log.filter((l) => /error/i.test(l));
    const invalid = log.filter((l) =>
      /Invalid (ShaderModule|RenderPipeline|CommandBuffer|Buffer|BindGroup|Texture)/.test(l));
    console.log(`screenshots: ${shots}, last: ${JSON.stringify(last && last.colors)}`);
    console.log(`quads show the pattern and the defaults: ${!!(last && last.ok)}`);
    console.log(`errors: ${errors.length}, invalid WebGPU objects: ${invalid.length}`);
    status = last && last.ok && !errors.length && !invalid.length ? 0 : 1;
    if (status) console.log(log.join('\n'));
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

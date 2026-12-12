#!/usr/bin/env node
import { writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { DELTA_TIME, decodePng, openPage, run, serve, sleep } from './harness.mjs';

const USAGE = `Checks Terrain in the browser build in headless Chrome: the height graphs of the
tiles evaluated into r32float images, copied into the storage buffer of the grid mesh and read by
the vertex stages of the color, depth and shadow passes.

  node test/integration/web/terrain.mjs [options] <bin dir>

<bin dir> holds boxrun.html, .js and .wasm, e.g.
.bake/local_env/<env>/wasm32-Emscripten/debug/bin, or under <output_dir>/local_env when
bake3's bake.json sets output_dir; "$(tools/integration.py local-env --env <env>)" prints the
local env folder either way. The page is served on a free localhost port and opened with
test/integration/web/terrain.flecs, which the page preloads from the same server (?preload=), at
a fixed delta of 1/60 s. The check takes screenshots until the terrain covers the image without
a magenta pixel of the clear and its green varies with light and shade, and passes when it does
and the log has no error and no invalid WebGPU object. Exits 0 on a pass, 1 on a failure and 2
when Chrome or the page cannot start.`;

const SCENE = '/test/integration/web/terrain.flecs';
// Files the page preloads: the scene
const PRELOAD = [SCENE];
const TIMEOUT_MS = 90000;
const SHOT_MS = 250;

// The terrain fills the image: no pixel is the magenta clear, and the green of the lit and the
// shaded slopes spans a range
function measure(image) {
  let magenta = 0, lo = 255, hi = 0;
  for (let y = 0; y < image.height; y++) {
    for (let x = 0; x < image.width; x++) {
      const [r, g, b] = image.pixel(x, y);
      if (r > 200 && g < 80 && b > 200) magenta++;
      else {
        lo = Math.min(lo, g);
        hi = Math.max(hi, g);
      }
    }
  }
  const colors = { magenta, green_min: lo, green_max: hi };
  return { colors, ok: magenta === 0 && hi - lo > 40 };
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
      if (opts.out) writeFileSync(join(opts.out, `terrain_${shots}.png`), png);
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

    // The terrain shows once the graphs of its tiles are evaluated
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
    console.log(`terrain covers the image without cracks: ${!!(last && last.ok)}`);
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

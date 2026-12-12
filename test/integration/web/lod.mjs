#!/usr/bin/env node
import { writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { DELTA_TIME, decodePng, openPage, run, serve, sleep } from './harness.mjs';

const USAGE = `Checks the levels of detail of a view (LodSettings) in the browser build in
headless Chrome: the cull pass picks a level for every round shape and appends it to the
indirect draw of that level's mesh, with no new binding in the cull or mesh shaders.

  node test/integration/web/lod.mjs [options] <bin dir>

<bin dir> holds boxrun.html, .js and .wasm, e.g.
.bake/local_env/<env>/wasm32-Emscripten/debug/bin, or under <output_dir>/local_env when
bake3's bake.json sets output_dir; "$(tools/integration.py local-env --env <env>)" prints the
local env folder either way. The page is served on a free localhost port and opened with
test/integration/web/lod.flecs, which the page preloads from the same server (?preload=), at a
fixed delta of 1/60 s: rows of orange spheres, blue tori and green vases at increasing distance,
with three levels, shadows and occlusion. The check takes screenshots for a few seconds once all
three show and passes when every row kept its color in each of them, so no level dropped its
shapes, and the log has no error and no invalid WebGPU object. Exits 0 on a pass, 1 on a failure
and 2 when Chrome or the page cannot start.`;

const SCENE = '/test/integration/web/lod.flecs';
const TIMEOUT_MS = 90000;
const STEADY_MS = 4000;
const SHOT_MS = 250;

// Pixels of the orange spheres, the blue tori and the green vases
function measure(image) {
  const result = { orange: 0, blue: 0, green: 0 };
  for (let y = 0; y < image.height; y++) {
    for (let x = 0; x < image.width; x++) {
      const [r, g, b] = image.pixel(x, y);
      if (r > 120 && r > g + 30 && g > b + 30) result.orange++;
      else if (b > 120 && b > r + 60 && g > r + 30) result.blue++;
      else if (g > 120 && g > r + 20 && g > b + 40) result.green++;
    }
  }
  return result;
}

// Pixels of a color that count as its row
const SEEN = 400;
const seen = (m) => m.orange > SEEN && m.blue > SEEN && m.green > SEEN;

async function main(opts) {
  const server = await serve(opts.dir, [SCENE]);
  let status = 2;
  let page = null;
  try {
    page = await openPage(opts);
    const { send, evaluate, waitFor, log } = page;
    let shots = 0;
    const shot = async () => {
      const r = await send('Page.captureScreenshot', { format: 'png' });
      const png = Buffer.from(r.result.data, 'base64');
      if (opts.out) writeFileSync(join(opts.out, `lod_${shots}.png`), png);
      shots++;
      return decodePng(png);
    };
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

    // Once all three rows show, every screenshot for a few seconds must show them
    const deadline = Date.now() + TIMEOUT_MS;
    let first = 0, last = null, steady = 0, lost = 0;
    while (Date.now() < deadline && (!first || Date.now() - first < STEADY_MS)) {
      last = measure(await shot());
      if (!first && seen(last)) first = Date.now();
      if (first) {
        steady++;
        lost += seen(last) ? 0 : 1;
      }
      await sleep(SHOT_MS);
    }
    const errors = log.filter((l) => /error/i.test(l));
    const invalid = log.filter((l) =>
      /Invalid (ShaderModule|RenderPipeline|ComputePipeline|CommandBuffer|Buffer|BindGroup|Texture)/
        .test(l));
    console.log(`screenshots: ${shots}, last: ${JSON.stringify(last)}`);
    console.log(`rows shown: ${!!first}, screenshots after: ${steady}, missing a row: ${lost}`);
    console.log(`errors: ${errors.length}, invalid WebGPU objects: ${invalid.length}`);
    status = first && steady > 1 && !lost && !errors.length && !invalid.length ? 0 : 1;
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

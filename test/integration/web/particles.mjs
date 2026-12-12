#!/usr/bin/env node
import { writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { DELTA_TIME, decodePng, openPage, run, serve, sleep } from './harness.mjs';

const USAGE = `Checks particle curves in the browser build in headless Chrome, where the curve
table of the particles is a storage buffer of the vertex stage like on native.

  node test/integration/web/particles.mjs [options] <bin dir>

<bin dir> holds boxrun.html, .js and .wasm, e.g.
.bake/local_env/<env>/wasm32-Emscripten/debug/bin, or under <output_dir>/local_env when
bake3's bake.json sets output_dir; "$(tools/integration.py local-env --env <env>)" prints the
local env folder either way. The page is served on a free localhost port and opened with
test/integration/web/particles.flecs, which the page preloads from the same server (?preload=),
at a fixed delta of 1/60 s. Three jets rise: on the left one that cools from white to red, in the
middle one without curves that stays white, on the right two that share their rows, from magenta
to cyan. At frame 180 the left jet changes to green and blue and the table grows. The check takes
screenshots until the left jet shows the new gradient and passes when one screenshot before
showed the warm gradient on the left, the last shows green and blue and no warm color on the
left, white in the middle and magenta and cyan on the right, and the log has no error and no
invalid WebGPU object. Exits 0 on a pass, 1 on a failure and 2 when Chrome or the page cannot
start.`;

const SCENE = '/test/integration/web/particles.flecs';
const TIMEOUT_MS = 90000;
const SHOT_MS = 250;

// Pixels of each color class in the left, middle and right third of the image
function measure(image) {
  const thirds = [0, 1, 2].map(() => ({ warm: 0, green: 0, blue: 0, white: 0, magenta: 0,
    cyan: 0 }));
  for (let y = 0; y < image.height; y++) {
    for (let x = 0; x < image.width; x++) {
      const [r, g, b] = image.pixel(x, y);
      const c = thirds[Math.min(2, Math.floor((3 * x) / image.width))];
      if (Math.min(r, g, b) > 220) c.white++;
      else if (r > 150 && r > g + 40 && b < 90) c.warm++;
      else if (g > 150 && r < 140 && b < 150) c.green++;
      else if (b > 150 && r < 100 && g < 200) c.blue++;
      else if (r > 150 && b > 150 && g < 130) c.magenta++;
      else if (g > 150 && b > 150 && r < 120) c.cyan++;
    }
  }
  return { left: thirds[0], middle: thirds[1], right: thirds[2] };
}

// Pixels of a class that count as present
const SEEN = 40;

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
      if (opts.out) writeFileSync(join(opts.out, `particles_${shots}.png`), png);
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

    // The left jet changes at frame 180: warm before, green and blue after
    const deadline = Date.now() + TIMEOUT_MS;
    let warm = false, last = null, changed = false;
    while (!changed && Date.now() < deadline) {
      last = measure(await shot());
      if (!warm && last.left.warm > SEEN && last.left.green < SEEN) warm = true;
      changed = last.left.green > SEEN && last.left.blue > SEEN && last.left.warm < SEEN;
      await sleep(SHOT_MS);
    }
    // The browser compiles shaders after the frame that asks for them, so the frames before the
    // simulation shader is there skip the pools with this error, as in every particle scene
    const errors = log.filter((l) => /error/i.test(l) &&
      !/particle shader is not available/.test(l));
    const invalid = log.filter((l) =>
      /Invalid (ShaderModule|RenderPipeline|CommandBuffer|Buffer|BindGroup|Texture)/.test(l));
    const shared = last && last.right.magenta > SEEN && last.right.cyan > SEEN;
    const plain = last && last.middle.white > SEEN && last.middle.warm < SEEN &&
      last.middle.magenta < SEEN;
    console.log(`screenshots: ${shots}, last: ${JSON.stringify(last)}`);
    console.log(`left warm before the change: ${warm}, green and blue after: ${changed}`);
    console.log(`middle white: ${plain}, right magenta and cyan: ${shared}`);
    console.log(`errors: ${errors.length}, invalid WebGPU objects: ${invalid.length}`);
    status = warm && changed && plain && shared && !errors.length && !invalid.length ? 0 : 1;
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

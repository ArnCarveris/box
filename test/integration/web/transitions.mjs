#!/usr/bin/env node
import { writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { DELTA_TIME, decodePng, openPage, run, serve, sleep } from './harness.mjs';

const USAGE = `Checks transitions in the browser build in headless Chrome, where the render runs
on the main thread.

  node test/integration/web/transitions.mjs [options] <bin dir>

<bin dir> holds boxrun.html, .js and .wasm, e.g.
.bake/local_env/<env>/wasm32-Emscripten/debug/bin, or under <output_dir>/local_env when
bake3's bake.json sets output_dir; "$(tools/integration.py local-env --env <env>)" prints the
local env folder either way. The page is served on a free localhost port and opened with
test/integration/web/transitions.flecs, which the page preloads from the same server
(?preload=), at a fixed delta of 1/60 s. At frame 30 the scene moves a white square from a grey
marker to a green one and turns a red square blue over 3 s. The check takes screenshots until
both reach their targets and passes when one shows the square in between, one shows the color in
between, the square never moves back, both end at their targets and the log has no error and no
invalid WebGPU object. Exits 0 on a pass, 1 on a failure and 2 when Chrome or the page cannot
start.`;

const SCENE = '/test/integration/web/transitions.flecs';
const TIMEOUT_MS = 90000;
const SHOT_MS = 250;

// The place and colors of the shapes the check measures, null for a shape it cannot find. They
// lie within 120 pixels of the center vertically, the faded circles and the box above them
function measure(image) {
  const sums = { white: [0, 0], grey: [0, 0], green: [0, 0], shifter: [0, 0, 0, 0] };
  const cy = Math.floor(image.height / 2);
  for (let y = Math.max(0, cy - 120); y < Math.min(image.height, cy + 120); y++) {
    for (let x = 0; x < image.width; x++) {
      const [r, g, b] = image.pixel(x, y);
      if (Math.min(r, g, b) > 200) { sums.white[0] += x; sums.white[1]++; }
      else if (r > 90 && r < 170 && Math.abs(r - g) < 12 && Math.abs(g - b) < 12) {
        sums.grey[0] += x; sums.grey[1]++;
      } else if (g > 120 && r < 80 && b < 80) { sums.green[0] += x; sums.green[1]++; }
      else if (g < 60 && r + b > 150) {
        sums.shifter[0] += r; sums.shifter[1] += g; sums.shifter[2] += b; sums.shifter[3]++;
      }
    }
  }
  const mean = (s) => (s[1] ? s[0] / s[1] : null);
  const n = sums.shifter[3];
  return {
    square: mean(sums.white), start: mean(sums.grey), target: mean(sums.green),
    color: n ? [sums.shifter[0] / n, sums.shifter[1] / n, sums.shifter[2] / n] : null,
  };
}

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
      if (opts.out) writeFileSync(join(opts.out, `transitions_${shots}.png`), png);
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

    // Progress of the square from the start to the target marker and the color of the other one
    const samples = [];
    const deadline = Date.now() + TIMEOUT_MS;
    let done = false;
    while (!done && Date.now() < deadline) {
      const m = measure(await shot());
      if (m.square !== null && m.start !== null && m.target !== null && m.color) {
        const p = (m.square - m.start) / (m.target - m.start);
        samples.push({ p, color: m.color });
        const last = samples.slice(-3);
        done = last.length === 3 && last.every((s) => Math.abs(s.p - 1) < 0.02 &&
          s.color[0] < 30 && s.color[2] > 150);
      }
      await sleep(SHOT_MS);
    }
    const between = samples.filter((s) => s.p > 0.1 && s.p < 0.9);
    const mixed = samples.filter((s) => s.color[0] > 50 && s.color[2] > 50);
    let back = 0;
    for (let i = 1; i < samples.length; i++) if (samples[i].p < samples[i - 1].p - 0.02) back++;
    const errors = log.filter((l) => /error/i.test(l));
    const invalid = log.filter((l) =>
      /Invalid (ShaderModule|RenderPipeline|CommandBuffer|Buffer|BindGroup|Texture)/.test(l));
    console.log(`screenshots: ${shots}, measured: ${samples.length}`);
    console.log(`square in between: ${between.length}, color in between: ${mixed.length}`);
    console.log(`square moved back: ${back}, reached the targets: ${done}`);
    console.log(`errors: ${errors.length}, invalid WebGPU objects: ${invalid.length}`);
    status = done && between.length && mixed.length && !back && !errors.length &&
      !invalid.length ? 0 : 1;
    if (status) {
      console.log(samples.map((s) => `p ${s.p.toFixed(3)} rgb ${s.color.map((c) =>
        c.toFixed(0)).join(',')}`).join('\n'));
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

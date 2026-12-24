#!/usr/bin/env node
import { writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { DELTA_TIME, decodePng, openPage, run, serve, sleep } from './harness.mjs';

const USAGE = `Checks the wireframe of a view (view.Debug.wireframe) in the browser build in
headless Chrome, where WebGPU has no line polygon mode: the lines come from barycentric
coordinates and the vertex stage pulls the vertices from storage buffers, with no optional device
feature.

  node test/integration/web/wireframe.mjs [options] <bin dir>

<bin dir> holds boxrun.html, .js and .wasm, e.g.
.bake/local_env/<env>/wasm32-Emscripten/debug/bin, or under <output_dir>/local_env when
bake3's bake.json sets output_dir; "$(tools/integration.py local-env --env <env>)" prints the
local env folder either way. The page is served on a free localhost port and opened with
test/integration/web/wireframe.flecs, which the page preloads from the same server (?preload=),
at a fixed delta of 1/60 s. A red box and a red sphere carry green lines with WireframeOverlay
until frame 120, when the view turns to WireframeOnly. The check takes screenshots until the red
is gone and passes when one screenshot before showed red shapes with green lines over them, the
last shows the green lines and no red and the log has no error and no invalid WebGPU object. The
device is created without the optional features the page asks for. Exits 0 on a pass, 1 on a
failure and 2 when Chrome or the page cannot start.`;

const SCENE = '/test/integration/web/wireframe.flecs';
const TIMEOUT_MS = 90000;
const SHOT_MS = 250;

// Red pixels of the shaded shapes and green pixels of the lines
function measure(image) {
  const result = { red: 0, green: 0 };
  for (let y = 0; y < image.height; y++) {
    for (let x = 0; x < image.width; x++) {
      const [r, g, b] = image.pixel(x, y);
      if (r > 120 && g < 60 && b < 60) result.red++;
      else if (g > 120 && g > r + 60 && b < 120) result.green++;
    }
  }
  return result;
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
      if (opts.out) writeFileSync(join(opts.out, `wireframe_${shots}.png`), png);
      shots++;
      return decodePng(png);
    };
    // The viewport of the scene's 640x480 surface, so the canvas shows it unscaled; headless
    // Chrome leaves less than the window size to the page
    await send('Emulation.setDeviceMetricsOverride',
      { width: 640, height: 480, deviceScaleFactor: 1, mobile: false });
    // Create the device without the optional features the page asks for, recording them: the
    // wireframe needs none
    await send('Page.addScriptToEvaluateOnNewDocument', { source: `
      window.__boxFeatures = [];
      window.__boxDevices = 0;
      if (navigator.gpu) {
        const request = GPUAdapter.prototype.requestDevice;
        GPUAdapter.prototype.requestDevice = function (desc) {
          window.__boxFeatures.push(...((desc && desc.requiredFeatures) || []));
          window.__boxDevices++;
          return request.call(this, { ...(desc || {}), requiredFeatures: ['depth32float-stencil8'] });
        };
      }` });
    const port = server.address().port;
    const hash = encodeURIComponent(`--delta-time ${DELTA_TIME} ${SCENE}`);
    await send('Page.navigate',
      { url: `http://127.0.0.1:${port}/boxrun.html?preload=${SCENE}#${hash}` });
    for (let i = 0; i < 100 && !(await evaluate('!!(window.Module && Module.FS)')); i++) {
      await sleep(200);
    }
    if (!(await evaluate('!!(window.Module && Module.FS)'))) throw new Error('page did not start');

    // The view turns from WireframeOverlay to WireframeOnly at frame 120: red shapes with green
    // lines before, the green lines alone after
    const deadline = Date.now() + TIMEOUT_MS;
    let overlay = false, last = null, only = false;
    while (!only && Date.now() < deadline) {
      last = measure(await shot());
      if (!overlay && last.red > SEEN * 50 && last.green > SEEN) overlay = true;
      only = overlay && last.red < SEEN && last.green > SEEN;
      await sleep(SHOT_MS);
    }
    const features = await evaluate('JSON.stringify(window.__boxFeatures || [])');
    const devices = await evaluate('window.__boxDevices || 0');
    const errors = log.filter((l) => /error/i.test(l));
    const invalid = log.filter((l) =>
      /Invalid (ShaderModule|RenderPipeline|CommandBuffer|Buffer|BindGroup|Texture)/.test(l));
    console.log(`screenshots: ${shots}, last: ${JSON.stringify(last)}`);
    console.log(`overlay before the change: ${overlay}, only after: ${only}`);
    console.log(`devices: ${devices}, optional features asked for and left out: ${features}`);
    console.log(`errors: ${errors.length}, invalid WebGPU objects: ${invalid.length}`);
    status = overlay && only && devices > 0 && !errors.length && !invalid.length ? 0 : 1;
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

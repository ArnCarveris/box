#!/usr/bin/env node
import { writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { DELTA_TIME, INVALID_WEBGPU, decodePng, openPage, run, serve, sleep } from './harness.mjs';

const USAGE = `Checks the effect chain of a view in the browser build in headless Chrome: Gtao, a
height fog, a bloom, a tone map, color grading, chromatic aberration, a vignette and SMAA, with the
height fog applied by the forward pass, the resolve passes specialized by pipeline constants, an 8
bit image between the last resolve and the chromatic aberration and the SMAA weights searched by a
compute pass for the pixels with edges.

  node test/integration/web/effects.mjs [options] <bin dir>

The page is served on a free localhost port and opened with test/integration/web/effects.flecs,
which the page preloads from the same server (?preload=), at a fixed delta of 1/60 s. The check
takes screenshots until the red emissive cube and its glow show and passes when they did, the
lit wall and floor are not the clear color and the log has no error and no invalid WebGPU
object. The device is created without the optional features the page asks for. Exits 0 on a
pass, 1 on a failure and 2 when Chrome or the page cannot start.`;

const SCENE = '/test/integration/web/effects.flecs';
const TIMEOUT_MS = 90000;
const SHOT_MS = 250;

// Red pixels of the cube and its glow, and pixels of the wall and floor: grey, brighter than the
// clear color
function measure(image) {
  const result = { red: 0, lit: 0 };
  for (let y = 0; y < image.height; y++) {
    for (let x = 0; x < image.width; x++) {
      const [r, g, b] = image.pixel(x, y);
      if (r > 150 && r > g + 60 && r > b + 60) result.red++;
      else if (r > 50 && g > 50 && b > 50 && Math.abs(r - b) < 60) result.lit++;
    }
  }
  return result;
}

// Pixels of a class that count as present
const SEEN = 2000;

async function main(opts) {
  const server = await serve(opts.dir, [SCENE]);
  let status = 2;
  let page = null;
  try {
    page = await openPage(opts);
    const { send, evaluate, log } = page;
    let shots = 0;
    const shot = async () => {
      const r = await send('Page.captureScreenshot', { format: 'png' });
      const png = Buffer.from(r.result.data, 'base64');
      if (opts.out) writeFileSync(join(opts.out, `effects_${shots}.png`), png);
      shots++;
      return decodePng(png);
    };
    await send('Emulation.setDeviceMetricsOverride',
      { width: 640, height: 480, deviceScaleFactor: 1, mobile: false });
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

    const deadline = Date.now() + TIMEOUT_MS;
    let last = null, shown = false;
    while (!shown && Date.now() < deadline) {
      last = measure(await shot());
      shown = last.red > SEEN && last.lit > SEEN * 10;
      await sleep(SHOT_MS);
    }
    const features = await evaluate('JSON.stringify(window.__boxFeatures || [])');
    const devices = await evaluate('window.__boxDevices || 0');
    const errors = log.filter((l) => /error/i.test(l));
    const invalid = log.filter((l) => INVALID_WEBGPU.test(l));
    console.log(`screenshots: ${shots}, last: ${JSON.stringify(last)}, shown: ${shown}`);
    console.log(`devices: ${devices}, optional features asked for and left out: ${features}`);
    console.log(`errors: ${errors.length}, invalid WebGPU objects: ${invalid.length}`);
    status = shown && devices > 0 && !errors.length && !invalid.length ? 0 : 1;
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

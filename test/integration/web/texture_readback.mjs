#!/usr/bin/env node
import { join } from 'node:path';
import { DELTA_TIME, openPage, run, serve, sleep } from './harness.mjs';

const USAGE = `Checks TextureReadback in the browser build in headless Chrome: the images of texture
graphs are mapped back to the CPU without waiting and kept as copies.

  node test/integration/web/texture_readback.mjs [options] <bin dir>

<bin dir> holds boxrun.html, .js and .wasm, e.g.
.bake/local_env/<env>/wasm32-Emscripten/debug/bin, or under <output_dir>/local_env when
bake3's bake.json sets output_dir; "$(tools/integration.py local-env --env <env>)" prints the
local env folder either way. The page is served on a free localhost port and opened with
test/integration/web/texture_readback.flecs, which the page preloads from the same server
(?preload=), at a fixed delta of 1/60 s: a GraphColor, a GraphFloat and a GraphHdr graph with a
TextureReadback. The check reads their box.texture.ReadbackStatus through the shell of the page
until all three are ready with the format and size of their copy, and passes when they are and
the log has no error and no invalid WebGPU object. Exits 0 on a pass, 1 on a failure and 2 when
Chrome or the page cannot start.`;

const SCENE = '/test/integration/web/texture_readback.flecs';
// Files the page preloads: the scene
const PRELOAD = [SCENE];
const TIMEOUT_MS = 90000;
const POLL_MS = 250;

// The graphs of the scene and the format and width of their copies
const COPIES = [
  { name: 'colors', format: 'ReadbackRGBA8', width: 64 },
  { name: 'heights', format: 'ReadbackR32Float', width: 64 },
  { name: 'hdr', format: 'ReadbackRGBA32Float', width: 32 }
];

// Runs a command line in the shell of the page and returns its output
const shell = (line) => `Module.cwrap('box_command_web_run', 'string', ['string'])(` +
  `${JSON.stringify(line)})`;

// Whether the status of a copy is ready with its format and width
function done(copy, status) {
  const value = (key) => (status.match(new RegExp(`"${key}":\\s*"?(\\w+)`)) || [])[1];
  return value('ready') === 'true' && value('format') === copy.format &&
    Number(value('width')) === copy.width && Number(value('revision')) > 0;
}

async function main(opts) {
  const server = await serve(opts.dir, PRELOAD);
  let status = 2;
  let page = null;
  try {
    page = await openPage(opts);
    const { send, evaluate, waitFor, log } = page;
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

    // The copies are ready once the graphs are evaluated and their images mapped
    const deadline = Date.now() + TIMEOUT_MS;
    const states = {};
    const ready = () => COPIES.every((c) => done(c, states[c.name] || ''));
    while (!ready() && Date.now() < deadline) {
      for (const c of COPIES) {
        states[c.name] = String(await evaluate(shell(`get ${c.name} box.texture.ReadbackStatus`)));
      }
      if (!ready()) await sleep(POLL_MS);
    }
    const errors = log.filter((l) => /error/i.test(l));
    const invalid = log.filter((l) =>
      /Invalid (ShaderModule|RenderPipeline|CommandBuffer|Buffer|BindGroup|Texture)/.test(l));
    for (const c of COPIES) console.log(`${c.name}: ${states[c.name].replace(/\s+/g, ' ')}`);
    console.log(`errors: ${errors.length}, invalid WebGPU objects: ${invalid.length}`);
    status = ready() && !errors.length && !invalid.length ? 0 : 1;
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

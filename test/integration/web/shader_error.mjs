#!/usr/bin/env node
import { writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { openPage, run, serve, sleep } from './harness.mjs';

const USAGE = `Checks the shader error path of the browser build in headless Chrome.

  node test/integration/web/shader_error.mjs [options] <bin dir>

<bin dir> holds boxrun.html, .js and .wasm, e.g.
.bake/local_env/<env>/wasm32-Emscripten/debug/bin, or under <output_dir>/local_env when
bake3's bake.json sets output_dir; "$(tools/integration.py local-env --env <env>)" prints the
local env folder either way. The page is served on a free localhost
port and opened with test/integration/web/shader_error.flecs, which the page preloads from the
same server; the check breaks /etc/shaders/mesh.wgsl in the page's file system, then restores it. It passes when the break logs one compile error with its
line, no WebGPU object turns invalid and the scene keeps rendering. Exits 0 on a pass, 1 on a
failure and 2 when Chrome or the page cannot start.`;

const SCENE = '/test/integration/web/shader_error.flecs';

async function main(opts) {
  const server = await serve(opts.dir, [SCENE]);
  let status = 2;
  let page = null;
  try {
    page = await openPage(opts);
    const { send, evaluate, waitFor, log } = page;
    const shot = async (name) => {
      const r = await send('Page.captureScreenshot', { format: 'png' });
      if (opts.out) writeFileSync(join(opts.out, name), Buffer.from(r.result.data, 'base64'));
      return r.result.data;
    };
    const port = server.address().port;
    await send('Page.navigate',
      { url: `http://127.0.0.1:${port}/boxrun.html?preload=${SCENE}#${encodeURIComponent(SCENE)}` });
    for (let i = 0; i < 100 && !(await evaluate('!!(window.Module && Module.FS)')); i++) {
      await sleep(200);
    }
    if (!(await evaluate('!!(window.Module && Module.FS)'))) throw new Error('page did not start');
    await sleep(2000);
    await shot('loaded.png');
    const lines = await evaluate(`window.orig = Module.FS.readFile('/etc/shaders/mesh.wgsl',
      {encoding: 'utf8'}); window.orig.split('\\n').length`);
    const start = log.length;
    await evaluate(`Module.FS.writeFile('/etc/shaders/mesh.wgsl', window.orig +
      '\\nfn broken() -> f32 { return undefined_name; }\\n'); 1`);
    await sleep(3000);
    const broken = await shot('broken.png');
    const during = log.slice(start);
    await evaluate("Module.FS.writeFile('/etc/shaders/mesh.wgsl', window.orig); 1");
    await sleep(3000);
    await shot('restored.png');
    const after = log.slice(start + during.length);
    const errors = during.filter((l) => /failed to compile: .*wgsl:\d+: error: .*undefined_name/.test(l));
    const invalid = log.filter((l) => /Invalid (ShaderModule|RenderPipeline|CommandBuffer)/.test(l));
    const relapse = after.filter((l) => /failed to compile/.test(l));
    console.log(`mesh.wgsl: ${lines} lines, broken at line ${lines + 1}`);
    console.log(`compile errors while broken: ${errors.length}`);
    console.log(`invalid WebGPU objects: ${invalid.length}`);
    console.log(`compile errors after restoring: ${relapse.length}`);
    status = errors.length === 1 && !invalid.length && !relapse.length && broken.length ? 0 : 1;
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

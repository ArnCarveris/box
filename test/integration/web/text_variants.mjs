#!/usr/bin/env node
import { writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { DELTA_TIME, decodePng, openPage, run, serve, sleep } from './harness.mjs';

const USAGE = `Checks that the wasm build loads the font variants of box.text.DefaultFont from the
etc folder it embeds, in headless Chrome.

  node test/integration/web/text_variants.mjs [options] <bin dir>

<bin dir> holds boxrun.html, .js and .wasm, e.g.
.bake/local_env/<env>/wasm32-Emscripten/debug/bin, or under <output_dir>/local_env when
bake3's bake.json sets output_dir; "$(tools/integration.py local-env --env <env>)" prints the
local env folder either way. The page is served on a free localhost port and opened with
test/integration/web/text_variants.flecs, which the page preloads from the same server
(?preload=), at a fixed delta of 1/60 s: a Text in the default font with a bold, an italic and a
bold italic span. The check reads the FontStatus of box.text.DefaultFontBold, DefaultFontItalic
and DefaultFontBoldItalic through the shell of the page until all three are LoadReady, and
passes when they are, a screenshot shows the text and the log has no error and no invalid WebGPU
object. Exits 0 on a pass, 1 on a failure and 2 when Chrome or the page cannot start.`;

const SCENE = '/test/integration/web/text_variants.flecs';
const TIMEOUT_MS = 90000;
const SHOT_MS = 250;

// Bright pixels of the text over the dark clear color
function measure(image) {
  let result = 0;
  for (let y = 0; y < image.height; y++) {
    for (let x = 0; x < image.width; x++) {
      const [r, g, b] = image.pixel(x, y);
      if (r > 160 && g > 160 && b > 160) result++;
    }
  }
  return result;
}

// The variants of box.text.DefaultFont
const VARIANTS = ['DefaultFontBold', 'DefaultFontItalic', 'DefaultFontBoldItalic'];

// Runs a command line in the shell of the page and returns its output
const shell = (line) => `Module.cwrap('box_command_web_run', 'string', ['string'])(` +
  `${JSON.stringify(line)})`;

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
      if (opts.out) writeFileSync(join(opts.out, `text_variants_${shots}.png`), png);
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

    // The styled spans request the variants, which load from the embedded etc folder
    const deadline = Date.now() + TIMEOUT_MS;
    let states = {}, lit = 0;
    const ready = () => VARIANTS.every((v) => /LoadReady/.test(states[v] || ''));
    while (!(ready() && lit > SEEN) && Date.now() < deadline) {
      for (const v of VARIANTS) {
        states[v] = String(await evaluate(shell(`get box.text.${v} box.text.FontStatus`)));
      }
      lit = measure(await shot());
      await sleep(SHOT_MS);
    }
    const errors = log.filter((l) => /error/i.test(l));
    const invalid = log.filter((l) =>
      /Invalid (ShaderModule|RenderPipeline|CommandBuffer|Buffer|BindGroup|Texture)/.test(l));
    for (const v of VARIANTS) console.log(`${v}: ${states[v].replace(/\s+/g, ' ')}`);
    console.log(`screenshots: ${shots}, text pixels: ${lit}`);
    console.log(`errors: ${errors.length}, invalid WebGPU objects: ${invalid.length}`);
    status = ready() && lit > SEEN && !errors.length && !invalid.length ? 0 : 1;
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

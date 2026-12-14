import { spawn, spawnSync } from 'node:child_process';
import { createServer } from 'node:http';
import { existsSync, mkdtempSync, readFileSync, realpathSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { dirname, extname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { inflateSync } from 'node:zlib';

export const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), '../../..');
export const DELTA_TIME = '0.016666667';
export const CHROME_DEFAULT = '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome';
export const INVALID_WEBGPU = new RegExp([
  'Invalid (ShaderModule|RenderPipeline|ComputePipeline|CommandBuffer|Buffer|BindGroup|Texture)',
  'Destroyed \\w+ .* used in a submit'].join('|'));
const MIME = { '.html': 'text/html', '.js': 'text/javascript', '.wasm': 'application/wasm',
  '.ogg': 'audio/ogg', '.wav': 'audio/wav' };
export const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

export const COMMON_USAGE = `Options shared by every check:
  --chrome <path>      the Chrome binary, else $CHROME, else the macOS install
  --chrome-port <n>    open a tab in the Chrome already listening on this DevTools port (the
                       one tools/integration.py web starts for all checks) instead of a Chrome
                       of its own
  --out <dir>          keep the screenshots of the check in dir

<bin dir> holds boxrun.html, .js and .wasm, e.g.
.bake/local_env/<env>/wasm32-Emscripten/debug/bin, or under <output_dir>/local_env when
bake3's bake.json sets output_dir; "$(tools/integration.py local-env --env <env>)" prints the
local env folder either way. Exits 0 on a pass, 1 on a failure and 2 when Chrome or the page
cannot start.`;

/** The options of a check: chrome, chromePort, out and the bin dir. */
export function parse(usage, argv) {
  const opts = { chrome: process.env.CHROME || CHROME_DEFAULT, chromePort: null, out: null,
    dir: null };
  for (let i = 0; i < argv.length; i++) {
    if (argv[i] === '--chrome') opts.chrome = argv[++i];
    else if (argv[i] === '--chrome-port') opts.chromePort = Number(argv[++i]);
    else if (argv[i] === '--out') opts.out = argv[++i];
    else if (argv[i] === '-h' || argv[i] === '--help') {
      console.log(`${usage}\n\n${COMMON_USAGE}`);
      process.exit(0);
    } else opts.dir = resolve(argv[i]);
  }
  if (!opts.dir || !existsSync(join(opts.dir, 'boxrun.html'))) {
    console.error(`${usage}\n\n${COMMON_USAGE}`);
    process.exit(2);
  }
  return opts;
}

// macOS holds a quarantined app at its first launch check, which a headless session never
// passes, so fail at once instead of "chrome did not start" after the connect timeout. Approving
// the app in the Finder keeps the attribute but sets the user-approved flag 0x0040, which passes.
export function checkQuarantine(chrome) {
  if (process.platform !== 'darwin') return;
  let app = existsSync(chrome) ? realpathSync(chrome) : resolve(chrome);
  while (!app.endsWith('.app')) {
    if (dirname(app) === app) return;
    app = dirname(app);
  }
  const xattr = spawnSync('xattr', ['-p', 'com.apple.quarantine', app], { encoding: 'utf8' });
  if (xattr.error || xattr.status !== 0) return;
  if (parseInt(xattr.stdout.split(';')[0], 16) & 0x0040) return;
  console.error(`FAIL: ${app} has the com.apple.quarantine attribute, so macOS holds Chrome at ` +
    'its first launch check. Open Chrome once from the Finder and confirm it, or run\n' +
    `  xattr -dr com.apple.quarantine "${app}"\n` +
    'or pass --chrome with a copy without the attribute.');
  process.exit(2);
}

/** Serve the page from the bin dir and the files of the repository in files, counting the
 * requests of every path in requests. */
export function serve(dir, files, requests = {}) {
  const server = createServer((req, res) => {
    const path = decodeURIComponent(new URL(req.url, 'http://x').pathname);
    requests[path] = (requests[path] || 0) + 1;
    const repo = files.includes(path);
    const file = repo ? join(ROOT, path) : join(dir, path);
    if ((!repo && !file.startsWith(dir)) || !existsSync(file)) {
      res.writeHead(404); res.end(); return;
    }
    res.writeHead(200, { 'Content-Type': MIME[extname(file)] || 'application/octet-stream' });
    res.end(readFileSync(file));
  });
  return new Promise((r) => server.listen(0, '127.0.0.1', () => r(server)));
}

async function json(url, method = 'GET') {
  return (await fetch(url, { method })).json();
}

// Chrome writes the DevTools port it picked for --remote-debugging-port=0 to the profile
async function activePort(profile) {
  const file = join(profile, 'DevToolsActivePort');
  for (let i = 0; i < 100; i++) {
    if (existsSync(file)) {
      const port = Number(readFileSync(file, 'utf8').split('\n')[0]);
      if (port) return port;
    }
    await sleep(100);
  }
  return null;
}

/** Start a headless Chrome on a DevTools port it picks itself: its port and a stop function. */
export async function launchChrome(chrome) {
  checkQuarantine(chrome);
  const profile = mkdtempSync(join(tmpdir(), 'box-web-'));
  const proc = spawn(chrome, ['--headless=new', '--enable-unsafe-webgpu',
    '--remote-debugging-port=0', `--user-data-dir=${profile}`, '--no-first-run',
    '--window-size=640,480', 'about:blank'], { stdio: 'ignore' });
  const stop = async () => {
    proc.kill('SIGTERM');
    await sleep(300);
    rmSync(profile, { recursive: true, force: true });
  };
  const port = await activePort(profile);
  if (!port) {
    await stop();
    throw new Error('chrome did not start');
  }
  return { port, stop };
}

/** A tab of its own in the Chrome of --chrome-port, or in a Chrome started for the check, with
 * the DevTools protocol: send, evaluate, waitFor, the log of the page and close. */
export async function openPage(opts) {
  const own = opts.chromePort ? null : await launchChrome(opts.chrome);
  const port = own ? own.port : opts.chromePort;
  let target;
  try {
    target = await json(`http://127.0.0.1:${port}/json/new?about:blank`, 'PUT');
  } catch {
    if (own) await own.stop();
    throw new Error(`chrome did not answer on port ${port}`);
  }
  const ws = new WebSocket(target.webSocketDebuggerUrl);
  await new Promise((r) => ws.addEventListener('open', r));
  let id = 0;
  const pending = new Map();
  const log = [];
  ws.addEventListener('message', (ev) => {
    const msg = JSON.parse(ev.data);
    if (msg.id && pending.has(msg.id)) { pending.get(msg.id)(msg); pending.delete(msg.id); }
    else if (msg.method === 'Runtime.consoleAPICalled') {
      log.push(msg.params.args.map((a) => a.value ?? a.description).join(' ')
        .replace(/\x1b\[[0-9;]*m/g, ''));
    } else if (msg.method === 'Log.entryAdded') {
      log.push(`[browser] ${msg.params.entry.text}`);
    } else if (msg.method === 'Runtime.exceptionThrown') {
      log.push(`[exception] ${msg.params.exceptionDetails.exception?.description ??
        msg.params.exceptionDetails.text}`);
    }
  });
  const send = (method, params = {}) => new Promise((r) => {
    const n = ++id; pending.set(n, r); ws.send(JSON.stringify({ id: n, method, params }));
  });
  const evaluate = async (expression) => (await send('Runtime.evaluate',
    { expression, awaitPromise: true, returnByValue: true })).result?.result?.value;
  const waitFor = async (expression, ms) => {
    const deadline = Date.now() + ms;
    while (Date.now() < deadline) {
      if (await evaluate(expression)) return true;
      await sleep(100);
    }
    return false;
  };
  const close = async () => {
    ws.close();
    try {
      await fetch(`http://127.0.0.1:${port}/json/close/${target.id}`);
    } catch { }
    if (own) await own.stop();
  };
  await send('Runtime.enable');
  await send('Log.enable');
  await send('Page.enable');
  return { send, evaluate, waitFor, log, close };
}

/** Run a check: main gets the options and returns 0 on a pass and 1 on a failure; a throw is
 * a page or Chrome that could not start, 2. Prints PASS or FAIL and exits with the status. */
export async function run(usage, main) {
  const opts = parse(usage, process.argv.slice(2));
  let status = 2;
  try {
    status = await main(opts);
  } catch (err) {
    console.error(String(err && err.message ? err.message : err));
  }
  console.log(status === 0 ? 'PASS' : 'FAIL');
  process.exit(status);
}

/** Decode an 8 bit RGB or RGBA PNG, as Chrome's screenshots are: its size and a pixel
 * function that returns [r, g, b]. */
export function decodePng(buf) {
  let pos = 8, width = 0, height = 0, channels = 0;
  const idat = [];
  while (pos < buf.length) {
    const length = buf.readUInt32BE(pos);
    const type = buf.toString('latin1', pos + 4, pos + 8);
    const body = buf.subarray(pos + 8, pos + 8 + length);
    if (type === 'IHDR') {
      width = body.readUInt32BE(0);
      height = body.readUInt32BE(4);
      if (body[8] !== 8 || (body[9] !== 2 && body[9] !== 6)) throw new Error('unsupported PNG');
      channels = body[9] === 6 ? 4 : 3;
    } else if (type === 'IDAT') idat.push(body);
    pos += 12 + length;
  }
  const data = inflateSync(Buffer.concat(idat));
  const stride = width * channels;
  const rows = [];
  let prev = new Uint8Array(stride);
  for (let y = 0; y < height; y++) {
    const filter = data[y * (stride + 1)];
    const line = new Uint8Array(data.subarray(y * (stride + 1) + 1, (y + 1) * (stride + 1)));
    for (let i = 0; i < stride; i++) {
      const a = i >= channels ? line[i - channels] : 0;
      const b = prev[i];
      const c = i >= channels ? prev[i - channels] : 0;
      let add = 0;
      if (filter === 1) add = a;
      else if (filter === 2) add = b;
      else if (filter === 3) add = (a + b) >> 1;
      else if (filter === 4) {
        const p = a + b - c, pa = Math.abs(p - a), pb = Math.abs(p - b), pc = Math.abs(p - c);
        add = pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
      }
      line[i] = (line[i] + add) & 255;
    }
    rows.push(line);
    prev = line;
  }
  return { width, height, pixel: (x, y) => {
    const row = rows[y], i = x * channels;
    return [row[i], row[i + 1], row[i + 2]];
  } };
}

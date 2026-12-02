#!/usr/bin/env node
import { openPage, run, serve, sleep } from './harness.mjs';

const USAGE = `Checks what the audio of the browser build does only in a browser, in headless
Chrome with test/integration/web/audio.flecs, whose music Stream plays
test/assets/audio/tone.ogg, 480 Hz at a peak of 0.5 in a loop of 0.25 s. The server serves the
file by its path without COOP/COEP headers; the page does not preload it, so the stream fetches
it next to the page. The mixer, the buses, the effects and the sounds of box.audio are checked
natively by test/integration/e2e/audio.py.

  node test/integration/web/audio.mjs [options] <bin dir>

The check expects the audio core in its AudioWorklet and the context suspended before a gesture
while the scene renders, the stream to start at a trusted click of the DevTools protocol, a
capture of two seconds (audio.capture 2) with 480 Hz at 0.5 and no step larger than the sine's
over its loop crossings, the file fetched once and not in the file system of the page, and a log
without an error or an audio warning.`;

const SCENE = '/test/integration/web/audio.flecs';
const FETCHED = '/test/assets/audio/tone.ogg';
const FILES = [SCENE, FETCHED];
const TONE = 480;
const LEVEL = 0.5;

// Counts the frames the page draws and keeps the start and the length of each animation frame
// callback, the main loop, before the page runs
const INSTRUMENT = `(() => {
  window.boxFrames = 0;
  window.boxFrameTimes = [];
  const raf = window.requestAnimationFrame;
  window.requestAnimationFrame = function (cb) {
    return raf.call(window, (t) => {
      const start = performance.now();
      cb(t);
      window.boxFrameTimes.push([start, performance.now() - start]);
      if (window.boxFrameTimes.length > 4096) window.boxFrameTimes.shift();
    });
  };
  if (!window.GPUCanvasContext) return;
  const getCurrentTexture = GPUCanvasContext.prototype.getCurrentTexture;
  GPUCanvasContext.prototype.getCurrentTexture = function () {
    window.boxFrames++;
    return getCurrentTexture.call(this);
  };
})();`;

// Runs a command line in the shell of the page and returns its output
const shell = (line) => `Module.cwrap('box_command_web_run', 'string', ['string'])(` +
  `${JSON.stringify(line)})`;

// Reads a capture of the file system of the page: its rate, the frequency and peak of the left
// channel after its first tenth of a second, and the largest step between two of its samples
const readCapture = (path) => `(() => {
  if (!Module.FS.analyzePath(${JSON.stringify(path)}).exists) return null;
  const bytes = Module.FS.readFile(${JSON.stringify(path)});
  if (bytes.length < 44) return { size: bytes.length };
  const v = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const rate = v.getUint32(24, true), frames = v.getUint32(40, true) / 4;
  const x = new Float32Array(frames);
  for (let i = 0; i < frames; i++) x[i] = v.getInt16(44 + i * 4, true) / 32767;
  let peak = 0, step = 0, first = -1, last = -1, count = 0, silent = 0;
  for (let i = Math.max(Math.floor(rate / 10), 1); i < frames; i++) {
    peak = Math.max(peak, Math.abs(x[i]));
    step = Math.max(step, Math.abs(x[i] - x[i - 1]));
    if (Math.abs(x[i]) < 0.001 && Math.abs(x[i - 1]) < 0.001) silent++;
    if (x[i - 1] < 0 && x[i] >= 0) {
      const at = i - 1 + x[i - 1] / (x[i - 1] - x[i]);
      if (first < 0) first = at; else count++;
      last = at;
    }
  }
  return { rate, frames, peak, step, silent,
    frequency: count && last > first ? count * rate / (last - first) : 0 };
})()`;

async function main(opts) {
  const requests = {};
  const server = await serve(opts.dir, FILES, requests);
  let status = 2;
  let page = null;
  try {
    page = await openPage(opts);
    const { send, evaluate, waitFor, log } = page;
    await send('Page.addScriptToEvaluateOnNewDocument', { source: INSTRUMENT });
    await send('Emulation.setDeviceMetricsOverride',
      { width: 640, height: 480, deviceScaleFactor: 1, mobile: false });
    const port = server.address().port;
    const preload = `preload=${encodeURIComponent(SCENE)}`;
    const startedAt = Date.now();
    await send('Page.navigate', { url: `http://127.0.0.1:${port}/boxrun.html?${preload}` +
      `#${encodeURIComponent(SCENE)}` });
    if (!(await waitFor('!!(window.Module && Module.FS)', 20000))) {
      throw new Error('page did not start');
    }
    if (!(await waitFor('!!(Module.boxAudio && (Module.boxAudio.node || ' +
      'Module.boxAudio.failed))', 10000))) {
      throw new Error('the worklet of the audio core did not load');
    }
    if (!(await waitFor('window.boxFrames >= 30', 20000))) {
      throw new Error('the scene did not start rendering');
    }

    const failures = [];
    const expect = (ok, what) => { if (!ok) failures.push(what); };
    // A component of an entity as get prints it, parsed
    const component = async (entity, name) => {
      const out = await evaluate(shell(`get ${entity} box.audio.${name}`));
      try {
        return JSON.parse(out)[name];
      } catch {
        return { raw: out };
      }
    };
    const streamOf = (entity) => component(entity, 'StreamStatus');

    // Before the gesture the stream loops, so it starts and waits for the gesture
    const before = await streamOf('music');
    console.log(`before the gesture: ${JSON.stringify(before)}, page started ` +
      `${Date.now() - startedAt} ms ago`);
    expect(await evaluate('Module.boxAudio.ctx.state') !== 'running',
      'the audio ran before a gesture');
    expect(await evaluate(`!Module.FS.analyzePath(${JSON.stringify(FETCHED)}).exists`),
      'the fetched file is in the file system of the page');

    for (const type of ['mousePressed', 'mouseReleased']) {
      await send('Input.dispatchMouseEvent',
        { type, x: 320, y: 240, button: 'left', buttons: type === 'mousePressed' ? 1 : 0,
          clickCount: 1 });
    }
    expect(await waitFor('Module.boxAudio.ctx.state === "running"', 5000),
      'the gesture did not start the audio');
    expect(await waitFor(`${shell('get music box.audio.StreamStatus')}` +
      `.includes('StreamPlaying')`, 5000), 'the stream does not play');
    await sleep(1500);

    // The frequency and the level, and no step over the loop crossings, 8 of them in 2 s
    const rate = await evaluate('Module.boxAudio.ctx.sampleRate');
    const path = await evaluate(shell('audio.capture 2'));
    let capture = null;
    let deadline = Date.now() + 6000;
    while (Date.now() < deadline && !(capture && capture.frames)) {
      await sleep(200);
      capture = await evaluate(readCapture(path));
    }
    const sineStep = 2 * Math.PI * TONE / rate * LEVEL;
    console.log(`capture: ${JSON.stringify(capture)}, context rate ${rate}, largest step of ` +
      `the sine ${sineStep.toFixed(4)}`);
    expect(capture && capture.rate === rate, 'the capture is not at the rate of the context');
    expect(capture && Math.abs(capture.frequency - TONE) < 1, `the stream is not ${TONE} Hz`);
    expect(capture && Math.abs(capture.peak - LEVEL) < 0.02, `the peak is not ${LEVEL}`);
    expect(capture && capture.step < sineStep * 1.15 + 0.002,
      'a step of the capture is larger than the sine: a loop crossing is not seamless');
    expect(capture && capture.silent === 0, 'the capture has a gap');

    // The file was fetched once, by the stream, and is not part of the page
    console.log(`requests: ${JSON.stringify(requests)}`);
    expect(requests[FETCHED] === 1, 'the stream did not fetch its file exactly once');
    expect(await evaluate(`!Module.FS.analyzePath(${JSON.stringify(FETCHED)}).exists`),
      'the fetched file is in the file system of the page');

    const errors = log.filter((l) => /error/i.test(l));
    const warnings = log.filter((l) => /box\.audio/.test(l));
    console.log(`errors: ${errors.length}, audio warnings: ${warnings.length}`);
    expect(!errors.length, 'the log has an error');
    expect(!warnings.length, 'the log has an audio warning');
    status = failures.length ? 1 : 0;
    if (status) {
      console.log(failures.map((f) => `failed: ${f}`).join('\n'));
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

#!/usr/bin/env node
import { openPage, run, serve, sleep } from './harness.mjs';

const USAGE = `Checks the shortcuts of a text field in the wasm build, in headless Chrome.

  node test/integration/web/text_shortcuts.mjs [options] <bin dir>

The page is served on a free localhost port and opened with
test/integration/web/text_shortcuts.flecs, which the page preloads from the same server: a text
field with the value hello world. The check clicks the field through the shell of the page, then
sends key events to the canvas with the DevTools protocol, with Cmd when the platform of the user
agent is a Mac and Ctrl elsewhere; with Cmd without the keyup of the other key, as macOS browsers
send them. It passes when box.input.Input.mac follows that platform, the modifier and A select all
of the field, A is not held once the modifier is up, the page does not act on the modifier and A
but is left the modifier and V, and a paste event of the canvas replaces the selection. Exits 0
on a pass, 1 on a failure and 2 when Chrome or the page cannot start.`;

const SCENE = '/test/integration/web/text_shortcuts.flecs';
const FIELD = 'hud.form.field';

// Runs a command line in the shell of the page and returns its output
const shell = (line) => `Module.cwrap('box_command_web_run', 'string', ['string'])(` +
  `${JSON.stringify(line)})`;

// DevTools modifier bits of Ctrl and Meta
const CTRL = 2;
const META = 4;

async function main(opts) {
  const server = await serve(opts.dir, [SCENE]);
  let status = 2;
  let page = null;
  try {
    page = await openPage(opts);
    const { send, evaluate, waitFor, log } = page;
    await send('Emulation.setDeviceMetricsOverride',
      { width: 640, height: 480, deviceScaleFactor: 1, mobile: false });
    const port = server.address().port;
    await send('Page.navigate',
      { url: `http://127.0.0.1:${port}/boxrun.html?preload=${SCENE}#${encodeURIComponent(SCENE)}` });
    if (!(await waitFor('!!(window.Module && Module.FS && Module.cwrap)', 20000))) {
      throw new Error('page did not start');
    }

    const cmd = async (line) => String(await evaluate(shell(line)));
    const settle = async () => {
      for (let i = 0; i < 100 && (await cmd('input_wait')).trim() !== '0'; i++) await sleep(50);
      await sleep(200);
    };
    const ready = shell(`eval "${FIELD}[box.layout.Bounds].height > 0"`);
    if (!(await waitFor(`${ready}.trim() === 'true'`, 30000))) {
      throw new Error('the text field did not finish layout');
    }

    const mac = await evaluate(`/mac|iphone|ipad|ipod/i.test(` +
      `(navigator.userAgentData && navigator.userAgentData.platform) || navigator.platform)`);
    const inputMac = (await cmd('eval "box.input.Input[box.input.Input].mac"')).trim();
    console.log(`platform: ${await evaluate('navigator.platform')}, mac: ${mac}, ` +
      `Input.mac: ${inputMac}`);

    await cmd('mouse_click left [320, 240]');
    await settle();
    const focused = (await cmd('eval "box.ui.FocusStatus[box.ui.FocusStatus].focused.path()"'))
      .trim().replace(/"/g, '');
    console.log(`focused: ${focused}`);

    await evaluate(`window.boxKeys = []; window.addEventListener('keydown',
      (e) => window.boxKeys.push(e.code + ':' + e.defaultPrevented)); 1`);
    await evaluate("document.querySelector('#canvas').focus(); 1");
    const mod = mac ? { key: 'Meta', code: 'MetaLeft', keyCode: 91, bit: META } :
      { key: 'Control', code: 'ControlLeft', keyCode: 17, bit: CTRL };
    const key = (type, k, code, keyCode, modifiers) => send('Input.dispatchKeyEvent', {
      type, key: k, code, windowsVirtualKeyCode: keyCode, modifiers });
    const chord = async (k, code, keyCode) => {
      await key('rawKeyDown', mod.key, mod.code, mod.keyCode, mod.bit);
      await key('rawKeyDown', k, code, keyCode, mod.bit);
      if (!mac) await key('keyUp', k, code, keyCode, mod.bit);
      await key('keyUp', mod.key, mod.code, mod.keyCode, 0);
      await sleep(300);
    };

    await cmd('key_press Home');
    await settle();
    await chord('a', 'KeyA', 65);
    const selected = await cmd(`get ${FIELD} box.ui.TextEditStatus`);
    const held = (await cmd('eval "box.input.Input[box.input.Input].keys[box.input.Key.A].down"'))
      .trim();
    await chord('v', 'KeyV', 86);
    const keys = await evaluate('window.boxKeys');
    console.log(`after select all: ${selected.replace(/\s+/g, ' ')}, A held: ${held}`);
    console.log(`keydown, prevented: ${keys.join(' ')}`);

    await evaluate(`(() => { const data = new DataTransfer(); data.setData('text/plain', 'pasted');
      document.querySelector('#canvas').dispatchEvent(new ClipboardEvent('paste',
      { clipboardData: data, bubbles: true, cancelable: true })); return 1; })()`);
    await sleep(500);
    const value = (await cmd(`get ${FIELD} box.ui.TextEdit`)).trim();
    console.log(`value after paste: ${value}`);

    const all = /anchor\W*0\b/.test(selected) && /caret\W*11\b/.test(selected);
    const preventA = keys.includes('KeyA:true');
    const keepV = keys.includes('KeyV:false');
    const errors = log.filter((l) => /error/i.test(l));
    console.log(`errors: ${errors.length}`);
    status = inputMac === String(mac) && focused === FIELD && all && held === 'false' && preventA && keepV &&
      /value\W*pasted\W/.test(value) && !errors.length ? 0 : 1;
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

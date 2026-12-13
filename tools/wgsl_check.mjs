#!/usr/bin/env node
import { execFileSync } from 'node:child_process';
import { existsSync, mkdtempSync, readFileSync, rmSync } from 'node:fs';
import { homedir, tmpdir } from 'node:os';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';

const PACKAGE = 'webgpu@0.6.2';
const HOME = process.env.BOX_WGSL_HOME || join(homedir(), '.cache', 'box', 'wgsl');
const ENTRY = join(HOME, 'node_modules', 'webgpu', 'index.js');
const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), '..');
const keep = {};
const USAGE = `Validates the shaders the engine compiles with Tint, the browser's compiler, through
Dawn's node binding.

  node tools/wgsl_check.mjs --install          install the validator when it is missing
  node tools/wgsl_check.mjs [--env <name>]     build boxrun with bake3 --local-env[=name] and
                                               validate the shaders it writes with --shaders
  node tools/wgsl_check.mjs <file>             validate the records of boxrun --shaders <file>
  node tools/wgsl_check.mjs -                  validate those records from stdin

boxrun --shaders writes every Shader of the engine, each variant with its defines, after the
engine's preprocessor (box_shader_write): a record of its name, its code and the file:line of
every line, each ended by a null character. Errors point at the original file and line. A
shader that enables a WGSL extension (enable clip_distances;) is skipped, and reported, when the
validator's adapter lacks the device feature. Tint runs the WGSL uniformity analysis that native
wgpu skips. The validator is installed in $BOX_WGSL_HOME, ~/.cache/box/wgsl when unset, which
every worktree shares. Exits 0 when every shader compiles, 1 when one fails and 2 when the
shaders cannot be written or the validator cannot run.`;

function install() {
  if (!existsSync(ENTRY)) {
    console.log(`installing ${PACKAGE} into ${HOME}`);
    execFileSync('npm', ['install', '--prefix', HOME, '--no-audit', '--no-fund', PACKAGE],
      { stdio: 'inherit' });
  }
  console.log(`validator: ${ENTRY}`);
}

function feature(extension) {
  return extension === 'f16' ? 'shader-f16' : extension.replaceAll('_', '-');
}

function parseRecords(text) {
  const parts = text.split('\0');
  const shaders = [];
  for (let i = 0; i + 2 < parts.length; i += 3) {
    const origin = parts[i + 2].split('\n').filter(Boolean).map((at) => {
      const colon = at.lastIndexOf(':');
      return { file: at.slice(0, colon), line: Number(at.slice(colon + 1)) };
    });
    const features = [...parts[i + 1].matchAll(/^\s*enable\s+([\w\s,]+);/gm)]
      .flatMap((m) => m[1].split(',').map((e) => feature(e.trim())));
    shaders.push({ name: parts[i], code: parts[i + 1], origin, features });
  }
  return shaders;
}

function writeShaders(env) {
  const dir = mkdtempSync(join(tmpdir(), 'wgsl_check-'));
  const file = join(dir, 'shaders');
  try {
    execFileSync('bake3', ['run', 'apps/boxrun', env ? `--local-env=${env}` : '--local-env',
      '--', '--shaders', file], { cwd: ROOT, stdio: ['ignore', 'ignore', 'inherit'] });
    return readFileSync(file, 'utf8');
  } catch (err) {
    console.log(`wgsl_check: boxrun --shaders failed: ${err.message}`);
    return null;
  } finally {
    rmSync(dir, { recursive: true, force: true });
  }
}

function readInputs(args) {
  if (args[0] === '-') {
    return parseRecords(readFileSync(0, 'utf8'));
  }
  if (args[0] === '--env' || !args.length) {
    const text = writeShaders(args[1]);
    return text === null ? null : parseRecords(text);
  }
  return parseRecords(readFileSync(args[0], 'utf8'));
}

async function openDevice(features) {
  if (!existsSync(ENTRY)) {
    console.log(`wgsl_check: ${PACKAGE} is not installed in ${HOME}, ` +
      'run node tools/wgsl_check.mjs --install');
    return null;
  }
  const { create, globals } = await import(pathToFileURL(ENTRY).href);
  Object.assign(globalThis, globals);
  keep.gpu = create([]);
  const adapter = await keep.gpu.requestAdapter();
  if (!adapter) {
    console.log('wgsl_check: no WebGPU adapter');
    return null;
  }
  const requiredFeatures = features.filter((f) => adapter.features.has(f));
  return adapter.requestDevice({ requiredFeatures });
}

async function check(device, shader) {
  device.pushErrorScope('validation');
  const module = device.createShaderModule({ label: shader.name, code: shader.code });
  const info = await module.getCompilationInfo();
  await device.popErrorScope();
  const lines = shader.code.split('\n');
  let errors = 0;
  for (const m of info.messages) {
    if (m.type === 'warning') {
      continue;
    }
    errors += m.type === 'error' ? 1 : 0;
    const at = shader.origin[m.lineNum - 1] || { file: shader.name, line: m.lineNum };
    console.log(`${at.file}:${at.line}:${m.linePos}: ${m.type}: ${m.message}`);
    if (m.type === 'error' && m.lineNum > 0) {
      console.log(`    ${lines[m.lineNum - 1].trim()}`);
    }
  }
  return errors;
}

async function main() {
  const args = process.argv.slice(2);
  if (args[0] === '--help' || args[0] === '-h') {
    console.log(USAGE);
    return 0;
  }
  if (args[0] === '--install') {
    install();
    return 0;
  }
  const shaders = readInputs(args);
  if (!shaders) {
    return 2;
  }
  const device = await openDevice([...new Set(shaders.flatMap((s) => s.features))]);
  if (!device) {
    return 2;
  }
  let failed = 0;
  let skipped = 0;
  for (const shader of shaders) {
    const missing = shader.features.find((f) => !device.features.has(f));
    if (missing) {
      console.log(`skip ${shader.name}: the validator lacks the ${missing} feature`);
      skipped++;
      continue;
    }
    const errors = await check(device, shader);
    failed += errors ? 1 : 0;
    if (!errors) {
      console.log(`ok ${shader.name}`);
    }
  }
  device.destroy();
  const checked = shaders.length - skipped;
  console.log(`wgsl_check: ${checked - failed} of ${checked} shader(s) passed` +
    (skipped ? `, ${skipped} skipped` : ''));
  return failed ? 1 : 0;
}

process.exit(await main());

// Headless capture of a QtPsd React Native export (see README.md).
//
//   node capture.mjs --work <dir> --out <png> [--width W --height H] [--timeout ms]
//
// <dir>/export is a copy of the export (components/MainScreen.tsx, assets/).
// The export is bundled with esbuild ("react-native" -> react-native-web,
// react-native-svg through its web build), loaded from a file URL in
// chrome-headless-shell driven by puppeteer-core, and the document-size area
// at the top-left corner (where the root View sits) is written to the PNG.
//
// Environment (tools/reactnative_capture/prepare.sh writes them to env.sh):
//   RN_CAPTURE_HOME    toolchain home (<home>/app/node_modules)
//   RN_CAPTURE_CHROME  chrome-headless-shell executable
import { createRequire } from 'node:module';
import { readFileSync, writeFileSync, mkdirSync, copyFileSync, existsSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));

function parseArgs(argv) {
  const args = { timeout: 60000 };
  for (let i = 0; i < argv.length; i++) {
    const key = argv[i];
    const value = argv[i + 1];
    switch (key) {
      case '--work': args.work = resolve(value); i++; break;
      case '--out': args.out = resolve(value); i++; break;
      case '--width': args.width = parseInt(value, 10); i++; break;
      case '--height': args.height = parseInt(value, 10); i++; break;
      case '--timeout': args.timeout = parseInt(value, 10); i++; break;
      default: throw new Error(`unknown argument: ${key}`);
    }
  }
  if (!args.work || !args.out) throw new Error('--work and --out are required');
  return args;
}

const fail = (message) => { console.error(message); process.exit(1); };

// The exporter writes the document size into the root style:
//   root: { flex: 1, width: W, height: H, ... }
function documentSize(screenFile) {
  const source = readFileSync(screenFile, 'utf8');
  const root = /\broot:\s*\{([^}]*)\}/.exec(source);
  if (!root) return null;
  const w = /\bwidth:\s*(\d+(?:\.\d+)?)/.exec(root[1]);
  const h = /\bheight:\s*(\d+(?:\.\d+)?)/.exec(root[1]);
  return w && h ? { width: Math.round(Number(w[1])), height: Math.round(Number(h[1])) } : null;
}

async function main() {
  const args = parseArgs(process.argv.slice(2));
  const home = process.env.RN_CAPTURE_HOME;
  const chrome = process.env.RN_CAPTURE_CHROME;
  if (!home || !chrome) fail('RN_CAPTURE_HOME / RN_CAPTURE_CHROME are not set (source <home>/env.sh)');
  const modules = join(home, 'app', 'node_modules');
  const require = createRequire(join(home, 'app', 'package.json'));
  const esbuild = require('esbuild');
  const { default: puppeteer } = await import(pathToFileURL(require.resolve('puppeteer-core')).href);

  const exportDir = join(args.work, 'export');
  const screen = ['tsx', 'ts', 'jsx', 'js'].map((e) => join(exportDir, 'components', `MainScreen.${e}`)).find(existsSync);
  if (!screen) fail(`no components/MainScreen.tsx in ${exportDir}`);

  let size = args.width > 0 && args.height > 0 ? { width: args.width, height: args.height } : documentSize(screen);

  // ---- bundle ----------------------------------------------------------------
  const out = join(args.work, 'out');
  mkdirSync(out, { recursive: true });
  copyFileSync(join(here, 'index.html'), join(out, 'index.html'));
  const screenPlugin = {
    name: 'qtpsd-screen',
    setup(build) {
      build.onResolve({ filter: /^@qtpsd\/screen$/ }, () => ({ path: screen }));
    },
  };
  try {
    await esbuild.build({
      entryPoints: [join(here, 'entry.jsx')],
      outfile: join(out, 'bundle.js'),
      bundle: true,
      format: 'iife',
      platform: 'browser',
      target: 'chrome120',
      jsx: 'automatic',
      nodePaths: [modules],
      alias: { 'react-native': 'react-native-web' },
      resolveExtensions: ['.web.tsx', '.web.ts', '.web.jsx', '.web.js', '.tsx', '.ts', '.jsx', '.js', '.mjs', '.json'],
      mainFields: ['browser', 'module', 'main'],
      loader: {
        '.png': 'file', '.jpg': 'file', '.jpeg': 'file', '.gif': 'file', '.webp': 'file', '.bmp': 'file',
        '.svg': 'file', '.ttf': 'file', '.otf': 'file',
        '.js': 'jsx',
      },
      assetNames: 'assets/[name]-[hash]',
      publicPath: '.',
      define: {
        'process.env.NODE_ENV': '"production"',
        __DEV__: 'false',
        global: 'globalThis',
      },
      plugins: [screenPlugin],
      logLevel: 'warning',
    });
  } catch (e) {
    fail(`esbuild failed: ${e.message}`);
  }

  // ---- render ----------------------------------------------------------------
  const browser = await puppeteer.launch({
    executablePath: chrome,
    headless: 'shell',
    args: [
      '--no-sandbox',
      '--allow-file-access-from-files',
      '--disable-gpu',
      '--font-render-hinting=none',
      '--disable-lcd-text',
      '--force-color-profile=srgb',
      '--hide-scrollbars',
    ],
    env: process.env,
  });
  const errors = [];
  try {
    const page = await browser.newPage();
    page.on('pageerror', (e) => errors.push(String(e && e.message || e)));
    page.on('console', (m) => { if (m.type() === 'error') errors.push(m.text()); });
    page.setDefaultTimeout(args.timeout);
    const initial = size || { width: 4096, height: 4096 };
    await page.setViewport({ width: initial.width, height: initial.height, deviceScaleFactor: 1 });
    await page.goto(pathToFileURL(join(out, 'index.html')).href, { waitUntil: 'load' });

    await page.waitForFunction(() => window.__qtpsdError || document.querySelector('#root > *'));
    const renderError = await page.evaluate(() => window.__qtpsdError || null);
    if (renderError) throw new Error(`render failed: ${renderError}`);

    // Wait until fonts and images are loaded and the page stopped changing:
    // every <img> complete, no new resource loads and no DOM mutation for a few
    // frames (react-native-web swaps an Image in after its loader finished).
    await page.evaluate(async () => {
      const frame = () => new Promise((r) => requestAnimationFrame(() => r()));
      let mutations = 0;
      new MutationObserver((list) => { mutations += list.length; })
        .observe(document.body, { subtree: true, childList: true, attributes: true });
      let stable = 0;
      let last = -1;
      const start = performance.now();
      while (stable < 6 && performance.now() - start < 20000) {
        await document.fonts.ready;
        const images = Array.from(document.images);
        await Promise.all(images.map((img) => (img.complete ? null : img.decode().catch(() => null))));
        const signature = performance.getEntriesByType('resource').length * 100000 + mutations;
        const done = images.every((img) => img.complete) && document.fonts.status === 'loaded';
        stable = done && signature === last ? stable + 1 : 0;
        last = signature;
        await frame();
        await new Promise((r) => setTimeout(r, 50));
      }
    });

    const rootRect = await page.evaluate(() => {
      const r = document.querySelector('#root > *').getBoundingClientRect();
      return { x: r.x, y: r.y, width: Math.round(r.width), height: Math.round(r.height) };
    });
    if (!size) size = { width: rootRect.width, height: rootRect.height };
    if (!(size.width > 0 && size.height > 0)) throw new Error(`empty document size: ${JSON.stringify(size)}`);
    if (rootRect.width !== size.width || rootRect.height !== size.height) {
      console.error(`note: root view is ${rootRect.width}x${rootRect.height}, capturing ${size.width}x${size.height}`);
    }
    if (size.width !== initial.width || size.height !== initial.height) {
      await page.setViewport({ width: size.width, height: size.height, deviceScaleFactor: 1 });
      await page.evaluate(() => new Promise((r) => requestAnimationFrame(() => requestAnimationFrame(r))));
    }

    mkdirSync(dirname(args.out), { recursive: true });
    const png = await page.screenshot({
      type: 'png',
      omitBackground: true,
      clip: { x: 0, y: 0, width: size.width, height: size.height },
      captureBeyondViewport: false,
    });
    writeFileSync(args.out, png);
  } finally {
    await browser.close();
  }
  if (errors.length) console.error(`page messages:\n  ${errors.join('\n  ')}`);
}

main().catch((e) => fail(String(e && e.stack || e)));

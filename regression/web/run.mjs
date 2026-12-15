// The Web build's checks, in headless Chrome over the DevTools protocol.
// Plain node (22 or later: its WebSocket), no packages.
//
//   node regression/web/run.mjs <smoke|gate|shots|scene> --site <dir> --data <pak0.pk3> [options]
//
//   smoke   the page as a player gets it: the demo fetched from --data (served
//           as testdata/pak0.pk3, never from archive.org), click to play,
//           `+map q3dm1` (or --map), then --seconds of play; passes when
//           frames were presented, the canvas shows a picture and the
//           console has no WebGPU error. Screenshots go to --out.
//   gate    the regression gate's capture (regression/gate.sh) on the Web:
//           the pinned state, the gate demo under timedemo 1, every frame
//           that drew the world read back from the canvas and hashed
//           (hashes.txt, XXH64 of the RGB rows bottom row first, as
//           tr_gate.c does), a PNG every 30th; --out is then a capture that
//           `gate.sh compare <native capture> <out> --perceptual` takes.
//   shots   smoke's run with a screenshot every --every seconds.
//   scene   gate.sh scene on the Web: regression/scenes/<--scene>.cfg run
//           after start-up (+exec scene.cfg) with gate.sh's scene autoexec
//           and --set lines, its marked frames read back as gate's are
//           (@CAPTURE@ is the Web's capture), a PNG of each; --assets puts
//           a directory's files (a pk3 of test textures) in demoq3.
//
//   --site <dir>        the laid-out site (build-web/site)
//   --data <file>       the demo's pak0.pk3
//   --out <dir>         where captures, screenshots and console.log go
//   --chrome <path>     Chrome (default: the usual place on macOS/Linux)
//   --seconds <n>       smoke/shots: seconds of play after the map loads (20)
//   --every <n>         shots: seconds between screenshots (5)
//   --map <name>        smoke/shots: the map (q3dm1); none for no map, the
//                       game's first menu
//   --profile <name>    gate: default or showcase, as gate.sh
//   --set <cvar=value>  gate, scene: one more set line for the autoexec
//                       (repeatable)
//   --scene <name>      scene: regression/scenes/<name>.cfg, or a .cfg file's
//                       path
//   --assets <dir>      gate, scene: files put in demoq3 before main()
//                       (gate.sh scene's --assets)
//   --withhold <name>   a WebGPU feature left out of the device's request
//                       (Module.eacpWebGPUWithheldFeatures; repeatable), e.g.
//                       texture-compression-bc for the BC decode path
//   --size <WxH>       the window (gate, scene: 640x480; otherwise 1280x720)
//   --timeout <n>       give up after n seconds (300)
//   --headful           a visible window instead of headless
//   --base <path>       serve the site under this path only (/QuakeEACP/, as
//                       GitHub Pages does), to catch a path that is not
//                       relative
//   --choose            smoke/shots: start as a first visit does, with the
//                       page's choice (Play the demo) and the download's
//                       progress, instead of a remembered choice of the demo
//   --browser <name>    chrome (the default, headless, over the DevTools
//                       protocol) or safari (macOS, a window, over
//                       safaridriver's WebDriver; see launchSafari for the
//                       one-time setup). smoke and shots; a gate needs the
//                       page exactly 640x480, which only Chrome is made to give
//
// The page is served with this script's harness first in its <head>: the
// console comes back through it (console.log in --out), the frames it reads
// back, and the counters smoke reads.
//
// How a frame is read on the Web: the engine names the frame
// (renderercommon/tr_gate.c, Module.qeacpGateFrame) and shows it without
// the gamma ramp; this page reads the canvas back in a microtask queued
// there, which runs once the frame is drawn, in the same task, while the
// canvas still holds it.

import {spawn} from 'node:child_process';
import fs from 'node:fs';
import http from 'node:http';
import os from 'node:os';
import path from 'node:path';
import zlib from 'node:zlib';

const here = path.dirname(new URL(import.meta.url).pathname);
const gateDemo = path.join(here, '..', 'demos', 'gate.dm_68');
const scenes = path.join(here, '..', 'scenes');

// gate.sh's do_scene autoexec (com_maxfps 0: the eacp build's)
const sceneState = [
    'set r_mode -1', 'set r_customwidth 640', 'set r_customheight 480', 'set r_fullscreen 0',
    'set r_noborder 0', 'set s_initsound 0', 'set in_mouse 0', 'set com_introplayed 1',
    'set cl_renderer opengl2', 'set sv_pure 0', 'set bot_enable 0', 'set r_gateCaptureEvery 1',
    'set r_drawSunRays 0', 'set r_flares 0', 'set con_notifytime 0', 'set cg_drawFPS 0',
    'set cg_lagometer 0', 'set com_maxfps 0', 'set r_swapInterval 0'];

// gate.sh's pinned_state and profile_state
const pinnedState = [
    'set com_maxfps 0', 'set r_swapInterval 0', 'set r_mode -1', 'set r_customwidth 640',
    'set r_customheight 480', 'set r_fullscreen 0', 'set r_noborder 0', 'set s_initsound 0',
    'set r_drawSunRays 0', 'set r_flares 0', 'set in_mouse 0', 'set net_enabled 0',
    'set con_notifytime 0', 'set cg_lagometer 0', 'set cg_drawFPS 0', 'set r_gateCaptureEvery 30',
    'set timedemo 1', 'set nextdemo quit'];
const profiles = {
    default: ['set cl_renderer opengl2'],
    showcase: ['set cl_renderer opengl2', 'set r_forceSun 1', 'set r_ssao 1', 'set r_cubeMapping 1',
               'set r_genNormalMaps 1', 'set r_parallaxMapping 1'],
};

function die(message)
{
    console.error(`run.mjs: ${message}`);
    process.exit(2);
}

function parse(argv)
{
    const options = {mode: argv[0], seconds: 20, every: 5, map: 'q3dm1', profile: 'default',
                     sets: [], withhold: [], timeout: 300, headful: false, size: null};

    if (!['smoke', 'gate', 'shots', 'scene'].includes(options.mode))
        die('usage: run.mjs <smoke|gate|shots|scene> --site <dir> --data <pak0.pk3> [options]');

    for (let i = 1; i < argv.length; i++)
    {
        const flag = argv[i];
        const value = () => argv[++i] ?? die(`${flag} needs a value`);

        switch (flag)
        {
            case '--site': options.site = path.resolve(value()); break;
            case '--data': options.data = path.resolve(value()); break;
            case '--out': options.out = path.resolve(value()); break;
            case '--chrome': options.chrome = value(); break;
            case '--seconds': options.seconds = Number(value()); break;
            case '--every': options.every = Number(value()); break;
            case '--map': options.map = value(); break;
            case '--profile': options.profile = value(); break;
            case '--set': options.sets.push(value()); break;
            case '--scene':
                options.scene = value();
                options.sceneFile = options.scene.endsWith('.cfg') ? path.resolve(options.scene)
                                                                   : path.join(scenes, `${options.scene}.cfg`);
                break;
            case '--assets': options.assets = path.resolve(value()); break;
            case '--withhold': options.withhold.push(value()); break;
            case '--size': options.size = value(); break;
            case '--timeout': options.timeout = Number(value()); break;
            case '--headful': options.headful = true; break;
            case '--browser': options.browser = value(); break;
            case '--choose': options.choose = true; break;
            case '--base': options.base = value(); break;
            default: die(`unknown option ${flag}`);
        }
    }

    if (!options.site || !fs.existsSync(path.join(options.site, 'index.html')))
        die('--site must be the laid-out site (build-web/site)');
    if (!options.data || !fs.existsSync(options.data))
        die('--data must be the demo\'s pak0.pk3');
    if (!profiles[options.profile])
        die(`unknown profile ${options.profile}`);
    if (options.mode === 'scene' && !(options.sceneFile && fs.existsSync(options.sceneFile)))
        die('scene needs --scene <name> (regression/scenes/<name>.cfg) or --scene <file.cfg>');
    if (options.assets && !fs.statSync(options.assets, {throwIfNoEntry: false})?.isDirectory())
        die('--assets must be a directory');

    options.out ??= path.resolve(`web-${options.mode}-${Date.now()}`);
    options.size ??= ['gate', 'scene'].includes(options.mode) ? '640x480' : '1280x720';
    options.chrome ??= process.platform === 'darwin'
        ? '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome'
        : ['/usr/bin/google-chrome', '/usr/bin/chromium', '/usr/bin/chromium-browser']
              .find(p => fs.existsSync(p));

    options.browser ??= 'chrome';
    options.base = ('/' + (options.base ?? '') + '/').replace(/\/+/g, '/');
    if (!['chrome', 'safari'].includes(options.browser))
        die('--browser is chrome or safari');
    if (options.browser === 'chrome' && (!options.chrome || !fs.existsSync(options.chrome)))
        die('no Chrome; pass --chrome <path>');

    return options;
}

// ---- XXH64 (seed 0), as tr_gate.c ------------------------------------------

const mask = (1n << 64n) - 1n;
const P1 = 0x9E3779B185EBCA87n, P2 = 0xC2B2AE3D27D4EB4Fn, P3 = 0x165667B19E3779F9n;
const P4 = 0x85EBCA77C2B2AE63n, P5 = 0x27D4EB2F165667C5n;
const rotl = (x, r) => ((x << BigInt(r)) | (x >> BigInt(64 - r))) & mask;
const round = (acc, lane) => (rotl((acc + lane * P2) & mask, 31) * P1) & mask;
const merge = (acc, value) => (((acc ^ round(0n, value)) * P1) + P4) & mask;

function xxh64(bytes)
{
    const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
    const length = bytes.byteLength;
    let at = 0;
    let h;

    if (length >= 32)
    {
        let v1 = (P1 + P2) & mask, v2 = P2, v3 = 0n, v4 = (mask + 1n - P1) & mask;

        for (; at + 32 <= length; at += 32)
        {
            v1 = round(v1, view.getBigUint64(at, true));
            v2 = round(v2, view.getBigUint64(at + 8, true));
            v3 = round(v3, view.getBigUint64(at + 16, true));
            v4 = round(v4, view.getBigUint64(at + 24, true));
        }

        h = (rotl(v1, 1) + rotl(v2, 7) + rotl(v3, 12) + rotl(v4, 18)) & mask;
        h = merge(h, v1); h = merge(h, v2); h = merge(h, v3); h = merge(h, v4);
    }
    else
        h = P5;

    h = (h + BigInt(length)) & mask;

    for (; at + 8 <= length; at += 8)
        h = ((rotl(h ^ round(0n, view.getBigUint64(at, true)), 27) * P1) + P4) & mask;

    if (at + 4 <= length)
    {
        h = ((rotl(h ^ ((BigInt(view.getUint32(at, true)) * P1) & mask), 23) * P2) + P3) & mask;
        at += 4;
    }

    for (; at < length; at++)
        h = (rotl(h ^ ((BigInt(bytes[at]) * P5) & mask), 11) * P1) & mask;

    h ^= h >> 33n; h = (h * P2) & mask;
    h ^= h >> 29n; h = (h * P3) & mask;
    h ^= h >> 32n;
    return h;
}

if (xxh64(new Uint8Array(0)).toString(16) !== 'ef46db3751d8e999'
    || xxh64(new TextEncoder().encode('abc')).toString(16) !== '44bc2cf5ad770999')
    die('XXH64 does not reproduce its test vectors');

// ---- PNG -------------------------------------------------------------------

const crcTable = Array.from({length: 256}, (_, n) =>
{
    let c = n;
    for (let k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ (c >>> 1) : c >>> 1;
    return c >>> 0;
});

function crc32(buffer)
{
    let c = 0xFFFFFFFF;
    for (const byte of buffer) c = crcTable[(c ^ byte) & 0xFF] ^ (c >>> 8);
    return (c ^ 0xFFFFFFFF) >>> 0;
}

function chunk(type, data)
{
    const head = Buffer.alloc(8);
    head.writeUInt32BE(data.length, 0);
    head.write(type, 4, 'ascii');
    const tail = Buffer.alloc(4);
    tail.writeUInt32BE(crc32(Buffer.concat([head.subarray(4), data])), 0);
    return Buffer.concat([head, data, tail]);
}

// rows of packed RGB, top row first
function png(rgb, width, height)
{
    const header = Buffer.alloc(13);
    header.writeUInt32BE(width, 0);
    header.writeUInt32BE(height, 4);
    header[8] = 8; header[9] = 2;
    const raw = Buffer.alloc((width * 3 + 1) * height);
    for (let y = 0; y < height; y++)
        rgb.copy(raw, y * (width * 3 + 1) + 1, y * width * 3, (y + 1) * width * 3);
    return Buffer.concat([Buffer.from([0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A]),
                          chunk('IHDR', header), chunk('IDAT', zlib.deflateSync(raw)),
                          chunk('IEND', Buffer.alloc(0))]);
}

// ---- the server ------------------------------------------------------------

const types = {'.html': 'text/html', '.js': 'text/javascript', '.wasm': 'application/wasm',
               '.pk3': 'application/octet-stream', '.json': 'application/json'};

// The page is served with the harness's script first in its <head>, so it
// runs before the page's own in any browser (no DevTools protocol needed).
function serve(options, capture, log)
{
    const harness = harnessScript(options);

    const server = http.createServer((request, response) =>
    {
        const url = new URL(request.url, 'http://localhost');

        // Cross-origin isolated, as a threads build (QEACP_WEB_THREADS) needs
        // for its SharedArrayBuffer; a one-thread build runs the same under
        // them. The page's coi-serviceworker.js then has nothing to do.
        response.setHeader('Cross-Origin-Opener-Policy', 'same-origin');
        response.setHeader('Cross-Origin-Embedder-Policy', 'require-corp');

        // --base: the site only under that path, as GitHub Pages serves a
        // project's (/<repo>/), so a path that is not relative fails here
        if (!url.pathname.startsWith(options.base))
        {
            log(`run.mjs: 404 for ${url.pathname} (outside ${options.base})`);
            response.writeHead(404);
            response.end();
            return;
        }
        url.pathname = '/' + url.pathname.slice(options.base.length);

        if (request.method === 'POST' && url.pathname === '/qeacp/log')
        {
            const parts = [];
            request.on('data', part => parts.push(part));
            request.on('end', () =>
            {
                for (const line of JSON.parse(Buffer.concat(parts).toString('utf8')))
                    log(line);
                response.end('ok');
            });
            return;
        }

        if (url.pathname === '/' || url.pathname === '/index.html')
        {
            const page = fs.readFileSync(path.join(options.site, 'index.html'), 'utf8')
                             .replace('<head>', `<head>\n<script>${harness}</script>`);
            response.writeHead(200, {'Content-Type': 'text/html', 'Cache-Control': 'no-store'});
            response.end(page);
            return;
        }

        if (request.method === 'POST' && url.pathname === '/qeacp/frame')
        {
            const parts = [];
            request.on('data', part => parts.push(part));
            request.on('end', () =>
            {
                capture(Number(url.searchParams.get('n')), Number(url.searchParams.get('w')),
                        Number(url.searchParams.get('h')), url.searchParams.get('png') === '1',
                        Buffer.concat(parts));
                response.end('ok');
            });
            return;
        }

        // --assets: qeacp/assets/<name>, one of the directory's own files
        const asset = options.assets && url.pathname.startsWith('/qeacp/assets/')
            ? assetFiles(options).find(name => name === decodeURIComponent(url.pathname.slice(14)))
            : undefined;

        const file = url.pathname === '/testdata/pak0.pk3'
            ? options.data
            : asset !== undefined ? path.join(options.assets, asset)
            : path.join(options.site, path.normalize(decodeURIComponent(url.pathname === '/' ? '/index.html' : url.pathname)));

        if (!file.startsWith(options.site) && file !== options.data && asset === undefined || !fs.existsSync(file)
            || !fs.statSync(file).isFile())
        {
            log(`run.mjs: 404 for ${request.url}`);
            response.writeHead(404);
            response.end();
            return;
        }

        response.writeHead(200, {'Content-Type': types[path.extname(file)] ?? 'application/octet-stream',
                                 'Content-Length': fs.statSync(file).size,
                                 'Cache-Control': 'no-store'});
        fs.createReadStream(file).pipe(response);
    });

    return new Promise(resolve => server.listen(0, '127.0.0.1', () => resolve(server)));
}

// ---- Chrome over the DevTools protocol -------------------------------------

async function launchChrome(options, profile)
{
    const [width, height] = options.size.split('x').map(Number);
    const linux = process.platform === 'linux'
        ? ['--enable-features=Vulkan', '--use-vulkan=swiftshader', '--use-webgpu-adapter=swiftshader',
           '--use-angle=swiftshader']
        : [];
    const chrome = spawn(options.chrome,
                         [...(options.headful ? [] : ['--headless=new']), '--no-first-run',
                          '--no-default-browser-check', '--enable-unsafe-webgpu', ...linux,
                          '--autoplay-policy=no-user-gesture-required',
                          '--force-device-scale-factor=1', `--window-size=${width},${height}`,
                          '--remote-debugging-port=0', `--user-data-dir=${profile}`, 'about:blank'],
                         {stdio: 'ignore', detached: process.platform !== 'win32'});

    const portFile = path.join(profile, 'DevToolsActivePort');
    for (let i = 0; i < 200 && !fs.existsSync(portFile); i++)
        await new Promise(r => setTimeout(r, 50));
    if (!fs.existsSync(portFile))
        die('Chrome did not start its DevTools server');

    const port = fs.readFileSync(portFile, 'utf8').split('\n')[0];
    let pages = [];
    for (let i = 0; i < 100 && !pages.length; i++)
    {
        pages = (await (await fetch(`http://127.0.0.1:${port}/json/list`)).json())
                    .filter(target => target.type === 'page');
        if (!pages.length) await new Promise(r => setTimeout(r, 50));
    }

    const socket = new WebSocket(pages[0].webSocketDebuggerUrl);
    await new Promise((resolve, reject) => { socket.onopen = resolve; socket.onerror = reject; });

    let next = 1;
    const waiting = new Map();
    const listeners = [];
    socket.onmessage = event =>
    {
        const message = JSON.parse(event.data);
        if (message.id && waiting.has(message.id))
        {
            const {resolve, reject} = waiting.get(message.id);
            waiting.delete(message.id);
            message.error ? reject(new Error(message.error.message)) : resolve(message.result);
        }
        else if (message.method)
            listeners.forEach(listener => listener(message.method, message.params));
    };

    const send = (method, params = {}) => new Promise((resolve, reject) =>
    {
        const id = next++;
        waiting.set(id, {resolve, reject});
        socket.send(JSON.stringify({id, method, params}));
    });

    const evaluate = async expression =>
    {
        const result = await send('Runtime.evaluate', {expression, awaitPromise: true, returnByValue: true});
        return result.result?.value;
    };

    const stop = () =>
    {
        try { socket.close(); } catch {}
        try { process.kill(-chrome.pid, 'SIGKILL'); } catch {}
        try { chrome.kill('SIGKILL'); } catch {}
    };

    const browser = {send, evaluate, on: listener => listeners.push(listener), stop, width, height};

    browser.start = async (url, onLine) =>
    {
        browser.on((method, params) =>
        {
            // what the GPU process and Chrome itself say; the page's own
            // console comes through the harness (/qeacp/log)
            if (method === 'Log.entryAdded')
                onLine(`[${params.entry.source}] ${params.entry.text}`);
            else if (method === 'Runtime.exceptionThrown')
                onLine('exception: ' + (params.exceptionDetails.exception?.description
                                        ?? params.exceptionDetails.text));
        });

        await send('Runtime.enable');
        await send('Log.enable');
        await send('Page.enable');
        // the page exactly --size, whatever the window's own furniture takes
        await send('Emulation.setDeviceMetricsOverride',
                   {width, height, deviceScaleFactor: 1, mobile: false});
        await send('Page.navigate', {url});
    };

    browser.click = async () =>
    {
        for (const type of ['mousePressed', 'mouseReleased'])
            await send('Input.dispatchMouseEvent',
                       {type, x: width / 2, y: height / 2, button: 'left', clickCount: 1});
    };

    browser.screenshot = async () =>
        Buffer.from((await send('Page.captureScreenshot', {format: 'png'})).data, 'base64');

    return browser;
}

// ---- Safari over WebDriver (safaridriver) ----------------------------------
//
// Needs, once per Mac: Safari > Settings > Advanced > "Show features for web
// developers", then Settings > Developer > "Allow remote automation", and
// `safaridriver --enable` in a terminal (it asks for an administrator's
// password). Safari runs in a window of its own while it is driven.

async function launchSafari(options)
{
    const [width, height] = options.size.split('x').map(Number);
    const port = 4400 + Math.floor(Math.random() * 500);
    const driver = spawn('/usr/bin/safaridriver', ['-p', String(port)], {stdio: 'ignore'});
    const base = `http://127.0.0.1:${port}`;

    for (let i = 0; i < 100; i++)
    {
        try { if ((await fetch(`${base}/status`)).ok) break; }
        catch {}
        await new Promise(r => setTimeout(r, 100));
    }

    const call = async (method, route, body) =>
    {
        const response = await fetch(`${base}${route}`, {
            method, headers: {'Content-Type': 'application/json'},
            body: body === undefined ? undefined : JSON.stringify(body)});
        const result = await response.json();
        if (result.value?.error)
            throw new Error(`${result.value.error}: ${result.value.message}`);
        return result.value;
    };

    let session;
    try
    {
        session = (await call('POST', '/session',
                              {capabilities: {alwaysMatch: {browserName: 'safari'}}})).sessionId;
    }
    catch (error)
    {
        driver.kill();
        die(`Safari: ${error.message}\nrun.mjs: enable it once: Safari > Settings > Advanced > "Show features `
            + 'for web developers"; Settings > Developer > "Allow remote automation"; then '
            + '`safaridriver --enable` in a terminal');
    }

    const at = route => `/session/${session}${route}`;

    // the window: the page gets what its furniture leaves of it
    await call('POST', at('/window/rect'), {x: 0, y: 0, width, height: height + 80}).catch(() => {});

    const browser = {width, height};

    browser.evaluate = expression => call('POST', at('/execute/async'), {
        script: `const done = arguments[arguments.length - 1];
                 Promise.resolve((0, eval)(arguments[0])).then(done, e => done('error: ' + e));`,
        args: [expression]});

    browser.start = url => call('POST', at('/url'), {url});

    browser.click = async () =>
    {
        const element = await call('POST', at('/element'), {using: 'css selector', value: '#overlay'});
        await call('POST', at(`/element/${Object.values(element)[0]}/click`), {});
    };

    browser.screenshot = async () => Buffer.from(await call('GET', at('/screenshot')), 'base64');

    browser.stop = () =>
    {
        call('DELETE', at('')).catch(() => {}).finally(() => driver.kill());
    };

    return browser;
}

// --assets' files (top level only, as gate.sh copies a flat directory)
function assetFiles(options)
{
    return fs.readdirSync(options.assets).filter(name => fs.statSync(path.join(options.assets, name)).isFile());
}

// The page's side: the gate's readback, and the frame counter smoke reads.
function harnessScript(options)
{
    const files = [];
    const home = '/home/web_user/.local/share/Quake3/demoq3';
    const sets = options.sets.map(set => set.startsWith('set ') ? set : `set ${set.replace('=', ' ')}`);

    if (options.mode === 'gate')
    {
        const autoexec = [...pinnedState, ...profiles[options.profile], ...sets,
                          'set r_gateCapture web'].join('\n') + '\n';
        files.push({path: `${home}/autoexec.cfg`, base64: Buffer.from(autoexec).toString('base64')});
        files.push({path: `${home}/demos/gate.dm_68`, base64: fs.readFileSync(gateDemo).toString('base64')});
    }
    else if (options.mode === 'scene')
    {
        // gate.sh's do_scene: comments and blank lines dropped, @CAPTURE@
        // the Web's capture (any non-empty r_gateCapture)
        const scene = fs.readFileSync(options.sceneFile, 'utf8').replace(/\r/g, '')
                          .split('\n').filter(l => !/^\s*(\/\/|$)/.test(l))
                          .map(l => l.replaceAll('@CAPTURE@', 'web')).join('\n') + '\n';
        const autoexec = [...sceneState, ...sets].join('\n') + '\n';
        files.push({path: `${home}/autoexec.cfg`, base64: Buffer.from(autoexec).toString('base64')});
        files.push({path: `${home}/scene.cfg`, base64: Buffer.from(scene).toString('base64')});
    }

    // big files (a pk3) are fetched by the page, not inlined in its <head>;
    // synchronously, so they are there before the page's own script runs
    const urls = options.assets && ['gate', 'scene'].includes(options.mode)
        ? assetFiles(options).map(name => ({path: `${home}/${name}`, url: `qeacp/assets/${encodeURIComponent(name)}`}))
        : [];

    return `(() => {
    const fetchNow = url => {
        const request = new XMLHttpRequest();
        request.open('GET', url, false);
        request.overrideMimeType('text/plain; charset=x-user-defined');
        request.send();
        if (request.status !== 200) throw new Error(url + ': ' + request.status);
        const text = request.responseText;
        const bytes = new Uint8Array(text.length);
        for (let i = 0; i < text.length; i++) bytes[i] = text.charCodeAt(i) & 0xFF;
        return bytes;
    };
    ${options.choose ? '' : "localStorage.setItem('ioquake3.gameData', 'demo');"}
    const decode = text => Uint8Array.from(atob(text), c => c.charCodeAt(0));
    const state = window.qeacpHarnessState = {frames: 0, gateFrames: 0, pending: 0, errors: [], exited: null};

    // the page's console, sent to run.mjs (console.log there), in batches
    const lines = [];
    for (const level of ['log', 'info', 'warn', 'error']) {
        const own = console[level].bind(console);
        console[level] = (...args) => {
            lines.push(args.map(a => typeof a === 'string' ? a : (a && a.stack) || String(a)).join(' '));
            own(...args);
        };
    }
    addEventListener('error', e => lines.push('page error: ' + e.message));
    addEventListener('unhandledrejection', e => lines.push('unhandled rejection: ' + e.reason));
    setInterval(() => {
        if (!lines.length) return;
        state.pending++;
        fetch('qeacp/log', {method: 'POST', body: JSON.stringify(lines.splice(0))})
            .catch(() => {}).finally(() => state.pending--);
    }, 200);

    let scratch = null;
    const capture = (frame, width, height, writePng) => {
        const canvas = window.qeacpDrawnCanvas;
        if (canvas.width !== width || canvas.height !== height) {
            state.errors.push('frame ' + frame + ': canvas ' + canvas.width + 'x' + canvas.height +
                              ', engine ' + width + 'x' + height);
            return;
        }
        scratch ??= document.createElement('canvas');
        if (scratch.width !== width || scratch.height !== height) { scratch.width = width; scratch.height = height; }
        const context = scratch.getContext('2d', {willReadFrequently: true});
        context.drawImage(canvas, 0, 0);
        const rgba = context.getImageData(0, 0, width, height).data;
        state.gateFrames++;
        state.pending++;
        fetch('qeacp/frame?n=' + frame + '&w=' + width + '&h=' + height + '&png=' + (writePng ? 1 : 0),
              {method: 'POST', body: rgba})
            .catch(e => state.errors.push(String(e)))
            .finally(() => state.pending--);
    };
    // A WebGPU canvas can be read only in the task that drew it, once the
    // drawing is submitted. eacp takes the canvas's texture for a frame's
    // present and submits it before its animation-frame callback returns,
    // so what waits here runs in a microtask queued as a frame takes the
    // texture: after the callback, in the same task, while the canvas still
    // holds the frame. The engine names a gate frame before that (as it
    // ends), so its readback is that frame's.
    const afterSubmit = [];
    if (globalThis.GPUCanvasContext) {
        const getCurrentTexture = GPUCanvasContext.prototype.getCurrentTexture;
        let queued = false;
        // eacp presents into a canvas of the view's own, over the page's
        // #canvas (which keeps the input): the one read is the one drawn
        GPUCanvasContext.prototype.getCurrentTexture = function() {
            window.qeacpDrawnCanvas = this.canvas;
            if (!queued) {
                queued = true;
                queueMicrotask(() => {
                    queued = false;
                    for (const run of afterSubmit.splice(0)) run();
                });
            }
            return getCurrentTexture.call(this);
        };
    }
    window.qeacpAfterSubmit = run => afterSubmit.push(run);
    window.qeacpHarness = {
        qeacpFiles: ${JSON.stringify(files)}.map(f => ({path: f.path, data: decode(f.base64)}))
            .concat(${JSON.stringify(urls)}.map(f => ({path: f.path, data: fetchNow(f.url)}))),
        qeacpGateFrame: (frame, width, height, writePng) =>
            afterSubmit.push(() => capture(frame, width, height, writePng)),
        onExit: code => { state.exited = code; },
        ${options.withhold.length ? `eacpWebGPUWithheldFeatures: ${JSON.stringify(options.withhold)},` : ''}
    };
    const count = () => { state.frames++; requestAnimationFrame(count); };
    requestAnimationFrame(count);
})();`;
}

async function main()
{
    const options = parse(process.argv.slice(2));
    fs.mkdirSync(options.out, {recursive: true});

    const consoleLog = fs.createWriteStream(path.join(options.out, 'console.log'));
    const hashes = [];
    let webgpuErrors = 0;

    const capture = (frame, width, height, writePng, rgba) =>
    {
        // RGB, bottom row first (glReadPixels's order, tr_gate.c's hash)
        const rgb = Buffer.alloc(width * height * 3);
        for (let y = 0; y < height; y++)
        {
            const from = (height - 1 - y) * width * 4;
            for (let x = 0; x < width; x++)
            {
                rgb[(y * width + x) * 3] = rgba[from + x * 4];
                rgb[(y * width + x) * 3 + 1] = rgba[from + x * 4 + 1];
                rgb[(y * width + x) * 3 + 2] = rgba[from + x * 4 + 2];
            }
        }
        hashes.push([frame, xxh64(rgb).toString(16).padStart(16, '0')]);

        if (writePng)
        {
            const top = Buffer.alloc(rgb.length);
            for (let y = 0; y < height; y++)
                rgb.copy(top, y * width * 3, (height - 1 - y) * width * 3, (height - y) * width * 3);
            fs.writeFileSync(path.join(options.out, `frame${String(frame).padStart(6, '0')}.png`),
                             png(top, width, height));
        }
    };

    let consoleText = '';
    const line = text =>
    {
        consoleLog.write(text + '\n');
        consoleText += text + '\n';
        if (/^WebGPU:|GPUValidationError|validation error/i.test(text))
        {
            webgpuErrors++;
            console.error(text);
        }
    };

    const server = await serve(options, capture, line);
    const base = `http://127.0.0.1:${server.address().port}${options.base.replace(/\/$/, '')}`;
    const profile = fs.mkdtempSync(path.join(os.tmpdir(), 'qeacp-web-'));
    const browser = options.browser === 'safari' ? await launchSafari(options)
                                                 : await launchChrome(options, profile);
    const started = Date.now();

    const finish = code =>
    {
        browser.stop();
        server.close();
        consoleLog.end();
        setTimeout(() =>
        {
            fs.rmSync(profile, {recursive: true, force: true, maxRetries: 5});
            process.exit(code);
        }, 500);
    };

    setTimeout(() => { console.error(`run.mjs: timed out after ${options.timeout} s`); finish(124); },
               options.timeout * 1000).unref();

    const query = new URLSearchParams({demoUrl: 'testdata/pak0.pk3'});
    if (options.mode === 'gate')
        ['+demo', 'gate'].forEach(arg => query.append('arg', arg));
    else if (options.mode === 'scene')
        ['+exec', 'scene.cfg'].forEach(arg => query.append('arg', arg));
    else if (options.map !== 'none')
        ['+set', 'sv_pure', '0', '+map', options.map].forEach(arg => query.append('arg', arg));

    await browser.start(`${base}/index.html?${query}`, line);

    const wait = ms => new Promise(r => setTimeout(r, ms));
    const state = () => browser.evaluate('JSON.stringify(window.qeacpHarnessState || {})').then(JSON.parse);
    const shot = async name =>
    {
        fs.writeFileSync(path.join(options.out, name), await browser.screenshot());
        console.log(`run.mjs: ${name}`);
    };

    if (options.mode === 'gate' || options.mode === 'scene')
    {
        // the demo plays to its end and quits (nextdemo quit), as a scene's
        // cfg ends
        let last;
        for (;;)
        {
            await wait(1000);
            last = await state();
            if (last.exited !== null && last.exited !== undefined && !last.pending)
                break;
        }

        hashes.sort((a, b) => a[0] - b[0]);
        fs.writeFileSync(path.join(options.out, 'hashes.txt'), hashes.map(([n, h]) => `${n},${h}\n`).join(''));
        fs.writeFileSync(path.join(options.out, 'meta.txt'),
                         [`label=${path.basename(options.out)}`,
                          options.mode === 'scene' ? `mode=scene ${options.scene}` : `profile=${options.profile}`,
                          ...(options.assets ? [`assets=${options.assets}`] : []),
                          ...options.sets.map(set => `set=${set}`),
                          ...options.withhold.map(name => `withhold=${name}`), `box=web-${options.browser}`,
                          `date=${new Date().toISOString()}`, `frames=${hashes.length}`,
                          `seconds=${Math.round((Date.now() - started) / 1000)}`, `exit=${last.exited}`,
                          `webgpu_errors=${webgpuErrors}`, ...last.errors.map(e => `error=${e}`)].join('\n') + '\n');
        console.log(`run.mjs: ${options.mode}: ${hashes.length} frames, exit ${last.exited}, ${webgpuErrors} WebGPU errors, `
                    + `${last.errors.length} capture errors -> ${options.out}`);
        return finish(hashes.length > 0 && !webgpuErrors && !last.errors.length ? 0 : 1);
    }

    // --choose: the first visit's choice, made as a player makes it, and the
    // demo's download with the page's progress bar on the way
    if (options.choose)
    {
        let offered = false;
        for (let i = 0; i < 60 && !offered; i++)
        {
            await wait(500);
            offered = await browser.evaluate(`!document.getElementById('choose').classList.contains('hidden')`);
        }
        await shot('choose.png');
        if (!offered)
        {
            console.error('run.mjs: the page never offered the choice');
            return finish(1);
        }

        await browser.evaluate(`document.getElementById('playDemo').click()`);

        let progress = '';
        for (let i = 0; i < 40 && !/[1-9]/.test(progress); i++)
        {
            await wait(250);
            progress = await browser.evaluate(`(() => {
                const bar = document.getElementById('bar');
                const fill = document.getElementById('fill');
                return bar && !bar.classList.contains('hidden') && parseFloat(fill.style.width) > 0
                    ? fill.style.width : '';
            })()`);
        }
        if (progress)
        {
            await shot('download.png');
            console.log(`run.mjs: the demo's download showed progress (${progress})`);
        }
    }

    // smoke / shots: wait for "Click to play", click, play
    let ready = false;
    for (let i = 0; i < 240 && !ready; i++)
    {
        await wait(500);
        ready = await browser.evaluate(`!document.getElementById('play').classList.contains('hidden')`);
    }
    await shot('ready.png');
    if (!ready)
    {
        console.error('run.mjs: the page never offered "Click to play"');
        return finish(1);
    }

    await browser.click();

    // the map loads behind the click (with none, the menu comes up instead)
    let loaded = options.map === 'none';
    for (let i = 0; i < 120 && !loaded; i++)
    {
        await wait(500);
        loaded = consoleText.includes('Server: ' + options.map);
    }

    // and its level load (the cgame's precaches) behind that
    await wait(8000);

    const before = await state();
    const t0 = Date.now();
    let n = 0;
    while (Date.now() - t0 < options.seconds * 1000)
    {
        await wait(options.mode === 'shots' ? options.every * 1000 : Math.min(5000, options.seconds * 1000));
        if (options.mode === 'shots' || n === 0)
            await shot(`play-${String(++n).padStart(2, '0')}.png`);
    }
    const after = await state();
    const fps = (after.frames - before.frames) / ((Date.now() - t0) / 1000);

    // a picture, not a cleared canvas: the colours of a read back, taken
    // right after a frame's submit (a WebGPU canvas holds its picture only
    // in the task that drew it)
    const colours = await browser.evaluate(`new Promise(resolve => qeacpAfterSubmit(() => {
        const canvas = window.qeacpDrawnCanvas;
        const probe = document.createElement('canvas');
        probe.width = canvas.width;
        probe.height = canvas.height;
        const c = probe.getContext('2d', {willReadFrequently: true});
        c.drawImage(canvas, 0, 0);
        const d = c.getImageData(0, 0, canvas.width, canvas.height).data;
        const seen = new Set();
        for (let i = 0; i < d.length; i += 4 * 97) seen.add((d[i] << 16) | (d[i + 1] << 8) | d[i + 2]);
        resolve(seen.size + ' colours, canvas ' + canvas.width + 'x' + canvas.height);
    }))`);
    await shot('last.png');

    const limits = await browser.evaluate(`(async () => {
        const adapter = await navigator.gpu?.requestAdapter();
        return adapter ? adapter.info?.vendor + ' ' + adapter.info?.architecture + ', maxTextureDimension2D '
                         + adapter.limits.maxTextureDimension2D : 'no adapter';
    })()`);

    console.log(`run.mjs: ${options.mode}: ${(after.frames - before.frames)} frames in ${options.seconds} s `
                + `(${fps.toFixed(1)} fps), ${colours}, ${webgpuErrors} WebGPU errors, map loaded: ${loaded}, `
                + `adapter: ${limits}, exited: ${after.exited ?? 'no'}`);
    finish(after.frames > before.frames && !webgpuErrors && loaded && after.exited == null ? 0 : 1);
}

main().catch(error => die(error.stack || error.message));

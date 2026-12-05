// webymodemtest.js -- web/index.html's sending to the Tab5 (0059), from the
// page's own code, under Node (18 or newer):
//
//   - its SHA-256, a piece at a time, against Node's crypto, on lengths
//     either side of every padding edge and on a Blob in pieces;
//   - consoleTitle() on Errant's, Avoidant's and a bare answer;
//   - ymodemSend() against feckless_console's receiver, rx_host, in
//     YMODEM-G and YMODEM, when it can be built (FECKLESS_CONSOLE=<dir of
//     the component>, or ../managed_components/feckless_console after a
//     firmware build); and against lrzsz's rz in YMODEM when rz is there.
//     Each skipped, and said so, when its receiver is not.
//
// Usage: node webymodemtest.js [web/index.html]
//
// SPDX-License-Identifier: MIT
'use strict';
const fs = require('fs');
const os = require('os');
const path = require('path');
const crypto = require('crypto');
const { spawn, execFileSync, spawnSync } = require('child_process');

const HERE = __dirname;
const html = fs.readFileSync(process.argv[2] || path.join(HERE, '..', '..', 'web', 'index.html'), 'utf8');
const core = html.slice(html.indexOf('/* ---------- core */'), html.indexOf('/* ---------- ui */'));
const X = new Function(`${core}; return { Sha256, sha256Blob, ymodemSend, ymFile, consoleTitle, YmodemError };`)();

let checks = 0, failures = 0;
const check = (ok, what) => { checks++; if (!ok) { failures++; console.error('FAIL ' + what); } };

async function hashing() {
  for (const n of [0, 1, 55, 56, 57, 63, 64, 65, 119, 120, 127, 128, 1000, 100003]) {
    const d = crypto.randomBytes(n);
    const want = crypto.createHash('sha256').update(d).digest('hex');
    check(new X.Sha256().update(new Uint8Array(d)).hex() === want, `SHA-256 of ${n} bytes`);
    // in uneven pieces
    const h = new X.Sha256();
    for (let o = 0, k = 1; o < n; o += k, k = k * 3 % 97 + 1) h.update(new Uint8Array(d.subarray(o, o + k)));
    check(h.hex() === want, `SHA-256 of ${n} bytes in pieces`);
  }
  const big = crypto.randomBytes((8 << 20) * 2 + 12345);
  const got = await X.sha256Blob(new Blob([big]));
  check(got === crypto.createHash('sha256').update(big).digest('hex'), 'sha256Blob over three 8 MB pieces');
}

function titles() {
  const t = X.consoleTitle(['I (100) errant: z14', 'Errant Moving Map v0.9', 'CONSOLE feckless 1', 'OK']);
  check(t && t.title === 'Errant Moving Map v0.9' && t.feckless, 'Errant, a log line first: ' + JSON.stringify(t));
  const a = X.consoleTitle(['Avoidant v2', 'ABI feckless v1', 'CONSOLE feckless 1', 'OK']);
  check(a && a.title === 'Avoidant v2', 'Avoidant: ' + JSON.stringify(a));
  const old = X.consoleTitle(['Avoidant v1', 'ABI feckless v1', 'OK']);
  check(old && old.title === 'Avoidant v1', 'an older Avoidant, no CONSOLE line');
  check(X.consoleTitle(['Launcher 2.4', 'OK']) === null, 'a launcher without the console is none');
}

// An io for ymodemSend() over a child's stdin and stdout.
function pipeIo(p) {
  const q = [];
  let wake = null;
  p.stdout.on('data', d => { for (const b of d) q.push(b); if (wake) { wake(); wake = null; } });
  return {
    async read(ms) {
      const end = Date.now() + ms;
      while (!q.length) {
        const left = end - Date.now();
        if (left <= 0) return -1;
        await new Promise(r => { wake = r; setTimeout(r, Math.min(left, 100)); });
      }
      return q.shift();
    },
    peek: () => (q.length ? q[0] : -1),
    write: b => new Promise(r => { if (p.stdin.write(Buffer.from(b))) r(); else p.stdin.once('drain', r); }),
  };
}

async function sendTo(cmd, args, cwd, files) {
  const p = spawn(cmd, args, { cwd, stdio: ['pipe', 'pipe', 'pipe'] });
  let err = '';
  p.stderr.on('data', d => { err += d; });
  const exited = new Promise(r => p.on('exit', c => r(c)));
  let threw = null;
  try { await X.ymodemSend(pipeIo(p), files.map(f => X.ymFile(f.name, new Blob([f.data])))); }
  catch (e) { threw = e; }
  p.stdin.end();
  const code = await Promise.race([exited, new Promise(r => setTimeout(() => { p.kill(); r('timeout'); }, 20000))]);
  return { threw, code, err };
}

function files() {
  return [
    { name: 'us-or_z6-14_20261203.pmtiles', data: crypto.randomBytes(300 * 1024 + 77) },
    { name: 'tiny.pmtiles', data: crypto.randomBytes(100) },
    { name: 'exact.pmtiles', data: crypto.randomBytes(64 * 1024 * 2) },  // two whole batches
  ];
}

function rxHost(tmp) {
  const dirs = [process.env.FECKLESS_CONSOLE, path.join(HERE, '..', 'managed_components', 'feckless_console')].filter(Boolean);
  const comp = dirs.find(d => fs.existsSync(path.join(d, 'src', 'ymodem.c')));
  if (!comp) return null;
  const out = path.join(tmp, 'rx_host');
  execFileSync('cc', ['-O2', '-I', path.join(comp, 'include'), '-I', path.join(comp, 'test', 'fake'),
    '-I', path.join(comp, '..', 'feckless_storage_handler', 'include'), '-o', out,
    path.join(comp, 'test', 'rx_host.c'), path.join(comp, 'src', 'ymodem.c'), path.join(comp, 'test', 'fakewriter.c')]);
  return out;
}

async function sending(tmp) {
  const rx = (() => { try { return rxHost(tmp); } catch (e) { console.log('rx_host would not build: ' + e.message); return null; } })();
  if (rx) {
    for (const mode of ['-g', '']) {
      const dir = fs.mkdtempSync(path.join(tmp, 'rx'));
      const fl = files();
      const r = await sendTo(rx, mode ? [mode, dir] : [dir], tmp, fl);
      check(!r.threw && r.code === 0, `rx_host ${mode || '(C)'}: ${r.threw ? r.threw.message : ''} ${r.err.trim()}`);
      for (const f of fl) {
        const p = path.join(dir, f.name);
        check(fs.existsSync(p) && fs.readFileSync(p).equals(f.data), `  ${f.name} arrived whole ${mode || '(C)'}`);
      }
    }
  } else {
    console.log('skipped: feckless_console\'s receiver (set FECKLESS_CONSOLE=<component dir>)');
  }
  if (spawnSync('sh', ['-c', 'command -v rz']).status === 0) {
    const dir = fs.mkdtempSync(path.join(tmp, 'rz'));
    const fl = files();
    const r = await sendTo('rz', ['--ymodem', '-q'], dir, fl);
    check(!r.threw && r.code === 0, `lrzsz rz: ${r.threw ? r.threw.message : ''} ${r.err.trim()}`);
    for (const f of fl) {
      const p = path.join(dir, f.name);
      check(fs.existsSync(p) && fs.readFileSync(p).equals(f.data), `  ${f.name} arrived whole (rz)`);
    }
  } else {
    console.log('skipped: lrzsz\'s rz');
  }
}

(async () => {
  const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'webymodem-'));
  try {
    await hashing();
    titles();
    await sending(tmp);
  } catch (e) { check(false, 'threw: ' + (e.stack || e)); }
  finally { fs.rmSync(tmp, { recursive: true, force: true }); }
  console.log(`webymodemtest: ${checks} checks, ${failures} failed`);
  process.exit(failures ? 1 : 0);
})();

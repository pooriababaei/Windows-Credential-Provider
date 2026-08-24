/**
 * End-to-end check of the agent, with no browser and no DLL.
 *
 * Plays both other roles: the credential provider over the named pipe, and the phone
 * over HTTP.
 *
 * Start the agent first, then:  node agent/scripts/e2e-test.js
 */

import net from 'node:net';

import { config } from '../src/config.js';

const BASE = `http://${config.host}:${config.port}`;
const USERNAME = 'testuser';
const PASSWORD = 'correct horse battery staple';

let failures = 0;
function check(label, ok) {
  console.log(`${ok ? 'PASS' : 'FAIL'}  ${label}`);
  if (!ok) failures++;
}

async function runPhoneSide(qr) {
  const sessionId = qr.sessionId;

  const res = await fetch(`${BASE}/api/session/${sessionId}/approve`, {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ sessionId, username: USERNAME, password: PASSWORD }),
  });
  check('approval is accepted', res.status === 200);
}

// ---------------------------------------------------------------------------------

const socket = net.createConnection(config.pipePath);
socket.setEncoding('utf8');

let buffer = '';
let sawCredentials = false;

socket.on('connect', () => {
  // Nothing to send - the agent pushes a QR as soon as we connect.
  console.log('connected to the agent pipe, waiting for a QR');
});

socket.on('error', (err) => {
  console.error(`\ncannot reach the agent's pipe: ${err.message}`);
  console.error('start the agent first:  npm run dev --workspace agent');
  process.exit(1);
});

socket.on('data', async (chunk) => {
  buffer += chunk;

  let idx;
  while ((idx = buffer.indexOf('\n')) !== -1) {
    const line = buffer.slice(0, idx).trim();
    buffer = buffer.slice(idx + 1);
    if (!line) continue;

    const msg = JSON.parse(line);

    if (msg.type === 'qr' && !sawCredentials) {
      try {
        await runPhoneSide(msg);
      } catch (err) {
        check(`phone-side run threw: ${err.message}`, false);
        finish();
      }
    }

    if (msg.type === 'credentials') {
      sawCredentials = true;
      check('credentials arrive over the pipe', true);
      check('username survives the round trip', msg.username === USERNAME);
      check('password survives the round trip', msg.password === PASSWORD);

      // Close the loop the way the DLL does, so the agent retires the session rather
      // than leaving it live behind us.
      socket.write(JSON.stringify({ type: 'result', success: true }) + '\n');

      setTimeout(finish, 200);
    }
  }
});

let finished = false;

function finish() {
  if (finished) return;
  finished = true;

  if (!sawCredentials) check('credentials reached the credential provider', false);
  console.log(`\n${failures === 0 ? 'ALL CHECKS PASSED' : `${failures} CHECK(S) FAILED`}`);

  // Set the code and let the socket close on its own. Calling process.exit() from
  // inside a 'data' handler tears the event loop down while the handle is still
  // closing, which trips an assertion inside libuv.
  process.exitCode = failures === 0 ? 0 : 1;
  socket.removeAllListeners('data');
  socket.end();
}

// Don't hang forever if something never arrives.
setTimeout(() => {
  check('test completed within 15s', false);
  finish();
}, 15_000).unref();

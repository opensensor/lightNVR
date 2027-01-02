import test from 'node:test';
import assert from 'node:assert/strict';
import {access, mkdtemp, writeFile, rm} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import path from 'node:path';
import net from 'node:net';
import {reservePort, startFixture} from './fixture-server.mjs';

async function assertAcceptsConnection(port) {
  await new Promise((resolve, reject) => {
    const socket = net.connect({host: '127.0.0.1', port});
    socket.once('connect', () => {
      socket.end();
      resolve();
    });
    socket.once('error', reject);
  });
}

test('occupied port fails without disturbing its owner', async () => {
  const owner = await reservePort();
  try {
    await assert.rejects(startFixture({port: owner.port}), /EADDRINUSE/);
    await assertAcceptsConnection(owner.port);
  }
  finally { await owner.release(); }
});

test('a lost automatic port reservation retries with a fresh fixture', {timeout: 60000}, async () => {
  const directory = await mkdtemp(path.join(tmpdir(), 'lightnvr-port-race-'));
  const binary = path.join(directory, 'launch');
  const server = path.resolve(process.env.LIGHTNVR_CONTRACT_BIN || 'build/eng-api-T2/bin/lightnvr');
  let fixture;
  try {
    // Hold the released port during the first real server startup only.
    await writeFile(binary, `#!/bin/sh
if mkdir "$0.once" 2>/dev/null; then
  exec node -e '
    const config = require("node:fs").readFileSync(process.argv[3], "utf8");
    const port = Number(config.match(/^port = ([0-9]+)$/m)[1]);
    require("node:net").createServer().listen(port, "127.0.0.1", () => {
      const result = require("node:child_process").spawnSync(process.argv[1], process.argv.slice(2), {stdio: "inherit"});
      process.exit(result.status ?? 2);
    });
  ' "${server}" "$@"
fi
exec "${server}" "$@"
`, {mode: 0o700});
    fixture = await startFixture({binary, seed: false});
    assert.equal((await fixture.json('/api/streams')).length, 0);
  } finally {
    await rm(directory, {recursive: true, force: true});
    await fixture?.stop();
  }
});

test('two real servers own independent ports, files and lifetimes', {timeout: 90000}, async () => {
  const fixtures = [];
  let failed = true;
  let primaryError;
  try {
    // Sequential initialization still leaves both real processes alive together.
    fixtures.push(await startFixture());
    fixtures.push(await startFixture());
    const [a,b] = fixtures;
    assert.notEqual(a.pid,b.pid); assert.notEqual(a.port,b.port); assert.notEqual(a.directory,b.directory);
    assert.equal((await a.json('/api/streams')).length,2);
    await a.stop();
    await assert.rejects(access(a.directory));
    assert.equal((await b.json('/api/streams')).length,2);
    await access(b.directory);
    failed = false;
  } catch (error) {
    primaryError = error;
  } finally {
    const stopResults = await Promise.allSettled(fixtures.map(fixture => fixture.stop({failed})));
    const stopErrors = stopResults
      .filter(result => result.status === 'rejected')
      .map(result => result.reason);
    if (stopErrors.length > 0) {
      throw new AggregateError(primaryError ? [primaryError, ...stopErrors] : stopErrors, 'Failed to stop one or more fixtures');
    }
  }
  if (primaryError) {
    throw primaryError;
  }
});

test('startup failures retain diagnostic directory', async () => {
  let retainedDirectory;
  try {
    await assert.rejects(startFixture({binary:'/nonexistent/lightnvr-contract-test'}), error => {
      assert.match(error.message, /ENOENT/);
      const marker = '; fixture: ';
      assert.ok(error.message.includes(marker));
      const directory = error.message.slice(error.message.lastIndexOf(marker) + marker.length);
      assert.equal(path.dirname(directory), path.resolve(tmpdir()));
      assert.match(path.basename(directory), /^lightnvr-contract-[A-Za-z0-9]+$/);
      retainedDirectory = directory;
      return true;
    });
    await access(retainedDirectory);
  } finally {
    if (retainedDirectory) await rm(retainedDirectory, {recursive: true, force: true});
  }
});

test('startup errors include native logs before a fixture can be returned', async () => {
  const directory = await mkdtemp(path.join(tmpdir(), 'lightnvr-startup-test-'));
  const binary = path.join(directory, 'exit-during-startup');
  let retainedDirectory;
  try {
    await writeFile(binary, '#!/bin/sh\necho "native startup diagnostic" >&2\nexit 0\n', {mode: 0o700});
    await assert.rejects(startFixture({binary}), error => {
      assert.match(error.message, /Server exited during startup \(0\/null\)/);
      assert.match(error.message, /Native startup log:\nnative startup diagnostic/);
      const match = error.message.match(/; fixture: ([^\n]+)/);
      assert.ok(match);
      retainedDirectory = match[1];
      assert.equal(path.dirname(retainedDirectory), path.resolve(tmpdir()));
      assert.match(path.basename(retainedDirectory), /^lightnvr-contract-[A-Za-z0-9]+$/);
      return true;
    });
    await access(retainedDirectory);
  } finally {
    await rm(directory, {recursive: true, force: true});
    if (retainedDirectory) await rm(retainedDirectory, {recursive: true, force: true});
  }
});

test('unexpected native signal is reported as failure and retains logs', {timeout: 45000}, async () => {
  const fixture = await startFixture({seed:false});
  try {
    process.kill(fixture.pid,'SIGKILL');
    await assert.rejects(fixture.stop(), /Native fixture failed/);
    await access(fixture.logPath);
  } finally {
    if (fixture.directory) await rm(fixture.directory, {recursive: true, force: true});
  }
});

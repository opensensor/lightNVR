/** Isolated current-source server. All identities and credentials are test-only. */
import { spawn } from 'node:child_process';
import { createServer } from 'node:net';
import { mkdtemp, mkdir, writeFile, readFile, rm, open } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import path from 'node:path';

// Invoke from repository root, or pass LIGHTNVR_CONTRACT_ROOT explicitly.
const root = path.resolve(process.env.LIGHTNVR_CONTRACT_ROOT || process.cwd());
export const credentials = Object.freeze({admin: {username: 'admin', password: 'ContractAdmin123!'}, viewer: {username: 'contract_viewer', password: 'ContractViewer123!'}});
export const basic = ({username, password}) => `Basic ${Buffer.from(`${username}:${password}`).toString('base64')}`;
const pause = ms => new Promise(resolve => setTimeout(resolve, ms));

/** Reserve a loopback port. Passing a port fails on collision without touching its owner. */
export async function reservePort(port = 0) {
  const server = createServer();
  await new Promise((resolve, reject) => { server.once('error', reject); server.listen(port, '127.0.0.1', resolve); });
  return {port: server.address().port, release: () => new Promise((resolve, reject) => server.close(e => e ? reject(e) : resolve()))};
}

export async function startFixture(options = {}) {
  return startAttempt(options, options.port ? 0 : 2);
}

async function startAttempt(options, retriesLeft) {
  const maxStreams = options.maxStreams ?? 8;
  if (!Number.isInteger(maxStreams) || maxStreams < 1 || maxStreams > 1024) {
    throw new Error('Fixture maxStreams must be an integer from 1 to 1024');
  }
  const directory = await mkdtemp(path.join(tmpdir(), 'lightnvr-contract-'));
  let child, output, reservation, exit, stopped = false, expectedSignal = null, configPath, env;
  const fixture = {
    directory, logPath: path.join(directory, 'process.log'), credentials, users: {}, cameras: {}, tokens: {},
    async request(route, {principal = 'admin', method = 'GET', body, headers = {}, ...rest} = {}) {
      const identity = credentials[principal];
      const authorization = identity ? basic(identity) : fixture.tokens[principal] ? `Bearer ${fixture.tokens[principal]}` : undefined;
      return fetch(`${fixture.baseURL}${route}`, {method, signal: AbortSignal.timeout(10000), ...rest,
        headers: {...(authorization ? {Authorization: authorization} : {}), ...(body !== undefined ? {'Content-Type': 'application/json'} : {}), ...headers},
        ...(body !== undefined ? {body: JSON.stringify(body)} : {})});
    },
    async json(route, options) {
      const response = await fixture.request(route, options);
      const text = await response.text();
      if (!response.ok) throw new Error(`${options?.method || 'GET'} ${route}: ${response.status} ${text}`);
      return JSON.parse(text);
    },
    async apiContext(request, principal = 'admin') {
      const authorization = credentials[principal] ? basic(credentials[principal]) : fixture.tokens[principal] ? `Bearer ${fixture.tokens[principal]}` : undefined;
      return request.newContext({baseURL: fixture.baseURL, extraHTTPHeaders: authorization ? {Authorization: authorization} : {}, timeout: 10000});
    },
    async browserContext(browser, principal = 'admin') {
      const context = await browser.newContext({baseURL: fixture.baseURL});
      if (credentials[principal]) {
        const response = await context.request.post('/api/auth/login', {data: credentials[principal], timeout: 10000});
        if (!response.ok()) { await context.close(); throw new Error(`UI session login failed: ${response.status()}`); }
      } else if (fixture.tokens[principal]) await context.setExtraHTTPHeaders({Authorization: `Bearer ${fixture.tokens[principal]}`});
      return context;
    },
    /** Test-only: end the current process (SIGKILL by default) and keep the directory. */
    async kill(signal = 'SIGKILL') {
      if (!child || child.exitCode !== null || child.signalCode !== null) throw new Error('Fixture process is not running');
      expectedSignal = signal;
      child.kill(signal);
      let timer;
      const done = await Promise.race([exit.then(() => true), new Promise(resolve => { timer = setTimeout(() => resolve(false), 15000); })]);
      clearTimeout(timer);
      if (!done) { child.kill('SIGKILL'); await exit; throw new Error(`Fixture did not exit on ${signal}`); }
      if (signal === 'SIGTERM' && child.exitCode !== 0) throw new Error(`Fixture exited ${child.exitCode}/${child.signalCode} on SIGTERM`);
    },
    /** Test-only: start the next process generation on the same directory, config and port. */
    async relaunch() {
      if (child && child.exitCode === null && child.signalCode === null) throw new Error('Fixture process is still running');
      expectedSignal = null;
      await launch();
    },
    async stop({failed = false, expectedExitCode = 0} = {}) {
      if (stopped) return;
      stopped = true;
      if (reservation) await reservation.release();
      let shutdownRequested = false, shutdownTimedOut = false;
      if (child && child.exitCode === null && child.signalCode === null) {
        shutdownRequested = true;
        child.kill('SIGTERM');
        let timer;
        const done = await Promise.race([exit.then(() => true), new Promise(resolve => { timer = setTimeout(() => resolve(false), 15000); })]);
        clearTimeout(timer);
        if (!done) { shutdownTimedOut = true; child.kill('SIGKILL'); await exit; failed = true; }
      }
      if (output) await output.close();
      const logs = await readFile(fixture.logPath, 'utf8').catch(() => '');
      const nativeFailure = /ERROR: (AddressSanitizer|LeakSanitizer)|runtime error:/.test(logs) || (child && child.exitCode !== expectedExitCode && child.exitCode !== null) || shutdownTimedOut ||
        (child?.signalCode && !(shutdownRequested && child.signalCode === 'SIGTERM') && child.signalCode !== expectedSignal);
      if (failed || nativeFailure || options.retain) console.error(`Contract fixture retained: ${directory}`);
      else await rm(directory, {recursive: true, force: true});
      if (nativeFailure) throw new Error(`Native fixture failed; inspect ${fixture.logPath}`);
    },
  };
  try {
    reservation = await reservePort(options.port);
    fixture.port = reservation.port;
    fixture.baseURL = `http://127.0.0.1:${fixture.port}`;
    for (const dir of ['recordings', 'models']) await mkdir(path.join(directory, dir));
    const config = `[general]\npid_file = ${directory}/lightnvr.pid\nlog_file = ${directory}/server.log\nlog_level = 2\nsyslog_enabled = false\n[storage]\npath = ${directory}/recordings\nmax_size = 0\nrecord_mp4_directly = false\n[database]\npath = ${directory}/lightnvr.db\n[web]\nport = ${fixture.port}\nbind_ip = 127.0.0.1\nroot = ${options.webRoot || `${root}/web/dist`}\nauth_enabled = true\nusername = admin\npassword = lightnvr-test-only\nweb_thread_pool_size = 4\n[streams]\nmax_streams = ${maxStreams}\n[models]\npath = ${directory}/models\n[go2rtc]\nenabled = false\nauto_start = false\n` + (options.extraConfig ? `${options.extraConfig}\n` : '');
    configPath = path.join(directory, 'lightnvr.ini');
    await writeFile(configPath, config);
    output = await open(fixture.logPath, 'w', 0o600);
    env = Object.fromEntries(Object.entries(process.env).filter(([key]) => !key.startsWith('LIGHTNVR_')));
    if(options.lprMasterKeyHex) env.LIGHTNVR_LPR_MASTER_KEY_HEX=options.lprMasterKeyHex;
    try {
      await launch();
    } catch (error) {
      // Another worker can claim the port between release and libuv's listen.
      // Restart only initial, auto-port launches, with a clean database and logs.
      if (!retriesLeft || child?.exitCode !== 1) throw error;
      const log = await readFile(fixture.logPath, 'utf8').catch(() => '');
      if (!/libuv_server_start: (Bind|Listen) failed: address already in use/.test(log) ||
          !log.includes(`Failed to start libuv web server on 127.0.0.1:${fixture.port}`)) throw error;
      await fixture.stop({expectedExitCode: 1});
      return startAttempt(options, retriesLeft - 1);
    }
    await fixture.json('/api/auth/users/1/password', {method: 'PUT', principal: 'anonymous', headers: {Authorization: basic({username: 'admin', password: 'lightnvr-test-only'})}, body: {old_password: 'lightnvr-test-only', new_password: credentials.admin.password}});
    if (options.seed !== false) await seedFixture(fixture);
    return fixture;
  } catch (error) {
    await fixture.stop({failed: true}).catch(stopError => { error.message += `; ${stopError.message}`; });
    error.message += `; fixture: ${directory}`;
    // Startup can fail before the caller receives a fixture to attach logs from.
    // Include them in the error so CI retains the cause when its tmpfs disappears.
    const startupLog = await readFile(fixture.logPath, 'utf8').catch(() => '');
    if (startupLog) error.message += `\nNative startup log:\n${startupLog}`;
    throw error;
  }

  /** Spawn one process generation; readiness is judged only on this generation's log output. */
  async function launch() {
    if (!reservation) reservation = await reservePort(fixture.port);
    const logOffset = (await readFile(path.join(directory, 'server.log')).catch(() => Buffer.alloc(0))).length;
    await reservation.release(); reservation = null;
    child = spawn(path.resolve(root, options.binary || process.env.LIGHTNVR_CONTRACT_BIN || 'build/eng-api-T2/bin/lightnvr'), ['-c', configPath], {cwd: root, env, stdio: ['ignore', output.fd, output.fd]});
    fixture.pid = child.pid;
    let spawnError;
    child.on('error', error => { spawnError = error; });
    exit = new Promise(resolve => child.once('close', resolve));
    const deadline = Date.now() + (options.startupTimeoutMs || 30000);
    let ready = false;
    while (Date.now() < deadline) {
      if (spawnError) throw spawnError;
      if (child.exitCode !== null || child.signalCode !== null) throw new Error(`Server exited during startup (${child.exitCode}/${child.signalCode})`);
      // Require our PID and successful bind in our own log before connecting.
      // A PID file alone does not prove ownership of a port lost after reservation.
      const pid = await readFile(path.join(directory, 'lightnvr.pid'), 'utf8').catch(() => '');
      const serverLog = (await readFile(path.join(directory, 'server.log')).catch(() => Buffer.alloc(0))).subarray(logOffset).toString('utf8');
      if (Number(pid.trim()) === child.pid && serverLog.includes(`libuv_server_start: Listening on 127.0.0.1:${fixture.port}`)) {
        try { const r = await fetch(`${fixture.baseURL}/api/streams`, {signal: AbortSignal.timeout(500)}); ready = r.status === 401; } catch {}
      }
      if (ready) break;
      await pause(100);
    }
    if (!ready) throw new Error('Server startup timed out (or port was taken after reservation)');
  }
}

export function cameraScope(uuid) {
  return {type: 'selector', selector: {version: 1, expression: {op: 'camera_uuid', values: [uuid]}}};
}
export async function seedFixture(fixture) {
  await fixture.json('/api/setup/status', {method: 'POST', body: {complete: true}});
  const cameras = JSON.parse(await readFile(path.join(root, 'tests/contracts/fixtures/cameras.json'), 'utf8'));
  for (const camera of cameras) {
    await fixture.json('/api/streams', {method: 'POST', body: camera});
    fixture.cameras[camera.name] = (await fixture.json(`/api/streams/${camera.name}/full`)).stream;
  }
  const user = await fixture.json('/api/auth/users', {method: 'POST', body: {...credentials.viewer, role: 2, is_active: true}});
  fixture.users.viewer = user;
  const policy = await fixture.json(`/api/authorization/users/${user.id}`);
  await fixture.json(`/api/authorization/users/${user.id}`, {method: 'PUT', body: {mode: 'policy', expected_policy_version: policy.policy_version, grants: [{role_uuid: '00000000-0000-4000-8000-000000000003', scope: cameraScope(fixture.cameras.A.camera_uuid)}]}});
  const token = await fixture.json('/api/authorization/users/1/tokens', {method: 'POST', body: {description: 'contract-test-read-A', expires_at: Math.floor(Date.now()/1000)+3600, actions: ['live.view'], scope: cameraScope(fixture.cameras.A.camera_uuid)}});
  fixture.tokens.readA = token.secret;
}

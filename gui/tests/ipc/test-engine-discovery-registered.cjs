const { spawn, execFile } = require('node:child_process')
const { promisify } = require('node:util')
const { createInterface } = require('node:readline')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const os = require('node:os')
const path = require('node:path')
const net = require('node:net')
const { setTimeout: delay } = require('node:timers/promises')

const root = path.resolve(__dirname, '../../..')
const engine = path.join(root, 'build/gui/chiaki.exe')
const fixture = path.join(root, 'build/gui/gamehub-ipc-registration-fixture.exe')
const fixtureName = 'GameHub IPC Test Console'
const targetName = process.argv[2]
const check = (condition, message) => assert.ok(condition, message)
const pass = message => console.log('[PASS]', message)
const info = message => console.log('[INFO]', message)
function setEnv(env, key, value) {
  for (const k of Object.keys(env)) if (k.toLowerCase() === key.toLowerCase()) delete env[k]
  env[key] = value
}
const env = { ...process.env }
setEnv(env, 'PATH', [process.env.GAMEHUB_TEST_MINGW_BIN || 'C:\\msys64\\mingw64\\bin', path.join(root, 'build/third-party/cpp-steam-tools'), process.env.PATH || ''].join(';'))

function validate(snapshot) {
  check(snapshot && Object.keys(snapshot).sort().join(',') === 'consoles,discoveryState', 'Unexpected snapshot fields')
  check(['not_started', 'running', 'unavailable'].includes(snapshot.discoveryState), 'Invalid discovery state')
  check(Array.isArray(snapshot.consoles), 'Missing console list')
  const seen = new Set()
  for (const row of snapshot.consoles) {
    check(row && Object.keys(row).sort().join(',') === 'address,id,name,powerState,reachable,registered,type', 'Unexpected console fields')
    check(typeof row.id === 'string' && /^[0-9a-f]{12}$/.test(row.id) && row.id !== '000000000000' && !seen.has(row.id), 'Invalid or duplicate console ID')
    seen.add(row.id)
    check(row.type === 'ps5' && typeof row.name === 'string' && row.name.length > 0 && row.name.length <= 128, 'Invalid console metadata')
    check(['ready', 'standby', 'unknown'].includes(row.powerState), 'Invalid power state')
    check(typeof row.reachable === 'boolean' && typeof row.registered === 'boolean', 'Invalid console flags')
    check(row.reachable ? typeof row.address === 'string' && net.isIP(row.address) !== 0 : row.address === null && row.powerState === 'unknown', 'Invalid console address or unreachable state')
  }
  return snapshot
}

async function runEngine(dataDir, action, timeoutMs) {
  const childEnv = { ...env }
  setEnv(childEnv, 'GAMEHUB_ENGINE_DATA_DIR', dataDir)
  const child = spawn(engine, ['--gamehub-ipc'], { cwd: path.dirname(engine), windowsHide: true, shell: false, stdio: ['pipe', 'pipe', 'pipe'], env: childEnv })
  const lines = createInterface({ input: child.stdout, crlfDelay: Infinity })
  const messages = lines[Symbol.asyncIterator]()
  let rejectFailure, diagnostic = false, tail = '', stderrBytes = 0, exited = false, requestId = 0
  const failure = new Promise((_, reject) => { rejectFailure = reject })
  const closed = new Promise(resolve => child.once('close', (code, signal) => { exited = true; resolve({ code, signal }) }))
  for (const stream of [child, child.stdin, child.stdout, child.stderr]) stream.on('error', rejectFailure)
  child.stderr.setEncoding('utf8')
  child.stderr.on('data', chunk => {
    stderrBytes += Buffer.byteLength(chunk)
    diagnostic ||= (tail + chunk).includes('GameHub IPC bootstrap diagnostic')
    tail = (tail + chunk).slice(-80)
  })
  const timeout = setTimeout(() => rejectFailure(new Error('Engine scenario timed out')), timeoutMs)
  async function next() {
    const item = await messages.next()
    check(!item.done && Buffer.byteLength(item.value) <= 65536, 'Missing or oversized protocol message')
    try { return JSON.parse(item.value) } catch { throw new Error('Non-JSON protocol output') }
  }
  async function command(name) {
    const id = ++requestId
    await new Promise((resolve, reject) => child.stdin.write(JSON.stringify({ type: 'request', id, command: name, params: {} }) + '\n', err => err ? reject(err) : resolve()))
    const reply = await next()
    check(reply?.type === 'response' && reply.id === id && reply.ok === true, `Unexpected or unsuccessful response to ${name}`)
    return reply.result
  }
  try {
    return await Promise.race([failure, (async () => {
      const ready = await next()
      check(ready?.type === 'ready' && ready.version === 1, 'Invalid ready message')
      const result = await action(command)
      check(await command('ping') === 'pong', 'Ping failed')
      check(await command('engine.shutdown') === 'shutting_down', 'Shutdown not acknowledged')
      check((await messages.next()).done, 'Unexpected extra stdout output')
      const exit = await closed
      check(exit.code === 0 && exit.signal === null && diagnostic, 'Unclean exit or missing stderr diagnostic')
      pass('Clean engine shutdown; stdout JSON only')
      return result
    })()])
  } catch (error) {
    console.log('[DIAG] Engine exit:', child.exitCode, 'stderr bytes:', stderrBytes)
    throw error
  } finally {
    clearTimeout(timeout)
    if (!exited) { child.kill(); await closed }
    lines.close()
  }
}

async function start(command) {
  check(await command('discovery.start') === 'accepted', 'Discovery start not accepted')
}
async function waitFor(command, condition, duration, message) {
  const deadline = Date.now() + duration
  while (Date.now() < deadline) {
    const snapshot = validate(await command('consoles.list'))
    check(snapshot.discoveryState !== 'unavailable', 'Discovery unavailable')
    const result = condition(snapshot)
    if (snapshot.discoveryState === 'running' && result) return result
    await delay(500)
  }
  throw new Error(message)
}
function registeredRow(snapshot, id) {
  const rows = snapshot.consoles.filter(row => row.registered)
  check(rows.length === 1 && rows[0].id === id, 'Fixture registration missing or unexpected registered console')
  return rows[0]
}
function offline(row) {
  return row.reachable === false && row.powerState === 'unknown' && row.address === null && row.name === fixtureName
}
function assertOfflineInitial(snapshot, id) {
  check(snapshot.discoveryState === 'not_started' && snapshot.consoles.length === 1 && offline(registeredRow(snapshot, id)), 'Expected one stored console before discovery')
}

async function main() {
  check(process.platform === 'win32', 'This fixture test requires Windows')
  check(fs.existsSync(engine) && fs.existsSync(fixture), 'Engine or registration fixture executable missing')
  const parent = fs.mkdtempSync(path.join(os.tmpdir(), 'gamehub-registered-test-'))
  let success = false
  try {
    const empty = fs.mkdtempSync(path.join(parent, 'empty-'))
    const stableId = await runEngine(empty, async command => {
      const initial = validate(await command('consoles.list'))
      check(initial.discoveryState === 'not_started' && initial.consoles.length === 0, 'Initial isolated profile not empty')
      await start(command)
      info('Waiting for powered-on PS5 (up to 60 seconds)')
      const row = await waitFor(command, snapshot => {
        check(snapshot.consoles.every(row => !row.registered), 'Unexpected registration in empty profile')
        const candidates = snapshot.consoles.filter(row => row.reachable && row.powerState === 'ready' && (!targetName || row.name === targetName))
        check(candidates.length <= 1, 'Multiple matching consoles; specify console name')
        return candidates[0]
      }, 60000, 'Powered-on PS5 not detected')
      pass('Real console detected in empty isolated profile')
      return row.id
    }, 75000)
    const fixtureEnv = { ...env }
    setEnv(fixtureEnv, 'TEMP', parent)
    setEnv(fixtureEnv, 'TMP', parent)
    setEnv(fixtureEnv, 'GAMEHUB_ENGINE_DATA_DIR', path.join(parent, 'unused'))
    // Do not display execFile errors, which may contain the full console ID.
    let output
    try { output = await promisify(execFile)(fixture, [stableId], { cwd: path.dirname(fixture), env: fixtureEnv, windowsHide: true, timeout: 30000, maxBuffer: 65536, encoding: 'utf8' }) }
    catch (error) { throw new Error(`Fixture failed (code ${error.code ?? 'unknown'})`) }
    const returned = output.stdout.trim()
    check(path.isAbsolute(returned) && !/[\r\n]/.test(returned), 'Invalid fixture directory response')
    const dataDir = fs.realpathSync(returned)
    check(path.dirname(dataDir).toLowerCase() === fs.realpathSync(parent).toLowerCase() && /^gamehub-ipc-fixture-[a-z0-9]+$/i.test(path.basename(dataDir)), 'Fixture directory is not inside isolated test root')
    check(!fs.lstatSync(returned).isSymbolicLink(), 'Unexpected fixture symlink')
    pass('Fake association saved and reloaded by native secure-storage fixture')
    await runEngine(dataDir, async command => {
      assertOfflineInitial(validate(await command('consoles.list')), stableId)
      pass('Stored association visible before discovery')
      await start(command)
      await waitFor(command, snapshot => { const row = registeredRow(snapshot, stableId); return row.reachable && row.powerState === 'ready' }, 60000, 'Registered PS5 not detected')
      pass('Real PS5 merged with fake association; registered and reachable, no duplicates')
      console.log('[ACTION] Fully shut down the PS5 using its Power menu. Do not unplug it.')
      info('Waiting for the registered console to become unreachable (up to 120 seconds)')
      let absentSince = null
      await waitFor(command, snapshot => {
        const row = registeredRow(snapshot, stableId)
        if (snapshot.discoveryState !== 'running' || row.reachable) { absentSince = null; return false }
        check(offline(row), 'Invalid unreachable registered console state')
        absentSince ??= Date.now()
        return Date.now() - absentSince >= 3000
      }, 120000, 'Registered console did not become unreachable for 3 seconds')
      pass('Registered console remains visible while unreachable; no stale address or power state')
      check(await command('ping') === 'pong', 'Ping failed with unreachable console')
      pass('IPC responsive while console unreachable')
    }, 200000)
    info('Restarting engine with the same isolated profile. Keep the PS5 off for now.')
    await runEngine(dataDir, async command => {
      assertOfflineInitial(validate(await command('consoles.list')), stableId)
      pass('Association persists across engine restart with the same ID')
      await start(command)
      let since = null
      await waitFor(command, snapshot => {
        const row = registeredRow(snapshot, stableId)
        check(offline(row), 'Console should still be off after engine restart')
        if (snapshot.discoveryState !== 'running') return false
        since ??= Date.now()
        return Date.now() - since >= 3000
      }, 30000, 'Discovery did not stabilize after restart')
      pass('Registered console remains visible after discovery resumes while PS5 is off')
      console.log('[ACTION] Turn the same PS5 back on now and leave it on the home screen.')
      info('Waiting for rediscovery (up to 120 seconds)')
      await waitFor(command, snapshot => { const row = registeredRow(snapshot, stableId); return row.reachable && row.powerState === 'ready' }, 120000, 'Registered PS5 not rediscovered')
      pass('Same registered PS5 rediscovered; stable ID and no duplicates')
    }, 165000)
    success = true
  } finally {
    // Only delete the root we created ourselves, never an externally supplied path.
    if (success) {
      fs.rmSync(parent, { recursive: true, force: true, maxRetries: 3, retryDelay: 200 })
      pass('Isolated test data removed')
    } else {
      info('Test data retained for diagnosis in: ' + parent)
    }
  }
  pass('Registered console persistence scenario passed')
}
main().catch(error => { console.error('[FAIL]', error.message || 'Unknown error'); process.exitCode = 1 })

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

async function runEngine(dataDir, action, timeoutMs, expectedId = null) {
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
  let pendingRead, subscribed = false, baseline, events = 0
  function validateExpected(snapshot) {
    validate(snapshot)
    if (expectedId) registeredRow(snapshot, expectedId)
    else check(snapshot.consoles.every(row => !row.registered), 'Unexpected registration in empty profile')
    return snapshot
  }
  async function next(waitMs = 10000, allowTimeout = false) {
    pendingRead ||= messages.next()
    let timer
    const expired = Symbol('timeout')
    const item = await Promise.race([pendingRead, new Promise(resolve => {
      timer = setTimeout(() => resolve(expired), Math.max(1, waitMs))
    })]).finally(() => clearTimeout(timer))
    if (item === expired) {
      if (allowTimeout) return null
      throw new Error('Timed out waiting for IPC message')
    }
    pendingRead = undefined
    check(!item.done && Buffer.byteLength(item.value) <= 65536, 'Missing or oversized protocol message')
    try { return JSON.parse(item.value) } catch { throw new Error('Non-JSON protocol output') }
  }
  function event(message) {
    check(subscribed && message?.type === 'event' && message.event === 'consoles.changed', 'Unexpected IPC event')
    check(Object.keys(message).sort().join(',') === 'data,event,type', 'Unexpected event fields')
    const snapshot = validateExpected(message.data)
    // Avoid assertion output containing full console IDs or IP addresses.
    check(!require('node:util').isDeepStrictEqual(snapshot, baseline), 'Redundant consecutive snapshot')
    check(snapshot.discoveryState !== 'unavailable', 'Discovery unavailable')
    baseline = snapshot
    events++
  }
  async function command(name) {
    const id = ++requestId
    await new Promise((resolve, reject) => child.stdin.write(JSON.stringify({ type: 'request', id, command: name, params: {} }) + '\n', err => err ? reject(err) : resolve()))
    const deadline = Date.now() + 10000
    while (Date.now() < deadline) {
      const reply = await next(deadline - Date.now())
      if (reply?.type === 'event') { event(reply); continue }
      check(reply?.type === 'response' && reply.id === id && reply.ok === true, `Unexpected or unsuccessful response to ${name}`)
      if (name === 'consoles.subscribe') { baseline = validateExpected(reply.result); subscribed = true }
      if (name === 'consoles.unsubscribe') { subscribed = false; baseline = undefined }
      return reply.result
    }
    throw new Error(`Response timeout: ${name}`)
  }
  async function waitEvent(predicate, duration, message) {
    const deadline = Date.now() + duration
    while (Date.now() < deadline) {
      if (baseline && predicate(baseline)) return baseline
      const item = await next(deadline - Date.now(), true)
      if (item === null) break
      event(item)
    }
    throw new Error(message)
  }
  async function observe(predicate, duration, message) {
    const deadline = Date.now() + duration
    check(baseline && predicate(baseline), message)
    while (Date.now() < deadline) {
      const item = await next(deadline - Date.now(), true)
      if (item === null) return
      event(item)
      check(predicate(baseline), message)
    }
  }
  try {
    return await Promise.race([failure, (async () => {
      const ready = await next()
      check(ready?.type === 'ready' && ready.version === 1, 'Invalid ready message')
      const result = await action(command, waitEvent, observe, () => events)
      check(await command('consoles.unsubscribe') === 'unsubscribed', 'Unsubscribe failed')
      check(await command('ping') === 'pong', 'Ping failed')
      check(await command('engine.shutdown') === 'shutting_down', 'Shutdown not acknowledged')
      check((await (pendingRead || messages.next())).done, 'Unexpected extra stdout output')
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
  const parent = fs.mkdtempSync(path.join(os.tmpdir(), 'gamehub-registered-events-'))
  let success = false
  try {
    const empty = fs.mkdtempSync(path.join(parent, 'empty-'))
    const stableId = await runEngine(empty, async (command, waitEvent, observe, eventCount) => {
      const initial = validate(await command('consoles.subscribe'))
      check(initial.discoveryState === 'not_started' && initial.consoles.length === 0, 'Initial isolated profile not empty')
      await start(command)
      info('Waiting for automatic powered-on PS5 notification (up to 60 seconds)')
      const candidates = snapshot => snapshot.consoles.filter(row => row.reachable && row.powerState === 'ready' && (!targetName || row.name === targetName))
      const snapshot = await waitEvent(s => s.discoveryState === 'running' && candidates(s).length > 0, 60000, 'Powered-on PS5 not detected')
      check(candidates(snapshot).length === 1 && eventCount() > 0, 'Expected one matching console via notification')
      pass('Real console discovered by notification in empty isolated profile')
      return candidates(snapshot)[0].id
    }, 85000)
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
    const isState = (snapshot, state) => {
      const row = registeredRow(snapshot, stableId)
      return snapshot.discoveryState === 'running' && row.reachable && row.powerState === state
    }
    const isOffline = snapshot => snapshot.discoveryState === 'running' && offline(registeredRow(snapshot, stableId))
    await runEngine(dataDir, async (command, waitEvent, observe, eventCount) => {
      assertOfflineInitial(validate(await command('consoles.subscribe')), stableId)
      pass('Subscription initial snapshot contains stored association')
      await start(command)
      await waitEvent(s => isState(s, 'ready'), 60000, 'Registered PS5 not detected')
      check(eventCount() > 0, 'No automatic discovery event')
      pass('Automatic ready notification merges real PS5 with stored association')
      console.log('[ACTION] Put the PS5 into Rest Mode now (not full shutdown).')
      let before = eventCount()
      await waitEvent(s => isState(s, 'standby'), 120000, 'No registered standby notification')
      check(eventCount() > before, 'Standby event missing')
      pass('Registered PS5 standby notification; stable ID and no duplicates')
      console.log('[ACTION] Wake the same PS5 using its controller or power button.')
      before = eventCount()
      await waitEvent(s => isState(s, 'ready'), 120000, 'No registered ready notification after wake')
      check(eventCount() > before, 'Wake event missing')
      pass('Registered PS5 ready notification after manual wake')
      console.log('[ACTION] Fully shut down the PS5 using its Power menu. Do not unplug it.')
      before = eventCount()
      await waitEvent(isOffline, 120000, 'No unreachable registered console notification')
      check(eventCount() > before, 'Unreachable event missing')
      await observe(isOffline, 3000, 'Unreachable registered console did not remain stable')
      pass('Unreachable notification retains association; address cleared and power unknown')
      check(await command('ping') === 'pong', 'Ping failed while unreachable')
      pass('IPC responsive while subscribed and console unreachable')
    }, 465000, stableId)
    info('Restarting engine with the same isolated profile. Keep the PS5 off for now.')
    await runEngine(dataDir, async (command, waitEvent, observe, eventCount) => {
      assertOfflineInitial(validate(await command('consoles.subscribe')), stableId)
      pass('Association survives restart in initial subscription snapshot')
      await start(command)
      await waitEvent(isOffline, 30000, 'No discovery-start notification with offline association')
      await observe(isOffline, 3000, 'Offline association unstable after restart')
      pass('Discovery resumes while PS5 is off; association retained')
      const before = eventCount()
      console.log('[ACTION] Turn the same PS5 back on now and leave it on the home screen.')
      await waitEvent(s => isState(s, 'ready'), 120000, 'No registered rediscovery notification')
      check(eventCount() > before, 'Rediscovery event missing')
      pass('Automatic rediscovery notification; same registered ID, no duplicates')
    }, 185000, stableId)
    success = true
  } finally {
    // Only delete the root we created ourselves, never an externally supplied path.
    if (success) {
      fs.rmSync(parent, { recursive: true, force: true, maxRetries: 10, retryDelay: 250 })
      pass('Isolated test data removed')
    } else {
      info('Test data retained for diagnosis in: ' + parent)
    }
  }
  pass('Registered console event lifecycle scenario passed (no consoles.list polling)')
}
main().catch(error => { console.error('[FAIL]', error.message || 'Unknown error'); process.exitCode = 1 })

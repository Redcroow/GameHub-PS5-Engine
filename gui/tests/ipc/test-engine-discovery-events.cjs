const { spawn } = require('node:child_process')
const { createInterface } = require('node:readline')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const os = require('node:os')
const path = require('node:path')
const net = require('node:net')
const { setTimeout: delay } = require('node:timers/promises')

const root = path.resolve(__dirname, '../../..')
const executable = path.join(root, 'build/gui/chiaki.exe')

async function main() {
  assert.ok(fs.existsSync(executable), 'Engine executable not found')
  const dataDir = fs.mkdtempSync(path.join(os.tmpdir(), 'gamehub-discovery-test-'))
  const env = { ...process.env, GAMEHUB_ENGINE_DATA_DIR: dataDir }
  const pathKey = Object.keys(env).find(k => k.toLowerCase() === 'path') || 'Path'
  env[pathKey] = [process.env.GAMEHUB_TEST_MINGW_BIN || 'C:\\msys64\\mingw64\\bin', path.join(root, 'build/third-party/cpp-steam-tools'), env[pathKey] || ''].join(';')
  const child = spawn(executable, ['--gamehub-ipc'], {
    cwd: path.dirname(executable), windowsHide: true, shell: false,
    stdio: ['pipe', 'pipe', 'pipe'], env
  })
  const lines = createInterface({ input: child.stdout, crlfDelay: Infinity })
  const messages = lines[Symbol.asyncIterator]()
  const closed = new Promise(resolve => child.once('close', (code, signal) => resolve({ code, signal })))
  let rejectFailure, failed = false, stderrBytes = 0, diagnostic = false, diagnosticTail = ''
  const failure = new Promise((_, reject) => { rejectFailure = reject })
  for (const stream of [child, child.stdin, child.stdout, child.stderr]) stream.on('error', rejectFailure)
  child.stderr.setEncoding('utf8')
  child.stderr.on('data', chunk => {
    stderrBytes += Buffer.byteLength(chunk)
    const combined = diagnosticTail + chunk
    diagnostic ||= combined.includes('GameHub IPC bootstrap diagnostic')
    diagnosticTail = combined.slice(-80)
  })
  const timeout = setTimeout(() => rejectFailure(new Error('Overall test timeout (360s)')), 360000)
  const targetName = process.argv[2]
  let id = 0
  let lastState = 'not_started', lastCount = 0
  let pendingRead, subscribed = false, baseline, events = 0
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
    assert.ok(!item.done, 'Unexpected end of protocol')
    assert.ok(Buffer.byteLength(item.value) <= 65536, 'Response too large')
    try { return JSON.parse(item.value) } catch { throw new Error('Non-JSON protocol output') }
  }
  function event(message) {
    assert.ok(subscribed, 'Unexpected event while unsubscribed')
    assert.ok(message?.type === 'event' && message.event === 'consoles.changed', 'Unexpected IPC message')
    assert.equal(Object.keys(message).sort().join(','), 'data,event,type', 'Unexpected event fields')
    const snapshot = validate(message.data)
    assert.notDeepEqual(snapshot, baseline, 'Redundant consecutive snapshot')
    baseline = snapshot
    events++
    assert.notEqual(snapshot.discoveryState, 'unavailable', 'Discovery unavailable')
    return snapshot
  }
  async function command(name) {
    const requestId = ++id
    await new Promise((resolve, reject) => child.stdin.write(JSON.stringify({ type: 'request', id: requestId, command: name, params: {} }) + '\n', err => err ? reject(err) : resolve()))
    const deadline = Date.now() + 10000
    while (Date.now() < deadline) {
      const reply = await next(deadline - Date.now())
      if (reply?.type === 'event') { event(reply); continue }
      assert.ok(reply?.type === 'response' && reply.id === requestId && reply.ok === true, `Unexpected or unsuccessful response to ${name}`)
      if (name === 'consoles.subscribe') { baseline = validate(reply.result); subscribed = true }
      if (name === 'consoles.unsubscribe') { subscribed = false; baseline = undefined }
      return reply.result
    }
    throw new Error(`Response timeout: ${name}`)
  }
  async function waitForEventState(predicate, timeoutMs) {
    const deadline = Date.now() + timeoutMs
    while (Date.now() < deadline) {
      if (baseline && predicate(baseline)) return baseline
      event(await next(deadline - Date.now()))
    }
    throw new Error('Expected console state was not received')
  }
  async function observe(duration) {
    const deadline = Date.now() + duration
    while (Date.now() < deadline) {
      const message = await next(deadline - Date.now(), true)
      if (message === null) return
      event(message)
    }
  }
  function validate(snapshot) {
    assert.ok(snapshot && ['not_started', 'running', 'unavailable'].includes(snapshot.discoveryState), 'Invalid discovery state')
    assert.ok(Array.isArray(snapshot.consoles), 'Missing console list')
    const seen = new Set()
    for (const row of snapshot.consoles) {
      assert.ok(row && Object.keys(row).sort().join(',') === 'address,id,name,powerState,reachable,registered,type', 'Unexpected console fields')
      assert.ok(typeof row.id === 'string' && /^[0-9a-f]{12}$/.test(row.id) && row.id !== '000000000000' && !seen.has(row.id), 'Invalid or duplicate console ID')
      seen.add(row.id)
      assert.ok(row.type === 'ps5' && typeof row.name === 'string' && row.name.length > 0 && row.name.length <= 128, 'Invalid console metadata')
      assert.ok(['ready', 'standby', 'unknown'].includes(row.powerState), 'Invalid power state')
      assert.ok(typeof row.reachable === 'boolean' && row.registered === false, 'Unexpected association or reachability in fresh test directory')
      assert.ok(row.reachable ? typeof row.address === 'string' && net.isIP(row.address) !== 0 : row.address === null && row.powerState === 'unknown', 'Invalid console address or unreachable state')
    }
    lastState = snapshot.discoveryState
    lastCount = snapshot.consoles.length
    return snapshot
  }
  try {
    await Promise.race([failure, (async () => {
      const ready = await next()
      assert.ok(ready?.type === 'ready' && ready.version === 1, 'Invalid ready message')
      console.log('[PASS] IPC ready')
      const initial = validate(await command('consoles.subscribe'))
      assert.ok(initial.discoveryState === 'not_started' && initial.consoles.length === 0, 'Unexpected initial discovery state')
      console.log('[PASS] Subscription returns initial isolated snapshot')
      assert.equal(await command('discovery.start'), 'accepted')
      console.log('[PASS] Discovery start accepted')
      console.log('[INFO] Waiting for automatic powered-on PS5 notification (up to 60 seconds)')
      const matches = snapshot => snapshot.consoles.filter(row => row.reachable && row.powerState === 'ready' && (!targetName || row.name === targetName))
      await waitForEventState(snapshot => snapshot.discoveryState === 'running' && matches(snapshot).length > 0, 60000)
      assert.equal(matches(baseline).length, 1, 'Multiple matching consoles')
      const stableId = matches(baseline)[0].id
      assert.ok(events > 0, 'No automatic notification')
      console.log('[PASS] Powered-on PS5 received through consoles.changed without polling')
      console.log('[ACTION] Put the detected PS5 into Rest Mode now (not full shutdown).')
      console.log('[INFO] Waiting for automatic standby notification (up to 120 seconds)')
      const beforeStandby = events
      await waitForEventState(snapshot => snapshot.consoles.some(row => row.id === stableId && row.reachable && row.powerState === 'standby'), 120000)
      assert.ok(events > beforeStandby, 'No automatic standby notification')
      console.log('[PASS] Standby notification received; stable ID and no duplicates')
      await observe(3000)
      console.log('[PASS] No redundant consecutive snapshots during observation')
      assert.equal(await command('ping'), 'pong')
      assert.equal(await command('consoles.unsubscribe'), 'unsubscribed')
      console.log('[PASS] Unsubscription acknowledged; ping responsive')
      const beforeWake = events
      console.log('[ACTION] Turn the same PS5 back on now using its controller or power button.')
      console.log('[INFO] Checking wake transition with explicit list requests only after unsubscribe (up to 120 seconds)')
      const wakeDeadline = Date.now() + 120000
      let awake = false
      while (Date.now() < wakeDeadline) {
        const snapshot = validate(await command('consoles.list'))
        if (snapshot.consoles.some(row => row.id === stableId && row.reachable && row.powerState === 'ready')) { awake = true; break }
        await delay(500)
      }
      assert.ok(awake, 'Same console did not return to ready state')
      await observe(3000)
      assert.equal(events, beforeWake, 'Events received after unsubscribe')
      console.log('[PASS] Real state changed while unsubscribed; no automatic events received')
      const resubscribed = validate(await command('consoles.subscribe'))
      assert.ok(resubscribed.consoles.some(row => row.id === stableId && row.reachable && row.powerState === 'ready'), 'Resubscription did not return current state')
      console.log('[PASS] Resubscription returns current snapshot')
      assert.equal(await command('consoles.unsubscribe'), 'unsubscribed')
      assert.equal(await command('engine.shutdown'), 'shutting_down')
      assert.ok((await messages.next()).done, 'Unexpected extra stdout output')
      const result = await closed
      assert.ok(result.code === 0 && result.signal === null, 'Engine did not exit cleanly')
      assert.ok(diagnostic, 'Missing diagnostic on stderr')
      console.log('[PASS] Clean shutdown; stdout JSON only')
      console.log('[PASS] Event subscription lifecycle scenario passed')
    })()])
  } catch (error) {
    failed = true
    process.exitCode = 1
    console.error('[FAIL]', error.message || error.code)
    console.log('[DIAG] Discovery:', lastState, 'consoles:', lastCount, 'exit:', child.exitCode, 'stderr bytes:', stderrBytes)
    console.log('[DIAG] Temporary directory:', dataDir)
    if (child.exitCode === null) child.kill()
    await closed
  } finally {
    clearTimeout(timeout)
    lines.close()
    if (!failed) fs.rmSync(dataDir, { recursive: true, force: true })
  }
}
main().catch(error => { console.error('[FAIL]', error.message || error.code); process.exitCode = 1 })

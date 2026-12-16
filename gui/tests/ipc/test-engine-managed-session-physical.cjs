// Opt-in physical managed-session test. Run from the native engine repository.
// Uses the existing development profile; never deletes or copies it.
const fs = require('node:fs')
const path = require('node:path')
const { spawn, execFileSync } = require('node:child_process')
const readline = require('node:readline')
const { setTimeout: delay } = require('node:timers/promises')

class TestFailure extends Error {}
function check(condition, message) {
  if (!condition) throw new TestFailure(message)
}
function directory(p) {
  return fs.statSync(p, { throwIfNoEntry: false })?.isDirectory() === true
}

async function main() {
  check(process.platform === 'win32', 'Windows is required')
  check(process.env.APPDATA && path.isAbsolute(process.env.APPDATA), 'APPDATA unavailable')
  check(process.env.GAMEHUB_TEST_APP_ROOT && path.isAbsolute(process.env.GAMEHUB_TEST_APP_ROOT), 'Explicit GAMEHUB_TEST_APP_ROOT is required')
  const packageInfo = JSON.parse(fs.readFileSync(path.join(process.env.GAMEHUB_TEST_APP_ROOT, 'package.json'), 'utf8'))
  const names = [packageInfo.productName, packageInfo.name].filter(
    name => typeof name === 'string' && name.length > 0 && path.basename(name) === name && name !== '.' && name !== '..'
  )
  const candidates = names.map(name => path.join(process.env.APPDATA, name, 'ps5-engine-dev'))
    .filter(p => directory(path.join(p, 'config')))
    .map(p => fs.realpathSync(p))
  const profiles = [...new Map(candidates.map(p => [p.toLowerCase(), p])).values()]
  check(profiles.length === 1, 'Expected exactly one existing GameHub development profile; no profile changed')
  const profile = profiles[0]
  const running = execFileSync('tasklist.exe', ['/FI', 'IMAGENAME eq chiaki.exe', '/FO', 'CSV', '/NH'], { encoding: 'utf8', windowsHide: true, timeout: 10000 })
  check(!/"chiaki\.exe"/i.test(running), 'Another native engine is running; close GameHub and retry')
  const exe = path.resolve('build/gui/chiaki.exe')
  const mingw = process.env.GAMEHUB_TEST_MINGW_BIN || 'C:/msys64/mingw64/bin'
  const steam = path.resolve('build/third-party/cpp-steam-tools')
  check(fs.statSync(exe, { throwIfNoEntry: false })?.isFile() && directory(mingw) && directory(steam), 'Engine or runtime dependencies missing')
  const env = { ...process.env }
  const pathKey = Object.keys(env).find(k => k.toLowerCase() === 'path')
  const inherited = pathKey ? env[pathKey] : ''
  for (const key of Object.keys(env)) {
    if (['path', 'gamehub_engine_data_dir'].includes(key.toLowerCase())) delete env[key]
  }
  env.Path = [mingw, steam, inherited].filter(Boolean).join(path.delimiter)
  env.GAMEHUB_ENGINE_DATA_DIR = profile
  console.log('[PASS] Existing development profile found; no other chiaki process')
  const child = spawn(exe, ['--gamehub-ipc'], {
    env, cwd: path.dirname(exe), windowsHide: true, stdio: ['pipe', 'pipe', 'pipe']
  })
  const closed = new Promise(resolve => child.once('close', (code, signal) => resolve({ code, signal })))
  const launchFailure = new Promise((_, reject) => child.once('error', () => reject(new TestFailure('Native engine launch failed'))))
  child.stdin.on('error', () => {})
  let diagnosticBytes = 0
  child.stderr.on('data', chunk => { diagnosticBytes += chunk.length })
  const lines = readline.createInterface({ input: child.stdout })
  const iterator = lines[Symbol.asyncIterator]()
  let id = 0
  let timer
  let shuttingDown = false
  const watchdog = new Promise((_, reject) => {
    timer = setTimeout(() => reject(new TestFailure('Physical streaming test exceeded ten minutes')), 600000)
  })
  const next = async () => {
    const item = await iterator.next()
    check(!item.done, 'Native IPC closed unexpectedly')
    try { return JSON.parse(item.value) } catch { throw new TestFailure('Malformed native IPC frame') }
  }
  const request = async (command, params = {}) => {
    const current = ++id
    check(!child.stdin.destroyed, 'Native IPC input closed')
    child.stdin.write(JSON.stringify({ type: 'request', id: current, command, params }) + '\n')
    const response = await next()
    check(response?.type === 'response' && response.id === current && typeof response.ok === 'boolean', 'Unexpected native IPC response')
    return response
  }
  const result = async (command, params) => {
    const r = await request(command, params)
    if (!r.ok) {
      const allowed = ['discovery_unavailable', 'operation_busy', 'console_not_found', 'console_not_registered', 'console_not_ready', 'invalid_address', 'session_busy', 'no_active_session']
      const code = allowed.includes(r.error?.code) ? r.error.code : 'native_rejection'
      throw new TestFailure(`${command}: ${code}`)
    }
    return r.result
  }
  const snapshot = async () => {
    const s = await result('consoles.list')
    check(s && Array.isArray(s.consoles), 'Invalid discovery snapshot')
    return s
  }
  const status = async () => {
    const s = await result('session.status')
    check(s && typeof s === 'object' && !Array.isArray(s), 'Invalid session snapshot')

    const connected = s.phase === 'connected'
    const ready = connected && s.videoReady === true

    const expectedKeys = ready
      ? 'consoleId,error,localAddress,phase,videoReady'
      : connected
        ? 'consoleId,error,phase,videoReady'
        : 'consoleId,error,phase'

    check(
      Object.keys(s).sort().join(',') === expectedKeys,
      'Invalid native session status shape'
    )

    if (connected) {
      check(typeof s.videoReady === 'boolean', 'Invalid video readiness')
    }

    if (ready) {
      check(
        typeof s.localAddress === 'string' &&
        require('node:net').isIP(s.localAddress) !== 0,
        'Invalid native local destination'
      )
    }
    check(['idle','starting','connected','stopping','ended','failed'].includes(s.phase), 'Unknown session phase')
    check(typeof s.error === 'string', 'Invalid public error type')
    check(s.consoleId === null || (typeof s.consoleId === 'string' && /^[0-9a-f]{12}$/.test(s.consoleId)), 'Invalid public identity')
    return s
  }
  const healthy = async (target) => {
    check(await result('ping') === 'pong', 'Native transport stopped responding')
    const s = await snapshot()
    check(s.discoveryState === 'running', 'Discovery stopped during streaming')
    const registered = s.consoles.filter(c => c.id === target.id && c.registered === true)
    check(registered.length === 1, 'Association lost or duplicated during streaming')
  }
  const readyTarget = async (expected = null) => {
    const deadline = Date.now() + 30000
    while (Date.now() < deadline) {
      const s = await snapshot()
      const registered = s.consoles.filter(c => c.type === 'ps5' && c.registered === true)
      check(registered.length <= 1, 'Multiple associated PS5 consoles; no automatic choice')
      if (s.discoveryState === 'running' && registered.length === 1 && registered[0].reachable && registered[0].powerState === 'ready') {
        const target = registered[0]
        check(/^[0-9a-f]{12}$/.test(target.id) && target.id !== '000000000000', 'Invalid target identity')
        check(expected === null || target.id === expected, 'Associated target changed')
        return target
      }
      await delay(500)
    }
    throw new TestFailure('No associated powered-on PS5 available; leave the console on')
  }
  const start = async target => {
    check(await result('session.start', {consoleId: target.id}) === 'accepted', 'Session request not accepted')
    console.log('[PASS] Session start accepted; waiting for real Remote Play video')
    const deadline = Date.now() + 100000
    while (Date.now() < deadline) {
      const s = await status()
      check(s.consoleId === target.id, 'Session identity changed')
      if (s.phase === 'connected' && s.videoReady === true) {
        check(s.error === '', 'Connected status contains an error')
        check(
          s.localAddress === target.address,
          'Native destination differs from selected local target'
        )
        console.log('[PASS] Native local destination confirmed')
        console.log('[PASS] Native Remote Play connection confirmed')
        await healthy(target)
        const duplicate = await request('session.start', {consoleId: target.id})
        check(!duplicate.ok && duplicate.error?.code === 'session_busy', 'Concurrent session start not refused')
        console.log('[PASS] Duplicate session refused; discovery and IPC still running')
        return
      }
      check(['starting', 'connected'].includes(s.phase), 'Session ended or failed before video readiness')
      await delay(500)
    }
    throw new TestFailure('Native session did not connect before timeout')
  }
  const waitEnd = async (target, maxMs, automaticStop = false) => {
    const begin = Date.now()
    let sent = false
    const deadline = begin + maxMs
    while (Date.now() < deadline) {
      const s = await status()
      check(s.consoleId === target.id, 'Session identity changed')
      check(s.phase !== 'failed', 'Native session failed during test')
      if (s.phase === 'ended') {
        check(!automaticStop || sent, 'Second session was closed before IPC stop could be tested')
        check(s.error === '', 'Session ended with an error')
        await healthy(target)
        console.log('[PASS] Session ended; decoder/session released; same engine responsive')
        return
      }
      check(['connected','stopping'].includes(s.phase), 'Unexpected active session state')
      if (automaticStop && !sent && Date.now() - begin >= 30000) {
        check(s.phase === 'connected', 'Second session stopped before IPC stop test')
        check(await result('session.stop') === 'accepted', 'IPC stop not accepted')
        sent = true
        console.log('[PASS] IPC stop accepted; waiting for cleanup')
      }
      await healthy(target)
      await delay(1000)
    }
    throw new TestFailure('Session close was not confirmed before diagnostic timeout')
  }
  const run = async () => {
    const ready = await next()
    check(ready?.type === 'ready' && ready.version === 1, 'Invalid engine readiness')
    check((await status()).phase === 'idle', 'Expected idle native session')
    check(await result('discovery.start') === 'accepted', 'Discovery start rejected')
    console.log('[INFO] Waiting for exactly one registered and powered-on PS5')
    const first = await readyTarget()
    console.log('[PASS] Existing association restored')
    console.log('[INFO] SESSION 1: play briefly, then Alt+F4 and disconnect WITHOUT sleep (within four minutes).')
    await start(first)
    await waitEnd(first, 240000)
    const second = await readyTarget(first.id)
    console.log('[INFO] SESSION 2: test image/audio/controller again. Leave it open; IPC will disconnect after 30 seconds.')
    await start(second)
    await waitEnd(second, 75000, true)
    await readyTarget(first.id)
    check(await result('engine.shutdown') === 'shutting_down', 'Unexpected shutdown acknowledgement')
    shuttingDown = true
    const exit = await closed
    check(exit.code === 0 && exit.signal === null, 'Native engine did not exit cleanly')
    const processes = execFileSync('tasklist.exe', ['/FI', 'IMAGENAME eq chiaki.exe', '/FO', 'CSV', '/NH'], { encoding: 'utf8', windowsHide: true, timeout: 10000 })
    check(!/"chiaki\.exe"/i.test(processes), 'A native engine remains active')
    console.log('[PASS] Same native process survived both sessions and shut down cleanly; no chiaki.exe remains')
  }
  try {
    await Promise.race([run(), watchdog, launchFailure])
    console.log(`[INFO] Native diagnostic bytes drained (not displayed or copied): ${diagnosticBytes}`)
    console.log('[SUCCESS] Two managed local sessions completed; quality requires manual confirmation')
  } finally {
    clearTimeout(timer)
    if (child.exitCode === null && child.signalCode === null) {
      child.stdin.end()
      const stopped = await Promise.race([closed.then(() => true), delay(5000, false)])
      if (!stopped) child.kill()
      const exited = await Promise.race([closed.then(() => true), delay(5000, false)])
      if (!exited) throw new TestFailure('Engine did not stop; check running processes before retrying')
    }
    lines.close()
    if (!shuttingDown) console.log('[INFO] Test stopped; existing profile preserved')
  }
}
main().catch(error => {
  console.error('[FAIL] ' + (error instanceof TestFailure ? error.message : 'Unexpected local test error (details withheld)'))
  process.exitCode = 1
})

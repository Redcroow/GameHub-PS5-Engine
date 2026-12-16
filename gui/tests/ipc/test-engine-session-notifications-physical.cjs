// Opt-in real session notification test. Run from the native engine repository.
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
  const mode = process.env.GAMEHUB_TEST_SESSION_MODE ?? 'lan'
  check(['lan', 'wan'].includes(mode), 'Invalid session test mode')

  const remoteMode = mode === 'wan'
  const startCommand = remoteMode ? 'session.start.remote' : 'session.start'

  console.log('[INFO] Session test mode: ' + mode.toUpperCase())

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
  let latest = null
  let subscribed = false
  let received = 0
  const validate = s => {
    check(s && typeof s === 'object' && !Array.isArray(s), 'Invalid session snapshot')

    const connected = s.phase === 'connected'
    const ready = connected && s.videoReady === true

    const expectedKeys = ready && !remoteMode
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

    if (ready && !remoteMode) {
      check(
        typeof s.localAddress === 'string' &&
        require('node:net').isIP(s.localAddress) !== 0,
        'Invalid native local destination'
      )
    }
    check(['idle','starting','connected','stopping','ended','failed'].includes(s.phase), 'Unknown session phase')
    check(typeof s.error === 'string', 'Invalid error type')
    check(s.consoleId === null || (typeof s.consoleId === 'string' && /^[0-9a-f]{12}$/.test(s.consoleId) && s.consoleId !== '000000000000'), 'Invalid public identity')
    return s
  }
  const event = frame => {
    check(subscribed && frame.event === 'session.changed', 'Unexpected event')
    const s = validate(frame.data)
    check(
      !latest ||
      s.phase !== latest.phase ||
      s.consoleId !== latest.consoleId ||
      s.error !== latest.error ||
      s.videoReady !== latest.videoReady ||
      s.localAddress !== latest.localAddress,
      'Duplicate session snapshot'
    )
    latest = s
    received++
    console.log('[EVENT] session.changed: ' + s.phase)
  }
  const request = async (command, params = {}) => {
    const current = ++id
    check(!child.stdin.destroyed, 'Native IPC input closed')
    child.stdin.write(JSON.stringify({ type: 'request', id: current, command, params }) + '\n')
    for (;;) {
      const response = await next()
      if (response?.type === 'event') { event(response); continue }
      check(response?.type === 'response' && response.id === current && typeof response.ok === 'boolean', 'Unexpected native IPC response')
      return response
    }
  }
  const waitPhase = async (target, wanted, timeout, requireVideo = false) => {
    let timerId
    const expired = new Promise((_, reject) => {
      timerId = setTimeout(() => reject(new TestFailure('No expected session event before timeout')), timeout)
    })
    try {
      await Promise.race([expired, (async () => {
        for (;;) {
          if (
            latest?.phase === wanted &&
            (!requireVideo || latest.videoReady === true)
          ) {
            check(latest.consoleId === target.id && latest.error === '', 'Invalid target or terminal error')

            if (requireVideo) {
              if (remoteMode) {
                check(
                  !Object.hasOwn(latest, 'localAddress'),
                  'Remote session exposed a local destination'
                )
              } else {
                check(
                  latest.localAddress === target.address,
                  'Native destination differs from selected local target'
                )
              }
            }

            return
          }
          check(latest?.phase !== 'failed' && (wanted === 'ended' || latest?.phase !== 'ended'), 'Unexpected terminal session state')
          const frame = await next()
          check(frame?.type === 'event', 'Expected session notification without status polling')
          event(frame)
        }
      })()])
    } finally { clearTimeout(timerId) }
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
      if (
        s.discoveryState === 'running' &&
        registered.length === 1 &&
        (remoteMode
          ? registered[0].reachable === false
          : registered[0].reachable === true &&
            registered[0].powerState === 'ready')
      ) {
        const target = registered[0]
        check(/^[0-9a-f]{12}$/.test(target.id) && target.id !== '000000000000', 'Invalid target identity')
        check(expected === null || target.id === expected, 'Associated target changed')
        return target
      }
      await delay(500)
    }
    throw new TestFailure(
      remoteMode
        ? 'No registered unreachable LAN target; verify the external network'
        : 'No associated powered-on PS5 available; leave the console on'
    )
  }
  const prepareRemote = async target => {
    const psn = await result('psn.status')

    check(
      psn?.credentialsStored === true,
      'Existing PSN authentication required'
    )

    console.log('[PASS] Existing PSN authentication available')

    const deadline = performance.now() + 75000

    let remote = await result('remote.status')

    if (
      remote?.phase !== 'refreshing' &&
      (
        remote?.phase !== 'ready' ||
        !Array.isArray(remote.candidateConsoleIds) ||
        !remote.candidateConsoleIds.includes(target.id)
      )
    ) {
      check(
        await result('remote.refresh') === 'accepted',
        'Remote discovery request rejected'
      )

      remote = await result('remote.status')
    }

    while (remote?.phase === 'refreshing') {
      check(
        performance.now() < deadline,
        'Remote discovery exceeded timeout'
      )

      await delay(250)
      remote = await result('remote.status')
    }

    check(
      performance.now() < deadline &&
      remote?.phase === 'ready' &&
      Array.isArray(remote.candidateConsoleIds) &&
      remote.candidateConsoleIds.includes(target.id),
      'Registered remote candidate unavailable'
    )

    const current = await snapshot()
    const matches = current.consoles.filter(
      c => c.id === target.id && c.registered === true
    )

    check(
      current.discoveryState === 'running' &&
      matches.length === 1 &&
      matches[0].reachable === false,
      'Target changed or became locally reachable'
    )

    console.log('[PASS] Exact registered PSN candidate confirmed')
  }

  const run = async () => {
    const ready = await next()
    check(ready?.type === 'ready' && ready.version === 1, 'Invalid engine readiness')
    latest = validate(await result('session.subscribe'))
    subscribed = true
    check(latest.phase === 'idle' && latest.consoleId === null && latest.error === '', 'Expected idle subscription baseline')
    console.log('[PASS] Initial session subscription baseline')
    check(await result('discovery.start') === 'accepted', 'Discovery start rejected')
    const target = await readyTarget()

    if (remoteMode) {
      await prepareRemote(target)
    }

    check(
      await result(startCommand, {consoleId: target.id}) === 'accepted',
      'Session request not accepted'
    )

    await waitPhase(
      target,
      'connected',
      remoteMode ? 280000 : 100000,
      true
    )
    console.log('[PASS] Real connection and video readiness received by event without session.status polling')
    console.log(
      remoteMode
        ? '[PASS] Remote session exposes no local destination'
        : '[PASS] Native local destination confirmed by event'
    )
    await healthy(target)
    const duplicate = await request(startCommand, {consoleId: target.id})
    check(!duplicate.ok && duplicate.error?.code === 'session_busy', 'Concurrent session accepted')
    console.log('[INFO] Play briefly; leave the window open. IPC will disconnect in 20 seconds.')
    await delay(20000)
    check(await result('session.stop') === 'accepted', 'IPC stop not accepted')
    await waitPhase(target, 'ended', remoteMode ? 100000 : 30000)
    console.log('[PASS] End received by event without session.status polling')
    check(received >= 2, 'Expected connection and end events')
    await healthy(target)
    check(await result('session.unsubscribe') === 'unsubscribed', 'Unsubscribe rejected')
    subscribed = false
    latest = validate(await result('session.subscribe'))
    subscribed = true
    check(latest.phase === 'ended' && latest.consoleId === target.id, 'Incorrect resubscription baseline')
    check(await result('session.unsubscribe') === 'unsubscribed', 'Unsubscribe rejected')
    subscribed = false
    console.log('[PASS] Unsubscribe and resubscribe restored terminal snapshot')
    check(await result('engine.shutdown') === 'shutting_down', 'Unexpected shutdown acknowledgement')
    shuttingDown = true
    const exit = await closed
    check(exit.code === 0 && exit.signal === null, 'Native engine did not exit cleanly')
    const processes = execFileSync('tasklist.exe', ['/FI', 'IMAGENAME eq chiaki.exe', '/FO', 'CSV', '/NH'], { encoding: 'utf8', windowsHide: true, timeout: 10000 })
    check(!/"chiaki\.exe"/i.test(processes), 'A native engine remains active')
    console.log('[PASS] Native engine shut down cleanly; no chiaki.exe remains')
  }
  try {
    await Promise.race([run(), watchdog, launchFailure])
    console.log(`[INFO] Native diagnostic bytes drained (not displayed or copied): ${diagnosticBytes}`)
    console.log('[SUCCESS] Real session notifications verified without status polling')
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

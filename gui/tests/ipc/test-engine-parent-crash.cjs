const { spawn, fork } = require('node:child_process')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const os = require('node:os')
const path = require('node:path')
const { setTimeout: delay } = require('node:timers/promises')

const root = path.resolve(__dirname, '../../..')
const executable = path.join(root, 'build/gui/chiaki.exe')

function helper(mode, dataDir) {
  const env = { ...process.env, GAMEHUB_ENGINE_DATA_DIR: dataDir }
  const pathKey = Object.keys(env).find(k => k.toLowerCase() === 'path') || 'Path'
  env[pathKey] = [process.env.GAMEHUB_TEST_MINGW_BIN || 'C:\\msys64\\mingw64\\bin', path.join(root, 'build/third-party/cpp-steam-tools'), env[pathKey] || ''].join(';')
  const child = spawn(executable, ['--gamehub-ipc'], {
    cwd: path.dirname(executable), env, windowsHide: true,
    shell: false, stdio: ['pipe', 'pipe', 'pipe']
  })
  const report = message => { if (process.connected) process.send(message) }
  child.on('spawn', () => report({ type: 'pid', pid: child.pid }))
  child.on('error', () => report({ type: 'failure', reason: 'Engine spawn failed' }))
  child.on('exit', () => report({ type: 'failure', reason: 'Engine exited before parent termination' }))
  child.stdin.on('error', () => report({ type: 'failure', reason: 'Engine stdin failed' }))
  child.stdout.on('error', () => report({ type: 'failure', reason: 'Engine stdout failed' }))
  child.stderr.on('error', () => report({ type: 'failure', reason: 'Engine stderr failed' }))
  child.stderr.resume()
  let pending = ''
  function onData(chunk) {
    pending += chunk.toString('utf8')
    if (pending.length > 4096) {
      report({ type: 'failure', reason: 'Unexpected readiness output' })
      return
    }
    if (!pending.includes('\n')) return
    try { assert.deepEqual(JSON.parse(pending.trim()), { type: 'ready', version: 1 }) }
    catch { report({ type: 'failure', reason: 'Invalid ready message' }); return }
    child.stdout.removeListener('data', onData)
    if (mode === 'idle') {
      child.stdout.resume()
      report({ type: 'armed', mode })
      return
    }
    // Deliberately stop consuming replies, and send a finite burst of requests.
    child.stdout.pause()
    const burst = Array.from({ length: 20000 }, (_, i) => JSON.stringify({
      type: 'request', id: i + 1, command: 'ping', params: {}
    }) + '\n').join('')
    child.stdin.write(burst, error => {
      if (error) report({ type: 'failure', reason: 'Burst write failed' })
    })
    setTimeout(() => {
      if (!child.stdin.writableNeedDrain) {
        report({ type: 'failure', reason: 'Backpressure not observed' })
      } else {
        report({ type: 'armed', mode, backpressure: true })
      }
    }, 750)
  }
  child.stdout.on('data', onData)
  // Keep the simulated parent alive until the supervisor terminates it.
  process.on('disconnect', () => process.exit(1))
}

function isAlive(pid) {
  try { process.kill(pid, 0); return true }
  catch (error) { if (error.code === 'ESRCH') return false; throw error }
}

const cleanupFailures = []

async function scenario(mode) {
  const dataDir = fs.mkdtempSync(path.join(os.tmpdir(), 'gamehub-parent-crash-'))
  const parent = fork(__filename, ['--helper', mode, dataDir], {
    windowsHide: true, stdio: ['ignore', 'ignore', 'ignore', 'ipc']
  })
  let enginePid, success = false, terminationRequested = false
  let failureReason
  let timer
  const closed = new Promise(resolve => parent.once('exit', (code, signal) => resolve({ code, signal })))
  const armed = new Promise((resolve, reject) => {
    parent.on('error', reject)
    parent.once('exit', () => { if (!terminationRequested) reject(new Error('Parent exited too early')) })
    parent.on('message', message => {
      if (message.type === 'pid') enginePid = message.pid
      if (message.type === 'failure') {
        failureReason = message.reason
        reject(new Error(message.reason))
      }
      if (message.type === 'armed') resolve(message)
    })
    timer = setTimeout(() => reject(new Error('Ready/backpressure timeout')), 30000)
  })
  try {
    const state = await armed
    clearTimeout(timer)
    assert.ok(Number.isInteger(enginePid) && enginePid > 0, 'Engine PID missing')
    assert.ok(isAlive(enginePid), 'Engine must be alive before parent termination')
    if (mode === 'backpressure') assert.equal(state.backpressure, true)
    assert.ok(!failureReason, failureReason)
    terminationRequested = true
    assert.ok(parent.kill('SIGKILL'), 'Unable to terminate simulated parent')
    let killTimer
    try {
      await Promise.race([closed, new Promise((_, reject) => {
        killTimer = setTimeout(() => reject(new Error('Parent termination timeout')), 5000)
      })])
    } finally { clearTimeout(killTimer) }
    const deadline = Date.now() + 10000
    while (isAlive(enginePid) && Date.now() < deadline) await delay(100)
    assert.ok(!isAlive(enginePid), 'Engine still alive 10 seconds after parent termination')
    success = true
    console.log('[PASS]', mode === 'idle' ? 'Parent killed while engine idle' : 'Parent killed during IPC backpressure')
    console.log('[PASS] Engine PID no longer running:', enginePid)
  } finally {
    clearTimeout(timer)
    if (parent.exitCode === null && parent.signalCode === null) parent.kill('SIGKILL')
    if (success) {
      try {
        await fs.promises.rm(dataDir, {
          recursive: true, force: true, maxRetries: 10, retryDelay: 200
        })
        console.log('[PASS] Temporary test data removed (' + mode + ')')
      } catch (error) {
        cleanupFailures.push({ mode, dataDir, code: error.code || 'UNKNOWN' })
        console.warn('[WARN] Temporary directory cleanup failed (' + mode + '): ' + (error.code || 'UNKNOWN'))
        console.warn('[DIAG] Temporary directory retained:', dataDir)
      }
    } else {
      console.log('[DIAG] Engine PID:', enginePid ?? 'unknown')
      console.log('[DIAG] Temporary directory:', dataDir)
      console.log('[DIAG] If the test engine is still running, inspect this PID before stopping it.')
    }
  }
}

async function main() {
  assert.equal(process.platform, 'win32', 'Run this test in Windows Node.js')
  assert.ok(fs.existsSync(executable), 'Engine executable not found')
  await scenario('idle')
  await scenario('backpressure')
  console.log('\n[PASS] 2/2 parent-crash scenarios passed')
  if (cleanupFailures.length) {
    console.warn('[WARN] ' + cleanupFailures.length + ' temporary directory cleanup failure(s); functional scenarios passed, cleanup not validated')
    process.exitCode = 2
  } else {
    console.log('[PASS] All temporary test directories removed')
  }
}
if (process.argv[2] === '--helper') helper(process.argv[3], process.argv[4])
else main().catch(error => { console.error('[FAIL]', error.message); process.exitCode = 1 })

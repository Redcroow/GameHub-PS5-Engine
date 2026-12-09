const assert = require('node:assert/strict')
const { spawn } = require('node:child_process')
const fs = require('node:fs')
const os = require('node:os')
const path = require('node:path')
const readline = require('node:readline')
const { once } = require('node:events')
const { setTimeout: delay } = require('node:timers/promises')

async function main() {
  const profile = fs.mkdtempSync(path.join(os.tmpdir(), 'gamehub-managed-session-'))
  const exe = path.resolve('build/gui/chiaki.exe')
  const env = { ...process.env }
  const oldPath = Object.keys(env).find(key => key.toLowerCase() === 'path')
  const inherited = oldPath ? env[oldPath] : ''
  if (oldPath) delete env[oldPath]
  env.Path = [process.env.GAMEHUB_TEST_MINGW_BIN || 'C:\\msys64\\mingw64\\bin', path.resolve('build/third-party/cpp-steam-tools'), inherited].join(path.delimiter)
  env.GAMEHUB_ENGINE_DATA_DIR = profile
  const child = spawn(exe, ['--gamehub-ipc'], { env, cwd: path.dirname(exe), windowsHide: true, stdio: ['pipe', 'pipe', 'pipe'] })
  child.stderr.resume() // Never print native log contents.
  child.stdin.on('error', () => {})
  const closed = new Promise(resolve => child.once('close', (code, signal) => resolve({ code, signal })))
  const lines = readline.createInterface({ input: child.stdout })
  const iterator = lines[Symbol.asyncIterator]()
  let id = 0
  let timer
  const watchdog = new Promise((_, reject) => { timer = setTimeout(() => reject(new Error('Managed session test timeout')), 45000) })
  const next = async () => {
    const item = await iterator.next()
    assert.equal(item.done, false)
    return JSON.parse(item.value)
  }
  const request = async (command, params = {}) => {
    const current = ++id
    child.stdin.write(JSON.stringify({ type: 'request', id: current, command, params }) + '\n')
    const response = await next()
    assert.equal(response.type, 'response')
    assert.equal(response.id, current)
    return response
  }
  const rejected = async (params, error) => {
    const response = await request('session.start', params)
    assert.equal(response.ok, false)
    assert.equal(response.error.code, error)
    assert.deepEqual(Object.keys(response.error), ['code'])
  }
  const run = async () => {
    assert.deepEqual(await next(), { type: 'ready', version: 1 })
    console.log('[PASS] Engine ready')
    const idle = { phase: 'idle', error: '', consoleId: null }
    assert.deepEqual((await request('session.status')).result, idle)
    console.log('[PASS] Strict initial public session status')
    assert.deepEqual((await request('session.subscribe')).result, idle)
    assert.deepEqual((await request('session.subscribe')).result, idle)
    assert.equal((await request('session.unsubscribe')).result, 'unsubscribed')
    assert.equal((await request('session.unsubscribe')).result, 'unsubscribed')
    assert.deepEqual((await request('session.subscribe')).result, idle)
    console.log('[PASS] Subscribe, unsubscribe, resubscribe and idle baseline')
    const stopped = await request('session.stop')
    assert.equal(stopped.ok, false)
    assert.equal(stopped.error.code, 'no_active_session')
    for (const command of ['session.status', 'session.stop', 'session.subscribe', 'session.unsubscribe']) {
      const invalid = await request(command, { consoleId: 'aabbccddeeff' })
      assert.equal(invalid.ok, false)
      assert.equal(invalid.error.code, 'invalid_request')
    }
    console.log('[PASS] Idle stop and extra arguments refused')
    const id = 'aabbccddeeff'
    for (const params of [{}, {consoleId: 123}, {consoleId: '000000000000'}, {consoleId: 'AABBCCDDEEFF'}, {consoleId: id + '\n'}, {consoleId: id, address: '127.0.0.1'}, {consoleId: id, key: '12345678'}]) {
      await rejected(params, 'invalid_request')
    }
    console.log('[PASS] Strict console identity and no caller-supplied address or key')
    await rejected({consoleId: id}, 'discovery_unavailable')
    console.log('[PASS] Session before discovery refused')
    assert.equal((await request('discovery.start')).result, 'accepted')
    let snapshot
    for (let i = 0; i < 40; i++) {
      snapshot = (await request('consoles.list')).result
      if (snapshot.discoveryState === 'running') break
      await delay(250)
    }
    assert.equal(snapshot.discoveryState, 'running')
    const unknown = ['aabbccddeeff','112233445566','223344556677'].find(id => !snapshot.consoles.some(c => c.id === id))
    assert.ok(unknown)
    await rejected({consoleId: unknown}, 'console_not_found')
    console.log('[PASS] Unknown console refused')
    for (const console of snapshot.consoles) assert.equal(console.registered, false)
    for (let i = 0; i < 12 && !snapshot.consoles.length; i++) {
      await delay(500)
      snapshot = (await request('consoles.list')).result
    }
    const unregistered = snapshot.consoles[0]
    if (unregistered) {
      await rejected({consoleId: unregistered.id}, 'console_not_registered')
      console.log('[PASS] Discovered unregistered console refused')
    } else console.log('[SKIP] No discovered console for unregistered scenario')
    assert.deepEqual((await request('session.status')).result, idle)
    console.log('[PASS] Rejected requests did not create a session or emit a change')
    assert.equal((await request('session.unsubscribe')).result, 'unsubscribed')
    assert.equal((await request('ping')).result, 'pong')
    assert.equal((await request('engine.shutdown')).result, 'shutting_down')
    assert.deepEqual(await closed, {code: 0, signal: null})
    console.log('[PASS] Transport responsive and clean shutdown')
  }
  try {
    await Promise.race([run(), watchdog, once(child, 'error').then(() => { throw new Error('Engine launch failed') })])
  } finally {
    clearTimeout(timer)
    lines.close()
    if (child.exitCode === null && child.signalCode === null) child.kill()
    await closed
    fs.rmSync(profile, { recursive: true, force: true, maxRetries: 5, retryDelay: 200 })
  }
  console.log('[SUCCESS] Native managed session rejection checks completed')
}
main().catch(() => { console.error('[FAIL] Native managed session checks failed'); process.exitCode = 1 })

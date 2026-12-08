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
  const timeout = setTimeout(() => rejectFailure(new Error('Overall test timeout (330s)')), 330000)
  const targetName = process.argv[2]
  let id = 0
  let lastState = 'not_started', lastCount = 0
  async function next() {
    const item = await messages.next()
    assert.ok(!item.done, 'Unexpected end of protocol')
    assert.ok(Buffer.byteLength(item.value) <= 65536, 'Response too large')
    try { return JSON.parse(item.value) } catch { throw new Error('Non-JSON protocol output') }
  }
  async function command(name) {
    const requestId = ++id
    await new Promise((resolve, reject) => child.stdin.write(JSON.stringify({ type: 'request', id: requestId, command: name, params: {} }) + '\n', err => err ? reject(err) : resolve()))
    const reply = await next()
    assert.ok(reply?.type === 'response' && reply.id === requestId && reply.ok === true, `Unexpected or unsuccessful response to ${name}`)
    return reply.result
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
      const initial = validate(await command('consoles.list'))
      assert.ok(initial.discoveryState === 'not_started' && initial.consoles.length === 0, 'Unexpected initial discovery state')
      console.log('[PASS] Initial discovery inactive, empty isolated profile')
      assert.ok(await command('discovery.start') === 'accepted', 'Discovery start not accepted')
      console.log('[PASS] Discovery start accepted')
      console.log('[INFO] Waiting for a powered-on PS5 (up to 60 seconds)')
      const deadline = Date.now() + 60000
      let found
      while (Date.now() < deadline) {
        const snapshot = validate(await command('consoles.list'))
        assert.ok(snapshot.discoveryState !== 'unavailable', 'Discovery manager reports unavailable')
        const candidates = snapshot.consoles.filter(row => row.reachable && row.powerState === 'ready' && (!targetName || row.name === targetName))
        assert.ok(candidates.length <= 1, 'Multiple matching powered-on PS5 consoles; specify the console name')
        found = candidates[0]
        if (snapshot.discoveryState === 'running' && found) break
        found = undefined
        await delay(500)
      }
      assert.ok(found, 'No powered-on PS5 detected within 60 seconds')
      console.log('[PASS] Real PS5 detected with valid public fields')
      console.log('[INFO]', JSON.stringify({ id: '********' + found.id.slice(-4), name: found.name, type: found.type, address: '[masked]', powerState: found.powerState, reachable: found.reachable, registered: found.registered }))
      const stableId = found.id
      console.log('[ACTION] Fully shut down the PS5 using its Power menu. Do not unplug its power cable.')
      console.log('[INFO] Waiting for the console to disappear (up to 120 seconds)')
      const lossDeadline = Date.now() + 120000
      let absentSince = null
      let confirmed = false
      while (Date.now() < lossDeadline) {
        const snapshot = validate(await command('consoles.list'))
        assert.equal(snapshot.discoveryState, 'running', 'Discovery stopped during loss test')
        const row = snapshot.consoles.find(row => row.id === stableId)
        if (!row) {
          if (absentSince === null) {
            absentSince = Date.now()
            console.log('[INFO] Console no longer detected; checking stability')
          }
          if (Date.now() - absentSince >= 3000) {
            confirmed = true
            break
          }
        } else {
          absentSince = null
        }
        await delay(500)
      }
      assert.ok(confirmed, 'Console did not disappear for at least 3 seconds within 120 seconds')
      console.log('[PASS] Unregistered console removed from snapshots for at least 3 seconds')
      assert.equal(await command('ping'), 'pong', 'Ping failed while console absent')
      console.log('[PASS] IPC remains responsive while console absent')
      console.log('[ACTION] Turn the same PS5 back on now and leave it on the home screen.')
      console.log('[INFO] Waiting for rediscovery (up to 120 seconds)')
      const returnDeadline = Date.now() + 120000
      let returned
      while (Date.now() < returnDeadline) {
        const snapshot = validate(await command('consoles.list'))
        assert.equal(snapshot.discoveryState, 'running', 'Discovery stopped during rediscovery')
        const row = snapshot.consoles.find(row => row.id === stableId)
        if (row?.reachable && row.powerState === 'ready') {
          returned = row
          break
        }
        await delay(500)
      }
      assert.ok(returned, 'Same console did not return in ready state within 120 seconds')
      console.log('[PASS] Same PS5 rediscovered in ready state; stable ID and no duplicates')
      console.log('[INFO]', JSON.stringify({ id: '********' + returned.id.slice(-4), name: returned.name, type: returned.type, address: '[masked]', powerState: returned.powerState, reachable: returned.reachable, registered: returned.registered }))
      assert.ok(await command('ping') === 'pong', 'Ping failed while discovery active')
      console.log('[PASS] Ping still works during discovery')
      assert.ok(await command('engine.shutdown') === 'shutting_down', 'Shutdown not acknowledged')
      assert.ok((await messages.next()).done, 'Unexpected extra stdout output')
      const result = await closed
      assert.ok(result.code === 0 && result.signal === null, 'Engine did not exit cleanly')
      assert.ok(diagnostic, 'Missing diagnostic on stderr')
      console.log('[PASS] Clean shutdown with discovery active; stdout JSON only')
      console.log('[PASS] PS5 disappearance and rediscovery scenario passed')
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

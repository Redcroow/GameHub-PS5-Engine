const { spawn } = require('node:child_process')
const { createInterface } = require('node:readline')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const os = require('node:os')
const path = require('node:path')
const { setTimeout: delay } = require('node:timers/promises')

const root = path.resolve(__dirname, '../../..')
const executable = path.join(root, 'build/gui/chiaki.exe')
const env = { ...process.env }
const pathKey = Object.keys(env).find(k => k.toLowerCase() === 'path') || 'Path'
env[pathKey] = [
  process.env.GAMEHUB_TEST_MINGW_BIN || 'C:\\msys64\\mingw64\\bin',
  path.join(root, 'build/third-party/cpp-steam-tools'),
  env[pathKey] || ''
].join(';')

const request = (id, command = 'ping', params = {}) => ({ type: 'request', id, command, params })
const response = (id, result = 'pong') => ({ type: 'response', id, ok: true, result })
const errorResponse = (id, code = 'invalid_request') => ({ type: 'response', id, ok: false, error: { code } })
const line = obj => JSON.stringify(obj) + '\n'

async function scenario(name, run, expectedCode = 0, args = ['--gamehub-ipc']) {
  const dataDir = fs.mkdtempSync(path.join(os.tmpdir(), 'gamehub-ipc-test-'))
  const child = spawn(executable, args, {
    cwd: path.dirname(executable), windowsHide: true, shell: false,
    stdio: ['pipe', 'pipe', 'pipe'], env: { ...env, GAMEHUB_ENGINE_DATA_DIR: dataDir }
  })
  let stderr = ''
  let overflow = false
  let failure = false
  const lines = createInterface({ input: child.stdout, crlfDelay: Infinity })
  const messages = lines[Symbol.asyncIterator]()
  const closed = new Promise(resolve => child.once('close', (code, signal) => resolve({ code, signal })))
  let rejectFailure
  const failed = new Promise((_, reject) => { rejectFailure = reject })
  child.on('error', rejectFailure)
  child.stdin.on('error', rejectFailure)
  child.stdout.on('error', rejectFailure)
  child.stderr.on('error', rejectFailure)
  child.stderr.setEncoding('utf8')
  child.stderr.on('data', chunk => {
    if (overflow) return
    stderr += chunk
    if (stderr.length > 1024 * 1024) {
      overflow = true
      rejectFailure(new Error('Diagnostic output limit exceeded'))
    }
  })
  const timeout = setTimeout(() => rejectFailure(new Error('Test timeout')), 30000)
  const next = async expected => {
    const item = await messages.next()
    assert.equal(item.done, false, 'Unexpected end of protocol')
    // Never print actual protocol data when a check fails.
    let actual
    try { actual = JSON.parse(item.value) } catch { throw new Error('Non-JSON protocol output') }
    try { assert.deepEqual(actual, expected) } catch { throw new Error('Unexpected protocol message') }
  }
  const write = data => new Promise((resolve, reject) => {
    child.stdin.write(data, err => err ? reject(err) : resolve())
  })
  const context = { child, next, write, send: obj => write(line(obj)) }
  try {
    await Promise.race([failed, (async () => {
      if (args[0] === '--gamehub-ipc') await next({ type: 'ready', version: 1 })
      await run(context)
      if (args[0] === '--gamehub-ipc') {
        assert.equal((await messages.next()).done, true, 'Unexpected extra stdout line')
      } else {
        // Legacy mode may emit ordinary diagnostic text; drain without logging.
        for await (const ignored of messages) { /* discard */ }
      }
      assert.deepEqual(await closed, { code: expectedCode, signal: null })
      if (args[0] === '--gamehub-ipc') {
        assert.ok(stderr.includes('GameHub IPC bootstrap diagnostic'), 'Missing stderr diagnostic')
      }
    })()])
    console.log('[PASS]', name)
  } catch (error) {
    failure = true
    console.error('[FAIL]', name, '-', error.code || error.message)
    console.log('[DIAG] Exit:', child.exitCode, 'stderr chars:', stderr.length)
    console.log('[DIAG] Temporary directory:', dataDir)
    child.kill()
    await closed
    throw new Error('Scenario failed')
  } finally {
    clearTimeout(timeout)
    lines.close()
    if (!failure) fs.rmSync(dataDir, { recursive: true, force: true })
  }
}

async function main() {
  assert.ok(fs.existsSync(executable), 'Engine executable not found')
  await scenario('Ready, idle, repeated ping and shutdown without closing stdin', async ({ child, next, send }) => {
    await delay(400)
    assert.equal(child.exitCode, null)
    await send(request(1)); await next(response(1))
    await send(request(2)); await next(response(2))
    await send(request(3, 'engine.shutdown')); await next(response(3, 'shutting_down'))
  })
  await scenario('Unknown commands, malformed JSON and invalid request fields', async ({ next, write, send }) => {
    await send(request(1, 'unknown')); await next(errorResponse(1, 'unknown_command'))
    await write('not-json\n'); await next(errorResponse(null))
    await write('[]\n'); await next(errorResponse(null))
    await send(request(0)); await next(errorResponse(null))
    await send(request(1.5)); await next(errorResponse(null))
    await send(request('2')); await next(errorResponse(null))
    await send(request(3, 'ping', { unexpected: true })); await next(errorResponse(3))
    await send({ ...request(4), extra: true }); await next(errorResponse(4))
    await send(request(5)); await next(response(5))
    await send(request(6, 'engine.shutdown')); await next(response(6, 'shutting_down'))
  })
  await scenario('Fragmented request and multiple requests in one write', async ({ next, write, send }) => {
    const frame = line(request(1))
    await write(frame.slice(0, 12)); await delay(60); await write(frame.slice(12))
    await next(response(1))
    await write(line(request(2)) + line(request(3)))
    await next(response(2)); await next(response(3))
    await send(request(4, 'engine.shutdown')); await next(response(4, 'shutting_down'))
  })
  await scenario('4096-byte message accepted (excluding LF)', async ({ next, write, send }) => {
    const frame = JSON.stringify(request(1))
    await write(frame.padEnd(4096, ' ') + '\n'); await next(response(1))
    await send(request(2, 'engine.shutdown')); await next(response(2, 'shutting_down'))
  })
  await scenario('4097-byte message rejected, exit code 3', async ({ write }) => {
    await write(JSON.stringify(request(1)).padEnd(4097, ' ') + '\n')
  }, 3)
  await scenario('Clean EOF, exit code 0', async ({ child }) => { child.stdin.end() })
  await scenario('Truncated message at EOF, exit code 3', async ({ child, write }) => {
    await write('{"type":"request"'); child.stdin.end()
  }, 3)
  await scenario('Legacy list command with empty temporary data', async ({ child }) => { child.stdin.end() }, 0, ['list'])
  console.log('\n[PASS] 8/8 engine IPC scenarios passed')
}
main().catch(error => {
  if (error.message !== 'Scenario failed') console.error('[FAIL]', error.message)
  process.exitCode = 1
})

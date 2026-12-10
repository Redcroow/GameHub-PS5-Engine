const assert = require('node:assert/strict')
const fs = require('node:fs')
const os = require('node:os')
const path = require('node:path')
const { spawn } = require('node:child_process')
const { createInterface } = require('node:readline')

const root = path.resolve(__dirname, '../../..')
const executable = path.join(root, 'build/gui/chiaki.exe')

const callback =
  'https://remoteplay.dl.playstation.net/remoteplay/redirect'

async function main() {
  const dataDir = fs.mkdtempSync(
    path.join(os.tmpdir(), 'gamehub-psn-ipc-')
  )

  const env = {
    ...process.env,
    GAMEHUB_ENGINE_DATA_DIR: dataDir
  }

  const pathKey =
    Object.keys(env).find(key => key.toLowerCase() === 'path') ||
    'Path'

  env[pathKey] = [
    process.env.GAMEHUB_TEST_MINGW_BIN ||
      'C:\\msys64\\mingw64\\bin',
    path.join(root, 'build/third-party/cpp-steam-tools'),
    env[pathKey] || ''
  ].join(';')

  const child = spawn(executable, ['--gamehub-ipc'], {
    cwd: path.dirname(executable),
    windowsHide: true,
    shell: false,
    stdio: ['pipe', 'pipe', 'pipe'],
    env
  })

  const closed = new Promise(resolve => {
    child.once('close', (code, signal) => resolve({ code, signal }))
  })

  const lines = createInterface({
    input: child.stdout,
    crlfDelay: Infinity
  })

  const messages = lines[Symbol.asyncIterator]()

  let rejectFailure
  let currentCheck = 'Engine startup'
  let completed = 0

  const failure = new Promise((_, reject) => {
    rejectFailure = reject
  })

  for (const stream of [
    child, child.stdin, child.stdout, child.stderr
  ]) {
    stream.on('error', rejectFailure)
  }

  // Never log native payloads or authentication URLs.
  child.stderr.resume()

  const timer = setTimeout(() => {
    rejectFailure(new Error('Overall test timeout'))
  }, 60000)

  let id = 0

  const operationEvents = []

  function validateOperations(data) {
    assert.deepEqual(
      Object.keys(data).sort(),
      ['psn', 'registration']
    )

    assert.deepEqual(
      Object.keys(data.psn).sort(),
      ['accessTokenExpired', 'credentialsStored', 'error', 'phase']
    )

    assert.deepEqual(
      Object.keys(data.registration).sort(),
      ['consoleId', 'error', 'phase']
    )

    assert.equal(typeof data.psn.credentialsStored, 'boolean')
    assert.equal(typeof data.psn.accessTokenExpired, 'boolean')
    assert.equal(typeof data.psn.phase, 'string')
    assert.equal(typeof data.psn.error, 'string')

    assert.equal(typeof data.registration.phase, 'string')
    assert.equal(typeof data.registration.error, 'string')

    assert.ok(
      data.registration.consoleId === null ||
      /^[0-9a-f]{12}$/.test(data.registration.consoleId)
    )
  }

  async function next() {
    const item = await messages.next()

    assert.equal(item.done, false)
    assert.ok(Buffer.byteLength(item.value) <= 65536)

    return JSON.parse(item.value)
  }

  async function request(command, params = {}) {
    const requestId = ++id

    const frame = JSON.stringify({
      type: 'request',
      id: requestId,
      command,
      params
    })

    assert.ok(Buffer.byteLength(frame) <= 4096)

    await new Promise((resolve, reject) => {
      child.stdin.write(frame + '\n', error => {
        if (error) reject(error)
        else resolve()
      })
    })

    let reply

    for (let count = 0; count < 128; count++) {
      const message = await next()

      if (message.type !== 'event') {
        reply = message
        break
      }

      assert.deepEqual(
        Object.keys(message).sort(),
        ['data', 'event', 'type']
      )

      assert.equal(message.event, 'operations.changed')

      validateOperations(message.data)

      operationEvents.push(message.data)

      assert.ok(operationEvents.length <= 64)
    }

    assert.ok(reply)
    assert.equal(reply.type, 'response')
    assert.equal(reply.id, requestId)

    return reply
  }

  async function success(command, params = {}) {
    const reply = await request(command, params)

    assert.equal(reply.ok, true)

    return reply.result
  }

  async function rejected(command, params, code) {
    const reply = await request(command, params)

    assert.equal(reply.ok, false)
    assert.deepEqual(reply.error, { code })
  }

  async function waitForOperation(predicate, start) {
    const deadline = Date.now() + 5000

    while (Date.now() < deadline) {
      const event = operationEvents.slice(start).find(predicate)

      if (event) return event

      assert.equal(await success('ping'), 'pong')

      await new Promise(resolve => setTimeout(resolve, 50))
    }

    throw new Error('Expected operation event not received')
  }

  async function flushMessages() {
    for (let i = 0; i < 5; i++) {
      assert.equal(await success('ping'), 'pong')

      await new Promise(resolve => setTimeout(resolve, 50))
    }
  }

  function passed(name) {
    completed++
    console.log('[PASS]', name)
  }

  async function check(name, run) {
    currentCheck = name
    await run()
    passed(name)
  }

  async function begin() {
    const result = await success('psn.login.begin')

    assert.deepEqual(Object.keys(result), ['loginUrl'])

    const url = new URL(result.loginUrl)

    assert.equal(
      url.origin,
      'https://auth.api.sonyentertainmentnetwork.com'
    )

    assert.equal(url.pathname, '/2.0/oauth/authorize')
    assert.equal(url.searchParams.get('redirect_uri'), callback)

    const state = url.searchParams.get('state')

    assert.ok(state)
    assert.ok(url.searchParams.get('duid'))
    assert.equal(url.searchParams.getAll('state').length, 1)

    return state
  }

  try {
    await Promise.race([
      failure,
      (async () => {
        await check('Engine ready', async () => {
          assert.deepEqual(await next(), {
            type: 'ready',
            version: 1
          })
        })

        await check('Initial public PSN status', async () => {
          assert.deepEqual(await success('psn.status'), {
            phase: 'idle',
            error: '',
            credentialsStored: false,
            accessTokenExpired: false
          })
        })

        let state

        await check('Login URL generated', async () => {
          state = await begin()
          const status = await success('psn.status')
          assert.equal(status.phase, 'awaiting_redirect')
        })

        await check('Concurrent login refused', async () => {
          await rejected(
            'psn.login.begin', {}, 'login_start_failed'
          )
        })

        await check('Invalid parameter schemas refused', async () => {
          await rejected(
            'psn.status', { extra: true }, 'invalid_request'
          )

          for (const params of [
            {},
            { redirect: 123 },
            { redirect: '' },
            { redirect: 'x', extra: true },
            { redirect: 'x'.repeat(3073) }
          ]) {
            await rejected(
              'psn.login.submit', params, 'invalid_request'
            )
          }
        })

        await check('Wrong OAuth state refused', async () => {
          await rejected(
            'psn.login.submit',
            { redirect: callback + '?code=TEST_ONLY&state=WRONG' },
            'redirect_rejected'
          )

          assert.equal(
            (await success('psn.status')).phase,
            'awaiting_redirect'
          )
        })

        await check('Unauthorized redirect refused', async () => {
          await rejected(
            'psn.login.submit',
            {
              redirect:
                'https://example.invalid/remoteplay/redirect' +
                '?code=TEST_ONLY&state=' + state
            },
            'redirect_rejected'
          )
        })

        await check('Transport remains responsive', async () => {
          assert.equal(await success('ping'), 'pong')
          assert.ok(await success('consoles.list'))
        })

        await check('Cancellation releases login', async () => {
          assert.equal(
            await success('psn.login.cancel'),
            'cancelled'
          )

          assert.equal(
            (await success('psn.status')).phase,
            'cancelled'
          )

          await rejected(
            'psn.login.cancel', {}, 'no_active_login'
          )
        })

        await check('Fresh login rejects previous state', async () => {
          const previous = state

          state = await begin()

          assert.notEqual(state, previous)

          await rejected(
            'psn.login.submit',
            {
              redirect:
                callback + '?code=TEST_ONLY&state=' + previous
            },
            'redirect_rejected'
          )
        })

        await check('Authorization denial handled', async () => {
          assert.equal(
            await success('psn.login.submit', {
              redirect:
                callback +
                '?error=access_denied&state=' + state
            }),
            'accepted'
          )

          assert.deepEqual(await success('psn.status'), {
            phase: 'failed',
            error: 'authorization_denied',
            credentialsStored: false,
            accessTokenExpired: false
          })
        })

        await check('Initial registration status', async () => {
          assert.deepEqual(await success('registration.status'), {
            phase: 'idle',
            error: '',
            consoleId: null
          })
        })

        await check('Registration schemas validated', async () => {
          const valid = {
            consoleId: '020000000001',
            pin: '01234567'
          }

          for (const params of [
            {},
            { consoleId: valid.consoleId },
            { pin: valid.pin },
            { ...valid, address: '192.0.2.10' },
            { ...valid, consoleId: 'invalid' },
            { ...valid, consoleId: '000000000000' },
            { ...valid, consoleId: 'ABCDEF012345' },
            { ...valid, pin: 12345678 },
            { ...valid, pin: '1234567' },
            { ...valid, pin: '123456789' },
            { ...valid, pin: '1234567A' },
            { ...valid, pin: '12345678\\n' }
          ]) {
            await rejected(
              'registration.begin',
              params,
              'invalid_request'
            )
          }

          await rejected(
            'registration.status',
            { extra: true },
            'invalid_request'
          )

          await rejected(
            'registration.cancel',
            { extra: true },
            'invalid_request'
          )
        })

        await check('Undiscovered console cannot be registered', async () => {
          await rejected(
            'registration.begin',
            {
              consoleId: '020000000001',
              pin: '01234567'
            },
            'console_not_found'
          )
        })

        await check('Inactive registration cancellation refused', async () => {
          await rejected(
            'registration.cancel',
            {},
            'no_active_registration'
          )
        })

        await check('Rejected registration leaves state unchanged', async () => {
          assert.deepEqual(await success('registration.status'), {
            phase: 'idle',
            error: '',
            consoleId: null
          })

          assert.equal(await success('ping'), 'pong')
        })

        await check('Operation subscription schemas validated', async () => {
          await rejected(
            'operations.subscribe',
            { extra: true },
            'invalid_request'
          )

          await rejected(
            'operations.unsubscribe',
            { extra: true },
            'invalid_request'
          )
        })

        await check('Operation subscription returns public baseline', async () => {
          const baseline = await success('operations.subscribe')

          validateOperations(baseline)

          assert.deepEqual(
            baseline.psn,
            await success('psn.status')
          )

          assert.deepEqual(
            baseline.registration,
            await success('registration.status')
          )

          assert.equal(baseline.psn.phase, 'failed')
          assert.equal(baseline.registration.phase, 'idle')

          await flushMessages()

          assert.equal(operationEvents.length, 0)
        })

        await check('Login changes are published without status requests', async () => {
          const start = operationEvents.length

          await begin()

          const event = await waitForOperation(
            value => value.psn.phase === 'awaiting_redirect',
            start
          )

          assert.equal(event.psn.error, '')
          assert.equal(event.psn.credentialsStored, false)
          assert.equal(event.registration.phase, 'idle')
        })

        await check('Cancellation publishes one new state without duplicates', async () => {
          const start = operationEvents.length

          assert.equal(
            await success('psn.login.cancel'),
            'cancelled'
          )

          await waitForOperation(
            value => value.psn.phase === 'cancelled',
            start
          )

          await flushMessages()

          const events = operationEvents.slice(start)

          assert.equal(events.length, 1)
          assert.equal(events[0].psn.phase, 'cancelled')
        })

        await check('Unsubscription stops events and resubscription restores current state', async () => {
          assert.equal(
            await success('operations.unsubscribe'),
            'unsubscribed'
          )

          const count = operationEvents.length

          await begin()

          await flushMessages()

          assert.equal(operationEvents.length, count)

          const baseline = await success('operations.subscribe')

          validateOperations(baseline)
          assert.equal(baseline.psn.phase, 'awaiting_redirect')

          const start = operationEvents.length

          assert.equal(
            await success('psn.login.cancel'),
            'cancelled'
          )

          await waitForOperation(
            value => value.psn.phase === 'cancelled',
            start
          )
        })

        await check('Discovery and operation subscriptions are independent', async () => {
          const discovery = await success('consoles.subscribe')

          assert.equal(discovery.discoveryState, 'not_started')
          assert.deepEqual(discovery.consoles, [])

          const start = operationEvents.length

          await begin()

          await waitForOperation(
            value => value.psn.phase === 'awaiting_redirect',
            start
          )

          assert.equal(
            await success('consoles.unsubscribe'),
            'unsubscribed'
          )

          const cancelStart = operationEvents.length

          assert.equal(
            await success('psn.login.cancel'),
            'cancelled'
          )

          await waitForOperation(
            value => value.psn.phase === 'cancelled',
            cancelStart
          )

          assert.equal(
            await success('operations.unsubscribe'),
            'unsubscribed'
          )

          await flushMessages()
        })

        await check('Shutdown during active browser login', async () => {
          await begin()

          assert.equal(
            await success('engine.shutdown'),
            'shutting_down'
          )

          assert.equal((await messages.next()).done, true)

          assert.deepEqual(await closed, {
            code: 0,
            signal: null
          })
        })
      })()
    ])

    assert.equal(completed, 23)

    console.log('[SUCCESS] 23/23 native PSN, registration and notification IPC checks passed')
  } catch {
    // Do not display assertion values or raw protocol messages.
    console.error('[FAIL]', currentCheck)

    if (child.exitCode === null && child.signalCode === null) {
      child.kill()
    }

    await closed

    process.exitCode = 1
  } finally {
    clearTimeout(timer)
    lines.close()

    fs.rmSync(dataDir, {
      recursive: true,
      force: true,
      maxRetries: 5,
      retryDelay: 200
    })
  }
}

main().catch(() => {
  console.error('[FAIL] PSN IPC test infrastructure')
  process.exitCode = 1
})

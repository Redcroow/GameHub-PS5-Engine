# GameHub PS5 engine — manual IPC integration tests

Windows development tests, using Node.js built-in modules only. These scripts are
not packaged with the engine and are not registered as automatic CTest tests.
No real PSN credentials or pairing keys are needed. Do not use the generated
fake associations for Remote Play.

## Prerequisites

- Build the engine with the repository's existing MSYS2 MINGW64 configuration
  (`build/` at the repository root, `CHIAKI_ENABLE_TESTS=ON`).
- Node.js (validated with v26.13.0) in a Windows terminal such as VS Code Git Bash.
- The matching development DLLs. The scripts prepend `C:\msys64\mingw64\bin`
  and `build/third-party/cpp-steam-tools` to the child process PATH only.
  Set `GAMEHUB_TEST_MINGW_BIN` to your absolute Windows DLL directory if needed.
- Close any manually launched engine using the test directories. Live tests
  need a powered-on PS5 on the same local network; choose its name explicitly
  where supported. Follow the `[ACTION]` prompts and run tests sequentially.

From the repository root, build in MSYS2 MINGW64:

```sh
cmake --build build --config Release --target chiaki gamehub-ipc-registration-fixture --parallel 4
```

Then use Node.js in VS Code Git Bash, from the repository root:

```sh
node gui/tests/ipc/test-engine-ipc.cjs
node gui/tests/ipc/test-engine-parent-crash.cjs
```

## Live discovery scenarios

Replace `PS5_NAME` with the console's actual network name. Each command is a
separate scenario; wait for its result before launching the next one.

```sh
node gui/tests/ipc/test-engine-discovery.cjs
node gui/tests/ipc/test-engine-discovery-standby.cjs "PS5_NAME"
node gui/tests/ipc/test-engine-discovery-reconnect.cjs "PS5_NAME"
node gui/tests/ipc/test-engine-discovery-registered.cjs "PS5_NAME"
node gui/tests/ipc/test-engine-discovery-events.cjs "PS5_NAME"
node gui/tests/ipc/test-engine-discovery-parent-crash.cjs "PS5_NAME"
node gui/tests/ipc/test-engine-discovery-registered-events.cjs "PS5_NAME"
```

Start each live test with the console fully on (wake it manually if a previous
scenario leaves it in rest mode). The first discovery script selects a ready PS5
without a name filter. The other scenarios test state changes, disappearance,
rediscovery, secure fake association persistence, event subscription and
unsubscription, and parent termination with active discovery and backpressure.

Tests create isolated temporary data directories and override the child engine's
`GAMEHUB_ENGINE_DATA_DIR`. Successful runs normally remove their test data;
failed runs or cleanup errors may leave temporary directories for diagnosis.
Do not point test tools at production data. Never share real credentials or raw
logs containing identifiers. The crash tests terminate their own helper parent
and check that the corresponding engine PID disappears. Both crash scripts
retry transient directory cleanup failures. If functional checks pass but
cleanup still fails, they report the retained path and exit with code 2;
functional failures exit with code 1. A fully successful run exits with code 0.

These are Windows development checks, not a Linux transport or installer test.
The parent-crash checks use observed backpressure, not a measurement of exact
pipe occupancy. The fixture verifies local persistence, not Sony authentication.

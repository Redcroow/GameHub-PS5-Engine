// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#include <gamehubipc.h>
#include <discoverymanager.h>
#include <settings.h>
#include <psnauthservice.h>
#include <psnremotediscovery.h>
#include <ps5registrationservice.h>
#include <qmlmainwindow.h>
#include <qmlbackend.h>
#include "gamehub_telemetry_json.h"
#include <QUuid>
#include <controllermanager.h>
#ifdef CHIAKI_GUI_ENABLE_SDL_GAMECONTROLLER
#include <SDL.h>
#endif
#include <cstdio>

#include <QCoreApplication>
#include <QGuiApplication>
#include <QDebug>
#include <QScreen>
#include <QtGui/qscreen_platform.h>
#include <QHostAddress>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMap>
#include <QRegularExpression>
#include <QJsonObject>
#include <QThread>
#include <QTimer>
#include <atomic>
#include <condition_variable>
#include <optional>
#include <memory>
#include <mutex>
#include <utility>
#include <future>
#include <chrono>
#include <exception>
#include <stdexcept>

#ifdef _WIN32
#include <windows.h>
#include <io.h>
#endif

namespace GameHub
{
IpcBootstrap::~IpcBootstrap()
{
#ifdef _WIN32
    if(output)
        CloseHandle(output);
#endif
}

bool IpcBootstrap::Prepare() noexcept
{
#ifdef _WIN32
    if(output)
        return false;

    const HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    const HANDLE original_output = GetStdHandle(STD_OUTPUT_HANDLE);
    const HANDLE logs = GetStdHandle(STD_ERROR_HANDLE);
    if(GetFileType(input) != FILE_TYPE_PIPE ||
       GetFileType(original_output) != FILE_TYPE_PIPE ||
       GetFileType(logs) != FILE_TYPE_PIPE || original_output == logs)
        return false;

    // Keep a private, non-inheritable copy of the original protocol pipe.
    HANDLE protocol = nullptr;
    if(!DuplicateHandle(GetCurrentProcess(), original_output,
                        GetCurrentProcess(), &protocol, 0, FALSE,
                        DUPLICATE_SAME_ACCESS))
        return false;
    output = protocol;

    if(!SetHandleInformation(input, HANDLE_FLAG_INHERIT, 0) ||
       !SetHandleInformation(original_output, HANDLE_FLAG_INHERIT, 0))
        return false;

    // Redirect both the C runtime stdout and the Win32 standard output.
    // Existing log filtering remains installed by main.cpp as before.
    const int out_fd = _fileno(stdout);
    const int err_fd = _fileno(stderr);
    if(out_fd < 0 || err_fd < 0 || out_fd == err_fd ||
       _dup2(err_fd, out_fd) != 0)
        return false;

    const auto redirected = reinterpret_cast<HANDLE>(_get_osfhandle(out_fd));
    if(GetFileType(redirected) != FILE_TYPE_PIPE ||
       !SetStdHandle(STD_OUTPUT_HANDLE, redirected))
        return false;

    return true;
#else
    return false; // Linux transport has not been implemented yet.
#endif
}

#ifdef _WIN32
namespace
{
constexpr qsizetype MaxMessageBytes = 4096;
constexpr qsizetype MaxResponseBytes = 64 * 1024; // excludes LF

// One pending request and four latest snapshots. No pipe I/O under this lock.
class TransportMailbox final
{
public:
    enum class Work { Stop, End, Request, Snapshot, Operations, Session, Input };

    void Publish(QJsonObject value)
    {
        std::lock_guard<std::mutex> lock(mutex);
        if(snapshot != value)
        {
            snapshot = std::move(value);
            changed.notify_all();
        }
    }

    QJsonObject Get() const
    {
        std::lock_guard<std::mutex> lock(mutex);
        return snapshot;
    }

    void PublishOperations(QJsonObject value)
    {
        std::lock_guard<std::mutex> lock(mutex);

        if(operations_snapshot != value)
        {
            operations_snapshot = std::move(value);
            changed.notify_all();
        }
    }

    QJsonObject GetOperations() const
    {
        std::lock_guard<std::mutex> lock(mutex);
        return operations_snapshot;
    }

    void PublishSession(QJsonObject value)
    {
        std::lock_guard<std::mutex> lock(mutex);
        if(session_snapshot != value)
        {
            session_snapshot = std::move(value);
            changed.notify_all();
        }
    }

    QJsonObject GetSession() const
    {
        std::lock_guard<std::mutex> lock(mutex);
        return session_snapshot;
    }

    void PublishInput(QJsonObject value)
    {
        std::lock_guard<std::mutex> lock(mutex);
        if(input_snapshot != value) {
            input_snapshot = std::move(value);
            changed.notify_all();
        }
    }

    bool Push(QByteArray line)
    {
        std::unique_lock<std::mutex> lock(mutex);
        changed.wait(lock, [this] { return stopped || !request.has_value(); });
        if(stopped)
            return false;
        request = std::move(line);
        changed.notify_all();
        return true;
    }

    void FinishInput(int code)
    {
        std::lock_guard<std::mutex> lock(mutex);
        input_done = true;
        input_code = code;
        changed.notify_all();
    }

    void Stop()
    {
        std::lock_guard<std::mutex> lock(mutex);
        stopped = true;
        changed.notify_all();
    }

    Work Next(
        bool subscribed, const QJsonObject &last,
        bool operations_subscribed, const QJsonObject &last_operations,
        bool session_subscribed, const QJsonObject &last_session,
        bool input_subscribed, const QJsonObject &last_input,
        bool prefer_request, int next_channel,
        QByteArray &line, QJsonObject &value, int &code)
    {
        std::unique_lock<std::mutex> lock(mutex);
        changed.wait(lock, [&] {
            return stopped || input_done || request.has_value() ||
                   (subscribed && snapshot != last) ||
                   (operations_subscribed &&
                    operations_snapshot != last_operations) ||
                   (session_subscribed && session_snapshot != last_session) ||
                   (input_subscribed && input_snapshot != last_input);
        });
        if(stopped)
            return Work::Stop;
        if(input_done && !request)
        {
            code = input_code;
            return Work::End;
        }
        const bool discovery_pending =
            subscribed && snapshot != last;

        const bool operations_pending =
            operations_subscribed &&
            operations_snapshot != last_operations;

        const bool session_pending = session_subscribed && session_snapshot != last_session;
        const bool input_pending = input_subscribed && input_snapshot != last_input;
        // Alternate requests and notifications; rotate fairly across all channels.
        if((discovery_pending || operations_pending || session_pending || input_pending) &&
           (!request || !prefer_request))
        {
            for(int offset = 0; offset < 4; ++offset)
            {
                switch((next_channel + offset) % 4)
                {
                    case 0:
                        if(discovery_pending) { value = snapshot; return Work::Snapshot; }
                        break;
                    case 1:
                        if(operations_pending) { value = operations_snapshot; return Work::Operations; }
                        break;
                    case 2:
                        if(session_pending) { value = session_snapshot; return Work::Session; }
                        break;
                    case 3:
                        if(input_pending) { value = input_snapshot; return Work::Input; }
                        break;
                }
            }
        }
        line = std::move(*request);
        request.reset();
        changed.notify_all();
        return Work::Request;
    }

private:
    mutable std::mutex mutex;
    std::condition_variable changed;
    QJsonObject snapshot;
    QJsonObject operations_snapshot;
    QJsonObject session_snapshot;
    QJsonObject input_snapshot;
    std::optional<QByteArray> request;
    bool stopped = false;
    bool input_done = false;
    int input_code = 0;
};

// Discovery and Settings live on the Qt application thread. The IPC worker
// can only request activation and copy an immutable, public-data snapshot.
class DiscoverySnapshot final
{
public:
    DiscoverySnapshot(Settings &settings, TransportMailbox &mailbox)
        : settings(settings), mailbox(mailbox)
    {
        discovery.SetSettings(&settings);
        QObject::connect(&discovery, &DiscoveryManager::HostsUpdated,
                         &discovery, [this] { Refresh(); });
        QObject::connect(&settings, &Settings::RegisteredHostsUpdated,
                         &discovery, [this] { Refresh(); });
        Refresh();
    }

    bool RequestStart()
    {
        // At most one activation callback, including when requests are flooded.
        if(start_requested.exchange(true))
            return true;
        if(QMetaObject::invokeMethod(&discovery, [this] {
            discovery.SetActive(true);
            state = discovery.GetActive() ? QStringLiteral("running")
                                          : QStringLiteral("unavailable");
            Refresh();
            if(!discovery.GetActive())
                start_requested.store(false);
        }, Qt::QueuedConnection))
            return true;
        start_requested.store(false);
        return false;
    }

    QJsonObject Get() const
    {
        return mailbox.Get();
    }

    // Qt owner thread only. Resolve the target from current discovery and
    // the secure registration store, never from an address or key in IPC.
    QString Wakeup(const QString &id)
    {
        if(state != QStringLiteral("running") || !discovery.GetActive())
            return QStringLiteral("discovery_unavailable");
        if(Settings::HasActivePsnOperation())
            return QStringLiteral("operation_busy");

        const auto snapshot = Get();
        QJsonObject target;
        for(const auto &value : snapshot.value("consoles").toArray())
        {
            const auto row = value.toObject();
            if(row.value("id").toString() == id)
            {
                target = row;
                break;
            }
        }
        if(target.isEmpty() || target.value("type") != "ps5")
            return QStringLiteral("console_not_found");
        if(!target.value("registered").toBool())
            return QStringLiteral("console_not_registered");
        if(!target.value("reachable").toBool() ||
           target.value("powerState") != "standby" ||
           !target.value("address").isString())
            return QStringLiteral("console_not_in_standby");

        const QHostAddress address(target.value("address").toString());
        if(address.isNull() || address.isLoopback() || address.isMulticast() ||
           address == QHostAddress(QHostAddress::AnyIPv4) ||
           address == QHostAddress(QHostAddress::AnyIPv6) ||
           address == QHostAddress(QHostAddress::Broadcast))
            return QStringLiteral("invalid_address");

        const auto bytes = QByteArray::fromHex(id.toLatin1());
        const HostMAC mac(reinterpret_cast<const uint8_t *>(bytes.constData()));
        if(!settings.GetRegisteredHostRegistered(mac))
            return QStringLiteral("console_not_registered");
        const auto registered = settings.GetRegisteredHost(mac);
        if(!chiaki_target_is_ps5(registered.GetTarget()) ||
           registered.GetServerMAC() != mac)
            return QStringLiteral("console_not_registered");

        const auto key = registered.GetRPRegistKey();
        const auto nul = key.indexOf('\0');
        const auto hex = key.left(nul < 0 ? key.size() : nul);
        static const QRegularExpression pattern(QStringLiteral("\\A[0-9a-fA-F]{1,8}\\z"));
        if(!pattern.match(QString::fromLatin1(hex)).hasMatch())
            return QStringLiteral("invalid_registration_key");

        // Bound repeated sends without changing discovery's normal timeout.
        if(last_wakeup.isValid() && last_wakeup.elapsed() < 2000)
            return QStringLiteral("wakeup_busy");
        last_wakeup.start();
        try
        {
            discovery.SendWakeup(address.toString(), key, true, true);
        }
        catch(...)
        {
            return QStringLiteral("wakeup_send_failed");
        }
        return {}; // UDP send succeeded, not a confirmation of power state.
    }

private:
    static bool ValidId(const QString &id)
    {
        static const QRegularExpression pattern(QStringLiteral("\\A[0-9a-f]{12}\\z"));
        return pattern.match(id).hasMatch() && id != QStringLiteral("000000000000");
    }

    static QString PublicName(const QString &name)
    {
        const QString bounded = name.left(128).trimmed();
        return bounded.isEmpty() ? QStringLiteral("PS5") : bounded;
    }

    void Refresh()
    {
        QMap<QString, QJsonObject> consoles;
        // Explicit projection: never use RegisteredHost::ToJson(), which
        // contains pairing keys and the console PIN.
        for(const auto &host : settings.GetRegisteredHosts())
        {
            if(!chiaki_target_is_ps5(host.GetTarget()))
                continue;
            const QString id = host.GetServerMAC().ToString();
            if(!ValidId(id))
                continue;
            consoles.insert(id, QJsonObject{
                {"id", id}, {"name", PublicName(host.GetServerNickname())},
                {"type", "ps5"}, {"address", QJsonValue(QJsonValue::Null)},
                {"powerState", "unknown"}, {"reachable", false}, {"registered", true}
            });
        }
        for(const auto &host : discovery.GetHosts())
        {
            if(!host.ps5)
                continue;
            const QString id = host.host_id.toLower();
            if(!ValidId(id) || host.host_addr.size() > 128)
                continue;
            const QHostAddress address(host.host_addr);
            if(address.isNull())
                continue;
            const bool registered = settings.GetRegisteredHostRegistered(host.GetHostMAC())
                && consoles.contains(id);
            QString power = QStringLiteral("unknown");
            if(host.state == CHIAKI_DISCOVERY_HOST_STATE_READY)
                power = QStringLiteral("ready");
            else if(host.state == CHIAKI_DISCOVERY_HOST_STATE_STANDBY)
                power = QStringLiteral("standby");
            const QString name = host.host_name.trimmed().isEmpty() && registered
                ? consoles.value(id).value("name").toString() : PublicName(host.host_name);
            consoles.insert(id, QJsonObject{
                {"id", id}, {"name", name}, {"type", "ps5"},
                {"address", address.toString()}, {"powerState", power},
                {"reachable", true}, {"registered", registered}
            });
        }
        QJsonArray rows;
        for(const auto &row : std::as_const(consoles))
            rows.append(row);
        mailbox.Publish({{"discoveryState", state}, {"consoles", rows}});
    }

    Settings &settings;
    TransportMailbox &mailbox;
    // Destroy the manager before the captured state (reverse order).
    QString state = QStringLiteral("not_started");
    std::atomic<bool> start_requested{false};
    QElapsedTimer last_wakeup;
    DiscoveryManager discovery;
};

// All session/window actions run on the Qt owner thread. Only the small
// public snapshot is read from the transport thread, including during GPU init.
// The optional source window is a decimal process ID and a hexadecimal HWND.
// Compare native monitor handles, not coordinates from different DPI spaces.
bool ParseSourceWindow(const QString &source, DWORD &owner, quintptr &handle)
{
    static const QRegularExpression pattern(
        QStringLiteral("\\A([1-9][0-9]{0,9}):([1-9a-f][0-9a-f]{0,15})\\z"));
    const auto match = pattern.match(source);
    if(!match.hasMatch())
        return false;
    bool owner_ok = false, handle_ok = false;
    owner = match.captured(1).toUInt(&owner_ok, 10);
    const auto raw = match.captured(2).toULongLong(&handle_ok, 16);
    handle = static_cast<quintptr>(raw);
    return owner_ok && handle_ok && owner != 0 && handle != 0 &&
        static_cast<qulonglong>(handle) == raw;
}

QScreen *ResolveSourceScreen(const QString &source)
{
    if(!source.isEmpty()) {
        DWORD owner = 0, actual_owner = 0;
        quintptr handle = 0;
        if(ParseSourceWindow(source, owner, handle)) {
            const auto hwnd = reinterpret_cast<HWND>(handle);
            if(IsWindow(hwnd) && GetWindowThreadProcessId(hwnd, &actual_owner) &&
               actual_owner == owner && GetAncestor(hwnd, GA_ROOT) == hwnd) {
                const auto monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
                if(monitor) {
                    for(auto *screen : QGuiApplication::screens()) {
                        auto *native_screen = screen->nativeInterface<QNativeInterface::QWindowsScreen>();
                        if(native_screen && native_screen->handle() == monitor)
                            return screen;
                    }
                }
            }
        }
        qWarning("GameHub PS5: source window unavailable; using primary screen");
    }
    return QGuiApplication::primaryScreen();
}

class ManagedLocalSession final : public QObject
{
public:
    ManagedLocalSession(Settings &settings, DiscoverySnapshot &discovery, PsnRemoteDiscovery &remote, TransportMailbox &mailbox)
        : settings(settings), discovery(discovery), remote(remote), mailbox(mailbox)
    {
        QObject::connect(&timer, &QTimer::timeout, this, [this] { Refresh(); });
        timer.setInterval(250);
        input_timer.setInterval(16);
        input_timer.setTimerType(Qt::PreciseTimer);
        QObject::connect(&input_timer, &QTimer::timeout, this, [this] { RefreshInput(); });
        Publish();
    }

    ~ManagedLocalSession() override
    {
        closing = true;
        timer.stop();
        StopInput();
        window.reset(); // Managed window destructor stops and joins the session.
        ReleaseLock();
    }

    QJsonObject Get() const
    {
        return mailbox.GetSession();
    }

    // GUI-thread only, on demand. No sampling timer or change to session.status.
    QJsonObject GetTelemetry()
    {
        if(closing || phase != "connected" || !video_ready || !window)
            return GameHub::telemetryEnvelope();
        auto *backend = window->getBackend();
        auto *session = backend ? backend->qmlSession() : nullptr;
        if(!session || !session->GetConnected() || backend->managedSessionRetiring() || backend->managedRemoteCleaning())
            return GameHub::telemetryEnvelope();
        if(telemetry_owner.data() != session || telemetry_id.isEmpty()) {
            telemetry_owner = session;
            telemetry_id = QUuid::createUuid().toString(QUuid::WithoutBraces);
            telemetry_clock.invalidate();
            telemetry_cache = QJsonObject{};
        }
        if(telemetry_clock.isValid() && telemetry_clock.elapsed() < 1000)
            return telemetry_cache;
        const auto native = session->GetNativeTelemetry();
        const auto graphics = backend->currentDecoderTelemetry();
        const auto presentation = window->presentationSnapshot(session);
        QJsonObject sample{
            {"sessionId", telemetry_id},
            {"mode", remote_session ? "wan" : "lan"},
            {"captured_us", GameHub::telemetryUnsigned(native.captured_us)},
            {"stream", native.stream ? QJsonValue(GameHub::telemetryJson(*native.stream)) : GameHub::telemetryNull()},
            {"ffmpeg", native.ffmpeg ? QJsonValue(GameHub::telemetryJson(*native.ffmpeg)) : GameHub::telemetryNull()},
            {"graphics", graphics ? QJsonValue(GameHub::telemetryJson(graphics->snapshot())) : GameHub::telemetryNull()},
            {"presentation", presentation ? QJsonValue(GameHub::telemetryJson(*presentation)) : GameHub::telemetryNull()}
        };
        telemetry_cache = GameHub::telemetryEnvelope(sample);
        telemetry_clock.start();
        return telemetry_cache;
    }

    QString Start(const QString &id, const QString &source, bool via_psn = false)
    {
        if(Busy())
            return QStringLiteral("session_busy");
        QString address;
        const auto invalid = via_psn
            ? (remote.ResolveCandidate(id).isEmpty() ? QStringLiteral("remote_candidate_unavailable") : QString())
            : Resolve(id, address);
        if(!invalid.isEmpty())
            return invalid;
        if(!Settings::TryBeginPsnOperation(this))
            return QStringLiteral("operation_busy");
        CloseInputControllers(); // No navigation handles during a stream.
        if(input_enabled) PublishInputState(QStringLiteral("suspended"), {}, true);
        locked = true;
        telemetry_owner.clear();
        telemetry_id.clear();
        telemetry_clock.invalidate();
        telemetry_cache = QJsonObject{};
        console_id = id;
        source_window = source;
        local_address.clear();
        remote_session = via_psn;
        activation_attempted = false;
        presentation_revealed = false;
        video_ready = false;
        phase = QStringLiteral("starting");
        error.clear();
        failure.clear();
        launch_pending = true;
        stop_requested = false;
        elapsed.start();
        Publish();
        // Acknowledge the request before potentially expensive GPU initialization.
        QTimer::singleShot(0, this, [this] {
            if(!launch_pending)
                return;
            launch_pending = false;
            launching = true;
            Launch();
            launching = false;
            if(stop_requested && Busy()) {
                stop_requested = false;
                Stop();
            }
            Refresh();
        });
        timer.start();
        return {};
    }

    QString ActivateStream(const QString &id, bool via_psn)
    {
        if(remote_session != via_psn || activation_attempted || phase != "connected" ||
           !video_ready || id != console_id || !window || !window->isVisible())
            return QStringLiteral("skipped");
        auto *session = window->getBackend()->qmlSession();
        if(!session || !session->GetConnected())
            return QStringLiteral("skipped");
        activation_attempted = true;
        DWORD owner = 0, actual_owner = 0;
        quintptr handle = 0;
        if(!ParseSourceWindow(source_window, owner, handle))
            return QStringLiteral("skipped");
        const auto source = reinterpret_cast<HWND>(handle);
        const auto target = reinterpret_cast<HWND>(window->winId());
        if(!IsWindow(source) || !IsWindow(target) ||
           !GetWindowThreadProcessId(source, &actual_owner) || actual_owner != owner ||
           GetAncestor(source, GA_ROOT) != source)
            return QStringLiteral("skipped");
        const auto foreground = GetForegroundWindow();
        if(foreground && GetAncestor(foreground, GA_ROOT) == target)
            return QStringLiteral("activated");
        // Recheck the exact originating window, not just the Electron process.
        if(!foreground || GetAncestor(foreground, GA_ROOT) != source)
            return QStringLiteral("skipped");
        return SetForegroundWindow(target) ? QStringLiteral("activated") : QStringLiteral("skipped");
    }

    QString Stop()
    {
        if(!Busy())
            return QStringLiteral("no_active_session");
        if(phase == "stopping")
            return {};
        if(launching) {
            stop_requested = true;
            return {};
        }
        if(launch_pending) {
            launch_pending = false;
            Finish();
            return {};
        }
        phase = QStringLiteral("stopping");
        elapsed.restart();
        timer.start();
        Publish();
        if(window && window->getBackend()->qmlSession())
            window->getBackend()->stopSession(false);
        return {};
    }

    // Subscription is owned by the Qt thread. It never writes directly to a pipe.
    QJsonObject StartInput()
    {
        input_enabled = true;
        RefreshInput(true);
        input_timer.start();
        return input_latest;
    }

    void StopInput()
    {
        input_enabled = false;
        input_timer.stop();
        CloseInputControllers();
        input_latest = {};
        input_payload = {};
        input_heartbeat.invalidate();
    }

private:
    void PublishInputState(const QString &state, const QJsonArray &rows, bool force = false)
    {
        const QJsonObject payload{{"state", state}, {"controllers", rows}};
        if(!force && payload == input_payload && input_heartbeat.isValid() &&
           input_heartbeat.elapsed() < 250)
            return;
        input_payload = payload;
        input_latest = payload;
        input_latest.insert("sequence", ++input_sequence);
        input_heartbeat.restart();
        mailbox.PublishInput(input_latest);
    }

    void RefreshInput(bool force = false)
    {
        if(!input_enabled || closing)
            return;
        // The stream owns its own controllers from starting through teardown.
        if(Busy() || (window && window->getBackend()->managedSessionRetiring())) {
            CloseInputControllers();
            PublishInputState(QStringLiteral("suspended"), {}, force);
            return;
        }
#ifdef CHIAKI_GUI_ENABLE_SDL_GAMECONTROLLER
        // Initialize the existing event pump even before the first stream.
        ControllerManager::GetInstance();
        if(!SDL_WasInit(SDL_INIT_GAMECONTROLLER)) {
            PublishInputState(QStringLiteral("unavailable"), {}, force);
            return;
        }
        for(auto it = input_controllers.begin(); it != input_controllers.end();) {
            if(!SDL_GameControllerGetAttached(it.value())) {
                SDL_GameControllerClose(it.value());
                it = input_controllers.erase(it);
            } else {
                ++it;
            }
        }
        for(int i = 0; i < SDL_NumJoysticks() && input_controllers.size() < 16; ++i) {
            if(!SDL_IsGameController(i))
                continue;
            const auto id = SDL_JoystickGetDeviceInstanceID(i);
            if(id < 0 || input_controllers.contains(id))
                continue;
            if(auto *controller = SDL_GameControllerOpen(i))
                input_controllers.insert(id, controller);
        }
        QJsonArray rows;
        // ControllerManager already pumps SDL events. Read current states only.
        for(auto it = input_controllers.cbegin(); it != input_controllers.cend(); ++it) {
            auto *controller = it.value();
            if(!SDL_GameControllerGetAttached(controller))
                continue;
            const SDL_GameControllerButton buttons[] = {
                SDL_CONTROLLER_BUTTON_A, SDL_CONTROLLER_BUTTON_B,
                SDL_CONTROLLER_BUTTON_DPAD_UP, SDL_CONTROLLER_BUTTON_DPAD_DOWN,
                SDL_CONTROLLER_BUTTON_DPAD_LEFT, SDL_CONTROLLER_BUTTON_DPAD_RIGHT
            };
            int mask = 0;
            for(int i = 0; i < 6; ++i)
                if(SDL_GameControllerGetButton(controller, buttons[i]))
                    mask |= 1 << i;
            const int x = SDL_GameControllerGetAxis(controller, SDL_CONTROLLER_AXIS_LEFTX);
            const int y = SDL_GameControllerGetAxis(controller, SDL_CONTROLLER_AXIS_LEFTY);
            const bool neutral = x > -8192 && x < 8192 && y > -8192 && y < 8192;
            rows.append(QJsonObject{
                {"id", static_cast<int>(it.key())},
                {"x", neutral ? 0 : x},
                {"y", neutral ? 0 : y},
                {"buttons", mask}
            });
        }
        PublishInputState(QStringLiteral("ready"), rows, force);
#else
        PublishInputState(QStringLiteral("unavailable"), {}, force);
#endif
    }

    void CloseInputControllers()
    {
#ifdef CHIAKI_GUI_ENABLE_SDL_GAMECONTROLLER
        for(auto *controller : input_controllers)
            SDL_GameControllerClose(controller);
        input_controllers.clear();
#endif
    }

    bool Busy() const { return phase == "starting" || phase == "connected" || phase == "stopping"; }

    QString Resolve(const QString &id, QString &address) const
    {
        const auto snapshot = discovery.Get();
        if(snapshot.value("discoveryState") != "running")
            return QStringLiteral("discovery_unavailable");
        QJsonObject target;
        for(const auto &value : snapshot.value("consoles").toArray()) {
            const auto row = value.toObject();
            if(row.value("id").toString() == id) { target = row; break; }
        }
        if(target.isEmpty() || target.value("type") != "ps5")
            return QStringLiteral("console_not_found");
        if(!target.value("registered").toBool())
            return QStringLiteral("console_not_registered");
        if(!target.value("reachable").toBool() || target.value("powerState") != "ready" ||
           !target.value("address").isString())
            return QStringLiteral("console_not_ready");
        const QHostAddress parsed(target.value("address").toString());
        if(parsed.isNull() || parsed.isLoopback() || parsed.isMulticast() ||
           parsed == QHostAddress(QHostAddress::AnyIPv4) ||
           parsed == QHostAddress(QHostAddress::AnyIPv6) ||
           parsed == QHostAddress(QHostAddress::Broadcast))
            return QStringLiteral("invalid_address");
        const auto bytes = QByteArray::fromHex(id.toLatin1());
        const HostMAC mac(reinterpret_cast<const uint8_t *>(bytes.constData()));
        if(!settings.GetRegisteredHostRegistered(mac))
            return QStringLiteral("console_not_registered");
        const auto registered = settings.GetRegisteredHost(mac);
        if(!chiaki_target_is_ps5(registered.GetTarget()) || registered.GetServerMAC() != mac)
            return QStringLiteral("console_not_registered");
        address = parsed.toString();
        return {};
    }

    // Only the active session can expose its persistent window. Explicit PIN
    // interaction and intentionally disabled video are the only early exceptions.
    void Reveal(bool interaction_required = false)
    {
        if(closing || stop_requested || presentation_revealed || !failure.isEmpty() ||
           (phase != "starting" && phase != "connected") || !window ||
           !window->getBackend()->qmlSession())
            return;
        presentation_revealed = true;
        window->show();
        if(!remote_session || interaction_required)
            window->requestActivate();
    }

    void Launch()
    {
        try {
            QString address;
            const QString duid = remote_session ? remote.ResolveCandidate(console_id) : QString();
            if(remote_session ? duid.isEmpty() : !Resolve(console_id, address).isEmpty()) {
                failure = QStringLiteral("console_not_ready");
                Finish();
                return;
            }
            const auto bytes = QByteArray::fromHex(console_id.toLatin1());
            const HostMAC mac(reinterpret_cast<const uint8_t *>(bytes.constData()));
            const auto registered = settings.GetRegisteredHost(mac);
            if(!window) {
                window = std::make_unique<QmlMainWindow>(&settings, false, true);
                // The renderer's existing video visibility signal is independent of
                // protocol connection and foreground permission. Observe it on Qt's owner thread.
                QObject::connect(window.get(), &QmlMainWindow::hasVideoChanged,
                    this, [this] { if(!closing && phase == "connected") Publish(); });
                QObject::connect(window.get(), &QWindow::visibleChanged,
                    this, [this](bool) { if(!closing && phase == "connected") Publish(); });
                auto *backend = window->getBackend();
                QObject::connect(backend, &QmlBackend::managedFramePrepared,
                    this, [this] { Reveal(); });
                QObject::connect(backend, &QmlBackend::sessionPinDialogRequested,
                    this, [this] { Reveal(true); });
                QObject::connect(backend, &QmlBackend::sessionError,
                    this, [this](const QString &, const QString &) {
                        if(Busy()) failure = QStringLiteral("session_failed");
                    });
                QObject::connect(backend, &QmlBackend::managedRemoteCleanupStarted,
                    this, [this] { Refresh(); });
                QObject::connect(backend, &QmlBackend::sessionChanged,
                    this, [this](StreamSession *session) {
                        if(session)
                            QObject::connect(session, &StreamSession::ConnectedChanged,
                                this, [this] { Refresh(); });
                        Refresh();
                    });
            }
            // The persistent window may still have the previous session's fullscreen
            // state and geometry. Reset those while hidden, before creating the stream.
            if(auto *screen = ResolveSourceScreen(source_window)) {
                window->setMinimumSize(QSize(0, 0));
                window->setMaximumSize(QSize(16777215, 16777215));
                window->setWindowState(Qt::WindowNoState);
                if(window->screen() != screen)
                    window->setScreen(screen);
                window->setGeometry(screen->geometry());
                qInfo() << "GameHub PS5: target screen" << screen->name()
                        << screen->geometry() << "DPR" << screen->devicePixelRatio();
            }
            if(!window->prepareManagedWindow()) {
                failure = QStringLiteral("session_start_failed");
                return;
            }
            auto *backend = window->getBackend();
            StreamSessionConnectInfo info(&settings, registered.GetTarget(),
                address, QString(), remote_session ? QByteArray() : registered.GetRPRegistKey(),
                remote_session ? QByteArray() : registered.GetRPKey(),
                registered.GetConsolePin(), duid, false, true, false, false);
            if(remote_session) {
                info.expected_remote_mac = bytes;
                info.video_profile = settings.GetVideoProfileRemotePS5();
                info.log_sanitize = true;
            } else {
                // Discovery resolved the LAN target. Keep the existing local profile.
                info.video_profile = settings.GetVideoProfileLocalPS5();
            }
            local_address = remote_session ? QString() : address;
            backend->createSession(info);
            if(!backend->qmlSession()) {
                failure = QStringLiteral("session_start_failed");
                return;
            }
            // The first prepared real frame (or an explicit PIN prompt) reveals the window.
        } catch(...) {
            // Do not continue with a partially constructed graphics/session stack.
            failure = QStringLiteral("session_start_failed");
            error = failure;
            phase = QStringLiteral("failed");
            Publish();
            QCoreApplication::exit(1);
        }
    }

    void Refresh()
    {
        if(closing || !Busy() || launch_pending || launching)
            return;
        auto *backend = window ? window->getBackend() : nullptr;
        auto *session = backend ? backend->qmlSession() : nullptr;
        if(backend && backend->managedRemoteCleaning() && phase != "stopping") {
            phase = QStringLiteral("stopping");
            elapsed.restart();
            timer.start();
            Publish();
        }
        if(!session) {
            if(backend && backend->managedSessionRetiring()) {
                if(phase != "stopping") {
                    phase = QStringLiteral("stopping");
                    elapsed.restart();
                    timer.start();
                    Publish();
                } else if(elapsed.elapsed() >= (remote_session ? 90000 : 20000)) {
                    // A terminal state must not claim resources were released if they are stuck.
                    error = QStringLiteral("session_stop_timeout");
                    phase = QStringLiteral("failed");
                    Publish();
                    QCoreApplication::exit(1);
                }
                return;
            }
            Finish();
            return;
        }
        if(phase == "starting" && session->GetConnected()) {
            phase = QStringLiteral("connected");
            elapsed.restart();
            if(settings.GetAudioVideoDisabled() & CHIAKI_VIDEO_DISABLED)
                Reveal(true);
            Publish();
            if(video_ready || (settings.GetAudioVideoDisabled() & CHIAKI_VIDEO_DISABLED))
                timer.stop();
        } else if(phase == "connected" && video_ready) {
            timer.stop();
        } else if(phase == "connected" && elapsed.elapsed() >= 30000) {
            // A successful network handshake alone must not leave the UI waiting forever.
            failure = QStringLiteral("session_start_timeout");
            Stop();
        } else if(phase == "starting" && elapsed.elapsed() >= (remote_session ? 240000 : 65000)) {
            failure = QStringLiteral("session_start_timeout");
            Stop();
        } else if(phase == "stopping" && elapsed.elapsed() >= (remote_session ? 90000 : 20000)) {
            // Fail closed; do not allow a second session over a stuck one.
            error = QStringLiteral("session_stop_timeout");
            phase = QStringLiteral("failed");
            Publish();
            QCoreApplication::exit(1);
        }
    }

    void Finish()
    {
        telemetry_owner.clear();
        telemetry_id.clear();
        telemetry_clock.invalidate();
        telemetry_cache = QJsonObject{};
        timer.stop();
        if(window)
            window->hide();
        error = failure;
        phase = error.isEmpty() ? QStringLiteral("ended") : QStringLiteral("failed");
        local_address.clear();
        ReleaseLock();
        Publish();
    }

    void ReleaseLock()
    {
        if(locked) {
            Settings::EndPsnOperation(this);
            locked = false;
        }
    }

    void Publish()
    {
        QJsonObject snapshot{{"phase", phase}, {"error", error},
                  {"consoleId", console_id.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(console_id)}};
        if(phase == "connected") {
            // Latch once per session, so hiding/teardown cannot return to startup.
            if(!video_ready && window && window->isVisible() && window->hasVideo())
                video_ready = true;
            snapshot.insert("videoReady", video_ready);
            if(video_ready && !remote_session && !local_address.isEmpty())
                snapshot.insert("localAddress", local_address);
        }
        mailbox.PublishSession(std::move(snapshot));
    }

    Settings &settings;
    DiscoverySnapshot &discovery;
    PsnRemoteDiscovery &remote;
    TransportMailbox &mailbox;
#ifdef CHIAKI_GUI_ENABLE_SDL_GAMECONTROLLER
    QMap<SDL_JoystickID, SDL_GameController *> input_controllers;
#endif
    QTimer input_timer;
    QElapsedTimer input_heartbeat;
    bool input_enabled = false;
    qint64 input_sequence = 0;
    QJsonObject input_payload;
    QJsonObject input_latest;
    std::unique_ptr<QmlMainWindow> window;
    QTimer timer;
    QElapsedTimer elapsed;
    QPointer<StreamSession> telemetry_owner;
    QString telemetry_id;
    QElapsedTimer telemetry_clock;
    QJsonObject telemetry_cache;
    bool locked = false;
    bool closing = false;
    bool launch_pending = false;
    bool launching = false;
    bool stop_requested = false;
    bool remote_session = false;
    bool activation_attempted = false;
    bool presentation_revealed = false;
    bool video_ready = false;
    QString phase = QStringLiteral("idle");
    QString error;
    QString failure;
    QString console_id;
    QString source_window;
    QString local_address;
};

// Only the transport worker writes protocol messages. Never log their contents.
bool WriteMessage(HANDLE output, const QJsonObject &message)
{
    QByteArray bytes = QJsonDocument(message).toJson(QJsonDocument::Compact);
    if(bytes.size() > MaxResponseBytes)
        return false;
    bytes.append('\n');
    qsizetype offset = 0;
    while(offset < bytes.size())
    {
        DWORD written = 0;
        if(!WriteFile(output, bytes.constData() + offset,
                      static_cast<DWORD>(bytes.size() - offset), &written, nullptr)
           || written == 0)
            return false;
        offset += written;
    }
    return true;
}

QJsonObject ErrorResponse(const QJsonValue &id, const QString &code)
{
    return {{"type", "response"}, {"id", id}, {"ok", false},
            {"error", QJsonObject{{"code", code}}}};
}

// Account and registration operations execute on the Qt thread.
QJsonObject HandleOperationRequest(
    PsnAuthService &auth,
    PsnRemoteDiscovery &remote,
    Ps5RegistrationService &registration,
    DiscoverySnapshot &discovery,
    ManagedLocalSession &stream,
    const QString &name,
    const QJsonObject &params,
    int id,
    const std::atomic<bool> &stopping)
{
    struct Dispatch
    {
        std::promise<QJsonObject> response;
        std::atomic<bool> abandoned{false};
    };

    auto dispatch = std::make_shared<Dispatch>();
    auto result = dispatch->response.get_future();

    const bool queued = QMetaObject::invokeMethod(
        &auth,
        [&auth, &remote, &registration, &discovery, &stream,
         &stopping, dispatch, name, params, id] {
            if(stopping.load() || dispatch->abandoned.load())
                return;

            try
            {
                const auto success = [id](const QJsonValue &value) {
                    return QJsonObject{
                        {"type", "response"},
                        {"id", id},
                        {"ok", true},
                        {"result", value}
                    };
                };

                QJsonObject response;

                if(name == "session.telemetry")
                    response = success(stream.GetTelemetry());
                else if(name == "remote.status")
                    response = success(remote.GetStatus());
                else if(name == "remote.refresh") {
                    const auto error = remote.Begin();
                    response = error.isEmpty() ? success("accepted") : ErrorResponse(id, error);
                }
                else if(name == "psn.status")
                {
                    response = success(auth.GetStatus());
                }
                else if(name == "psn.login.begin")
                {
                    const auto url = auth.BeginLogin();

                    response = url.isEmpty()
                        ? ErrorResponse(id, "login_start_failed")
                        : success(QJsonObject{
                            {"loginUrl",
                             QString::fromLatin1(url.toEncoded())}
                        });
                }
                else if(name == "psn.login.submit")
                {
                    const auto redirect =
                        params.value("redirect").toString().toUtf8();

                    response = auth.SubmitRedirect(redirect)
                        ? success("accepted")
                        : ErrorResponse(id, "redirect_rejected");
                }
                else if(name == "psn.login.cancel")
                {
                    response = auth.Cancel()
                        ? success("cancelled")
                        : ErrorResponse(id, "no_active_login");
                }
                else if(name == "registration.status")
                {
                    response = success(registration.GetStatus());
                }
                else if(name == "registration.cancel")
                {
                    response = registration.Cancel()
                        ? success("accepted")
                        : ErrorResponse(id, "no_active_registration");
                }
                else if(name == "input.subscribe")
                    response = success(stream.StartInput());
                else if(name == "input.unsubscribe") {
                    stream.StopInput();
                    response = success("unsubscribed");
                }
                else if(name == "session.activate.remote" || name == "session.activate.local")
                    response = success(stream.ActivateStream(params.value("consoleId").toString(),
                        name == "session.activate.remote"));
                else if(name == "session.start" || name == "session.start.remote" || name == "session.stop")
                {
                    const auto error = name != "session.stop"
                        ? stream.Start(params.value("consoleId").toString(),
                                       params.value("sourceWindow").toString(), name == "session.start.remote") : stream.Stop();
                    response = error.isEmpty() ? success("accepted") : ErrorResponse(id, error);
                }
                else if(name == "console.wakeup")
                {
                    const auto error = discovery.Wakeup(params.value("consoleId").toString());
                    response = error.isEmpty() ? success("sent") : ErrorResponse(id, error);
                }
                else if(name == "registration.begin")
                {
                    const auto console_id =
                        params.value("consoleId").toString();

                    const auto snapshot = discovery.Get();

                    QJsonObject target;

                    if(snapshot.value("discoveryState") == "running")
                    {
                        const auto consoles =
                            snapshot.value("consoles").toArray();

                        for(const auto &value : consoles)
                        {
                            const auto row = value.toObject();

                            if(row.value("id").toString() == console_id)
                            {
                                target = row;
                                break;
                            }
                        }
                    }

                    if(target.isEmpty() ||
                       target.value("type") != "ps5")
                    {
                        response = ErrorResponse(
                            id, "console_not_found");
                    }
                    else if(target.value("registered").toBool())
                    {
                        response = ErrorResponse(
                            id, "already_registered");
                    }
                    else if(!target.value("reachable").toBool() ||
                            target.value("powerState") != "ready" ||
                            !target.value("address").isString())
                    {
                        response = ErrorResponse(
                            id, "console_not_ready");
                    }
                    else
                    {
                        response = registration.Begin(
                            console_id,
                            target.value("address").toString(),
                            params.value("pin").toString())
                            ? success("accepted")
                            : ErrorResponse(
                                id, "registration_start_failed");
                    }
                }
                else
                {
                    response = ErrorResponse(id, "unknown_command");
                }

                dispatch->response.set_value(std::move(response));
            }
            catch(...)
            {
                dispatch->response.set_exception(
                    std::current_exception());
            }
        },
        Qt::QueuedConnection);

    if(!queued ||
       result.wait_for(std::chrono::seconds(2)) !=
           std::future_status::ready)
    {
        dispatch->abandoned.store(true);

        // Optional activation must not terminate a working stream.
        if(name == "session.activate.remote" || name == "session.activate.local")
            return ErrorResponse(id, "activation_unavailable");

        // Optional telemetry must never terminate a working stream.
        if(name == "session.telemetry")
            return ErrorResponse(id, "telemetry_unavailable");

        // Fail closed rather than leaving the transport blocked.
        // The writer's existing error path shuts down the engine.
        throw std::runtime_error("Operation dispatch unavailable");
    }

    if(name == "session.telemetry") {
        try { return result.get(); }
        catch(...) { return ErrorResponse(id, "telemetry_unavailable"); }
    }
    return result.get();
}

QJsonObject HandleRequest(const QByteArray &line, bool &shutdown,
                          DiscoverySnapshot &discovery,
                          PsnAuthService &auth,
                          PsnRemoteDiscovery &remote,
                          Ps5RegistrationService &registration,
                          ManagedLocalSession &stream,
                          const std::atomic<bool> &stopping,
                          bool &subscribed, QJsonObject &last,
                          TransportMailbox &mailbox,
                          bool &operations_subscribed,
                          QJsonObject &last_operations,
                          bool &session_subscribed, QJsonObject &last_session,
                          bool &input_subscribed, QJsonObject &last_input)
{
    QJsonParseError parse_error;
    const auto document = QJsonDocument::fromJson(line, &parse_error);
    if(parse_error.error != QJsonParseError::NoError || !document.isObject())
        return ErrorResponse(QJsonValue(QJsonValue::Null), "invalid_request");

    const auto request = document.object();
    const auto raw_id = request.value("id");
    const int id = raw_id.toInt(-1);
    const QJsonValue response_id = id > 0 ? QJsonValue(id) : QJsonValue(QJsonValue::Null);
    const auto params = request.value("params");
    const auto command = request.value("command");
    if(id <= 0 || !raw_id.isDouble() || request.size() != 4 ||
       request.value("type") != QJsonValue("request") ||
       !command.isString() || !params.isObject())
        return ErrorResponse(response_id, "invalid_request");

    const auto name = command.toString();
    const auto arguments = params.toObject();

    if(name == "psn.login.submit")
    {
        const auto redirect = arguments.value("redirect");

        if(arguments.size() != 1 ||
           !redirect.isString() ||
           redirect.toString().isEmpty() ||
           redirect.toString().toUtf8().size() > 3072)
            return ErrorResponse(response_id, "invalid_request");
    }
    else if(name == "console.wakeup" || name == "session.start" || name == "session.start.remote" ||
            name == "session.activate.remote" || name == "session.activate.local")
    {
        const auto console_id = arguments.value("consoleId");
        static const QRegularExpression pattern(QStringLiteral("\\A[0-9a-f]{12}\\z"));
        const bool has_source = (name == "session.start" || name == "session.start.remote") &&
            arguments.contains("sourceWindow");
        if(arguments.size() != (has_source ? 2 : 1) || !console_id.isString() ||
           !pattern.match(console_id.toString()).hasMatch() ||
           console_id.toString() == "000000000000")
            return ErrorResponse(response_id, "invalid_request");
        if(has_source) {
            const auto source = arguments.value("sourceWindow");
            DWORD owner = 0;
            quintptr handle = 0;
            if(!source.isString() || !ParseSourceWindow(source.toString(), owner, handle))
                return ErrorResponse(response_id, "invalid_request");
        }
    }
    else if(name == "registration.begin")
    {
        const auto console_id = arguments.value("consoleId");
        const auto pin = arguments.value("pin");

        static const QRegularExpression id_pattern(
            QStringLiteral("\\A[0-9a-f]{12}\\z"));

        static const QRegularExpression pin_pattern(
            QStringLiteral("\\A[0-9]{8}\\z"));

        if(arguments.size() != 2 ||
           !console_id.isString() ||
           !pin.isString() ||
           !id_pattern.match(console_id.toString()).hasMatch() ||
           console_id.toString() == "000000000000" ||
           !pin_pattern.match(pin.toString()).hasMatch())
            return ErrorResponse(response_id, "invalid_request");
    }
    else if(!arguments.isEmpty())
    {
        return ErrorResponse(response_id, "invalid_request");
    }

    if(name == "session.status")
        return {{"type", "response"}, {"id", id}, {"ok", true}, {"result", stream.Get()}};
    if(name == "session.subscribe")
    {
        const auto snapshot = stream.Get();
        last_session = snapshot;
        session_subscribed = true;
        return {{"type", "response"}, {"id", id}, {"ok", true}, {"result", snapshot}};
    }
    if(name == "session.unsubscribe")
    {
        session_subscribed = false;
        last_session = QJsonObject{};
        return {{"type", "response"}, {"id", id}, {"ok", true}, {"result", "unsubscribed"}};
    }

    if(name == "input.subscribe" || name == "input.unsubscribe")
    {
        const auto response = HandleOperationRequest(auth, remote, registration, discovery, stream,
            name, arguments, id, stopping);
        if(response.value("ok").toBool()) {
            input_subscribed = name == "input.subscribe";
            last_input = input_subscribed ? response.value("result").toObject() : QJsonObject{};
        }
        return response;
    }

    if(name == "session.telemetry" || name == "remote.status" || name == "remote.refresh" ||
       name == "psn.status" ||
       name == "psn.login.begin" ||
       name == "psn.login.submit" ||
       name == "psn.login.cancel" ||
       name == "registration.status" ||
       name == "registration.begin" ||
       name == "registration.cancel" ||
       name == "console.wakeup" ||
       name == "session.start" || name == "session.start.remote" || name == "session.stop" ||
       name == "session.activate.remote" || name == "session.activate.local")
        return HandleOperationRequest(
            auth, remote, registration, discovery, stream,
            name, arguments, id, stopping);

    if(name == "discovery.start")
    {
        if(!discovery.RequestStart())
            return ErrorResponse(response_id, "discovery_start_failed");
        return {{"type", "response"}, {"id", id}, {"ok", true}, {"result", "accepted"}};
    }
    if(name == "operations.unsubscribe")
    {
        operations_subscribed = false;
        last_operations = QJsonObject{};

        return {
            {"type", "response"},
            {"id", id},
            {"ok", true},
            {"result", "unsubscribed"}
        };
    }

    if(name == "operations.subscribe")
    {
        const auto snapshot = mailbox.GetOperations();

        const QJsonObject response{
            {"type", "response"},
            {"id", id},
            {"ok", true},
            {"result", snapshot}
        };

        if(QJsonDocument(response)
            .toJson(QJsonDocument::Compact).size() > MaxResponseBytes)
            return ErrorResponse(response_id, "response_too_large");

        // A later change is delivered after this initial response.
        last_operations = snapshot;
        operations_subscribed = true;

        return response;
    }

    if(name == "consoles.unsubscribe")
    {
        subscribed = false;
        last = QJsonObject{};
        return {{"type", "response"}, {"id", id}, {"ok", true}, {"result", "unsubscribed"}};
    }
    if(name == "consoles.list" || name == "consoles.subscribe")
    {
        const QJsonObject response{{"type", "response"}, {"id", id}, {"ok", true},
                                   {"result", discovery.Get()}};
        if(QJsonDocument(response).toJson(QJsonDocument::Compact).size() > MaxResponseBytes)
            return ErrorResponse(response_id, "response_too_large");
        if(name == "consoles.subscribe")
        {
            // Baseline is delivered in the response. A concurrent change is
            // delivered after that response, never lost between the two.
            last = response.value("result").toObject();
            subscribed = true;
        }
        return response;
    }
    if(name != "ping" && name != "engine.shutdown")
        return ErrorResponse(response_id, "unknown_command");

    shutdown = name == "engine.shutdown";
    return {{"type", "response"}, {"id", id}, {"ok", true},
            {"result", shutdown ? QJsonValue("shutting_down") : QJsonValue("pong")}};
}

// Reader never writes. A full request slot applies backpressure to stdin.
int ReadRequests(HANDLE input, const std::atomic<bool> &stopping,
                 TransportMailbox &mailbox)
{
    QByteArray pending;
    pending.reserve(MaxMessageBytes);
    char buffer[1024];
    while(!stopping.load())
    {
        DWORD count = 0;
        if(!ReadFile(input, buffer, sizeof(buffer), &count, nullptr))
        {
            const DWORD error = GetLastError();
            if(stopping.load())
                return 0;
            if(error == ERROR_BROKEN_PIPE || error == ERROR_HANDLE_EOF || error == ERROR_NO_DATA)
                return pending.isEmpty() ? 0 : 3;
            return 2;
        }
        if(count == 0)
            return pending.isEmpty() ? 0 : 3;

        for(DWORD i = 0; i < count; ++i)
        {
            if(stopping.load())
                return 0;
            if(buffer[i] != '\n')
            {
                if(pending.size() >= MaxMessageBytes)
                    return 3;
                pending.append(buffer[i]);
                continue;
            }
            if(!mailbox.Push(std::move(pending)))
                return 0;
            pending.clear();
        }
    }
    return 0;
}

// The sole writer owns the subscription and all protocol output ordering.
int Serve(HANDLE output, const std::atomic<bool> &stopping,
          DiscoverySnapshot &discovery, PsnAuthService &auth,
          PsnRemoteDiscovery &remote,
          Ps5RegistrationService &registration,
          ManagedLocalSession &stream,
          TransportMailbox &mailbox)
{
    if(stopping.load())
        return 0;
    if(!WriteMessage(output, {{"type", "ready"}, {"version", 1}}))
        return 1;

    bool subscribed = false;
    bool operations_subscribed = false;
    bool session_subscribed = false;
    bool input_subscribed = false;

    bool prefer_request = true;
    int next_channel = 0;

    QJsonObject last;
    QJsonObject last_operations;
    QJsonObject last_session;
    QJsonObject last_input;
    while(!stopping.load())
    {
        QByteArray line;
        QJsonObject value;
        int code = 0;
        switch(mailbox.Next(
            subscribed, last,
            operations_subscribed, last_operations,
            session_subscribed, last_session,
            input_subscribed, last_input,
            prefer_request, next_channel,
            line, value, code))
        {
            case TransportMailbox::Work::Stop:
                return 0;
            case TransportMailbox::Work::End:
                return code;
            case TransportMailbox::Work::Request:
            {
                bool shutdown = false;
                const auto response = HandleRequest(
                    line, shutdown, discovery, auth, remote,
                    registration, stream, stopping, subscribed, last,
                    mailbox, operations_subscribed, last_operations,
                    session_subscribed, last_session, input_subscribed, last_input);
                if(!WriteMessage(output, response))
                    return stopping.load() ? 0 : 1;
                if(shutdown)
                    return 0;
                prefer_request = false;
                break;
            }
            case TransportMailbox::Work::Snapshot:
                if(!WriteMessage(output, {{"type", "event"}, {"event", "consoles.changed"},
                                          {"data", value}}))
                    return stopping.load() ? 0 : 1;
                last = std::move(value);
                prefer_request = true;
                next_channel = 1;
                break;

            case TransportMailbox::Work::Operations:
                if(!WriteMessage(output, {
                    {"type", "event"},
                    {"event", "operations.changed"},
                    {"data", value}
                }))
                    return stopping.load() ? 0 : 1;

                last_operations = std::move(value);
                prefer_request = true;
                next_channel = 2;
                break;

            case TransportMailbox::Work::Session:
                if(!WriteMessage(output, {{"type", "event"}, {"event", "session.changed"}, {"data", value}}))
                    return stopping.load() ? 0 : 1;
                last_session = std::move(value);
                prefer_request = true;
                next_channel = 3;
                break;

            case TransportMailbox::Work::Input:
                if(!WriteMessage(output, {{"type", "event"}, {"event", "input.changed"}, {"data", value}}))
                    return stopping.load() ? 0 : 1;
                last_input = std::move(value);
                prefer_request = true;
                next_channel = 0;
                break;
        }
    }
    return 0;
}

}
#endif

int IpcBootstrap::Run(QCoreApplication &app, Settings &settings) const
{
#ifdef _WIN32
    if(!output)
        return 1;

    // Keep the existing fixed diagnostic as an isolation check, before ready.
    if(std::fputs("GameHub IPC bootstrap diagnostic\n", stdout) == EOF ||
       std::fflush(stdout) != 0)
        return 1;

    const HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    TransportMailbox mailbox;
    DiscoverySnapshot discovery(settings, mailbox);
    PsnAuthService auth(settings);
    PsnRemoteDiscovery remote(settings);
    Ps5RegistrationService registration(settings);
    ManagedLocalSession stream(settings, discovery, remote, mailbox);

    // Both services and their public status live on the Qt thread.
    const auto publish_operations = [&] {
        mailbox.PublishOperations({
            {"psn", auth.GetStatus()},
            {"registration", registration.GetStatus()}
        });
    };

    QObject::connect(
        &auth, &PsnAuthService::Changed,
        &auth, publish_operations);

    QObject::connect(
        &registration, &Ps5RegistrationService::Changed,
        &auth, publish_operations);

    QObject::connect(&remote, &PsnRemoteDiscovery::Changed, &auth, publish_operations);

    publish_operations();

    std::atomic<bool> stopping{false};
    std::atomic<int> exit_code{1};
    std::atomic<HANDLE> reader_handle{nullptr};
    std::atomic<HANDLE> writer_handle{nullptr};

    std::unique_ptr<QThread> reader(QThread::create([&]() {
        HANDLE handle = nullptr;
        if(!DuplicateHandle(GetCurrentProcess(), GetCurrentThread(),
                            GetCurrentProcess(), &handle, THREAD_TERMINATE, FALSE, 0))
        {
            mailbox.FinishInput(2);
            return;
        }
        reader_handle.store(handle);
        int code = 2;
        try { code = ReadRequests(input, stopping, mailbox); }
        catch(...) { /* Fail closed without logging payloads. */ }
        mailbox.FinishInput(code);
    }));
    std::unique_ptr<QThread> writer(QThread::create([&]() {
        HANDLE handle = nullptr;
        if(!DuplicateHandle(GetCurrentProcess(), GetCurrentThread(),
                            GetCurrentProcess(), &handle, THREAD_TERMINATE, FALSE, 0))
            return;
        writer_handle.store(handle);
        try { exit_code.store(Serve(output, stopping, discovery, auth, remote, registration, stream, mailbox)); }
        catch(...) { exit_code.store(1); }
    }));
    QObject::connect(writer.get(), &QThread::finished, &app, [&]() {
        app.exit(exit_code.load());
    }, Qt::QueuedConnection);

    QTimer::singleShot(0, writer.get(), [&]() {
        reader->start();
        writer->start();
    });
    const int result = app.exec();

    // Wake mailbox waiters and cancel both synchronous pipe operations.
    stopping.store(true);
    mailbox.Stop();
    for(;;)
    {
        const bool reader_done = reader->wait(50);
        const bool writer_done = writer->wait(50);
        if(reader_done && writer_done)
            break;
        if(!reader_done)
            if(const HANDLE handle = reader_handle.load())
                CancelSynchronousIo(handle);
        if(!writer_done)
            if(const HANDLE handle = writer_handle.load())
                CancelSynchronousIo(handle);
    }
    if(const HANDLE handle = reader_handle.load())
        CloseHandle(handle);
    if(const HANDLE handle = writer_handle.load())
        CloseHandle(handle);
    return result;
#else
    (void)app;
    (void)settings;
    return 1;
#endif
}
}

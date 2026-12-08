// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#include <gamehubipc.h>
#include <cstdio>

#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QThread>
#include <QTimer>
#include <atomic>
#include <memory>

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

// Only the transport worker writes protocol messages. Never log their contents.
bool WriteMessage(HANDLE output, const QJsonObject &message)
{
    QByteArray bytes = QJsonDocument(message).toJson(QJsonDocument::Compact);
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

// Transport-only commands; no access to settings, credentials or QML objects.
QJsonObject HandleRequest(const QByteArray &line, bool &shutdown)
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
       !command.isString() || !params.isObject() || !params.toObject().isEmpty())
        return ErrorResponse(response_id, "invalid_request");

    const auto name = command.toString();
    if(name != "ping" && name != "engine.shutdown")
        return ErrorResponse(response_id, "unknown_command");

    shutdown = name == "engine.shutdown";
    return {{"type", "response"}, {"id", id}, {"ok", true},
            {"result", shutdown ? QJsonValue("shutting_down") : QJsonValue("pong")}};
}

int Serve(HANDLE input, HANDLE output, const std::atomic<bool> &stopping)
{
    if(stopping.load())
        return 0;
    if(!WriteMessage(output, {{"type", "ready"}, {"version", 1}}))
        return 1;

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
            bool shutdown = false;
            const auto response = HandleRequest(pending, shutdown);
            pending.clear();
            if(!WriteMessage(output, response))
                return stopping.load() ? 0 : 1;
            if(shutdown)
                return 0;
        }
    }
    return 0;
}
}
#endif

int IpcBootstrap::Run(QCoreApplication &app) const
{
#ifdef _WIN32
    if(!output)
        return 1;

    // Keep the existing fixed diagnostic as an isolation check, before ready.
    if(std::fputs("GameHub IPC bootstrap diagnostic\n", stdout) == EOF ||
       std::fflush(stdout) != 0)
        return 1;

    const HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    std::atomic<bool> stopping{false};
    std::atomic<int> exit_code{1};
    std::atomic<HANDLE> worker_handle{nullptr};

    std::unique_ptr<QThread> worker(QThread::create([&]() {
        HANDLE handle = nullptr;
        if(!DuplicateHandle(GetCurrentProcess(), GetCurrentThread(),
                            GetCurrentProcess(), &handle, THREAD_TERMINATE, FALSE, 0))
            return;
        worker_handle.store(handle);
        try
        {
            exit_code.store(Serve(input, output, stopping));
        }
        catch(...)
        {
            // Fail closed; do not expose exception details or protocol payloads.
            exit_code.store(1);
        }
    }));
    QObject::connect(worker.get(), &QThread::finished, &app, [&]() {
        app.exit(exit_code.load());
    }, Qt::QueuedConnection);

    // Start the transport only once the main Qt event loop is active.
    QTimer::singleShot(0, worker.get(), [thread = worker.get()] { thread->start(); });
    const int result = app.exec();

    // If Qt exits independently, unblock pending synchronous pipe I/O before joining.
    // Repeat cancellation to cover the race between the stop flag and entering ReadFile/WriteFile.
    stopping.store(true);
    while(!worker->wait(50))
    {
        if(const HANDLE handle = worker_handle.load())
            CancelSynchronousIo(handle);
    }
    if(const HANDLE handle = worker_handle.load())
        CloseHandle(handle);
    return result;
#else
    (void)app;
    return 1;
#endif
}
}

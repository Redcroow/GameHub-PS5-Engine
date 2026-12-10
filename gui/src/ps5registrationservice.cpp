// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include <ps5registrationservice.h>
#include <settings.h>
#include <host.h>

#include <QHostAddress>
#include <QRegularExpression>
#include <QMetaObject>

#include <algorithm>
#include <cstring>

namespace GameHub
{
namespace
{
template<typename T, size_t N>
bool HasNonZero(const T (&bytes)[N])
{
    return std::any_of(
        bytes, bytes + N,
        [](T value) { return value != 0; });
}

template<size_t N>
bool Terminated(const char (&value)[N])
{
    return std::memchr(value, '\0', N) != nullptr;
}
}

Ps5RegistrationService::Ps5RegistrationService(
    Settings &settings,
    QObject *parent)
    : Ps5RegistrationService(
          settings, NativeOperations{}, parent)
{
}

Ps5RegistrationService::Ps5RegistrationService(
    Settings &settings,
    NativeOperations operations,
    QObject *parent)
    : QObject(parent),
      settings(settings),
      operations(operations)
{
    timeout.setSingleShot(true);

    connect(&timeout, &QTimer::timeout,
            this, [this] {
        RequestStop(QStringLiteral("registration_timeout"));
    });

    chiaki_log_init(
        &log, 0,
        &Ps5RegistrationService::NativeLog,
        nullptr);
}

Ps5RegistrationService::~Ps5RegistrationService()
{
    timeout.stop();

    if(active)
    {
        if(!stopping)
            operations.stop(&registration);

        operations.finish(&registration);
    }

    Settings::EndPsnOperation(this);
}

void Ps5RegistrationService::NativeLog(
    ChiakiLogLevel,
    const char *,
    void *)
{
    // Do not forward registration protocol diagnostics.
    // Registration messages may contain sensitive material.
}

void Ps5RegistrationService::SetPhase(
    const QString &next,
    const QString &next_error)
{
    phase = next;
    error = next_error;

    emit Changed();
}

bool Ps5RegistrationService::Begin(
    const QString &requested_id,
    const QString &address,
    const QString &pin)
{
    if(active || Settings::HasActivePsnOperation())
        return false;

    console_id.clear();

    static const QRegularExpression id_pattern(
        QStringLiteral("\\A[0-9a-f]{12}\\z"));

    static const QRegularExpression pin_pattern(
        QStringLiteral("\\A[0-9]{8}\\z"));

    if(!id_pattern.match(requested_id).hasMatch() ||
       requested_id == QStringLiteral("000000000000"))
    {
        SetPhase("failed", "invalid_console");
        return false;
    }

    if(!pin_pattern.match(pin).hasMatch())
    {
        SetPhase("failed", "invalid_pin");
        return false;
    }

    const QHostAddress host_address(address);

    if(host_address.isNull() ||
       host_address.isMulticast() ||
       host_address.isLoopback() ||
       host_address == QHostAddress::AnyIPv4 ||
       host_address == QHostAddress::AnyIPv6 ||
       host_address == QHostAddress::Broadcast)
    {
        SetPhase("failed", "invalid_address");
        return false;
    }

    const auto mac = QByteArray::fromHex(
        requested_id.toLatin1());

    const HostMAC expected_mac(
        reinterpret_cast<const uint8_t *>(
            mac.constData()));

    if(settings.GetRegisteredHostRegistered(expected_mac))
    {
        SetPhase("failed", "already_registered");
        return false;
    }

    const auto credentials = settings.GetPsnCredentials();

    const auto account_text =
        credentials.accountId.toLatin1();

    const auto account_id =
        QByteArray::fromBase64(account_text);

    if(account_id.size() != CHIAKI_PSN_ACCOUNT_ID_SIZE ||
       account_id.toBase64() != account_text ||
       account_id == QByteArray(
           CHIAKI_PSN_ACCOUNT_ID_SIZE, char(0)))
    {
        SetPhase("failed", "psn_account_required");
        return false;
    }

    if(!Settings::TryBeginPsnOperation(this))
        return false;

    credentials_revision =
        settings.GetPsnCredentialsRevision();

    console_id = requested_id;
    stopping = false;
    stop_reason.clear();

    ++generation;

    const auto host =
        host_address.toString().toUtf8();

    ChiakiRegistInfo info{};

    info.target = CHIAKI_TARGET_PS5_1;
    info.host = host.constData();
    info.broadcast = false;
    info.pin = pin.toUInt();
    info.console_pin = 0;

    std::memcpy(
        info.psn_account_id,
        account_id.constData(),
        CHIAKI_PSN_ACCOUNT_ID_SIZE);

    registration = {};

    const auto result = operations.start(
        &registration,
        &log,
        &info,
        &Ps5RegistrationService::NativeCallback,
        this);

    if(result != CHIAKI_ERR_SUCCESS)
    {
        Settings::EndPsnOperation(this);

        SetPhase("failed", "registration_start_failed");
        return false;
    }

    active = true;

    timeout.start(30000);

    SetPhase("registering");

    return true;
}

void Ps5RegistrationService::NativeCallback(
    ChiakiRegistEvent *event,
    void *user)
{
    auto *service =
        static_cast<Ps5RegistrationService *>(user);

    const auto current_generation =
        service->generation;

    const auto result = event->type;

    const bool has_host =
        result == CHIAKI_REGIST_EVENT_TYPE_FINISHED_SUCCESS &&
        event->registered_host != nullptr;

    ChiakiRegisteredHost host{};

    // The native host pointer is valid only during the callback.
    if(has_host)
        host = *event->registered_host;

    QMetaObject::invokeMethod(
        service,
        [service, current_generation, result, has_host, host] {
            service->Complete(
                current_generation,
                result,
                has_host,
                host);
        },
        Qt::QueuedConnection);
}

void Ps5RegistrationService::RequestStop(
    const QString &reason)
{
    if(!active || stopping)
        return;

    stopping = true;
    stop_reason = reason;

    timeout.stop();

    operations.stop(&registration);

    SetPhase("cancelling");
}

bool Ps5RegistrationService::Cancel()
{
    if(!active || stopping)
        return false;

    RequestStop(QStringLiteral("cancelled"));

    return true;
}

void Ps5RegistrationService::Complete(
    quint64 completed_generation,
    ChiakiRegistEventType result,
    bool has_host,
    const ChiakiRegisteredHost &raw)
{
    if(!active || completed_generation != generation)
        return;

    timeout.stop();

    // Join and release the native worker before reusing its state.
    operations.finish(&registration);

    active = false;

    QString next_phase = QStringLiteral("failed");
    QString next_error = QStringLiteral("registration_failed");

    if(stopping)
    {
        if(stop_reason == QStringLiteral("cancelled"))
        {
            next_phase = QStringLiteral("cancelled");
            next_error.clear();
        }
        else
        {
            next_error = stop_reason;
        }
    }
    else if(
        !Settings::IsPsnOperationOwner(this) ||
        credentials_revision !=
            settings.GetPsnCredentialsRevision())
    {
        next_error = QStringLiteral("registration_invalidated");
    }
    else if(result == CHIAKI_REGIST_EVENT_TYPE_FINISHED_CANCELED)
    {
        next_phase = QStringLiteral("cancelled");
        next_error.clear();
    }
    else if(
        result == CHIAKI_REGIST_EVENT_TYPE_FINISHED_SUCCESS &&
        has_host)
    {
        if(raw.target != CHIAKI_TARGET_PS5_1 ||
           HostMAC(raw.server_mac).ToString() != console_id)
        {
            next_error = QStringLiteral("console_identity_mismatch");
        }
        else if(
            !Terminated(raw.ap_ssid) ||
            !Terminated(raw.ap_bssid) ||
            !Terminated(raw.ap_key) ||
            !Terminated(raw.ap_name) ||
            !Terminated(raw.server_nickname) ||
            !HasNonZero(raw.rp_regist_key) ||
            !HasNonZero(raw.rp_key))
        {
            next_error = QStringLiteral("invalid_registration_result");
        }
        else if(
            settings.GetRegisteredHostRegistered(
                HostMAC(raw.server_mac)))
        {
            next_error = QStringLiteral("already_registered");
        }
        else if(!settings.AddRegisteredHost(RegisteredHost(raw)))
        {
            next_error = QStringLiteral("storage_failed");
        }
        else
        {
            next_phase = QStringLiteral("succeeded");
            next_error.clear();
        }
    }

    stopping = false;
    stop_reason.clear();

    Settings::EndPsnOperation(this);

    SetPhase(next_phase, next_error);
}

QJsonObject Ps5RegistrationService::GetStatus() const
{
    return {
        {"phase", phase},
        {"error", error},
        {"consoleId", console_id.isEmpty()
            ? QJsonValue(QJsonValue::Null)
            : QJsonValue(console_id)}
    };
}
}

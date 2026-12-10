// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#include <psnremotediscovery.h>
#include <settings.h>
#include <psntoken.h>
#include <chiaki/remote/holepunch.h>
#include <QtConcurrent/QtConcurrentRun>
#include <QDateTime>
#include <QJsonArray>
#include <cstring>
#include <utility>

namespace GameHub {
namespace {
constexpr int MaxDevices = 128;
constexpr int SnapshotLifetimeMs = 120000;

bool FreshToken(const PsnCredentials &credentials, const Settings &settings)
{
    const auto expiry = QDateTime::fromString(credentials.expiry, settings.GetTimeFormat());
    return !credentials.accessToken.isEmpty() && expiry.isValid() &&
        expiry > QDateTime::currentDateTime().addSecs(60);
}
}

PsnRemoteDiscovery::PsnRemoteDiscovery(Settings &settings) : settings(settings)
{
    refresh_timeout.setSingleShot(true);
    connect(&refresh_timeout, &QTimer::timeout, this, [this] {
        DisposeToken();
        Finish(QStringLiteral("token_refresh_timeout"));
    });
    connect(&watcher, &QFutureWatcher<Result>::finished, this, [this] {
        try {
            auto result = watcher.result();
            if(revision != this->settings.GetPsnCredentialsRevision()) {
                Finish(QStringLiteral("credentials_changed"));
            } else if(!result.ok) {
                Finish(QStringLiteral("device_list_failed"));
            } else {
                devices = std::move(result.devices);
                Finish();
            }
        } catch(...) {
            Finish(QStringLiteral("device_list_failed"));
        }
    });
}

PsnRemoteDiscovery::~PsnRemoteDiscovery()
{
    DisposeToken();
    // Worker captures only the token by value, never this or Settings.
    disconnect(&watcher, nullptr, this, nullptr);
    try { watcher.waitForFinished(); } catch(...) { /* No result is consumed on shutdown. */ }
    Settings::EndPsnOperation(this);
}

QString PsnRemoteDiscovery::Begin()
{
    if(phase == "refreshing" || !Settings::TryBeginPsnOperation(this))
        return QStringLiteral("operation_busy");
    devices.clear();
    age.invalidate();
    phase = QStringLiteral("refreshing");
    error.clear();
    revision = settings.GetPsnCredentialsRevision();
    emit Changed();
    const auto credentials = settings.GetPsnCredentials();
    if(credentials.accessToken.isEmpty() || credentials.refreshToken.isEmpty() || credentials.accountId.isEmpty()) {
        Finish(QStringLiteral("psn_account_required"));
        return {};
    }
    if(FreshToken(credentials, settings)) {
        Fetch();
        return {};
    }
    auto *token = new PSNToken(&settings, this);
    refresh = token;
    refresh_succeeded = false;
    connect(token, &PSNToken::PSNTokenSuccess, this, [this] { refresh_succeeded = true; });
    connect(token, &PSNToken::Finished, this, [this, token] {
        if(refresh.data() != token)
            return;
        refresh_timeout.stop();
        refresh.clear();
        token->deleteLater();
        // PSNToken releases its own lock in its earlier Finished connection.
        if(!refresh_succeeded) {
            Finish(QStringLiteral("token_refresh_failed"));
        } else if(!Settings::TryBeginPsnOperation(this)) {
            Finish(QStringLiteral("operation_busy"));
        } else {
            revision = settings.GetPsnCredentialsRevision();
            Fetch();
        }
    });
    // Transfer the existing native lock synchronously on the Qt owner thread.
    Settings::EndPsnOperation(this);
    refresh_timeout.start(60000);
    token->RefreshPsnToken(credentials.refreshToken);
    return {};
}

void PsnRemoteDiscovery::Fetch()
{
    const auto credentials = settings.GetPsnCredentials();
    if(!Settings::IsPsnOperationOwner(this) || revision != settings.GetPsnCredentialsRevision() ||
       !FreshToken(credentials, settings)) {
        Finish(QStringLiteral("credentials_changed"));
        return;
    }
    try {
        watcher.setFuture(QtConcurrent::run([token = credentials.accessToken.toUtf8()] {
            try { return ListDevices(token); } catch(...) { return Result{}; }
        }));
    } catch(...) {
        Finish(QStringLiteral("device_list_failed"));
    }
}

PsnRemoteDiscovery::Result PsnRemoteDiscovery::ListDevices(const QByteArray &token)
{
    Result result;
    ChiakiHolepunchDeviceInfo *rows = nullptr;
    size_t count = 0;
    ChiakiLog log;
    // No upstream diagnostics from this account-specific request.
    chiaki_log_init(&log, 0, chiaki_log_cb_print, nullptr);
    const auto err = chiaki_holepunch_list_devices(token.constData(), CHIAKI_HOLEPUNCH_CONSOLE_TYPE_PS5,
        &rows, &count, &log);
    // Ownership is transferred only on success by the C API.
    if(err != CHIAKI_ERR_SUCCESS)
        return result;
    struct Guard {
        ChiakiHolepunchDeviceInfo *&rows;
        ~Guard() { if(rows) chiaki_holepunch_free_device_list(&rows); }
    } guard{rows};
    if(count > MaxDevices || (count != 0 && !rows))
        return result;
    QSet<QByteArray> uids;
    for(size_t i = 0; i < count; ++i) {
        const auto &row = rows[i];
        const auto *end = static_cast<const char *>(std::memchr(row.device_name, '\0', sizeof(row.device_name)));
        if(!end || row.type != CHIAKI_HOLEPUNCH_CONSOLE_TYPE_PS5)
            return {};
        const QByteArray name(row.device_name, end - row.device_name);
        const auto decoded = QString::fromUtf8(name);
        const QByteArray uid(reinterpret_cast<const char *>(row.device_uid), sizeof(row.device_uid));
        if(decoded.toUtf8() != name || uid == QByteArray(32, '\0') || uids.contains(uid))
            return {};
        uids.insert(uid);
        result.devices.append(RemoteDevice{uid, decoded, row.remoteplay_enabled});
    }
    result.ok = true;
    return result;
}

void PsnRemoteDiscovery::DisposeToken()
{
    refresh_timeout.stop();
    auto *token = refresh.data();
    refresh.clear();
    if(token) {
        disconnect(token, nullptr, this, nullptr);
        Settings::EndPsnOperation(token);
        delete token;
    }
}

void PsnRemoteDiscovery::Finish(const QString &next_error)
{
    Settings::EndPsnOperation(this);
    error = next_error;
    phase = error.isEmpty() ? QStringLiteral("ready") : QStringLiteral("failed");
    if(error.isEmpty())
        age.start();
    else {
        devices.clear();
        age.invalidate();
    }
    emit Changed();
}

bool PsnRemoteDiscovery::SnapshotFresh() const
{
    return phase == "ready" && revision == settings.GetPsnCredentialsRevision() &&
        age.isValid() && age.elapsed() < SnapshotLifetimeMs &&
        FreshToken(settings.GetPsnCredentials(), settings);
}

QMap<QString, QByteArray> PsnRemoteDiscovery::CurrentCandidates() const
{
    if(!SnapshotFresh())
        return {};
    QList<LocalConsoleIdentity> local;
    for(const auto &host : settings.GetRegisteredHosts())
        if(chiaki_target_is_ps5(host.GetTarget()))
            local.append(LocalConsoleIdentity{host.GetServerMAC().ToString(), host.GetServerNickname()});
    return RemoteCandidates(local, devices);
}

QString PsnRemoteDiscovery::ResolveCandidate(const QString &id) const
{
    return QString::fromLatin1(CurrentCandidates().value(id).toHex());
}

QJsonObject PsnRemoteDiscovery::GetStatus() const
{
    // Re-evaluate the current registration store instead of retaining a MAC/name map.
    QString current = phase;
    QString current_error = error;
    QJsonArray candidates;
    int count = 0;
    if(current == "ready") {
        if(!SnapshotFresh()) {
            current = QStringLiteral("idle");
            current_error.clear();
        } else {
            const auto matches = CurrentCandidates();
            for(auto it = matches.cbegin(); it != matches.cend(); ++it)
                candidates.append(it.key());
            for(const auto &device : devices)
                if(device.enabled) ++count;
        }
    }
    return {{"phase", current}, {"error", current_error}, {"remoteDeviceCount", count}, {"candidateConsoleIds", candidates}};
}
}

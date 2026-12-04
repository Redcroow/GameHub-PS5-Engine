// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include "unicastdiscovery.h"

#include <QNetworkInterface>
#include <QRegularExpression>
#include <QUdpSocket>
#include <algorithm>
#include <utility>

#ifndef _WIN32
#include <netinet/in.h>
#endif

namespace {
constexpr int MaxScopes = 2;
constexpr int MaxHosts = 16;
constexpr int TickMs = 250;
constexpr int BatchSize = 8;
constexpr qint64 GraceMs = 3000;
constexpr qint64 ScanCooldownMs = 30000;
constexpr qint64 RefreshMs = 1000;
constexpr qint64 KnownPingMs = 1000;
constexpr qint64 ResponseWindowMs = 3000;
constexpr qint64 ExpiryMs = 5500;

bool PrivateAddress(quint32 address)
{
    return (address & 0xff000000u) == 0x0a000000u
        || (address & 0xfff00000u) == 0xac100000u
        || (address & 0xffff0000u) == 0xc0a80000u;
}
}

UnicastDiscovery::UnicastDiscovery(QObject *parent) : QObject(parent)
{
    clock.start();
    timer.setInterval(TickMs);
    connect(&timer, &QTimer::timeout, this, &UnicastDiscovery::Tick);

    ChiakiDiscoveryPacket request{};
    request.cmd = CHIAKI_DISCOVERY_CMD_SRCH;
    char version[] = CHIAKI_DISCOVERY_PROTOCOL_VERSION_PS5;
    request.protocol_version = version;
    char buffer[512];
    const int size = chiaki_discovery_packet_fmt(buffer, sizeof(buffer), &request);
    if(size > 0 && size < static_cast<int>(sizeof(buffer)))
        packet = QByteArray(buffer, size + 1);
}

UnicastDiscovery::~UnicastDiscovery()
{
    timer.stop();
    ClearScopes();
}

void UnicastDiscovery::SetActive(bool enabled)
{
    if(active == enabled)
        return;
    active = enabled;
    if(!active)
    {
        timer.stop();
        ClearScopes();
        specs.clear();
        nativePs5Present = false;
        scanning = false;
        return; // DiscoveryManager publishes the combined empty state.
    }
    const qint64 now = clock.elapsed();
    nextRefresh = now;
    nextBindRetry = now;
    nextScan = now + GraceMs;
    nextKnown = now;
    timer.start();
}

void UnicastDiscovery::SetNativePs5Present(bool present)
{
    if(nativePs5Present == present)
        return;
    nativePs5Present = present;
    scanning = false;
    nextScan = clock.elapsed() + GraceMs;
}

QList<quint32> UnicastDiscovery::BuildTargets(quint32 local, int prefix,
                                               const QSet<quint32> &ownAddresses)
{
    QList<quint32> result;
    // Never scan public addresses, oversized networks or point-to-point links.
    if(!PrivateAddress(local) || prefix < 24 || prefix > 30)
        return result;
    const quint32 mask = 0xffffffffu << (32 - prefix);
    const quint32 network = local & mask;
    const quint32 broadcast = network | ~mask;
    if(local == network || local == broadcast)
        return result;
    for(quint32 address = network + 1; address < broadcast; ++address)
        if(address != local && !ownAddresses.contains(address))
            result.append(address);
    return result;
}

QList<UnicastDiscovery::ScopeSpec> UnicastDiscovery::LocalScopes()
{
    QList<ScopeSpec> result;
    for(const auto &iface : QNetworkInterface::allInterfaces())
    {
        const auto flags = iface.flags();
        if(!flags.testFlag(QNetworkInterface::IsUp)
            || !flags.testFlag(QNetworkInterface::IsRunning)
            || !flags.testFlag(QNetworkInterface::CanBroadcast)
            || flags.testFlag(QNetworkInterface::IsLoopBack)
            || flags.testFlag(QNetworkInterface::IsPointToPoint))
            continue;
        if(iface.type() != QNetworkInterface::Ethernet
            && iface.type() != QNetworkInterface::Wifi)
            continue;
        for(const auto &entry : iface.addressEntries())
        {
            if(entry.ip().protocol() != QAbstractSocket::IPv4Protocol)
                continue;
            const quint32 local = entry.ip().toIPv4Address();
            const int prefix = entry.prefixLength();
            if(BuildTargets(local, prefix, {}).isEmpty())
                continue;
            result.append({iface.index(), local, prefix});
        }
    }
    std::sort(result.begin(), result.end(), [](const ScopeSpec &a, const ScopeSpec &b) {
        if(a.interfaceIndex != b.interfaceIndex)
            return a.interfaceIndex < b.interfaceIndex;
        if(a.local != b.local)
            return a.local < b.local;
        return a.prefix < b.prefix;
    });
    QList<ScopeSpec> selected;
    for(const auto &entry : result)
    {
        bool duplicate = false;
        const quint32 mask = 0xffffffffu << (32 - entry.prefix);
        for(const auto &existing : selected)
            if(existing.prefix == entry.prefix
                && (existing.local & mask) == (entry.local & mask))
                duplicate = true;
        if(!duplicate)
            selected.append(entry);
        if(selected.size() == MaxScopes)
            break;
    }
    return selected;
}

void UnicastDiscovery::ClearScopes()
{
    for(auto *scope : scopes)
    {
        delete scope->socket;
        delete scope;
    }
    scopes.clear();
}

void UnicastDiscovery::RefreshScopes(qint64 now)
{
    nextRefresh = now + RefreshMs;
    const auto newSpecs = LocalScopes();
    if(newSpecs == specs)
    {
        const bool anyBound = std::any_of(scopes.cbegin(), scopes.cend(),
            [](const Scope *scope) {
                return scope->socket->state() == QAbstractSocket::BoundState;
            });
        if(newSpecs.isEmpty() || anyBound || now < nextBindRetry)
            return;
    }
    nextBindRetry = now + ScanCooldownMs;

    const bool changed = HostCount() > 0;
    ClearScopes();
    specs = newSpecs;
    scanning = false;
    nextScan = now + GraceMs;
    nextKnown = now;

    QSet<quint32> ownAddresses;
    for(const auto &address : QNetworkInterface::allAddresses())
        if(address.protocol() == QAbstractSocket::IPv4Protocol)
            ownAddresses.insert(address.toIPv4Address());

    for(const auto &spec : specs)
    {
        auto *scope = new Scope;
        scope->spec = spec;
        scope->targets = BuildTargets(spec.local, spec.prefix, ownAddresses);
        scope->socket = new QUdpSocket(this);
        // A separate ephemeral socket avoids interfering with native discovery.
        if(scope->targets.isEmpty()
            || !scope->socket->bind(QHostAddress(spec.local), 0,
                                     QAbstractSocket::DontShareAddress))
        {
            delete scope->socket;
            delete scope;
            continue;
        }
        scopes.append(scope);
        connect(scope->socket, &QUdpSocket::readyRead, this,
                [this, scope]() { ReadPending(scope); });
    }
    if(changed)
        emit HostsUpdated();
}

int UnicastDiscovery::HostCount() const
{
    int count = 0;
    for(const auto *scope : scopes)
        count += static_cast<int>(scope->hosts.size());
    return count;
}

QList<DiscoveryHost> UnicastDiscovery::GetHosts() const
{
    QList<DiscoveryHost> result;
    for(const auto *scope : scopes)
    {
        auto keys = scope->hosts.keys();
        std::sort(keys.begin(), keys.end());
        for(const auto &key : keys)
            result.append(scope->hosts.value(key).host);
    }
    return result;
}

void UnicastDiscovery::Send(Scope *scope, quint32 address, qint64 now)
{
    if(packet.isEmpty() || scope->socket->state() != QAbstractSocket::BoundState
        || scope->socket->localAddress() != QHostAddress(scope->spec.local))
        return;
    if(scope->socket->writeDatagram(packet, QHostAddress(address),
                                    CHIAKI_DISCOVERY_PORT_PS5) == packet.size())
        scope->sent.insert(address, now);
}

void UnicastDiscovery::Tick()
{
    if(!active)
        return;
    const qint64 now = clock.elapsed();
    if(now >= nextRefresh)
        RefreshScopes(now);
    if(!active || scopes.isEmpty())
        return;

    bool changed = false;
    for(auto *scope : scopes)
    {
        for(auto it = scope->hosts.begin(); it != scope->hosts.end();)
        {
            if(now - it.value().lastSeen >= ExpiryMs)
            {
                it = scope->hosts.erase(it);
                changed = true;
            }
            else
                ++it;
        }
    }
    if(changed && HostCount() == 0 && !scanning)
        nextScan = now + GraceMs;

    if(now >= nextKnown)
    {
        nextKnown = now + KnownPingMs;
        for(auto *scope : scopes)
            for(const auto &seen : std::as_const(scope->hosts))
                Send(scope, seen.address, now);
    }

    if(!nativePs5Present && !scanning && HostCount() == 0 && now >= nextScan)
    {
        scanning = true;
        scanScope = 0;
        scanOffset = 0;
    }
    if(scanning)
    {
        // Finish the bounded round to find more than one PS5, then stop.
        int sent = 0;
        while(sent < BatchSize && scanScope < scopes.size())
        {
            auto *scope = scopes.at(scanScope);
            if(scanOffset >= scope->targets.size())
            {
                ++scanScope;
                scanOffset = 0;
                continue;
            }
            Send(scope, scope->targets.at(scanOffset++), now);
            ++sent;
        }
        if(scanScope >= scopes.size())
        {
            scanning = false;
            nextScan = now + ScanCooldownMs;
        }
    }
    if(changed)
        emit HostsUpdated();
}

bool UnicastDiscovery::ParseResponse(char *data, qsizetype size, quint32 sender,
                                      DiscoveryHost &result)
{
    if(!data || size <= 0 || size > 511)
        return false;
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(sender);
    char addressBuffer[64];
    ChiakiDiscoveryHost response{};
    if(chiaki_discovery_srch_response_parse(&response,
            reinterpret_cast<sockaddr *>(&address), addressBuffer,
            sizeof(addressBuffer), data, static_cast<size_t>(size)) != CHIAKI_ERR_SUCCESS)
        return false;
    if(!chiaki_discovery_host_is_ps5(&response)
        || (response.state != CHIAKI_DISCOVERY_HOST_STATE_READY
            && response.state != CHIAKI_DISCOVERY_HOST_STATE_STANDBY)
        || !response.host_id || !response.system_version)
        return false;

    const QString id = QString::fromLatin1(response.host_id).toLower();
    static const QRegularExpression idPattern(QStringLiteral("\\A[0-9a-f]{12}\\z"));
    if(!idPattern.match(id).hasMatch() || id == QStringLiteral("000000000000"))
        return false;
    const QString version = QString::fromLatin1(response.system_version);
    static const QRegularExpression versionPattern(QStringLiteral("\\A[0-9]{1,10}\\z"));
    bool versionOk = false;
    const int versionNumber = version.toInt(&versionOk);
    if(!versionPattern.match(version).hasMatch() || !versionOk || versionNumber < 8050001)
        return false;

    result = {};
    result.ps5 = true;
    result.target = chiaki_discovery_host_system_version_target(&response);
    result.state = response.state;
    result.host_request_port = response.host_request_port;
#define COPY_STRING(name) if(response.name) result.name = QString::fromLocal8Bit(response.name);
    CHIAKI_DISCOVERY_HOST_STRING_FOREACH(COPY_STRING)
#undef COPY_STRING
    result.host_id = id;
    result.host_addr = QHostAddress(sender).toString();
    return true;
}

bool UnicastDiscovery::SameHost(const DiscoveryHost &a, const DiscoveryHost &b)
{
    if(a.ps5 != b.ps5 || a.state != b.state || a.target != b.target
        || a.host_request_port != b.host_request_port)
        return false;
#define COMPARE_STRING(name) if(a.name != b.name) return false;
    CHIAKI_DISCOVERY_HOST_STRING_FOREACH(COMPARE_STRING)
#undef COMPARE_STRING
    return true;
}

void UnicastDiscovery::ReadPending(Scope *scope)
{
    bool changed = false;
    // Keep the Qt event loop responsive even if a LAN peer sends many packets.
    int budget = 32;
    while(budget-- > 0 && scope->socket->hasPendingDatagrams())
    {
        const qint64 expected = scope->socket->pendingDatagramSize();
        char data[512];
        QHostAddress sender;
        const qint64 size = scope->socket->readDatagram(data, sizeof(data) - 1, &sender);
        if(size <= 0 || size != expected || size > 511
            || sender.protocol() != QAbstractSocket::IPv4Protocol)
            continue;
        const quint32 address = sender.toIPv4Address();
        const qint64 now = clock.elapsed();
        const auto sent = scope->sent.constFind(address);
        if(sent == scope->sent.constEnd() || now - sent.value() > ResponseWindowMs)
            continue;
        data[size] = '\0';
        DiscoveryHost host{};
        if(!ParseResponse(data, static_cast<qsizetype>(size), address, host))
            continue;
        auto it = scope->hosts.find(host.host_id);
        if(it == scope->hosts.end())
        {
            if(HostCount() >= MaxHosts)
                continue;
            scope->hosts.insert(host.host_id, SeenHost{host, address, now});
            changed = true;
        }
        else
        {
            changed |= !SameHost(it.value().host, host);
            it.value() = SeenHost{host, address, now};
        }
    }
    if(scope->socket->hasPendingDatagrams())
    {
        // Continue draining in a subsequent event-loop turn. The socket is
        // the context so destroying a scope also cancels this callback.
        QTimer::singleShot(0, scope->socket, [this, scope]() { ReadPending(scope); });
    }
    if(changed)
        emit HostsUpdated();
}

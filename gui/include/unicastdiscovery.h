// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#ifndef GAMEHUB_UNICASTDISCOVERY_H
#define GAMEHUB_UNICASTDISCOVERY_H

#include "discoverymanager.h"

#include <QByteArray>
#include <QElapsedTimer>
#include <QHostAddress>
#include <QTimer>
#include <QSet>

class QUdpSocket;
class UnicastDiscoveryTestAccess;

// A bounded IPv4 fallback, isolated from the native discovery socket/threads.
class UnicastDiscovery : public QObject
{
    Q_OBJECT
    friend class UnicastDiscoveryTestAccess;

public:
    explicit UnicastDiscovery(QObject *parent = nullptr);
    ~UnicastDiscovery() override;
    void SetActive(bool active);
    void SetNativePs5Present(bool present);
    QList<DiscoveryHost> GetHosts() const;

signals:
    void HostsUpdated();

private:
    struct ScopeSpec
    {
        int interfaceIndex;
        quint32 local;
        int prefix;
        bool operator==(const ScopeSpec &other) const
        {
            return interfaceIndex == other.interfaceIndex
                && local == other.local && prefix == other.prefix;
        }
    };
    struct SeenHost
    {
        DiscoveryHost host;
        quint32 address;
        qint64 lastSeen;
    };
    struct Scope
    {
        ScopeSpec spec;
        QUdpSocket *socket = nullptr;
        QList<quint32> targets;
        QHash<quint32, qint64> sent;
        QHash<QString, SeenHost> hosts;
    };

    static QList<quint32> BuildTargets(quint32 local, int prefix,
                                       const QSet<quint32> &ownAddresses);
    static bool ParseResponse(char *data, qsizetype size, quint32 sender,
                              DiscoveryHost &result);
    static bool SameHost(const DiscoveryHost &a, const DiscoveryHost &b);
    static QList<ScopeSpec> LocalScopes();
    void ClearScopes();
    void RefreshScopes(qint64 now);
    void Tick();
    void Send(Scope *scope, quint32 address, qint64 now);
    void ReadPending(Scope *scope);
    int HostCount() const;

    QTimer timer;
    QElapsedTimer clock;
    QByteArray packet;
    QList<ScopeSpec> specs;
    QList<Scope *> scopes;
    bool active = false;
    bool nativePs5Present = false;
    bool scanning = false;
    qsizetype scanScope = 0;
    qsizetype scanOffset = 0;
    qint64 nextRefresh = 0;
    qint64 nextBindRetry = 0;
    qint64 nextScan = 0;
    qint64 nextKnown = 0;
};

#endif

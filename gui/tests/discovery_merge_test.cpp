// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include "discoverymanager.h"

#include <QCoreApplication>
#include <QScopedValueRollback>
#include <cstdio>

class DiscoveryManagerTestAccess
{
public:
    static void Publish(
        DiscoveryManager &manager,
        bool ipv6,
        const QList<DiscoveryHost> &hosts)
    {
        QScopedValueRollback<bool> active(
            ipv6 ? manager.service_active_ipv6
                 : manager.service_active,
            true);

        manager.DiscoveryServiceHosts(ipv6, hosts);
    }

    static void PublishInactive(
        DiscoveryManager &manager,
        bool ipv6,
        const QList<DiscoveryHost> &hosts)
    {
        manager.DiscoveryServiceHosts(ipv6, hosts);
    }
};

static DiscoveryHost MakeHost(
    const QString &id,
    const QString &address)
{
    DiscoveryHost host{};
    host.ps5 = true;
    host.state = CHIAKI_DISCOVERY_HOST_STATE_READY;
    host.target = CHIAKI_TARGET_PS5_1;
    host.host_id = id;
    host.host_addr = address;
    return host;
}

static bool Check(bool condition, const char *description)
{
    std::printf(
        "[%s] %s\n",
        condition ? "OK" : "FAIL",
        description);

    return condition;
}

static bool HasOnly(
    const DiscoveryManager &manager,
    const QString &address)
{
    const auto hosts = manager.GetHosts();

    return hosts.size() == 1
        && hosts.first().host_addr == address;
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    DiscoveryManager manager;

    const auto ipv4 = MakeHost(
        "AABBCCDDEE01", "192.0.2.10");

    const auto ipv6 = MakeHost(
        "aabbccddee01", "2001:db8::10");

    const auto other = MakeHost(
        "AABBCCDDEE02", "2001:db8::20");

    bool ok = true;

    DiscoveryManagerTestAccess::Publish(
        manager, false, {ipv4});

    ok &= Check(
        HasOnly(manager, ipv4.host_addr),
        "IPv4-only console");

    DiscoveryManagerTestAccess::Publish(
        manager, false, {});

    DiscoveryManagerTestAccess::Publish(
        manager, true, {ipv6});

    ok &= Check(
        HasOnly(manager, ipv6.host_addr),
        "IPv6-only console");

    DiscoveryManagerTestAccess::Publish(
        manager, true, {other});

    DiscoveryManagerTestAccess::Publish(
        manager, false, {ipv4});

    ok &= Check(
        manager.GetHosts().size() == 2,
        "Distinct IPv4 and IPv6 consoles coexist");

    DiscoveryManagerTestAccess::Publish(
        manager, true, {ipv6});

    ok &= Check(
        HasOnly(manager, ipv4.host_addr),
        "Same console deduplicated with IPv4 priority");

    DiscoveryManagerTestAccess::Publish(
        manager, true, {});

    ok &= Check(
        HasOnly(manager, ipv4.host_addr),
        "IPv6 loss preserves IPv4");

    DiscoveryManagerTestAccess::Publish(
        manager, true, {ipv6});

    DiscoveryManagerTestAccess::Publish(
        manager, false, {});

    ok &= Check(
        HasOnly(manager, ipv6.host_addr),
        "IPv4 loss preserves IPv6");

    DiscoveryManagerTestAccess::Publish(
        manager, false, {ipv4});

    ok &= Check(
        HasOnly(manager, ipv4.host_addr),
        "IPv4 priority restored after recovery");

    DiscoveryManagerTestAccess::Publish(
        manager, false, {});

    DiscoveryManagerTestAccess::Publish(
        manager, true, {});

    ok &= Check(
        manager.GetHosts().isEmpty(),
        "Both sources empty");

    DiscoveryManagerTestAccess::PublishInactive(
        manager, false, {ipv4});

    ok &= Check(
        manager.GetHosts().isEmpty(),
        "Inactive discovery callback ignored");

    return ok ? 0 : 1;
}

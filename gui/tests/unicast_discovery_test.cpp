// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include "unicastdiscovery.h"
#include <QCoreApplication>
#include <cstdio>

class UnicastDiscoveryTestAccess
{
public:
    static QList<quint32> Targets(const char *local, int prefix,
                                  const QSet<quint32> &own = {})
    {
        return UnicastDiscovery::BuildTargets(
            QHostAddress(QString::fromLatin1(local)).toIPv4Address(), prefix, own);
    }

    static bool Parse(QByteArray data, DiscoveryHost &host)
    {
        return UnicastDiscovery::ParseResponse(data.data(), data.size(),
            QHostAddress(QStringLiteral("192.168.10.20")).toIPv4Address(), host);
    }
};

static quint32 Ip(const char *address)
{
    return QHostAddress(QString::fromLatin1(address)).toIPv4Address();
}

static QByteArray Response(int status = 200,
                           const QByteArray &id = "AABBCCDDEE01",
                           const QByteArray &version = "8050001",
                           const QByteArray &protocol = "00030010")
{
    QByteArray data = "HTTP/1.1 " + QByteArray::number(status) + " OK\r\n";
    if(!id.isEmpty()) data += "host-id:" + id + "\r\n";
    if(!version.isEmpty()) data += "system-version:" + version + "\r\n";
    if(!protocol.isEmpty()) data += "device-discovery-protocol-version:" + protocol + "\r\n";
    data += "host-name:Test PS5\r\nhost-type:PS5\r\nhost-request-port:9295\r\n\r\n";
    return data;
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    using Access = UnicastDiscoveryTestAccess;
    int passed = 0, total = 0;
    const auto check = [&](bool ok, const char *description) {
        ++total;
        if(ok) ++passed;
        std::printf("[%s] %s\n", ok ? "OK" : "FAIL", description);
    };

    const auto targets = Access::Targets("192.168.10.61", 24);
    check(targets.size() == 253, "/24 contains exactly 253 other usable addresses");
    check(!targets.isEmpty() && targets.first() == Ip("192.168.10.1")
        && targets.last() == Ip("192.168.10.254"), "Targets stay inside subnet");
    check(!targets.contains(Ip("192.168.10.61")), "Local address excluded");
    check(!targets.contains(Ip("192.168.10.0"))
        && !targets.contains(Ip("192.168.10.255")), "Network and broadcast excluded");
    const auto own = Access::Targets("192.168.10.61", 24,
        {Ip("192.168.10.62"), Ip("192.168.10.63")});
    check(own.size() == 251 && !own.contains(Ip("192.168.10.62"))
        && !own.contains(Ip("192.168.10.63")), "Other local addresses excluded");
    check(Access::Targets("10.0.0.2", 30) == QList<quint32>{Ip("10.0.0.1")},
        "Small private /30 subnet");
    check(Access::Targets("172.16.0.2", 30).size() == 1, "172.16/12 private range");
    check(Access::Targets("8.8.8.8", 24).isEmpty(), "Public addresses excluded");
    check(Access::Targets("172.32.0.2", 30).isEmpty(), "Outside private 172.16/12 excluded");
    check(Access::Targets("127.0.0.1", 24).isEmpty(), "Loopback excluded");
    check(Access::Targets("169.254.1.1", 24).isEmpty(), "Link-local excluded");
    check(Access::Targets("192.168.10.61", 23).isEmpty(), "Oversized subnet excluded");
    check(Access::Targets("192.168.10.61", 31).isEmpty()
        && Access::Targets("192.168.10.61", 32).isEmpty(), "Point-to-point and host prefixes excluded");
    check(Access::Targets("192.168.10.0", 24).isEmpty()
        && Access::Targets("192.168.10.255", 24).isEmpty(), "Invalid local network/broadcast address excluded");

    DiscoveryHost host{};
    check(Access::Parse(Response(), host)
        && host.ps5 && host.state == CHIAKI_DISCOVERY_HOST_STATE_READY
        && host.target == CHIAKI_TARGET_PS5_1
        && host.host_id == QStringLiteral("aabbccddee01")
        && host.host_addr == QStringLiteral("192.168.10.20")
        && host.host_name == QStringLiteral("Test PS5")
        && host.host_request_port == 9295, "Valid awake PS5 response and metadata");
    check(Access::Parse(Response(620), host)
        && host.state == CHIAKI_DISCOVERY_HOST_STATE_STANDBY, "Valid standby PS5 response");
    check(!Access::Parse(Response(500), host), "Unsupported response status rejected");
    check(!Access::Parse(Response(200, ""), host), "Missing host ID rejected");
    check(!Access::Parse(Response(200, "ZZBBCCDDEE01"), host), "Non-hex host ID rejected");
    check(!Access::Parse(Response(200, "000000000000"), host), "Zero host ID rejected");
    check(!Access::Parse(Response(200, "AABB"), host), "Short host ID rejected");
    check(!Access::Parse(Response(200, "AABBCCDDEE01", ""), host), "Missing system version rejected");
    check(!Access::Parse(Response(200, "AABBCCDDEE01", "invalid"), host), "Non-numeric version rejected");
    check(!Access::Parse(Response(200, "AABBCCDDEE01", "9999999999"), host), "Overflowing version rejected");
    check(!Access::Parse(Response(200, "AABBCCDDEE01", "8050000"), host), "Unsupported version rejected");
    check(!Access::Parse(Response(200, "AABBCCDDEE01", "8050001", "00020020"), host), "PS4 protocol rejected");
    check(!Access::Parse(Response(200, "AABBCCDDEE01", "8050001", ""), host), "Missing protocol rejected");
    check(!Access::Parse(QByteArray(), host), "Empty datagram rejected");
    check(!Access::Parse(QByteArray(512, 'x'), host), "Oversized datagram rejected");
    check(!Access::Parse(QByteArray("not a discovery response\r\n\r\n"), host), "Malformed datagram rejected");
    std::printf("%d/%d scenarios passed\n", passed, total);
    return passed == total ? 0 : 1;
}

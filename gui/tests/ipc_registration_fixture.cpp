// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#include <settings.h>

#include <QCoreApplication>
#include <QDir>
#include <QRegularExpression>
#include <QSettings>
#include <QTemporaryDir>

#include <cstdio>
#include <cstring>

// Standalone test helper. Never accepts a destination path, never reads the
// real engine profile, and never starts discovery, pairing or streaming.
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const auto args = app.arguments();
    const QRegularExpression idPattern(QStringLiteral("\\A[0-9a-f]{12}\\z"));
    if(args.size() != 2 || !idPattern.match(args.at(1)).hasMatch() ||
       args.at(1) == QStringLiteral("000000000000"))
    {
        std::fputs("Expected one valid lowercase console ID.\n", stderr);
        return 1;
    }

    QTemporaryDir directory(QDir(QDir::tempPath()).filePath(
        QStringLiteral("gamehub-ipc-fixture-XXXXXX")));
    if(!directory.isValid())
        return 1;

    const QString config = directory.filePath("config");
    const QString system = directory.filePath("config/system");
    if(!QDir().mkpath(config) || !QDir().mkpath(system))
        return 1;

    // Match the engine's settings namespace, but only in this new directory.
    QCoreApplication::setOrganizationName("GameHub");
    QCoreApplication::setApplicationName("PS5Engine");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, config);
    QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, system);

    const QByteArray mac = QByteArray::fromHex(args.at(1).toLatin1());
    ChiakiRegisteredHost raw{};
    raw.target = CHIAKI_TARGET_PS5_1;
    std::memcpy(raw.server_mac, mac.constData(), 6);
    const char nickname[] = "GameHub IPC Test Console";
    static_assert(sizeof(nickname) <= sizeof(raw.server_nickname));
    std::memcpy(raw.server_nickname, nickname, sizeof(nickname));
    // Deliberately fake keys: the fixture is for list/discovery only.
    std::memset(raw.rp_regist_key, 0x41, sizeof(raw.rp_regist_key));
    std::memset(raw.rp_key, 0x42, sizeof(raw.rp_key));
    raw.console_pin = 1234;
    const RegisteredHost fixture(raw);

    {
        Settings settings(QString{});
        if(!settings.GetRegisteredHosts().isEmpty() ||
           !settings.AddRegisteredHost(fixture))
        {
            std::fputs("Could not store isolated fixture.\n", stderr);
            return 1;
        }
        settings.Sync();
    }
    {
        Settings settings(QString{});
        if(settings.GetRegisteredHosts().size() != 1 ||
           !settings.GetRegisteredHostRegistered(fixture.GetServerMAC()))
        {
            std::fputs("Could not reload isolated fixture.\n", stderr);
            return 1;
        }
    }

    // Return only the temporary directory; the caller owns its cleanup.
    const QByteArray result = directory.path().toUtf8() + '\n';
    if(std::fwrite(result.constData(), 1, static_cast<size_t>(result.size()), stdout)
           != static_cast<size_t>(result.size()) || std::fflush(stdout) != 0)
        return 1;
    directory.setAutoRemove(false);
    return 0;
}

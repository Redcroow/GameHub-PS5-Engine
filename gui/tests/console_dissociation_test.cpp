// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include <settings.h>

#include <QCoreApplication>
#include <QTemporaryDir>
#include <QDirIterator>
#include <QSettings>
#include <QDateTime>

#include <cstdio>
#include <cstring>

static bool Check(bool condition, const char *description)
{
    std::printf("[%s] %s\n", condition ? "OK" : "FAIL", description);
    return condition;
}

static RegisteredHost MakeHost(
    uint8_t mac_suffix, const char *nickname, uint8_t key)
{
    ChiakiRegisteredHost host{};

    host.target = CHIAKI_TARGET_PS5_1;

    host.server_mac[0] = 0x02;
    host.server_mac[5] = mac_suffix;

    std::memcpy(
        host.server_nickname, nickname, std::strlen(nickname) + 1);

    std::memset(host.rp_regist_key, key, sizeof(host.rp_regist_key));
    std::memset(host.rp_key, key, sizeof(host.rp_key));

    host.console_pin = 1234;

    return RegisteredHost(host);
}

static bool CheckStoredHosts(
    const QString &directory,
    int expected_count,
    const RegisteredHost &removed)
{
    QDirIterator files(
        directory,
        QStringList{QStringLiteral("*.ini")},
        QDir::Files,
        QDirIterator::Subdirectories);

    bool found = false;
    bool ok = true;

    while(files.hasNext())
    {
        QSettings disk(files.next(), QSettings::IniFormat);
        disk.setFallbacksEnabled(false);

        if(!disk.contains("registered_hosts/size"))
            continue;

        found = true;

        ok &= disk.value("registered_hosts/size").toInt()
            == expected_count;

        for(const QString &key : disk.allKeys())
        {
            if(!key.startsWith("registered_hosts/") ||
               key == "registered_hosts/size")
                continue;

            const QStringList parts = key.split('/');

            bool valid_index = false;
            const int index = parts.value(1).toInt(&valid_index);

            ok &= valid_index &&
                  index > 0 &&
                  index <= expected_count;

            if(key.endsWith("/rp_regist_key"))
                ok &= disk.value(key).toByteArray()
                    != removed.GetRPRegistKey();

            if(key.endsWith("/rp_key"))
                ok &= disk.value(key).toByteArray()
                    != removed.GetRPKey();

            if(key.endsWith("/server_nickname"))
                ok &= disk.value(key).toString()
                    != removed.GetServerNickname();
        }
    }

    return found && ok;
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    QTemporaryDir directory;

    if(!directory.isValid())
        return 1;

    QCoreApplication::setOrganizationName("GameHubTest");
    QCoreApplication::setApplicationName("DissociationTest");

    QSettings::setDefaultFormat(QSettings::IniFormat);

    QSettings::setPath(
        QSettings::IniFormat,
        QSettings::UserScope,
        directory.filePath("user"));

    QSettings::setPath(
        QSettings::IniFormat,
        QSettings::SystemScope,
        directory.filePath("system"));

    const RegisteredHost keep =
        MakeHost(1, "TestConsoleA", 0x41);

    const RegisteredHost remove =
        MakeHost(2, "TestConsoleB", 0x42);

    const HostMAC keep_mac = keep.GetServerMAC();
    const HostMAC remove_mac = remove.GetServerMAC();

    int manual_id = -1;
    bool ok = true;

    {
        Settings settings(QString{});

        settings.AddRegisteredHost(keep);
        settings.AddRegisteredHost(remove);

#ifdef Q_OS_WIN
        ok &= Check(
            settings.StorePsnCredentials({
                "FAKE_TEST_ACCESS",
                "FAKE_TEST_REFRESH",
                QDateTime::currentDateTime().addSecs(3600)
                    .toString(settings.GetTimeFormat()),
                "AQAAAAAAAAA="
            }),
            "Fake PSN credentials stored securely");
#endif
        settings.SetAudioVolume(73);

        settings.SetAutoConnectHost(
            QByteArray(
                reinterpret_cast<const char *>(remove_mac.GetMAC()), 6));

        settings.SetAutomaticConnect(true);

        manual_id = settings.SetManualHost(
            ManualHost(-1, "192.0.2.10", true, remove_mac));

        settings.Sync();

        ok &= Check(
            settings.GetRegisteredHosts().size() == 2,
            "Two registered consoles");

        ok &= Check(
            settings.RemoveRegisteredHost(remove_mac),
            "Dissociation persisted");

        ok &= Check(
            !settings.GetRegisteredHostRegistered(remove_mac),
            "Removed MAC absent");

        ok &= Check(
            !settings.GetNicknameRegisteredHostRegistered(
                remove.GetServerNickname()),
            "Removed nickname absent");

        ok &= Check(
            settings.GetRegisteredHostRegistered(keep_mac),
            "Other console preserved");

        ok &= Check(
            !settings.GetAutomaticConnect(),
            "Automatic connection disabled");

        ok &= Check(
            settings.GetManualHostExists(manual_id) &&
            !settings.GetManualHost(manual_id).GetRegistered() &&
            settings.GetManualHost(manual_id).GetMAC() == HostMAC() &&
            settings.GetManualHost(manual_id).GetHost() == "192.0.2.10",
            "Manual address preserved and detached");

#ifdef Q_OS_WIN
        ok &= Check(
            settings.GetPsnAuthToken() == "FAKE_TEST_ACCESS" &&
            settings.GetPsnRefreshToken() == "FAKE_TEST_REFRESH" &&
            settings.GetPsnAccountId() == "AQAAAAAAAAA=",
            "PSN account preserved");
#endif

        ok &= Check(
            settings.GetAudioVolume() == 73,
            "Audio preference preserved");

        ok &= Check(
            CheckStoredHosts(directory.path(), 1, remove),
            "No stale registered host entries on disk");
    }

    {
        Settings settings(QString{});

        ok &= Check(
            settings.GetRegisteredHosts().size() == 1 &&
            settings.GetRegisteredHostRegistered(keep_mac) &&
            !settings.GetRegisteredHostRegistered(remove_mac),
            "Dissociation survives settings reload");

        ok &= Check(
            !settings.GetNicknameRegisteredHostRegistered(
                remove.GetServerNickname()),
            "Removed nickname stays absent");

        ok &= Check(
            settings.GetRegisteredHost(keep_mac).GetRPKey()
                == keep.GetRPKey(),
            "Remaining console keys preserved");

        ok &= Check(
            settings.GetAutoConnectHost().GetServerMAC() == HostMAC() &&
            !settings.GetAutomaticConnect(),
            "Automatic connection cleared after reload");

        ok &= Check(
            settings.GetManualHostExists(manual_id) &&
            !settings.GetManualHost(manual_id).GetRegistered(),
            "Manual dissociation survives reload");

        ok &= Check(
            settings.RemoveRegisteredHost(keep_mac),
            "Last console removed");

        ok &= Check(
            CheckStoredHosts(directory.path(), 0, keep),
            "No residual entries after removing last console");

        ok &= Check(
            settings.RemoveRegisteredHost(keep_mac),
            "Repeated dissociation is safe");
    }

    return ok ? 0 : 1;
}

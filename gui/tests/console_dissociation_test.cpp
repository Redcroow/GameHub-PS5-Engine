// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include <settings.h>

#include <QCoreApplication>
#include <QTemporaryDir>
#include <QDirIterator>
#include <QSettings>
#include <QFile>
#include <QDir>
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
    QDirIterator ini_files(
        directory,
        QStringList{"*.ini"},
        QDir::Files,
        QDirIterator::Subdirectories);

    while(ini_files.hasNext())
    {
        QSettings disk(ini_files.next(), QSettings::IniFormat);

        disk.setFallbacksEnabled(false);
        disk.sync();

        if(disk.status() != QSettings::NoError)
            return false;

        for(const auto &key : disk.allKeys())
        {
            if(key.startsWith("registered_hosts/"))
                return false;
        }
    }

    QDirIterator secret_files(
        directory,
        QStringList{"secret-hosts-v1-*.bin"},
        QDir::Files,
        QDirIterator::Subdirectories);

    int files = 0;

    while(secret_files.hasNext())
    {
        QFile file(secret_files.next());

        if(!file.open(QIODevice::ReadOnly))
            return false;

        const QByteArray encrypted = file.readAll();

        if(encrypted.isEmpty() ||
           encrypted.contains(removed.GetRPRegistKey()) ||
           encrypted.contains(removed.GetRPKey()) ||
           encrypted.contains(
               removed.GetServerNickname().toUtf8()))
            return false;

        ++files;
    }

    return files == (expected_count > 0 ? 1 : 0);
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

#ifndef Q_OS_WIN
        return Check(
            !settings.AddRegisteredHost(keep),
            "Unsupported platform refuses console storage")
                ? 0 : 1;
#endif

        ok &= Check(
            settings.AddRegisteredHost(keep),
            "First console encrypted and stored");

        ok &= Check(
            settings.AddRegisteredHost(remove),
            "Second console encrypted and stored");

        ok &= Check(
            CheckStoredHosts(directory.path(), 2, remove),
            "Console credentials absent from plaintext storage");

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
            "Encrypted association list updated without plaintext entries");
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
            "Encrypted association file removed after last console");

        ok &= Check(
            settings.RemoveRegisteredHost(keep_mac),
            "Repeated dissociation is safe");
    }

    {
        Settings primary(QString{});
        Settings secondary("profile-b");

        ok &= Check(
            primary.AddRegisteredHost(keep) &&
            secondary.AddRegisteredHost(remove),
            "Two profiles store encrypted associations");

        ok &= Check(
            primary.GetRegisteredHostRegistered(keep_mac) &&
            !primary.GetRegisteredHostRegistered(remove_mac) &&
            secondary.GetRegisteredHostRegistered(remove_mac) &&
            !secondary.GetRegisteredHostRegistered(keep_mac),
            "Console associations isolated by profile");
    }

    {
        Settings primary(QString{});

        primary.DeleteProfile("profile-b");

        Settings secondary("profile-b");

        ok &= Check(
            secondary.GetRegisteredHosts().isEmpty() &&
            primary.GetRegisteredHostRegistered(keep_mac),
            "Profile deletion preserves other console associations");

        ok &= Check(
            primary.GetRegisteredHost(keep_mac).GetRPRegistKey()
                == keep.GetRPRegistKey() &&
            primary.GetRegisteredHost(keep_mac).GetRPKey()
                == keep.GetRPKey() &&
            primary.GetRegisteredHost(keep_mac).GetConsolePin()
                == keep.GetConsolePin(),
            "Keys and console PIN restored correctly");
    }

    {
        QDirIterator files(
            directory.path(),
            QStringList{"secret-hosts-v1-*.bin"},
            QDir::Files,
            QDirIterator::Subdirectories);

        const QString path =
            files.hasNext() ? files.next() : QString();

        QFile file(path);

        bool corrupted = !path.isEmpty() &&
            file.open(QIODevice::WriteOnly | QIODevice::Truncate);

        if(corrupted)
        {
            corrupted = file.write("invalid", 7) == 7;
            file.close();
        }

        ok &= Check(
            corrupted,
            "Corrupt encrypted association prepared");

        Settings broken(QString{});

        ok &= Check(
            broken.GetRegisteredHosts().isEmpty(),
            "Corrupt association record rejected");

        ok &= Check(
            !broken.AddRegisteredHost(remove),
            "Invalid storage cannot be silently overwritten");

        ok &= Check(
            !broken.RemoveRegisteredHost(keep_mac),
            "Unavailable storage cannot report successful dissociation");
    }

    return ok ? 0 : 1;
}

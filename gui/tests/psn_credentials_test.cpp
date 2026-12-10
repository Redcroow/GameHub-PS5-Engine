// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include <settings.h>
#include <psntoken.h>
#include <psnaccountid.h>
#include "psn_auth_flow_checks.h"
#include "ps5_registration_checks.h"

#include <QCoreApplication>
#include <QTemporaryDir>
#include <QSettings>
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QDirIterator>
#include <QFile>

#include <cstdio>

static bool Check(bool condition, const char *description)
{
    std::printf("[%s] %s\n", condition ? "OK" : "FAIL", description);
    return condition;
}

static bool SameCredentials(
    const PsnCredentials &a,
    const PsnCredentials &b)
{
    return a.accessToken == b.accessToken &&
           a.refreshToken == b.refreshToken &&
           a.expiry == b.expiry &&
           a.accountId == b.accountId;
}

static bool InvokeRefresh(
    PSNToken &token,
    const QJsonObject &object)
{
    return QMetaObject::invokeMethod(
        &token,
        "handleAccessTokenResponse",
        Qt::DirectConnection,
        Q_ARG(QString, QString()),
        Q_ARG(QJsonDocument, QJsonDocument(object)));
}

static bool NoPlaintext(const QString &root)
{
    QDirIterator files(
        root,
        QStringList{"*.ini", "*.bin"},
        QDir::Files,
        QDirIterator::Subdirectories);

    while(files.hasNext())
    {
        QFile file(files.next());

        if(!file.open(QIODevice::ReadOnly))
            return false;

        if(file.readAll().contains("FAKE_PSN_"))
            return false;
    }

    return true;
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir directory;

    if(!directory.isValid())
        return 1;

    QCoreApplication::setOrganizationName("GameHubTest");
    QCoreApplication::setApplicationName("PsnCredentialsTest");

    QSettings::setDefaultFormat(QSettings::IniFormat);

    QSettings::setPath(
        QSettings::IniFormat,
        QSettings::UserScope,
        directory.filePath("user"));

    QSettings::setPath(
        QSettings::IniFormat,
        QSettings::SystemScope,
        directory.filePath("system"));

    {
        QSettings legacy;

        legacy.setValue(
            "settings/psn_auth_token", "FAKE_PSN_LEGACY_ACCESS");
        legacy.setValue(
            "settings/psn_refresh_token", "FAKE_PSN_LEGACY_REFRESH");
        legacy.setValue(
            "settings/psn_auth_token_expiry", "FAKE_PSN_LEGACY_EXPIRY");
        legacy.setValue(
            "settings/psn_account_id", "FAKE_PSN_LEGACY_ACCOUNT");

        legacy.sync();
    }

    Settings settings(QString{});

    bool ok = true;

    ok &= TestGameHubPsnAuthFlow(settings);

    ok &= Check(
        settings.GetPsnCredentials().accessToken.isEmpty(),
        "Legacy plaintext credentials not loaded");

    {
        QSettings legacy;
        legacy.sync();

        ok &= Check(
            !legacy.contains("settings/psn_auth_token") &&
            !legacy.contains("settings/psn_refresh_token") &&
            !legacy.contains("settings/psn_auth_token_expiry") &&
            !legacy.contains("settings/psn_account_id"),
            "Legacy plaintext keys removed");
    }

    const PsnCredentials original{
        "FAKE_PSN_ACCESS_A",
        "FAKE_PSN_REFRESH_A",
        QDateTime::currentDateTime()
            .addSecs(3600).toString(settings.GetTimeFormat()),
        "AQAAAAAAAAA="
    };

#ifndef Q_OS_WIN

    ok &= Check(
        !settings.StorePsnCredentials(original),
        "Unsupported platform refuses credential storage");

    ok &= Check(
        NoPlaintext(directory.path()),
        "No plaintext fallback");

    return ok ? 0 : 1;

#else

    ok &= Check(
        settings.StorePsnCredentials(original),
        "Complete PSN credentials stored");

    ok &= Check(
        SameCredentials(settings.GetPsnCredentials(), original),
        "All four credentials restored");

    {
        Settings reopened(QString{});

        ok &= Check(
            SameCredentials(reopened.GetPsnCredentials(), original),
            "Credentials survive settings reload");
    }

    auto invalid = original;
    invalid.accountId.clear();

    ok &= Check(
        !settings.StorePsnCredentials(invalid),
        "Incomplete credentials rejected");

    invalid = original;
    invalid.expiry = "invalid-date";

    ok &= Check(
        !settings.StorePsnCredentials(invalid),
        "Invalid expiry rejected");

    ok &= Check(
        SameCredentials(settings.GetPsnCredentials(), original),
        "Previous credentials preserved");

    // Verify profile isolation.

    auto profile_b = original;
    profile_b.accessToken = "FAKE_PSN_ACCESS_B";
    profile_b.refreshToken = "FAKE_PSN_REFRESH_B";
    profile_b.accountId = "AgAAAAAAAAA=";

    {
        Settings second("profile-b");

        ok &= Check(
            second.GetPsnCredentials().accessToken.isEmpty(),
            "New profile has no inherited credentials");

        ok &= Check(
            second.StorePsnCredentials(profile_b),
            "Second profile credentials stored");

        ok &= Check(
            SameCredentials(second.GetPsnCredentials(), profile_b) &&
            SameCredentials(settings.GetPsnCredentials(), original),
            "Profile credentials isolated");
    }

    settings.DeleteProfile("profile-b");

    {
        Settings second("profile-b");

        ok &= Check(
            second.GetPsnCredentials().accessToken.isEmpty() &&
            SameCredentials(settings.GetPsnCredentials(), original),
            "Profile deletion removes only its own credentials");
    }

    // Check the actual request entry points without contacting PSN.
    {
        QObject owner;
        QObject other;
        if(!Check(Settings::TryBeginPsnOperation(&owner),
                  "First PSN operation acquired"))
            return 1;
        if(!Check(!Settings::TryBeginPsnOperation(&other),
                  "Concurrent PSN operation refused"))
            return 1;
        Settings::EndPsnOperation(&other);
        if(!Check(Settings::IsPsnOperationOwner(&owner),
                  "Non-owner cannot release PSN operation"))
            return 1;

        const auto before = settings.GetPsnCredentials();
        PSNToken refresh(&settings);
        PSNAccountID login(&settings);
        int errors = 0;
        int finished = 0;
        QObject::connect(&refresh, &PSNToken::PSNTokenError,
                         [&](const QString &) { ++errors; });
        QObject::connect(&login, &PSNAccountID::AccountIDError,
                         [&](const QString &) { ++errors; });
        QObject::connect(&refresh, &PSNToken::Finished,
                         [&]() { ++finished; });
        QObject::connect(&login, &PSNAccountID::Finished,
                         [&]() { ++finished; });
        refresh.RefreshPsnToken(before.refreshToken);
        login.GetPsnAccountId("unused-test-code");
        ok &= Check(errors == 2 && finished == 2 &&
                    refresh.children().isEmpty() && login.children().isEmpty() &&
                    SameCredentials(settings.GetPsnCredentials(), before),
                    "Overlapping login and refresh rejected before network requests");
        const auto profile = settings.GetCurrentProfile();
        settings.SetCurrentProfile("blocked-profile");
        ok &= Check(settings.GetCurrentProfile() == profile,
                    "Profile change refused during PSN operation");
        ok &= Check(Settings::IsPsnOperationOwner(&owner),
                    "Rejected requests did not release owner lock");
        Settings::EndPsnOperation(&owner);
        ok &= Check(!Settings::HasActivePsnOperation() &&
                    Settings::TryBeginPsnOperation(&other),
                    "Next operation allowed after release");
        Settings::EndPsnOperation(&other);
    }
    {
        QObject temporary;
        ok &= Check(Settings::TryBeginPsnOperation(&temporary),
                    "Temporary operation acquired");
    }
    ok &= Check(!Settings::HasActivePsnOperation(),
                "Destroyed owner releases PSN operation");

    // Simulate token refresh responses without network access.

    {
        PSNToken token(&settings);
        int successes = 0;
        int errors = 0;

        QObject::connect(
            &token, &PSNToken::PSNTokenSuccess,
            [&]() { ++successes; });

        QObject::connect(
            &token, &PSNToken::PSNTokenError,
            [&](const QString &) { ++errors; });

        const QJsonObject response{
            {"access_token", "FAKE_PSN_ACCESS_NEW"},
            {"refresh_token", "FAKE_PSN_REFRESH_NEW"},
            {"expires_in", 7200}
        };

        const bool invoked = InvokeRefresh(token, response);
        const auto refreshed = settings.GetPsnCredentials();

        ok &= Check(
            invoked && successes == 1 && errors == 0,
            "Token refresh succeeds");

        ok &= Check(
            refreshed.accessToken == "FAKE_PSN_ACCESS_NEW" &&
            refreshed.refreshToken == "FAKE_PSN_REFRESH_NEW" &&
            refreshed.accountId == original.accountId,
            "Atomic refresh preserves account identity");
    }

    {
        PSNToken token(&settings);
        const auto before = settings.GetPsnCredentials();

        const QJsonObject response{
            {"access_token", "FAKE_PSN_ACCESS_NEXT"},
            {"expires_in", 3600}
        };

        const bool invoked = InvokeRefresh(token, response);
        const auto after = settings.GetPsnCredentials();

        ok &= Check(
            invoked &&
            after.accessToken == "FAKE_PSN_ACCESS_NEXT" &&
            after.refreshToken == before.refreshToken &&
            after.accountId == before.accountId,
            "Refresh without replacement token preserves existing token");
    }

    {
        PSNToken token(&settings);
        const auto before = settings.GetPsnCredentials();

        int errors = 0;

        QObject::connect(
            &token, &PSNToken::PSNTokenError,
            [&](const QString &) { ++errors; });

        const bool invoked = InvokeRefresh(
            token, QJsonObject{{"expires_in", -1}});

        ok &= Check(
            invoked && errors == 1 &&
            SameCredentials(settings.GetPsnCredentials(), before),
            "Invalid refresh leaves credentials unchanged");
    }

    // Invalid initial authentication must not replace valid data.

    {
        PSNAccountID account(&settings);
        const auto before = settings.GetPsnCredentials();

        int errors = 0;

        QObject::connect(
            &account, &PSNAccountID::AccountIDError,
            [&](const QString &) { ++errors; });

        const bool invoked = QMetaObject::invokeMethod(
            &account,
            "handleAccessTokenResponse",
            Qt::DirectConnection,
            Q_ARG(QString, QString()),
            Q_ARG(QJsonDocument, QJsonDocument(QJsonObject{})));

        ok &= Check(
            invoked && errors == 1 &&
            SameCredentials(settings.GetPsnCredentials(), before),
            "Incomplete login cannot replace credentials");
    }

    ok &= Check(
        NoPlaintext(directory.path()),
        "No plaintext PSN credentials on disk");

    // An in-flight refresh must not restore a logged-out account.

    PSNToken delayed(&settings);

    ok &= Check(
        settings.ClearPsnCredentials(),
        "Complete PSN record removed");

    const QJsonObject late_response{
        {"access_token", "FAKE_PSN_LATE_ACCESS"},
        {"refresh_token", "FAKE_PSN_LATE_REFRESH"},
        {"expires_in", 3600}
    };

    const bool invoked = InvokeRefresh(delayed, late_response);

    ok &= Check(
        invoked &&
        SameCredentials(settings.GetPsnCredentials(), PsnCredentials{}),
        "Late refresh cannot restore logged-out credentials");

    {
        Settings reopened(QString{});

        ok &= Check(
            SameCredentials(
                reopened.GetPsnCredentials(), PsnCredentials{}),
            "Logout persists after settings reload");
    }

    ok &= Check(
        settings.ClearPsnCredentials(),
        "Repeated logout is safe");

    ok &= Check(
        NoPlaintext(directory.path()),
        "No plaintext credentials after logout");

    ok &= TestGameHubPs5Registration(settings);

    ok &= Check(
        NoPlaintext(directory.path()),
        "No plaintext PSN credentials after registration tests");

    return ok ? 0 : 1;

#endif
}

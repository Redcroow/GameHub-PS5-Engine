// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#pragma once

#include <psnauthflow.h>
#include <psnauthservice.h>

#include <cstdio>

inline bool TestGameHubPsnAuthFlow(Settings &settings)
{
    using namespace GameHub;

    bool ok = true;

    const auto check = [&](bool result, const char *name) {
        std::printf(
            "[%s] Auth flow: %s\n",
            result ? "PASS" : "FAIL",
            name);

        ok &= result;
    };

    const QByteArray base =
        "https://remoteplay.dl.playstation.net"
        "/remoteplay/redirect";

    const QUrl expected = QUrl::fromEncoded(base);

    const QString state = QStringLiteral("TEST_STATE");

    QString code;

    const auto parse = [&](const QByteArray &url) {
        return ParsePsnRedirect(
            url, expected, state, code);
    };

    check(
        parse(base + "?code=A%2BB%26C&state=TEST_STATE")
            == PsnRedirectResult::Accepted &&
        code == QStringLiteral("A+B&C"),
        "Valid redirect and decoded authorization code");

    check(
        EncodePsnForm({
            {"code", "A+B&C=%"},
            {"scope", "one two"}
        }) == QStringLiteral(
            "code=A%2BB%26C%3D%25&scope=one+two"),
        "Form encoding protects reserved characters");

    const QList<QByteArray> invalid = {
        "http://remoteplay.dl.playstation.net"
        "/remoteplay/redirect?code=A&state=TEST_STATE",

        "https://remoteplay.dl.playstation.net.example.invalid"
        "/remoteplay/redirect?code=A&state=TEST_STATE",

        "https://remoteplay.dl.playstation.net"
        "@example.invalid/remoteplay/redirect"
        "?code=A&state=TEST_STATE",

        "https://remoteplay.dl.playstation.net:444"
        "/remoteplay/redirect?code=A&state=TEST_STATE",

        base + "/other?code=A&state=TEST_STATE",

        base + "?code=A",

        base + "?code=A&state=WRONG",

        base + "?code=A&code=B&state=TEST_STATE",

        base + "?code=A&state=TEST_STATE&state=TEST_STATE",

        base + "?code=&state=TEST_STATE",

        base + "?code=A&state=TEST_STATE#fragment",

        base + "?code=A%0AB&state=TEST_STATE",

        base + "?code=A&error=access_denied&state=TEST_STATE",

        base + "?code=" + QByteArray(4096, 'A')
             + "&state=TEST_STATE"
    };

    bool all_rejected = true;

    for(const auto &url : invalid)
    {
        all_rejected &=
            parse(url) == PsnRedirectResult::Invalid &&
            code.isEmpty();
    }

    check(
        all_rejected,
        "All malformed and unauthorized redirects rejected");

    check(
        parse(base + "?error=access_denied&state=TEST_STATE")
            == PsnRedirectResult::Denied &&
        code.isEmpty(),
        "Authorization denial handled without a code");

    PsnAuthService service(settings);

    const auto initial = service.GetStatus();

    check(
        initial.value("phase").toString() == "idle" &&
        initial.size() == 4,
        "Initial status contains only public fields");

    const auto first = service.BeginLogin();

    const auto first_state =
        QUrlQuery(first).queryItemValue("state");

    check(
        first.isValid() &&
        first.scheme() == "https" &&
        !first_state.isEmpty() &&
        !QUrlQuery(first).queryItemValue("duid").isEmpty() &&
        service.GetStatus().value("phase").toString()
            == "awaiting_redirect",
        "Login session initialized");

    check(
        service.BeginLogin().isEmpty(),
        "Concurrent login rejected");

    check(
        Settings::IsPsnOperationOwner(&service),
        "Interactive login reserves the native PSN operation");

    {
        PsnAuthService competing(settings);

        check(
            competing.BeginLogin().isEmpty(),
            "Second service cannot initiate a concurrent login");
    }

    QObject competing_owner;

    check(
        !Settings::TryBeginPsnOperation(&competing_owner),
        "Other native PSN operations blocked during browser login");

    Settings::EndPsnOperation(&competing_owner);

    check(
        !service.SubmitRedirect(
            base + "?code=TEST_ONLY&state=WRONG") &&
        service.GetStatus().value("phase").toString()
            == "awaiting_redirect",
        "Wrong state cannot initiate network exchange");

    check(
        service.Cancel() &&
        !service.Cancel() &&
        service.GetStatus().value("phase").toString()
            == "cancelled",
        "Login cancellation is safe");

    check(
        !Settings::HasActivePsnOperation(),
        "Cancellation releases the native PSN operation");

    const auto second = service.BeginLogin();

    const auto second_state =
        QUrlQuery(second).queryItemValue("state");

    check(
        !second_state.isEmpty() &&
        second_state != first_state,
        "New login generates a fresh state");

    check(
        !service.SubmitRedirect(
            base + "?code=TEST_ONLY&state="
            + first_state.toUtf8()),
        "Previous login redirect cannot be reused");

    check(
        service.SubmitRedirect(
            base + "?error=access_denied&state="
            + second_state.toUtf8()) &&
        service.GetStatus().value("phase").toString()
            == "failed",
        "Login denial ends the active session");

    check(
        !Settings::HasActivePsnOperation() &&
        service.GetStatus().value("credentialsStored") ==
            initial.value("credentialsStored"),
        "Rejected flows do not modify stored credentials");

    {
        PsnAuthService temporary(settings);

        const auto temporary_url = temporary.BeginLogin();

        check(
            !temporary_url.isEmpty() &&
            Settings::IsPsnOperationOwner(&temporary),
            "Temporary service owns the active operation");
    }

    check(
        !Settings::HasActivePsnOperation(),
        "Service destruction releases an interactive login");

#ifdef Q_OS_WIN
    {
        const auto url = service.BeginLogin();

        const auto active_state =
            QUrlQuery(url).queryItemValue("state");

        // Test settings are isolated in a temporary directory.
        const bool cleared = settings.ClearPsnCredentials();

        check(
            !active_state.isEmpty() &&
            cleared &&
            !service.SubmitRedirect(
                base + "?code=TEST_ONLY&state="
                + active_state.toUtf8()) &&
            service.GetStatus().value("phase").toString()
                == "failed" &&
            service.GetStatus().value("error").toString()
                == "login_invalidated" &&
            !Settings::HasActivePsnOperation(),
            "Logout invalidates an outstanding browser login");
    }
#endif

    return ok;
}

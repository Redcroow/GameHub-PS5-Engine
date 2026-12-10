// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#pragma once

#include <ps5registrationservice.h>
#include <settings.h>
#include <host.h>

#include <QCoreApplication>
#include <QEvent>
#include <QDateTime>

#include <cstdio>
#include <cstring>

namespace GameHubRegistrationTest
{
struct FakeNative
{
    inline static ChiakiRegistCb callback = nullptr;
    inline static void *user = nullptr;

    inline static int starts = 0;
    inline static int stops = 0;
    inline static int finishes = 0;

    inline static bool fail_start = false;
    inline static bool valid_input = false;

    static ChiakiErrorCode Start(
        ChiakiRegist *,
        ChiakiLog *,
        const ChiakiRegistInfo *info,
        ChiakiRegistCb cb,
        void *context)
    {
        ++starts;

        if(fail_start)
            return CHIAKI_ERR_UNKNOWN;

        callback = cb;
        user = context;

        valid_input =
            info->target == CHIAKI_TARGET_PS5_1 &&
            !info->broadcast &&
            info->pin == 1234567 &&
            info->console_pin == 0 &&
            info->psn_online_id == nullptr &&
            info->psn_account_id[0] == 1 &&
            info->holepunch_info == nullptr &&
            info->rudp == nullptr &&
            std::strcmp(info->host, "192.0.2.10") == 0;

        return CHIAKI_ERR_SUCCESS;
    }

    static void Stop(ChiakiRegist *)
    {
        ++stops;
    }

    static void Finish(ChiakiRegist *)
    {
        ++finishes;
        callback = nullptr;
        user = nullptr;
    }

    static void Emit(
        ChiakiRegistEventType type,
        ChiakiRegisteredHost *host = nullptr)
    {
        ChiakiRegistEvent event{};

        event.type = type;
        event.registered_host = host;

        callback(&event, user);
    }
};
}

inline bool TestGameHubPs5Registration(Settings &settings)
{
    using GameHub::Ps5RegistrationService;
    using GameHubRegistrationTest::FakeNative;

    bool ok = true;

    const auto check = [&](bool result, const char *name) {
        std::printf(
            "[%s] Registration: %s\n",
            result ? "PASS" : "FAIL",
            name);

        ok &= result;
    };

    const Ps5RegistrationService::NativeOperations native{
        &FakeNative::Start,
        &FakeNative::Stop,
        &FakeNative::Finish
    };

    Ps5RegistrationService service(settings, native);

    const QString id = QStringLiteral("020000000001");
    const QString address = QStringLiteral("192.0.2.10");
    const QString pin = QStringLiteral("01234567");

    const auto phase = [&] {
        return service.GetStatus().value("phase").toString();
    };

    const auto error = [&] {
        return service.GetStatus().value("error").toString();
    };

    const auto drain = [&] {
        QCoreApplication::sendPostedEvents(
            &service, QEvent::MetaCall);
    };

    check(
        phase() == "idle" &&
        service.GetStatus().size() == 3,
        "Initial status contains public fields only");

    check(
        !service.Begin("invalid", address, pin) &&
        error() == "invalid_console",
        "Invalid console identity rejected");

    check(
        !service.Begin(id, address, "1234567") &&
        !service.Begin(id, address, "abcdefgh") &&
        !service.Begin(id, address, "123456789"),
        "Only eight ASCII digits accepted");

    check(
        !service.Begin(id, "example.invalid", pin) &&
        !service.Begin(id, "127.0.0.1", pin),
        "Invalid local destination rejected");

    check(
        !service.Begin(id, address, pin) &&
        error() == "psn_account_required" &&
        FakeNative::starts == 0,
        "Registration requires stored PSN identity");

    const PsnCredentials credentials{
        "FAKE_PSN_REGISTRATION_ACCESS",
        "FAKE_PSN_REGISTRATION_REFRESH",
        QDateTime::currentDateTime()
            .addSecs(3600).toString(settings.GetTimeFormat()),
        "AQAAAAAAAAA="
    };

    if(!settings.StorePsnCredentials(credentials))
    {
        check(false, "Store isolated test credentials");
        return false;
    }

    FakeNative::fail_start = true;

    check(
        !service.Begin(id, address, pin) &&
        error() == "registration_start_failed" &&
        !Settings::HasActivePsnOperation() &&
        FakeNative::finishes == 0,
        "Native startup failure releases operation lock");

    FakeNative::fail_start = false;

    if(!service.Begin(id, address, pin))
    {
        check(false, "Start simulated registration");
        return false;
    }

    check(
        FakeNative::valid_input &&
        phase() == "registering" &&
        Settings::IsPsnOperationOwner(&service),
        "Native parameters and leading-zero PIN handled");

    check(
        !service.Begin(id, address, pin),
        "Concurrent registration refused");

    check(
        service.Cancel() &&
        !service.Cancel() &&
        phase() == "cancelling" &&
        FakeNative::stops == 1,
        "Cancellation requests native stop exactly once");

    ChiakiRegisteredHost raw{};

    raw.target = CHIAKI_TARGET_PS5_1;

    const auto mac = QByteArray::fromHex(id.toLatin1());

    std::memcpy(raw.server_mac, mac.constData(), 6);

    const char nickname[] = "GameHub Test PS5";

    std::memcpy(
        raw.server_nickname,
        nickname,
        sizeof(nickname));

    std::memset(raw.rp_regist_key, 0x41,
                sizeof(raw.rp_regist_key));

    std::memset(raw.rp_key, 0x42,
                sizeof(raw.rp_key));

    FakeNative::Emit(
        CHIAKI_REGIST_EVENT_TYPE_FINISHED_SUCCESS, &raw);

    drain();

    check(
        phase() == "cancelled" &&
        !Settings::HasActivePsnOperation() &&
        settings.GetRegisteredHosts().isEmpty() &&
        FakeNative::finishes == 1,
        "Late success after cancellation cannot store keys");

    if(!service.Begin(id, address, pin))
        return false;

    auto wrong_host = raw;

    wrong_host.server_mac[5] = 2;

    FakeNative::Emit(
        CHIAKI_REGIST_EVENT_TYPE_FINISHED_SUCCESS,
        &wrong_host);

    drain();

    check(
        phase() == "failed" &&
        error() == "console_identity_mismatch" &&
        settings.GetRegisteredHosts().isEmpty(),
        "Response from another console rejected");

    if(!service.Begin(id, address, pin))
        return false;

    FakeNative::Emit(
        CHIAKI_REGIST_EVENT_TYPE_FINISHED_FAILED);

    drain();

    check(
        phase() == "failed" &&
        error() == "registration_failed" &&
        !Settings::HasActivePsnOperation(),
        "Native registration failure handled");

    if(!service.Begin(id, address, pin))
        return false;

    FakeNative::Emit(
        CHIAKI_REGIST_EVENT_TYPE_FINISHED_SUCCESS, &raw);

    drain();

    const HostMAC expected(raw.server_mac);

    check(
        phase() == "succeeded" &&
        settings.GetRegisteredHosts().size() == 1 &&
        settings.GetRegisteredHostRegistered(expected) &&
        !Settings::HasActivePsnOperation(),
        "Successful registration persisted");

    {
        Settings reopened(QString{});

        check(
            reopened.GetRegisteredHostRegistered(expected),
            "Registered console survives settings reload");
    }

    check(
        !service.Begin(id, address, pin) &&
        error() == "already_registered",
        "Existing association cannot be overwritten");

    check(
        settings.RemoveRegisteredHost(expected) &&
        settings.ClearPsnCredentials() &&
        settings.GetRegisteredHosts().isEmpty(),
        "Isolated fixture removed");

    check(
        FakeNative::finishes == FakeNative::starts - 1,
        "Every successful native start has one cleanup");

    return ok;
}

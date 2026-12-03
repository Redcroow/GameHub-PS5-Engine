// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include <securestorage.h>

#include <QCoreApplication>
#include <QTemporaryDir>
#include <QFile>
#include <QFileInfo>
#include <QDir>

#include <cstdio>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

using namespace GameHub;

static bool Check(bool condition, const char *description)
{
    std::printf(
        "[%s] %s\n",
        condition ? "OK" : "FAIL",
        description);

    return condition;
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    QTemporaryDir directory;

    if(!directory.isValid())
        return 1;

    const QString root = directory.filePath("secrets");

    SecureStorage storage(root);

    const QString key = QStringLiteral("psn-test");
    const QByteArray secret("FAKE_GAMEHUB_SECRET_123456789");

    using Status = SecureStorageStatus;

    bool ok = true;

    ok &= Check(
        storage.Store("../escape", secret)
            == Status::InvalidArgument,
        "Path traversal rejected");

    ok &= Check(
        storage.Store(key, QByteArray())
            == Status::InvalidArgument,
        "Empty secret rejected");

    ok &= Check(
        storage.Store(key, QByteArray(65537, 'x'))
            == Status::InvalidArgument,
        "Oversized secret rejected");

    SecureStorage invalid("relative-path");

    ok &= Check(
        invalid.Store(key, secret)
            == Status::InvalidArgument,
        "Relative storage path rejected");

#ifdef Q_OS_WIN

    ok &= Check(
        storage.Read(key).status == Status::NotFound,
        "Missing secret detected");

    ok &= Check(
        storage.Store(key, secret) == Status::Ok,
        "Secret encrypted and stored");

    auto result = storage.Read(key);

    ok &= Check(
        result.status == Status::Ok &&
        result.data == secret,
        "Secret decrypted correctly");

    const QString path =
        QDir(root).filePath("secret-psn-test.bin");

    QFile file(path);
    QByteArray encrypted;

    if(file.open(QIODevice::ReadOnly))
    {
        encrypted = file.readAll();
        file.close();
    }

    ok &= Check(
        !encrypted.isEmpty() &&
        encrypted != secret &&
        !encrypted.contains(secret),
        "No plaintext secret in stored file");

    // Simulate a file locked by another consumer.
    const auto native_path =
        QDir::toNativeSeparators(path).toStdWString();

    HANDLE locked = CreateFileW(
        native_path.c_str(),
        GENERIC_READ,
        0,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);

    ok &= Check(
        locked != INVALID_HANDLE_VALUE,
        "Exclusive file lock acquired");

    if(locked != INVALID_HANDLE_VALUE)
    {
        result = storage.Read(key);

        ok &= Check(
            result.status == Status::IoError &&
            result.data.isEmpty(),
            "Locked secret reported as inaccessible");

        ok &= Check(
            storage.Remove(key) == Status::IoError,
            "Failed deletion not reported as successful");

        CloseHandle(locked);
    }

    result = storage.Read(key);

    ok &= Check(
        result.status == Status::Ok &&
        result.data == secret,
        "Secret preserved after failed deletion");

    SecureStorage reopened(root);

    result = reopened.Read(key);

    ok &= Check(
        result.status == Status::Ok &&
        result.data == secret,
        "Secret persists across storage instances");

    const QString swapped =
        QDir(root).filePath("secret-other-test.bin");

    ok &= Check(
        QFile::copy(path, swapped),
        "Encrypted record copied for context test");

    result = storage.Read("other-test");

    ok &= Check(
        result.status == Status::CryptoError &&
        result.data.isEmpty(),
        "Encrypted record cannot change logical key");

    const QByteArray replacement("FAKE_REPLACEMENT_SECRET");

    ok &= Check(
        storage.Store(key, replacement) == Status::Ok,
        "Secret replaced");

    result = storage.Read(key);

    ok &= Check(
        result.status == Status::Ok &&
        result.data == replacement,
        "Replacement readable");

    ok &= Check(
        storage.Store(key, QByteArray()) == Status::InvalidArgument,
        "Invalid replacement rejected");

    result = storage.Read(key);

    ok &= Check(
        result.status == Status::Ok &&
        result.data == replacement,
        "Existing secret preserved after invalid replacement");

    QFile corrupted(path);

    bool corrupted_written =
        corrupted.open(QIODevice::WriteOnly | QIODevice::Truncate);

    if(corrupted_written)
    {
        corrupted_written = corrupted.write("invalid", 7) == 7;
        corrupted.close();
    }

    ok &= Check(
        corrupted_written,
        "Invalid encrypted record prepared");

    result = storage.Read(key);

    ok &= Check(
        result.status == Status::CryptoError &&
        result.data.isEmpty(),
        "Invalid encrypted record rejected");

    ok &= Check(
        storage.Remove(key) == Status::Ok &&
        !QFileInfo::exists(path),
        "Secret file removed");

    ok &= Check(
        storage.Read(key).status == Status::NotFound,
        "Removed secret unavailable");

    ok &= Check(
        storage.Remove(key) == Status::Ok,
        "Repeated removal is safe");

    ok &= Check(
        storage.Remove("other-test") == Status::Ok,
        "Copied test record removed");

#else

    ok &= Check(
        storage.Store(key, secret) == Status::Unavailable,
        "Unsupported platform refuses storage");

    ok &= Check(
        storage.Read(key).status == Status::Unavailable,
        "Unsupported platform refuses reading");

    ok &= Check(
        storage.Remove(key) == Status::Unavailable,
        "Unsupported platform reports unavailable removal");

    ok &= Check(
        !QFileInfo::exists(root),
        "No plaintext fallback created");

#endif

    return ok ? 0 : 1;
}

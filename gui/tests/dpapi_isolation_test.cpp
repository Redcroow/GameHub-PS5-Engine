// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include <securestorage.h>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <cstdio>

using namespace GameHub;

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const auto args = app.arguments();

    if(args.size() != 4)
        return 2;

    const QString mode = args.at(1);
    const QString directory = args.at(2);
    const QString key = args.at(3);

    if(!QDir::isAbsolutePath(directory) ||
       (key != "owner-a" && key != "owner-b"))
        return 2;

    const QByteArray secret =
        QByteArray("FAKE_DPAPI_ISOLATION_") + key.toUtf8();

    const QString path = QDir(directory).filePath(
        "secret-" + key + ".bin");

    SecureStorage storage(directory);

    if(mode == "store")
    {
        if(QFileInfo::exists(path))
        {
            std::puts("[FAIL] Test file already exists");
            return 1;
        }

        if(storage.Store(key, secret) != SecureStorageStatus::Ok)
        {
            std::puts("[FAIL] Encrypted storage failed");
            return 1;
        }

        std::puts("[OK] Test secret encrypted");
    }

    QFile file(path);

    if(!file.open(QIODevice::ReadOnly))
    {
        std::puts("[FAIL] Encrypted file cannot be accessed");
        return 1;
    }

    const QByteArray encrypted = file.readAll();
    file.close();

    if(encrypted.isEmpty() || encrypted.contains(secret))
    {
        std::puts("[FAIL] Invalid encrypted file");
        return 1;
    }

    std::puts("[OK] Encrypted file accessible, no plaintext");

    const auto result = storage.Read(key);

    bool ok = false;

    if(mode == "store" || mode == "own")
    {
        ok = result.status == SecureStorageStatus::Ok &&
             result.data == secret;

        std::puts(ok
            ? "[OK] Owner can decrypt secret"
            : "[FAIL] Owner cannot decrypt secret");
    }
    else if(mode == "foreign")
    {
        ok = result.status == SecureStorageStatus::CryptoError &&
             result.data.isEmpty();

        std::puts(ok
            ? "[OK] Foreign Windows account cannot decrypt secret"
            : "[FAIL] Account isolation not confirmed");
    }

    return ok ? 0 : 1;
}

// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#ifndef GAMEHUB_SECURESTORAGE_H
#define GAMEHUB_SECURESTORAGE_H

#include <QByteArray>
#include <QString>

namespace GameHub
{

enum class SecureStorageStatus
{
    Ok,
    NotFound,
    InvalidArgument,
    Unavailable,
    CryptoError,
    IoError
};

struct SecureStorageReadResult
{
    SecureStorageStatus status;
    QByteArray data;
};

class SecureStorage
{
public:
    explicit SecureStorage(const QString &directory);

    SecureStorageStatus Store(
        const QString &key,
        const QByteArray &data) const;

    SecureStorageReadResult Read(
        const QString &key) const;

    SecureStorageStatus Remove(
        const QString &key) const;

private:
    QString directory;

    QString PathFor(const QString &key) const;
};

}

#endif

// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include <securestorage.h>

#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QRegularExpression>

#ifdef Q_OS_WIN
#include <windows.h>
#include <wincrypt.h>
#endif

namespace GameHub
{

static constexpr qsizetype MaxSecretSize = 64 * 1024;
static constexpr qsizetype MaxEncryptedSize = 1024 * 1024;

SecureStorage::SecureStorage(const QString &directory)
{
    if(!directory.isEmpty() && QDir::isAbsolutePath(directory))
        this->directory = QDir::cleanPath(directory);
}

QString SecureStorage::PathFor(const QString &key) const
{
    static const QRegularExpression valid_key(
        QStringLiteral("\\A[a-z0-9][a-z0-9_-]{0,127}\\z"));

    if(directory.isEmpty() || !valid_key.match(key).hasMatch())
        return {};

    return QDir(directory).filePath(
        QStringLiteral("secret-") + key + QStringLiteral(".bin"));
}

#ifdef Q_OS_WIN

static bool IsMissingFileError(DWORD error)
{
    return error == ERROR_FILE_NOT_FOUND ||
           error == ERROR_PATH_NOT_FOUND;
}

// Release DPAPI-owned memory and clear its contents first.
struct DpapiOutput
{
    DATA_BLOB blob{};

    ~DpapiOutput()
    {
        if(blob.pbData)
        {
            SecureZeroMemory(blob.pbData, blob.cbData);
            LocalFree(blob.pbData);
        }
    }

    DpapiOutput() = default;
    DpapiOutput(const DpapiOutput &) = delete;
    DpapiOutput &operator=(const DpapiOutput &) = delete;
};

static DATA_BLOB MakeBlob(const QByteArray &data)
{
    DATA_BLOB blob{};

    blob.cbData = static_cast<DWORD>(data.size());
    blob.pbData = reinterpret_cast<BYTE *>(
        const_cast<char *>(data.constData()));

    return blob;
}

// Bind encrypted data to its logical record name.
// This is context binding, not a secret encryption key.
static QByteArray RecordContext(const QString &key)
{
    return QByteArray("GameHub/PS5Engine/SecureStorage/v1/")
        + key.toUtf8();
}

#endif

SecureStorageStatus SecureStorage::Store(
    const QString &key, const QByteArray &data) const
{
    const QString path = PathFor(key);

    if(path.isEmpty() || data.isEmpty() ||
       data.size() > MaxSecretSize)
        return SecureStorageStatus::InvalidArgument;

#ifdef Q_OS_WIN

    const QByteArray context = RecordContext(key);

    DATA_BLOB input = MakeBlob(data);
    DATA_BLOB entropy = MakeBlob(context);
    DpapiOutput output;

    if(!CryptProtectData(
            &input,
            L"GameHub PS5 Engine",
            &entropy,
            nullptr,
            nullptr,
            CRYPTPROTECT_UI_FORBIDDEN,
            &output.blob))
        return SecureStorageStatus::CryptoError;

    if(!output.blob.pbData ||
       output.blob.cbData == 0 ||
       output.blob.cbData > MaxEncryptedSize)
        return SecureStorageStatus::CryptoError;

    if(!QDir().mkpath(directory))
        return SecureStorageStatus::IoError;

    QSaveFile file(path);

    file.setDirectWriteFallback(false);

    if(!file.open(QIODevice::WriteOnly))
        return SecureStorageStatus::IoError;

    const qint64 size = output.blob.cbData;

    if(file.write(
            reinterpret_cast<const char *>(output.blob.pbData),
            size) != size)
    {
        file.cancelWriting();
        return SecureStorageStatus::IoError;
    }

    if(!file.commit())
        return SecureStorageStatus::IoError;

    return SecureStorageStatus::Ok;

#else

    return SecureStorageStatus::Unavailable;

#endif
}

SecureStorageReadResult SecureStorage::Read(
    const QString &key) const
{
    const QString path = PathFor(key);

    if(path.isEmpty())
        return {SecureStorageStatus::InvalidArgument, {}};

#ifdef Q_OS_WIN

    QFile file(path);

    if(!file.open(QIODevice::ReadOnly))
    {
        const auto native_path =
            QDir::toNativeSeparators(path).toStdWString();

        const DWORD attributes =
            GetFileAttributesW(native_path.c_str());

        if(attributes == INVALID_FILE_ATTRIBUTES)
        {
            const DWORD error = GetLastError();

            if(IsMissingFileError(error))
                return {SecureStorageStatus::NotFound, {}};
        }

        return {SecureStorageStatus::IoError, {}};
    }

    if(file.size() <= 0 ||
       file.size() > MaxEncryptedSize)
        return {SecureStorageStatus::CryptoError, {}};

    const QByteArray encrypted =
        file.read(MaxEncryptedSize + 1);

    if(file.error() != QFileDevice::NoError)
        return {SecureStorageStatus::IoError, {}};

    if(encrypted.isEmpty() ||
       encrypted.size() > MaxEncryptedSize)
        return {SecureStorageStatus::CryptoError, {}};

    const QByteArray context = RecordContext(key);

    DATA_BLOB input = MakeBlob(encrypted);
    DATA_BLOB entropy = MakeBlob(context);
    DpapiOutput output;

    if(!CryptUnprotectData(
            &input,
            nullptr,
            &entropy,
            nullptr,
            nullptr,
            CRYPTPROTECT_UI_FORBIDDEN,
            &output.blob))
        return {SecureStorageStatus::CryptoError, {}};

    if(!output.blob.pbData ||
       output.blob.cbData == 0 ||
       output.blob.cbData > MaxSecretSize)
        return {SecureStorageStatus::CryptoError, {}};

    return {
        SecureStorageStatus::Ok,
        QByteArray(
            reinterpret_cast<const char *>(output.blob.pbData),
            static_cast<qsizetype>(output.blob.cbData))
    };

#else

    return {SecureStorageStatus::Unavailable, {}};

#endif
}

SecureStorageStatus SecureStorage::Remove(
    const QString &key) const
{
    const QString path = PathFor(key);

    if(path.isEmpty())
        return SecureStorageStatus::InvalidArgument;

#ifdef Q_OS_WIN

    const auto native_path =
        QDir::toNativeSeparators(path).toStdWString();

    if(DeleteFileW(native_path.c_str()))
        return SecureStorageStatus::Ok;

    const DWORD error = GetLastError();

    return IsMissingFileError(error)
        ? SecureStorageStatus::Ok
        : SecureStorageStatus::IoError;

#else

    return SecureStorageStatus::Unavailable;

#endif
}

}

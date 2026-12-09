// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#pragma once

#include <QUrl>
#include <QUrlQuery>
#include <QList>
#include <QPair>

namespace GameHub
{
inline QString EncodePsnForm(
    const QList<QPair<QString, QString>> &fields)
{
    QByteArray result;

    for(const auto &field : fields)
    {
        if(!result.isEmpty())
            result.append('&');

        result.append(QUrl::toPercentEncoding(field.first));
        result.append('=');
        result.append(QUrl::toPercentEncoding(field.second));
    }

    result.replace("%20", "+");
    return QString::fromLatin1(result);
}

enum class PsnRedirectResult
{
    Invalid,
    Denied,
    Accepted
};

inline PsnRedirectResult ParsePsnRedirect(
    const QByteArray &raw,
    const QUrl &expected,
    const QString &state,
    QString &code)
{
    code.clear();

    if(raw.isEmpty() || raw.size() > 4096 || state.isEmpty())
        return PsnRedirectResult::Invalid;

    const QUrl url = QUrl::fromEncoded(raw, QUrl::StrictMode);

    if(!url.isValid() ||
       url.scheme() != QStringLiteral("https") ||
       url.authority(QUrl::FullyEncoded) !=
           expected.authority(QUrl::FullyEncoded) ||
       url.path(QUrl::FullyEncoded) !=
           expected.path(QUrl::FullyEncoded) ||
       url.hasFragment())
        return PsnRedirectResult::Invalid;

    QString returned_state;
    QString returned_code;
    QString returned_error;

    int states = 0;
    int codes = 0;
    int errors = 0;

    const auto items =
        QUrlQuery(url).queryItems(QUrl::FullyDecoded);

    for(const auto &item : items)
    {
        if(item.first == QStringLiteral("state"))
        {
            ++states;
            returned_state = item.second;
        }
        else if(item.first == QStringLiteral("code"))
        {
            ++codes;
            returned_code = item.second;
        }
        else if(item.first == QStringLiteral("error"))
        {
            ++errors;
            returned_error = item.second;
        }
    }

    if(states != 1 || returned_state != state)
        return PsnRedirectResult::Invalid;

    if(errors == 1 && codes == 0 &&
       !returned_error.isEmpty())
        return PsnRedirectResult::Denied;

    if(errors != 0 || codes != 1 ||
       returned_code.isEmpty() ||
       returned_code.size() > 2048)
        return PsnRedirectResult::Invalid;

    for(const QChar character : returned_code)
    {
        const auto value = character.unicode();

        if(value < 0x21 || value > 0x7e)
            return PsnRedirectResult::Invalid;
    }

    code = returned_code;
    return PsnRedirectResult::Accepted;
}
}

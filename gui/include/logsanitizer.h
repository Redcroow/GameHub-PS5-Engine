// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#ifndef GAMEHUB_LOGSANITIZER_H
#define GAMEHUB_LOGSANITIZER_H

#include <QString>

namespace GameHub
{
    // Redact sensitive information before logging.
    QString SanitizeLogMessage(const QString &msg);
}

#endif // GAMEHUB_LOGSANITIZER_H

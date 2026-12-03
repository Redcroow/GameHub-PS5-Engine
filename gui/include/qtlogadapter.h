// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#ifndef GAMEHUB_QTLOGADAPTER_H
#define GAMEHUB_QTLOGADAPTER_H

#include <chiaki/log.h>

namespace GameHub
{
    // Install after the native filter, before QApplication.
    void InstallQtLogAdapter();

    // Detach the destination before destroying its owner.
    void SetQtLogDestination(ChiakiLog *destination);
}

#endif

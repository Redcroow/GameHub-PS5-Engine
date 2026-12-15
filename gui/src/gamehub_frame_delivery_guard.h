#pragma once

#include <QPointer>
#include <QAtomicInteger>

namespace GameHub
{

// Must be called on the backend's owning GUI thread.
template<typename Backend>
bool isCurrentFrameDelivery(
    const QPointer<Backend> &backend,
    QAtomicInteger<quint64> Backend::*generation,
    quint64 expected) noexcept
{
    const auto *target = backend.data();

    return target &&
           (target->*generation).loadAcquire() == expected;
}

}

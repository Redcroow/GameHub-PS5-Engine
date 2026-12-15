#pragma once

#include <QObject>
#include <QMetaObject>
#include <QCoreApplication>
#include <QPointer>
#include <QThread>
#include <functional>
#include <utility>

namespace GameHub
{

// Must be called from the application GUI thread.
// The application must outlive the render worker.
inline bool postSessionRenderBarrier(
    QObject *render_context,
    QObject *gui_context,
    std::function<void()> completion)
{
    auto *dispatcher = QCoreApplication::instance();

    if (!dispatcher || !render_context ||
        !gui_context || !completion)
        return false;

    if (QThread::currentThread() != dispatcher->thread() ||
        gui_context->thread() != dispatcher->thread())
        return false;

    const QPointer<QObject> target(gui_context);

    return QMetaObject::invokeMethod(
        render_context,
        [dispatcher, target,
         completion = std::move(completion)]() mutable {

            QMetaObject::invokeMethod(
                dispatcher,
                [target,
                 completion = std::move(completion)]() mutable {

                    if (!target)
                        return;

                    completion();
                },
                Qt::QueuedConnection);
        },
        Qt::QueuedConnection);
}

}

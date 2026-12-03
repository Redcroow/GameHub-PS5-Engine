// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include <logsanitizer.h>
#include <qtlogadapter.h>
#include <QtLogging>
#include <mutex>
#include <cstdio>
#include <QRegularExpression>
#include <QByteArray>
#include <QMutex>
#include <QMutexLocker>
#include <QScopedValueRollback>

#include <chiaki/log.h>

namespace GameHub
{

// Heap-allocated regexes that intentionally outlive static destruction,
// preventing use-after-free when background threads (e.g. takion) log
// while the process is shutting down.
static const QRegularExpression &sanitize_ipv4_re()
{
	static const auto *re = new QRegularExpression(
		R"(\b(?:(?:25[0-5]|2[0-4]\d|1\d\d|[1-9]?\d)\.){3}(?:25[0-5]|2[0-4]\d|1\d\d|[1-9]?\d)\b)");
	return *re;
}
static const QRegularExpression &sanitize_ipv6_re()
{
	static const auto *re = new QRegularExpression(
		R"((?<![0-9A-Za-z])\[?(?:(?:[0-9A-Fa-f]{1,4}:){3,7}[0-9A-Fa-f]{1,4}|(?:[0-9A-Fa-f]{0,4}:){0,7}::(?:[0-9A-Fa-f]{0,4}:){0,7}[0-9A-Fa-f]{0,4})\]?(?![0-9A-Za-z]))");
	return *re;
}
static const QRegularExpression &sanitize_labeled_secret_re()
{
	static const auto *re = new QRegularExpression(
		R"((((?:console|host|server|session|account|psn|public|remote)\s+(?:id|ip|address)|duid)\s*:\s*)([^\s,;]+))",
		QRegularExpression::CaseInsensitiveOption);
	return *re;
}
static const QRegularExpression &sanitize_session_id_token_re()
{
	static const auto *re = new QRegularExpression(
		R"((session\s+id\s+)([A-Za-z0-9+/=_-]{8,}))",
		QRegularExpression::CaseInsensitiveOption);
	return *re;
}
static const QRegularExpression &sanitize_uuid_re()
{
	static const auto *re = new QRegularExpression(
		R"(\b[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[1-5][0-9a-fA-F]{3}-[89abAB][0-9a-fA-F]{3}-[0-9a-fA-F]{12}\b)");
	return *re;
}
static const QRegularExpression &sanitize_long_hex_re()
{
	static const auto *re = new QRegularExpression(
		R"(\b[a-fA-F0-9]{16,}\b)");
	return *re;
}
static const QRegularExpression &sanitize_account_id_re()
{
	static const auto *re = new QRegularExpression(
		R"((account(?:_id)?\s*=\s*)([^\s,;]+))", QRegularExpression::CaseInsensitiveOption);
	return *re;
}
static const QRegularExpression &sanitize_duid_re()
{
	static const auto *re = new QRegularExpression(
		R"((duid\s*=\s*)([^\s,;]+))", QRegularExpression::CaseInsensitiveOption);
	return *re;
}
static const QRegularExpression &sanitize_session_id_eq_re()
{
	static const auto *re = new QRegularExpression(
		R"((session\s+id\s*=\s*)([^\s,;]+))", QRegularExpression::CaseInsensitiveOption);
	return *re;
}

static const QRegularExpression &sanitize_credentials_re()
{
    static const auto *re = new QRegularExpression(
        R"gh(((?<![A-Za-z0-9_])["']?(?:authorization|proxy[ _-]*authorization|(?:psn[ _-]*)?(?:access[ _-]*token|refresh[ _-]*token|auth[ _-]*token)|(?:psn|oauth)[ _-]*token|rp[ _-]*regist(?:ration)?[ _-]*key|rp[ _-]*key|ap[ _-]*key|(?:console[ _-]*|login[ _-]*|regist(?:ration)?[ _-]*)?pin|(?:psn[ _-]*)?account[ _-]*id|password|client[ _-]*secret|authorization[ _-]*code|redirect[ _-]*code)["']?[ \t]*[:=][ \t]*|\bBearer[ \t]+)[^\r\n]+)gh",
        QRegularExpression::CaseInsensitiveOption);
    return *re;
}

QString SanitizeLogMessage(const QString &msg)
{
    // Prevent recursive sanitization on the same thread.
    static thread_local bool sanitizing = false;

    if(sanitizing)
        return QStringLiteral("[Log message suppressed]");

    QScopedValueRollback<bool> guard(sanitizing, true);

    // Keep the mutex alive during process shutdown.
    static auto *mutex = new QMutex;
    QMutexLocker lock(mutex);

	QString sanitized = msg;

    // Redact credential fields before generic identifiers.
    sanitized.replace(
        sanitize_credentials_re(),
        QStringLiteral("\\1<redacted>")
    );

	sanitized.replace(sanitize_ipv4_re(), QStringLiteral("<redacted-ipv4>"));
	sanitized.replace(sanitize_ipv6_re(), QStringLiteral("<redacted-ipv6>"));
	sanitized.replace(sanitize_labeled_secret_re(), QStringLiteral("\\1<redacted>"));
	sanitized.replace(sanitize_account_id_re(), QStringLiteral("\\1<redacted>"));
	sanitized.replace(sanitize_duid_re(), QStringLiteral("\\1<redacted>"));
	sanitized.replace(sanitize_session_id_eq_re(), QStringLiteral("\\1<redacted>"));
	sanitized.replace(sanitize_session_id_token_re(), QStringLiteral("\\1<redacted>"));
	sanitized.replace(sanitize_uuid_re(), QStringLiteral("<redacted-uuid>"));

	// Catch unlabeled long hex identifiers, which commonly occur in console IDs and device UIDs.
	sanitized.replace(sanitize_long_hex_re(), QStringLiteral("<redacted-hex>"));

	return sanitized;
}


// Prevent Qt logging from re-entering a native log destination.
static thread_local bool native_log_forwarding = false;

// Native C-to-C++ logging bridge.
static void NativeLogFilter(
    ChiakiLogLevel level,
    const char *msg,
    ChiakiLogCb destination,
    void *user
) noexcept
{
    if(!msg || !destination)
        return;

    try
    {
        QScopedValueRollback<bool> forwarding_guard(
            native_log_forwarding, true);

        const QByteArray sanitized =
            SanitizeLogMessage(
                QString::fromUtf8(msg)
            ).toUtf8();

        // Sanitization has completed and its lock
        // has been released before forwarding.
        destination(
            level,
            sanitized.constData(),
            user
        );
    }
    catch(...)
    {
        // Fail closed: never forward the original message.
        // Do not log recursively from this error handler.
    }
}

bool InstallNativeLogFilter() noexcept
{
    try
    {
        // Validate every existing sanitization rule before
        // enabling native logging.
        const QRegularExpression *rules[] = {
            &sanitize_credentials_re(),
            &sanitize_ipv4_re(),
            &sanitize_ipv6_re(),
            &sanitize_labeled_secret_re(),
            &sanitize_account_id_re(),
            &sanitize_duid_re(),
            &sanitize_session_id_eq_re(),
            &sanitize_session_id_token_re(),
            &sanitize_uuid_re(),
            &sanitize_long_hex_re()
        };

        for(const auto *rule : rules)
        {
            if(!rule->isValid())
                return false;
        }

        return chiaki_log_install_filter(
            NativeLogFilter
        );
    }
    catch(...)
    {
        return false;
    }
}


struct QtLogRoute
{
    QMutex mutex;
    ChiakiLog *destination = nullptr;
};

static QtLogRoute &GetQtLogRoute()
{
    // Keep the routing state alive until process termination.
    static auto *route = new QtLogRoute;
    return *route;
}

static void QtLogHandler(
    QtMsgType type,
    const QMessageLogContext &context,
    const QString &msg
) noexcept
{
    (void)context;

    static thread_local bool handling = false;

    if(handling || native_log_forwarding)
    {
        if(type == QtFatalMsg)
            std::fputs("Fatal Qt error.\n", stderr);
        return;
    }

    QScopedValueRollback<bool> guard(handling, true);

    try
    {
        ChiakiLogLevel level;

        switch(type)
        {
        case QtDebugMsg:
            level = CHIAKI_LOG_DEBUG;
            break;
        case QtInfoMsg:
            level = CHIAKI_LOG_INFO;
            break;
        case QtWarningMsg:
            level = CHIAKI_LOG_WARNING;
            break;
        case QtCriticalMsg:
        case QtFatalMsg:
            level = CHIAKI_LOG_ERROR;
            break;
        default:
            return;
        }

        const QByteArray utf8 = msg.toUtf8();

        auto &route = GetQtLogRoute();

        // Avoid blocking on another logging thread.
        std::unique_lock<QMutex> lock(
            route.mutex, std::try_to_lock);

        ChiakiLog *destination =
            lock.owns_lock() && type != QtFatalMsg
                ? route.destination
                : nullptr;

        // Both destinations pass through the native filter.
        chiaki_log(
            destination, level, "[Qt] %s", utf8.constData());

        if(type == QtFatalMsg)
            std::fflush(stdout);
    }
    catch(...)
    {
        // Never forward the original message on failure.
        if(type == QtFatalMsg)
            std::fputs("Fatal Qt error.\n", stderr);
    }
}

void InstallQtLogAdapter()
{
    GetQtLogRoute();
    qInstallMessageHandler(QtLogHandler);
}

void SetQtLogDestination(ChiakiLog *destination)
{
    auto &route = GetQtLogRoute();
    QMutexLocker lock(&route.mutex);
    route.destination = destination;
}

} // namespace GameHub

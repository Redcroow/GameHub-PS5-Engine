// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#include <psnremotematching.h>
#include <cstdio>

using namespace GameHub;
int main()
{
    const QString id = QStringLiteral("112233445566");
    const QString other = QStringLiteral("112233445577");
    const QByteArray a(32, 'a'), b(32, 'b');
    const QList<LocalConsoleIdentity> local{{id, "Console"}};
    int failures = 0;
    const auto check = [&](bool ok, const char *label) {
        std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", label);
        if(!ok) ++failures;
    };
    check(RemoteCandidates(local, {{a, "Console", true}}).value(id) == a, "unique exact name candidate");
    check(RemoteCandidates(local, {}).isEmpty(), "empty device list");
    check(RemoteCandidates({}, {{a, "Console", true}}).isEmpty(), "no registered console");
    check(RemoteCandidates(local, {{a, "Other", true}}).isEmpty(), "different name");
    check(RemoteCandidates(local, {{a, "console", true}}).isEmpty(), "no fuzzy match");
    check(RemoteCandidates(local, {{a, "Console", false}}).isEmpty(), "disabled device");
    check(RemoteCandidates(local, {{a, "Console", true}, {b, "Console", true}}).isEmpty(), "duplicate remote name");
    check(RemoteCandidates(local, {{a, "Console", true}, {b, "Console", false}}).isEmpty(), "disabled duplicate still ambiguous");
    check(RemoteCandidates({{id, "Console"}, {other, "Console"}}, {{a, "Console", true}}).isEmpty(), "duplicate local name");
    check(RemoteCandidates(local, {{a, "Console", true}, {a, "Other", true}}).isEmpty(), "duplicate remote UID");
    check(RemoteCandidates(local, {{QByteArray(32, '\0'), "Console", true}}).isEmpty(), "zero UID");
    check(RemoteCandidates(local, {{QByteArray(31, 'a'), "Console", true}}).isEmpty(), "invalid UID length");
    check(RemoteCandidates({{id, " "}}, {{a, " ", true}}).isEmpty(), "empty name");
    check(RemoteCandidates({{id, "Console"}, {id, "Other"}}, {{a, "Console", true}}).isEmpty(), "duplicate local ID");
    check(RemoteCandidates({{"bad", "Console"}}, {{a, "Console", true}}).isEmpty(), "invalid local ID");
    const auto two = RemoteCandidates({{id, "Console"}, {other, "Other"}}, {{a, "Console", true}, {b, "Other", true}});
    check(two.size() == 2 && two.value(id) == a && two.value(other) == b, "independent candidates");
    return failures == 0 ? 0 : 1;
}

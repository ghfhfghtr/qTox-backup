/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#include "src/net/updateversion.h"

#include <QRegularExpression>

namespace {
// 匹配 "2608.26", "v2608.26", "2608.26-3-gabcdef1", "v2608.26-3-gabcdef1"
const QRegularExpression versionRegex{QStringLiteral(R"(^v?([0-9]{4})\.([0-9]{2})(?:-[0-9]+-g[0-9a-f]+)?$)")};
} // namespace

QDebug& operator<<(QDebug& stream, const Version& version)
{
    stream.noquote() << version.toString();
    return stream.quote();
}

std::optional<Version> tagToVersion(const QString& tagName)
{
    const auto& matches = versionRegex.match(tagName.trimmed());
    if (matches.lastCapturedIndex() != 2) {
        return std::nullopt;
    }

    bool ok;
    const auto yearMonth = matches.captured(1).toInt(&ok);
    if (!ok || yearMonth < 2000) {
        return std::nullopt;
    }

    const auto sequence = matches.captured(2).toInt(&ok);
    if (!ok || sequence < 1) {
        return std::nullopt;
    }

    return Version{yearMonth, sequence};
}

bool isUpdateAvailable(const Version& current, const Version& available)
{
    return available > current;
}

bool isVersionStable(const QString& gitDescribeExact)
{
    return versionRegex.match(gitDescribeExact).hasMatch();
}

bool isBuildUpdateAvailable(const Version& current, const QString& currentBuild,
                            const Version& available, const QString& availableBuild)
{
    if (available > current) return true;
    if (!(available == current)) return false;
    static const QRegularExpression numeric(QStringLiteral("^[0-9]{10,14}$"));
    if (!numeric.match(availableBuild).hasMatch()) return false;
    bool valid = false;
    const auto local = currentBuild.toULongLong(&valid);
    return availableBuild.toULongLong() > (valid ? local : 0);
}

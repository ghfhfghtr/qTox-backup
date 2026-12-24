/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#pragma once

#include <QDebug>
#include <QString>

#include <optional>

struct Version
{
    int yearMonth;  // YYMM, e.g. 2608
    int sequence;   // NN, e.g. 01

    bool operator==(const Version& other) const
    {
        return yearMonth == other.yearMonth && sequence == other.sequence;
    }

    bool operator<(const Version& other) const
    {
        if (yearMonth < other.yearMonth) return true;
        if (yearMonth > other.yearMonth) return false;
        return sequence < other.sequence;
    }

    bool operator>(const Version& other) const
    {
        return other < *this;
    }

    QString toString() const
    {
        return QStringLiteral("%1.%2")
            .arg(yearMonth, 4, 10, QChar('0'))
            .arg(sequence, 2, 10, QChar('0'));
    }
};

QDebug& operator<<(QDebug& stream, const Version& version);

std::optional<Version> tagToVersion(const QString& tagName);

bool isUpdateAvailable(const Version& current, const Version& available);
bool isBuildUpdateAvailable(const Version& current, const QString& currentBuild,
                            const Version& available, const QString& availableBuild);

bool isVersionStable(const QString& gitDescribeExact);

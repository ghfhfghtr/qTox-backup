/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QString>

// Node directories use both "-" and "NONE" for an unavailable address.
inline QString normalizedBootstrapAddress(const QString& address)
{
    const QString value = address.trimmed();
    if (value == QLatin1String("-") || value.compare(QLatin1String("NONE"), Qt::CaseInsensitive) == 0)
        return {};
    return value;
}

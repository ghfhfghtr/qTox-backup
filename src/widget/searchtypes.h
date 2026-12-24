/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include <QDate>
#include <QRegularExpression>

#include "src/core/toxpk.h"

enum class FilterSearch
{
    None,
    Register,
    WordsOnly,
    Regular,
    RegisterAndWordsOnly,
    RegisterAndRegular
};

enum class PeriodSearch
{
    None,
    WithTheEnd,
    WithTheFirst,
    AfterDate,
    BeforeDate
};

enum class SearchDirection
{
    Up,
    Down
};

struct ParameterSearch
{
    FilterSearch filter{FilterSearch::None};
    PeriodSearch period{PeriodSearch::None};
    QDate date;
    bool isUpdate{false};

    /* ---- 分页加载：全库搜索用 ----
     * 内存窗口化之后，用户搜索期望"搜整段历史"，需要能按发送者过滤并翻页。
     * 默认值保持既有搜索（不按发送者过滤、不翻页）行为不变。 */
    /// 发送者过滤，为空表示不限
    ToxPk sender;
    /// 跳过的命中数（向前翻页搜索用）
    size_t offset = 0;

    bool operator==(const ParameterSearch& other) const
    {
        return filter == other.filter && period == other.period && date == other.date
               && sender == other.sender && offset == other.offset;
    }

    bool operator!=(const ParameterSearch& other) const
    {
        return !(*this == other);
    }
};

class SearchExtraFunctions
{
public:
    /**
     * @brief generateFilterWordsOnly generate string for filter "Whole words only" for correct
     * search phrase containing symbols "\[]/^$.|?*+(){}"
     * @param phrase for search
     * @return new phrase for search
     */
    static QString generateFilterWordsOnly(const QString& phrase)
    {
        QString filter = QRegularExpression::escape(phrase);

        const QString symbols = QStringLiteral("\\[]/^$.|?*+(){}");

        if (filter != phrase) {
            if (filter.left(1) != QLatin1String("\\")) {
                filter = QLatin1String("\\b") + filter;
            } else {
                filter = QLatin1String("(^|\\s)") + filter;
            }
            if (!symbols.contains(filter.right(1))) {
                filter += QLatin1String("\\b");
            } else {
                filter += QLatin1String("($|\\s)");
            }
        } else {
            filter = QStringLiteral("\\b%1\\b").arg(filter);
        }

        return filter;
    }
};

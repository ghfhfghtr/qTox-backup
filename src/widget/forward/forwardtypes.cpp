/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#include "forwardtypes.h"

namespace Forward {

bool Entry::isValid() const
{
    return !content.trimmed().isEmpty();
}

bool Target::isValid() const
{
    return !name.isEmpty() && (type == Type::Friend ? friendPk.isEmpty() == false : !conferenceId.isEmpty());
}

} // namespace Forward
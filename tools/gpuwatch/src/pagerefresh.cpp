// SPDX-License-Identifier: MIT
#include "pagerefresh.h"

bool PageRefresh::due(bool shown, bool presenting, bool client)
{
    if (!shown || (client && !presenting && !m_pending))
        return false;
    m_pending = false;
    return true;
}

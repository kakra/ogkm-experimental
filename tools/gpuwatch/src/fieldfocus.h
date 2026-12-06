// SPDX-License-Identifier: MIT
#pragma once

#include <QString>

class QLayout;

// A field's focus across a rebuild of the rows it sits in. Hiding the
// focus widget makes Qt pass the focus on along the tab chain, and a
// QScrollArea scrolls to wherever it lands; so the field gives it up
// first, and its successor under the same key takes it back with the
// cursor and selection where they were.
class FieldFocus
{
public:
    // Takes the focus from the field in one of the rows, if it has it.
    FieldFocus(QLayout *rows, const char *keyProperty);
    // Gives it to the line edit in the rows with the same key.
    void restore(QLayout *rows) const;

private:
    const char *m_property;
    QString m_key;
    int m_cursor = 0;
    int m_selectionStart = -1;
    int m_selectionLength = 0;
};

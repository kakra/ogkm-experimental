// SPDX-License-Identifier: MIT
#include "fieldfocus.h"

#include <algorithm>

#include <QApplication>
#include <QLayout>
#include <QLineEdit>

namespace {

bool inRows(QLayout *rows, const QWidget *w)
{
    for (int i = 0; i < rows->count(); ++i) {
        const QWidget *row = rows->itemAt(i)->widget();
        if (row && (row == w || row->isAncestorOf(w)))
            return true;
    }
    return false;
}

} // namespace

FieldFocus::FieldFocus(QLayout *rows, const char *keyProperty)
    : m_property(keyProperty)
{
    QWidget *focus = QApplication::focusWidget();
    if (!rows || !focus || !inRows(rows, focus))
        return;
    m_key = focus->property(m_property).toString();
    if (const auto *edit = qobject_cast<const QLineEdit *>(focus)) {
        m_cursor = edit->cursorPosition();
        m_selectionStart = edit->selectionStart();
        m_selectionLength = int(edit->selectedText().size());
    }
    // Losing the focus deselects: what to restore is read before.
    focus->clearFocus();
}

void FieldFocus::restore(QLayout *rows) const
{
    if (!rows || m_key.isEmpty())
        return;
    for (int i = 0; i < rows->count(); ++i) {
        QWidget *row = rows->itemAt(i)->widget();
        if (!row)
            continue;
        for (QLineEdit *edit : row->findChildren<QLineEdit *>()) {
            if (edit->property(m_property).toString() != m_key)
                continue;
            edit->setFocus(Qt::OtherFocusReason);
            const int length = int(edit->text().size());
            if (m_selectionStart >= 0 && m_selectionStart + m_selectionLength <= length) {
                // Backwards when the cursor sat at the selection's start.
                if (m_cursor == m_selectionStart)
                    edit->setSelection(m_selectionStart + m_selectionLength, -m_selectionLength);
                else
                    edit->setSelection(m_selectionStart, m_selectionLength);
            } else {
                edit->setCursorPosition(std::min(m_cursor, length));
            }
            return;
        }
    }
}

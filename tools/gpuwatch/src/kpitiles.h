// SPDX-License-Identifier: MIT
#pragma once

#include <QLayout>
#include <QWidget>

#include <vector>

#include "theme.h"

class QLabel;

// A small card with one figure: a muted label, the value in large with its
// unit, and a muted line below (e.g. the same figure over 10 s). The value
// turns to the warning colour when it is worth a look.
class KpiTile : public QWidget
{
public:
    KpiTile(const QString &label, const QString &toolTip, QWidget *parent = nullptr);
    // warn 0..1: how strongly the value shows in the warning colour (see
    // Glow), 0 neutral.
    void setValue(const QString &value, const QString &unit, const QString &detail, double warn = 0);
    // A tooltip that changes with the values, after the fixed one; rich
    // text if it starts with a tag.
    void setDetails(const QString &text);
    // The warning colour, red (Pressure) unless set.
    void setWarnColor(Category color);

protected:
    void paintEvent(QPaintEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    void applyColors();

    QLabel *m_label = nullptr;
    QLabel *m_value = nullptr;
    QLabel *m_unit = nullptr;
    QLabel *m_detail = nullptr;
    double m_warn = 0;
    Category m_warnColor = Category::Pressure;
    QString m_toolTip;
};

// Lays out widgets left to right and wraps to further rows when the width
// runs out; all items take their size hint.
class FlowLayout : public QLayout
{
public:
    explicit FlowLayout(QWidget *parent = nullptr, int spacing = 8);
    ~FlowLayout() override;

    void addItem(QLayoutItem *item) override;
    int count() const override;
    QLayoutItem *itemAt(int index) const override;
    QLayoutItem *takeAt(int index) override;
    Qt::Orientations expandingDirections() const override;
    bool hasHeightForWidth() const override;
    int heightForWidth(int width) const override;
    void setGeometry(const QRect &rect) override;
    QSize sizeHint() const override;
    QSize minimumSize() const override;

private:
    int arrange(const QRect &rect, bool apply) const;

    std::vector<QLayoutItem *> m_items;
    int m_spacing;
};

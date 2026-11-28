// SPDX-License-Identifier: MIT
#pragma once

#include <QString>
#include <QWidget>

#include <vector>

// Values next to the GPU name in the header, each a muted label and the
// value in a slightly rounded box: "Perf [P5]", "PCIe [Gen4 x16]". When
// the header gets narrow the labels go first, then the boxes; the widget
// never takes room from the name or the window buttons. Clicks pass to
// the header, which moves the window.
class HeaderBadges : public QWidget
{
public:
    explicit HeaderBadges(QWidget *parent = nullptr);

    int addBadge(const QString &label);
    // An empty value hides the badge.
    void setValue(int badge, const QString &value, const QString &toolTip = QString());

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    bool event(QEvent *event) override;

private:
    struct Badge
    {
        QString label, value, toolTip;
        double x = 0, width = 0;
    };
    enum class Mode { Full, Values, None };

    double totalWidth(Mode mode) const;
    Mode mode() const;
    void place(Mode mode);

    std::vector<Badge> m_badges;
};

// SPDX-License-Identifier: MIT
#pragma once

#include <QColor>
#include <QFrame>
#include <QPainter>
#include <QStringList>

#include <vector>

#include "theme.h"

class ChartWidget;
class QGridLayout;
class QLabel;

namespace sensorcard {
class ValueBlock;
}

// A card of the overview: colored title, source, current value and a chart.
// A card with two series shows both values side by side, each under a
// small key (line swatch and short name): the first at the right edge,
// where single cards have their value, the second left of it in the same
// size, as one group with a fixed gap.
// The header has the same height either way.
class SensorCard : public QFrame
{
    Q_OBJECT

public:
    SensorCard(const QString &title, const QString &source, Category color,
               QWidget *parent = nullptr);

    ChartWidget *chart() const { return m_chart; }
    void setValue(const QString &value, const QString &unit);
    // The mean of the first series, e.g. "avg 10 s: 231 W", in the value's
    // tooltip.
    void setAverage(const QString &text);

    // Switches to two values with keys. tooltips may be empty.
    void setSeriesKeys(const QString &first, const QString &firstToolTip, const QString &second,
                       Category secondColor, const QString &secondToolTip);
    void setSecondValue(const QString &value, const QString &unit);
    // A third value with its key, left of the second, for the third series
    // of the chart, also on the mirrors.
    void setThirdKey(const QString &key, Category color, const QString &toolTip);
    void setThirdValue(const QString &value, const QString &unit);
    void setSecondAverage(const QString &text);
    // A small line under value 0, 1 or 2 (rich text), e.g. a limit.
    void setValueNote(int value, const QString &text);
    // Values beyond the three large ones, small in a line under them,
    // each with its key: every line of the chart gets a figure.
    struct Extra
    {
        QString key;
        Category color = Category::GpuClock;
        QString value, unit;
        bool operator==(const Extra &o) const
        {
            return key == o.key && color == o.color && value == o.value && unit == o.unit;
        }
    };
    void setExtraValues(const std::vector<Extra> &extras);
    // The figures shown: the large values and the extras, for checking
    // them against the chart's lines.
    int valueCount() const;
    // Room for values as wide as this text, so they don't shift.
    void reserveValueWidth(const QString &widest);
    bool hasTwoValues() const { return m_two; }
    QString title() const { return m_title; }
    QString source() const { return m_sourceText; }
    // The source line under the title, also on the mirrors.
    void setSource(const QString &source);
    // A small widget right of the title, e.g. a badge; not on the mirrors.
    void addTitleWidget(QWidget *widget);
    // A widget at the right end of the header, after the values, e.g.
    // mode buttons; not on the mirrors.
    void addHeaderWidget(QWidget *widget);
    Category category() const { return m_category; }
    // The colour of the category in the current colour scheme.
    QColor color() const;
    // Names of the series as in the keys; the title for a single card.
    QStringList seriesNames() const;

    // A card that shows the same values, e.g. on a detail page: it gets
    // the keys, values and averages of this one. Its chart is mirrored.
    void addMirror(SensorCard *mirror);

protected:
    void paintEvent(QPaintEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    // Category colours and the muted colour of the secondary texts, again
    // after a palette change (a colour scheme switch).
    void applyColors();

    QGridLayout *m_titleCell = nullptr;
    class QHBoxLayout *m_header = nullptr;
    QLabel *m_dot = nullptr;
    QLabel *m_source = nullptr;
    QString m_title, m_sourceText;
    Category m_category;
    bool m_two = false;
    QString m_keys[2], m_keyTips[2];
    Category m_secondColor = Category::GpuClock;
    QString m_values[2], m_units[2], m_averages[2];
    QString m_notes[3];
    std::vector<SensorCard *> m_mirrors;
    QString m_widest;
    sensorcard::ValueBlock *m_first = nullptr;
    sensorcard::ValueBlock *m_second = nullptr;
    sensorcard::ValueBlock *m_third = nullptr;
    QString m_thirdKey, m_thirdTip, m_thirdValue, m_thirdUnit;
    Category m_thirdColor = Category::Vram;
    std::vector<Extra> m_extras;
    QLabel *m_extraLabel = nullptr;
    ChartWidget *m_chart = nullptr;
};

// Paints the rounded card background with its 1 px outline on whole device
// pixels, as cards and similar panels have it.
void paintCard(QPainter &p, const QWidget *widget);

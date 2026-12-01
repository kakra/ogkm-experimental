// SPDX-License-Identifier: MIT
#include "theme.h"

#include <QVariant>
#include <QWidget>

QColor Theme::color(Category c) const
{
    //                               dark        light
    static const char *const kColors[][2] = {
        /* Power       */ {"#F6D365", "#A86A00"},
        /* Clock       */ {"#7CB8FF", "#1B64C4"},
        /* Temperature */ {"#FFA27A", "#C4501A"},
        /* Fan         */ {"#FFCFB0", "#E08A55"},
        /* Utilization */ {"#8EDFA4", "#23803F"},
        /* Memory      */ {"#C6A8FF", "#6F3FC8"},
        /* Pressure    */ {"#FF8C98", "#C42F3E"},
        /* FixHits     */ {"#6FDDD2", "#0B8278"},
        /* Bus         */ {"#D9C7A0", "#7A6A45"},
        /* ClockAlt    */ {"#FFB86B", "#C76A00"},
        /* UtilAlt     */ {"#E89BF2", "#A6329F"},
        /* FanAlt      */ {"#7FD8E6", "#0E7F93"},
        /* Frames      */ {"#DCEB7A", "#6E8500"},
    };
    return QColor(QLatin1String(kColors[int(c)][dark ? 0 : 1]));
}

Theme Theme::fromPalette(const QPalette &palette)
{
    Theme t;
    t.dark = palette.color(QPalette::Window).lightness() < 128;
    t.text = palette.color(QPalette::WindowText);
    // Not PlaceholderText: some platform themes (gtk3) leave it black on a
    // dark palette. A mix of text and window colour reads in any palette.
    const QColor window = palette.color(QPalette::Window);
    constexpr double kText = 0.55;
    t.muted = QColor::fromRgbF(float(kText * t.text.redF() + (1 - kText) * window.redF()),
                               float(kText * t.text.greenF() + (1 - kText) * window.greenF()),
                               float(kText * t.text.blueF() + (1 - kText) * window.blueF()));
    const QColor base = palette.color(QPalette::Base);
    constexpr double kFrame = 0.2;
    t.frame = QColor::fromRgbF(float(kFrame * t.text.redF() + (1 - kFrame) * base.redF()),
                               float(kFrame * t.text.greenF() + (1 - kFrame) * base.greenF()),
                               float(kFrame * t.text.blueF() + (1 - kFrame) * base.blueF()));
    if (t.dark) {
        t.inset = palette.color(QPalette::Base).darker(115);
        t.grid = QColor(255, 255, 255, 15);
        t.gridMajor = QColor(255, 255, 255, 41);
        t.bandAlpha = 0.22;
    } else {
        t.inset = palette.color(QPalette::Base).darker(102);
        t.grid = QColor(0, 0, 0, 15);
        t.gridMajor = QColor(0, 0, 0, 46);
        t.bandAlpha = 0.16;
    }
    return t;
}

QColor tintOf(const QWidget *widget)
{
    for (const QWidget *w = widget; w; w = w->parentWidget()) {
        const QVariant v = w->property("gpuwatchTint");
        if (v.isValid())
            return v.value<QColor>();
    }
    return QColor();
}

QColor tinted(const QColor &c, const QColor &tint, double strength)
{
    if (!tint.isValid())
        return c;
    const double t = tint.alphaF() * strength;
    return QColor::fromRgbF(float(c.redF() + (tint.redF() - c.redF()) * t),
                            float(c.greenF() + (tint.greenF() - c.greenF()) * t),
                            float(c.blueF() + (tint.blueF() - c.blueF()) * t), c.alphaF());
}

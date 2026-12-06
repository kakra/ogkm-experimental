// SPDX-License-Identifier: MIT
// The Settings page of gpuwatch's main window: one scrolling page with
// headed sections. A change is written and applied at once; until the
// page is left, each changed field can go back to the value it had when
// the page was entered.
#include "gpuview.h"

#include <QActionGroup>
#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>

#include "autopick.h"
#include "configlines.h"
#include "cooling.h"
#include "cpusensors.h"
#include "fieldfocus.h"
#include "frameclients.h"
#include "gpuwatch_shm.h"
#include "keepabove.h"
#include "systemfans.h"
#include "theme.h"

namespace {

QString readText(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

bool writeText(const QString &path, const QString &text)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(text.toUtf8()) >= 0;
}

// Labels in a colour of the theme, set again when the scheme changes.
enum class Tone { Muted, Later, Warning };
const char kTone[] = "gpuwatchTone";

void setTone(QLabel *label, Tone tone)
{
    label->setProperty(kTone, int(tone) + 1);
}

QString fixed(double v, int decimals)
{
    return std::isnan(v) ? QStringLiteral("–") : QString::number(v, 'f', decimals);
}

// Keys of the page's fields: "app/…" in gpuwatch.conf, "sensors/<key>"
// and "cooling/intake" in gpuwatch-sensors.conf, "layer/blacklist" in
// gpuwatch-layer.conf.
const std::string kSensors = "sensors/";
const std::string kIntake = "cooling/intake";
const char *const kSchemes[] = {"auto", "light", "dark"};
constexpr int kAnchorGap = 16;      // between the form's two parts
constexpr int kPageMargin = 24;

// Calls back when a widget changes its size.
class ResizeWatch : public QObject
{
public:
    ResizeWatch(QWidget *widget, std::function<void()> resized)
        : QObject(widget)
        , m_resized(std::move(resized))
    {
        widget->installEventFilter(this);
    }
    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() == QEvent::Resize)
            m_resized();
        return false;
    }

private:
    std::function<void()> m_resized;
};

bool startsWith(const std::string &s, const std::string &prefix)
{
    return s.compare(0, prefix.size(), prefix) == 0;
}

std::string join(const std::vector<std::string> &lines)
{
    std::string out;
    for (const std::string &line : lines)
        out += (out.empty() ? "" : "\n") + line;
    return out;
}

std::vector<std::string> split(const std::string &text)
{
    std::vector<std::string> lines;
    size_t at = 0;
    while (at < text.size()) {
        const size_t end = std::min(text.find('\n', at), text.size());
        if (end > at)
            lines.push_back(text.substr(at, end - at));
        at = end + 1;
    }
    return lines;
}

// Icons the theme has no fitting one for, drawn in black for tinting: a
// chip with its pins, and a board with a socket and slots.
QIcon drawnIcon(const QString &name)
{
    QIcon icon;
    for (int size : {16, 22, 24, 32, 48}) {
        QPixmap pm(size, size);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        p.scale(size / 16.0, size / 16.0);
        QPen pen(Qt::black, 1.2);
        p.setPen(pen);
        if (name == QLatin1String("gpuwatch-chip")) {
            p.drawRoundedRect(QRectF(4, 4, 8, 8), 1, 1);
            for (double at : {5.5, 8.0, 10.5}) {
                p.drawLine(QPointF(at, 1.5), QPointF(at, 4));
                p.drawLine(QPointF(at, 12), QPointF(at, 14.5));
                p.drawLine(QPointF(1.5, at), QPointF(4, at));
                p.drawLine(QPointF(12, at), QPointF(14.5, at));
            }
        } else {
            p.drawRoundedRect(QRectF(1.5, 2.5, 13, 11), 1, 1);
            p.setBrush(Qt::black);
            p.drawRect(QRectF(4, 5, 4, 4));
            p.drawLine(QPointF(10, 5), QPointF(10, 11));
            p.drawLine(QPointF(12, 5), QPointF(12, 11));
            p.drawLine(QPointF(4, 11), QPointF(8, 11));
        }
        p.end();
        icon.addPixmap(pm);
    }
    return icon;
}

QIcon segmentIcon(const QString &name)
{
    // The header's colour scheme icons, drawn black for tinting.
    if (name.startsWith(QLatin1String("gpuwatch-scheme-"))) {
        QIcon icon;
        for (qreal dpr : {1.0, 1.5, 2.0, 3.0})
            icon.addPixmap(schemeIcon(name.back().digitValue(), Qt::black, dpr).pixmap(QSize(16, 16), dpr));
        return icon;
    }
    return name.startsWith(QLatin1String("gpuwatch-")) ? drawnIcon(name) : QIcon::fromTheme(name);
}

// Checks button i; while Auto is checked, the buttons it does not pick
// are dimmed (AccentStyle draws them paler).
void checkSegment(const std::vector<QToolButton *> &buttons, int i, int automatic, int pick)
{
    const std::vector<bool> dim = autopick::dimmed(buttons.size(), i, automatic, pick);
    for (size_t b = 0; b < buttons.size(); ++b) {
        const QSignalBlocker block(buttons[b]);
        buttons[b]->setChecked(int(b) == i);
        if (buttons[b]->property("gpuwatchDim").toBool() != dim[b]) {
            buttons[b]->setProperty("gpuwatchDim", bool(dim[b]));
            buttons[b]->update();
        }
    }
}

} // namespace

QString GpuView::layerConfigPath() const
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)
           + QStringLiteral("/ogkm/gpuwatch-layer.conf");
}

QString GpuView::raplHint() const
{
    if (m_recorder->cpu().sensors().hasPower() || !m_recorder->cpu().sensors().hasPowerZone())
        return QString();
    return tr("CPU power disabled: %1. Install gpuwatch's udev rule (meson option install_udev_rules) and join "
              "its group, or make energy_uj readable another way; see the README.")
        .arg(QString::fromStdString(m_recorder->cpu().sensors().powerProblem()));
}

SettingsUndo::Values GpuView::settingsValues(bool files) const
{
    SettingsUndo::Values v;
    QSettings settings;
    if (files) {
        settings.sync();
        const QString scheme = settings.value(QStringLiteral("colorScheme")).toString();
        v["app/scheme"] = scheme == QLatin1String("light") || scheme == QLatin1String("dark") ? scheme.toStdString()
                                                                                              : "auto";
        v["app/rate"] = std::to_string(settings.value(QStringLiteral("redrawRate"), 4).toInt());
        v["app/smooth"] = settings.value(QStringLiteral("smooth"), false).toBool() ? "1" : "0";
        v["app/average"] = settings.value(QStringLiteral("average"), true).toBool() ? "1" : "0";
        v["app/keepAbove"] = settings.value(QStringLiteral("keepAbove"), false).toBool() ? "1" : "0";
        v["app/sidebar"] = settings.value(QStringLiteral("sidebar")).toString() == QLatin1String("expanded") ? "1" : "0";
        v["app/ornament"] = settings.value(QStringLiteral("ornament"), true).toBool() ? "1" : "0";
    } else {
        // What runs: the header's buttons set it too.
        v["app/scheme"] = kSchemes[int(m_scheme)];
        for (QAction *a : m_rateActions->actions()) {
            if (a->isChecked())
                v["app/rate"] = std::to_string(a->data().toInt());
        }
        v["app/smooth"] = m_smoothButton->isChecked() ? "1" : "0";
        v["app/average"] = m_showAverage ? "1" : "0";
        v["app/keepAbove"] = m_pin->isChecked() ? "1" : "0";
        v["app/sidebar"] = m_sidebarMode == QLatin1String("expanded") ? "1" : "0";
        v["app/ornament"] = m_ornament ? "1" : "0";
    }
    v["app/decorations"] =
        settings.value(QStringLiteral("decorations")).toString() == QLatin1String("server") ? "server" : "client";
    const ConfigLines sensors(readText(sensorsConfigFile()).toStdString());
    for (const auto &[key, value] : sensors.entries()) {
        if ((startsWith(key, "fan.") || startsWith(key, "temp.")) && !v.count(kSensors + key))
            v[kSensors + key] = value;
    }
    v[kIntake] = cooling::intakeKey(sensors.text());
    v["layer/blacklist"] = join(ConfigLines(readText(layerConfigPath()).toStdString()).values("blacklist"));
    return v;
}

void GpuView::writeSetting(const std::string &key, const std::string &value, bool runtime)
{
    // gpuwatch.conf: through what runs, which saves it, or in the file
    // alone while reloadConfig() reads it next.
    if (startsWith(key, "app/")) {
        const std::string name = key.substr(4);
        if (runtime) {
            if (name == "scheme")
                setColorScheme(value == "light" ? ColorScheme::Light
                               : value == "dark" ? ColorScheme::Dark
                                                 : ColorScheme::Auto);
            else if (name == "rate")
                setRedrawRate(std::atoi(value.c_str()));
            else if (name == "smooth")
                m_smoothButton->setChecked(value == "1");
            else if (name == "average")
                setShowAverage(value == "1");
            else if (name == "keepAbove")
                m_pin->setChecked(value == "1");
            else if (name == "sidebar")
                setSidebarMode(value == "1" ? QStringLiteral("expanded") : QStringLiteral("auto"));
            else if (name == "ornament")
                setOrnament(value == "1");
        }
        QSettings settings;
        if (name == "scheme")
            settings.setValue(QStringLiteral("colorScheme"), QString::fromStdString(value));
        else if (name == "rate")
            settings.setValue(QStringLiteral("redrawRate"), std::atoi(value.c_str()));
        else if (name == "decorations")
            settings.setValue(QStringLiteral("decorations"), QString::fromStdString(value));
        else if (name == "sidebar")
            settings.setValue(QStringLiteral("sidebar"), value == "1" ? QStringLiteral("expanded") : QStringLiteral("auto"));
        else
            settings.setValue(QString::fromStdString(name), value == "1");
        settings.sync();
        return;
    }
    if (startsWith(key, kSensors) || key == kIntake) {
        ConfigLines config(readText(sensorsConfigFile()).toStdString());
        const std::string k = key == kIntake ? std::string(cooling::kIntakeKey) : key.substr(kSensors.size());
        if (value.empty())
            config.remove(k);
        else
            config.set(k, value);
        writeText(sensorsConfigFile(), QString::fromStdString(config.text()));
        // Applied as an edit from outside, which rebuilds the rows.
        m_configTimer->start();
        return;
    }
    if (key == "layer/blacklist") {
        ConfigLines config(readText(layerConfigPath()).toStdString());
        const std::vector<std::string> names = split(value);
        if (config.values("blacklist") == names)
            return;
        config.setValues("blacklist", names, false);
        writeText(layerConfigPath(), QString::fromStdString(config.text()));
        // The layer reads the list when an application starts: those
        // running now keep what they read.
        for (const auto &c : m_frames->clients()) {
            if (!c->ended)
                m_blacklistStale.insert(c->pid);
        }
        updateLayerStatus();
    }
}

void GpuView::editSetting(const std::string &key, const std::string &value)
{
    m_undo.set(key, value);
    writeSetting(key, value, true);
    syncSettingsPage();
}

void GpuView::mergeOutsideSettings()
{
    // Edited outside while the page is open: the user's changes on the
    // page stay, so they go back into the files.
    if (!m_undo.active())
        return;
    const SettingsUndo::Values outside = settingsValues(true);
    const SettingsUndo::Values merged = m_undo.merge(outside);
    for (const auto &[key, value] : merged) {
        const auto it = outside.find(key);
        if ((it == outside.end() ? std::string() : it->second) != value)
            writeSetting(key, value, false);
    }
}

QLabel *GpuView::makeHint(QWidget *parent)
{
    // Like a validator's text: shown while a setting differs from what
    // runs, in a room kept for it, so nothing moves when it comes or goes.
    auto *hint = new QLabel(parent);
    QFont small = hint->font();
    small.setPointSizeF(small.pointSizeF() * 0.85);
    hint->setFont(small);
    hint->setFixedHeight(QFontMetrics(small).height() + 2);
    hint->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    setTone(hint, Tone::Later);
    return hint;
}

QWidget *GpuView::settingsField(const std::string &key, QWidget *control,
                                   std::function<void(const std::string &)> show,
                                   std::function<QString(const std::string &)> describe)
{
    // The control and its revert button, whose room is kept while it
    // hides.
    auto *box = new QWidget(control->parentWidget());
    auto *layout = new QHBoxLayout(box);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(2);
    control->setParent(box);
    layout->addWidget(control);
    auto *revert = new QToolButton(box);
    revert->setAutoRaise(true);
    QIcon icon = QIcon::fromTheme(QStringLiteral("edit-undo"));
    if (icon.isNull())
        revert->setText(QStringLiteral("↶"));
    else
        revert->setIcon(tinted(icon));
    QSizePolicy policy = revert->sizePolicy();
    policy.setRetainSizeWhenHidden(true);
    revert->setSizePolicy(policy);
    revert->hide();
    layout->addWidget(revert);
    layout->addStretch(1);
    connect(revert, &QToolButton::clicked, this, [this, key]() {
        writeSetting(key, m_undo.revert(key), true);
        syncSettingsPage();
    });
    m_settingsFields.push_back({key, std::move(show), std::move(describe), revert});
    return box;
}

void GpuView::retintSettings()
{
    if (!m_settingsScroll)
        return;
    const Theme theme = Theme::fromPalette(palette());
    for (QLabel *label : m_settingsScroll->findChildren<QLabel *>()) {
        const int tone = label->property(kTone).toInt();
        if (!tone)
            continue;
        const QColor color = tone == int(Tone::Muted) + 1   ? theme.muted
                             : tone == int(Tone::Later) + 1 ? theme.color(Category::Power)
                                                            : theme.color(Category::Pressure);
        QPalette p = label->palette();
        if (p.color(QPalette::WindowText) != color) {
            p.setColor(QPalette::WindowText, color);
            label->setPalette(p);
        }
    }
    for (QToolButton *b : m_settingsScroll->findChildren<QToolButton *>()) {
        const QString name = b->property("gpuwatchIcon").toString();
        if (!name.isEmpty())
            b->setIcon(tinted(segmentIcon(name), true));
    }
    if (m_coolingNote)
        m_coolingNote->setText(coolingNote());
    const QIcon undo = QIcon::fromTheme(QStringLiteral("edit-undo"));
    if (!undo.isNull()) {
        for (const SettingsField &f : m_settingsFields) {
            if (f.revert)
                f.revert->setIcon(tinted(undo));
        }
    }
}

QWidget *GpuView::segments(QWidget *parent, const std::string &key, const std::vector<Segment> &options,
                              std::function<int(const std::string &)> index, std::function<int()> pick)
{
    // Side by side, one of them checked, like the header's buttons; an
    // icon where the theme has one, else the text.
    auto *box = new QWidget(parent);
    auto *layout = new QHBoxLayout(box);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(2);
    std::vector<QToolButton *> buttons;
    int automatic = -1;
    for (const Segment &o : options) {
        if (o.value.empty())
            automatic = int(buttons.size());
        auto *b = new QToolButton(box);
        b->setCheckable(true);
        b->setAutoExclusive(true);
        // The monochrome variant where there is one: tinted, a coloured
        // icon would turn into a blot.
        QString name;
        if (o.icon && QLatin1String(o.icon).startsWith(QLatin1String("gpuwatch-"))) {
            name = QLatin1String(o.icon);
        } else if (o.icon) {
            for (const QString &n : {QLatin1String(o.icon) + QStringLiteral("-symbolic"), QString::fromLatin1(o.icon)}) {
                if (name.isEmpty() && QIcon::hasThemeIcon(n))
                    name = n;
            }
        }
        if (name.isEmpty()) {
            b->setText(o.text);
        } else if (name.startsWith(QLatin1String("gpuwatch-scheme-"))) {
            // Icon and text, as both are short.
            b->setProperty("gpuwatchIcon", name);
            b->setIcon(tinted(segmentIcon(name), true));
            b->setText(o.text);
            b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        } else {
            b->setProperty("gpuwatchIcon", name);
            b->setIcon(tinted(segmentIcon(name), true));
        }
        b->setToolTip(o.tip.isEmpty() ? o.text : o.tip);
        const std::string value = o.value;
        connect(b, &QToolButton::clicked, this, [this, key, value]() {
            if (m_undo.value(key) != value || !m_undo.active())
                pickSegment(key, value);
        });
        layout->addWidget(b);
        buttons.push_back(b);
    }
    if (!index) {
        index = [options](const std::string &v) {
            for (size_t i = 0; i < options.size(); ++i) {
                if (options[i].value == v)
                    return int(i);
            }
            return -1;
        };
    }
    return settingsField(
        key, box,
        [buttons, index, automatic, pick](const std::string &v) {
            checkSegment(buttons, index(v), automatic, pick ? pick() : -1);
        },
        [options, index](const std::string &v) {
            const int i = index(v);
            return i >= 0 && size_t(i) < options.size() ? options[size_t(i)].text : QString();
        });
}

void GpuView::pickSegment(const std::string &key, const std::string &value)
{
    // A sensor's ".show": the old "= -" goes, the name field shows none.
    const std::string suffix = ".show";
    if (key.size() > suffix.size() && key.compare(key.size() - suffix.size(), suffix.size(), suffix) == 0) {
        const std::string name = key.substr(0, key.size() - suffix.size());
        if (m_settingsNow.count(name) && m_settingsNow.at(name) == "-")
            editSetting(name, std::string());
    }
    editSetting(key, value);
}

QWidget *GpuView::formRow(QWidget *parent, QWidget *left, QWidget *right, bool top)
{
    // Like a form of the desktop's settings: the left part right-aligned
    // before a common anchor, the right part left-aligned after it.
    auto *row = new QWidget(parent);
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(kAnchorGap);
    auto *box = new QWidget(row);
    auto *boxLayout = new QHBoxLayout(box);
    boxLayout->setContentsMargins(0, 0, 0, 0);
    boxLayout->addStretch(1);
    if (left) {
        left->setParent(box);
        boxLayout->addWidget(left, 0, top ? Qt::AlignTop : Qt::AlignVCenter);
    }
    m_formLefts.push_back({box, left});
    const Qt::Alignment align = Qt::AlignLeft | (top ? Qt::AlignTop : Qt::AlignVCenter);
    layout->addWidget(box, 0, top ? Qt::AlignTop : Qt::AlignVCenter);
    if (right) {
        right->setParent(row);
        layout->addWidget(right, 0, align);
        m_formRights.push_back(right);
    }
    layout->addStretch(1);
    return row;
}

void GpuView::layoutSettingsForm()
{
    if (!m_settingsBlock)
        return;
    // The form as a whole in the middle: left parts as wide as the widest,
    // right parts the same.
    int left = 0, right = 0;
    m_formLefts.erase(std::remove_if(m_formLefts.begin(), m_formLefts.end(),
                                     [](const auto &l) { return !l.first; }),
                      m_formLefts.end());
    m_formRights.erase(std::remove_if(m_formRights.begin(), m_formRights.end(),
                                      [](const QPointer<QWidget> &w) { return !w; }),
                       m_formRights.end());
    for (const auto &[box, content] : m_formLefts) {
        if (content)
            left = std::max(left, content->sizeHint().width());
    }
    for (const auto &w : m_formRights)
        right = std::max(right, w->sizeHint().width());
    for (const auto &l : m_formLefts) {
        if (l.first->width() != left || l.first->minimumWidth() != left)
            l.first->setFixedWidth(left);
    }
    const int avail = m_settingsScroll->viewport()->width() - 2 * kPageMargin;
    const int total = left + kAnchorGap + right;
    const int x = std::max(0, (avail - total) / 2);
    m_settingsBlock->setFixedWidth(std::max(0, std::min(avail, total)));
    if (m_settingsIndent->geometry().width() != x) {
        m_settingsIndent->changeSize(x, 0, QSizePolicy::Fixed, QSizePolicy::Minimum);
        m_settingsBlock->parentWidget()->layout()->invalidate();
    }
}

QWidget *GpuView::buildSettingsPage()
{
    auto *scroll = new QScrollArea(this);
    m_settingsScroll = scroll;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *content = new QWidget(scroll);
    auto *outer = new QHBoxLayout(content);
    outer->setContentsMargins(kPageMargin, 12, kPageMargin, 24);
    outer->setSpacing(0);
    m_settingsIndent = new QSpacerItem(0, 0, QSizePolicy::Fixed, QSizePolicy::Minimum);
    outer->addItem(m_settingsIndent);
    auto *block = new QWidget(content);
    m_settingsBlock = block;
    outer->addWidget(block, 0, Qt::AlignTop);
    outer->addStretch(1);
    auto *page = new QVBoxLayout(block);
    page->setContentsMargins(0, 0, 0, 0);
    page->setSpacing(6);
    new ResizeWatch(scroll->viewport(), [this]() { layoutSettingsForm(); });

    // At the top: what needs doing (a source gpuwatch can't read), and
    // the way back to how everything was when the page was opened.
    auto *top = new QHBoxLayout;
    top->setSpacing(16);
    m_raplStatus = new QLabel(block);
    m_raplStatus->setWordWrap(true);
    m_raplStatus->setTextInteractionFlags(Qt::TextSelectableByMouse);
    if (!raplHint().isEmpty()) {
        m_raplStatus->setText(raplHint());
        m_raplStatus->setToolTip(raplHint());
        setTone(m_raplStatus, Tone::Warning);
    } else {
        m_raplStatus->hide();
    }
    m_settingsSections[QStringLiteral("power")] = m_raplStatus;
    top->addWidget(m_raplStatus, 1);
    top->addStretch(m_raplStatus->isHidden() ? 1 : 0);
    m_revertAll = new QPushButton(tr("Revert all"), block);
    m_revertAll->setToolTip(tr("Back to the settings when this page was opened"));
    QSizePolicy keep = m_revertAll->sizePolicy();
    keep.setRetainSizeWhenHidden(true);
    m_revertAll->setSizePolicy(keep);
    m_revertAll->hide();
    connect(m_revertAll, &QPushButton::clicked, this, [this]() {
        for (const auto &[key, value] : m_undo.revertAll())
            writeSetting(key, value, true);
        syncSettingsPage();
    });
    top->addWidget(m_revertAll, 0, Qt::AlignTop);
    page->addLayout(top);

    // A section: a heading at the edge of the form, a small tag after it
    // in amber ("experimental"), and a note.
    auto section = [&](const QString &key, const QString &title, const QString &note, const QString &tag = QString()) {
        page->addSpacing(14);
        auto *head = new QLabel(title, block);
        QFont font = head->font();
        font.setPointSizeF(font.pointSizeF() * 1.3);
        font.setWeight(QFont::DemiBold);
        head->setFont(font);
        if (tag.isEmpty()) {
            page->addWidget(head);
        } else {
            auto *line = new QHBoxLayout;
            line->setSpacing(8);
            line->addWidget(head, 0, Qt::AlignBaseline);
            auto *label = new QLabel(tag, block);
            QFont small = label->font();
            small.setPointSizeF(small.pointSizeF() * 0.85);
            label->setFont(small);
            setTone(label, Tone::Later);
            line->addWidget(label, 0, Qt::AlignBaseline);
            line->addStretch(1);
            page->addLayout(line);
        }
        m_settingsSections[key] = head;
        if (!note.isEmpty()) {
            auto *text = new QLabel(note, block);
            text->setWordWrap(true);
            setTone(text, Tone::Muted);
            page->addWidget(text);
        }
        page->addSpacing(4);
    };
    auto row = [&](const QString &label, QWidget *control, bool top = false) {
        page->addWidget(formRow(block, new QLabel(label, block), control, top));
    };
    auto check = [&](const std::string &key, const QString &text) {
        auto *box = new QCheckBox(text, block);
        connect(box, &QCheckBox::toggled, this, [this, key](bool on) { editSetting(key, on ? "1" : "0"); });
        return settingsField(
            key, box,
            [box](const std::string &v) {
                const QSignalBlocker block(box);
                box->setChecked(v == "1");
            },
            [this](const std::string &v) { return v == "1" ? tr("on") : tr("off"); });
    };

    // Appearance: the header's buttons, coupled both ways.
    section(QStringLiteral("appearance"), tr("Appearance"), QString());
    row(tr("Colour scheme"), segments(block, "app/scheme",
                                      {{"auto", tr("System"), "gpuwatch-scheme-0", tr("As the desktop's colour scheme")},
                                       {"light", tr("Light"), "gpuwatch-scheme-1", QString()},
                                       {"dark", tr("Dark"), "gpuwatch-scheme-2", QString()}}));
    std::vector<Segment> rates;
    for (QAction *a : m_rateActions->actions())
        rates.push_back({std::to_string(a->data().toInt()), a->text(), nullptr, QString()});
    row(tr("Drawing rate"), segments(block, "app/rate", rates));
    row(tr("Smooth"), check("app/smooth", tr("Draw wider, antialiased lines")));
    row(tr("Averages"), check("app/average", tr("A dashed line at the mean of the last 10 s")));
    QWidget *above = check("app/keepAbove", tr("Keep the window above others"));
    above->setEnabled(m_keepAbove->isAvailable());
    row(tr("Keep above"), above);
    row(tr("Sidebar"), check("app/sidebar", tr("Keep expanded, also in a narrow window")));
    row(tr("Ornament"), check("app/ornament", tr("A corner ornament and a line in the colour of the GPU's vendor")));
    row(tr("Window frame"),
        segments(block, "app/decorations",
                 {{"client", tr("Own title bar"), nullptr, tr("gpuwatch's own title bar with rounded corners")},
                  {"server", tr("Window manager's"), nullptr, tr("The window manager's title bar and frame")}}));
    m_frameHint = makeHint(block);
    page->addWidget(formRow(block, nullptr, m_frameHint));
    for (QToolButton *b : {m_smoothButton, m_pin})
        connect(b, &QToolButton::toggled, this, [this]() { syncSettingsPage(); });

    // The system's sensors: fans and temperatures, named and shown.
    section(QStringLiteral("sensors"), tr("Sensors"),
            tr("Fans and temperatures of the board's chips and drives, as hwmon reports them. Their channels have "
               "no fixed meaning: name them after the headers they are on. Kept in %1; entries of sensors that are "
               "not present stay there until removed.")
                .arg(QDir::toNativeSeparators(sensorsConfigFile())));
    auto *sensors = new QWidget(block);
    m_sensorRows = new QVBoxLayout(sensors);
    m_sensorRows->setContentsMargins(0, 0, 0, 0);
    m_sensorRows->setSpacing(8);
    page->addWidget(sensors);
    rebuildSensorSettings();

    // Cooling (experimental): the reference for ΔT and thermal resistance.
    section(QStringLiteral("cooling"), tr("Cooling"), QString(), tr("experimental"));
    m_coolingNote = new QLabel(coolingNote(), block);
    m_coolingNote->setWordWrap(true);
    m_coolingNote->setTextFormat(Qt::RichText);
    m_coolingNote->setProperty(kTone, int(Tone::Muted) + 1);
    page->addWidget(m_coolingNote);
    page->addSpacing(4);
    row(tr("Intake air"), intakeField(block));

    // The Vulkan layer: its state and the programs it leaves out.
    section(QStringLiteral("layer"), tr("Vulkan layer"),
            tr("Kept in %1.").arg(QDir::toNativeSeparators(layerConfigPath())));
    m_layerStatus = new QLabel(block);
    m_layerStatus->setWordWrap(true);
    m_layerStatus->setMinimumWidth(460);
    m_layerStatus->setMaximumWidth(560);
    m_layerStatus->setTextFormat(Qt::RichText);
    m_layerStatus->setTextInteractionFlags(Qt::TextSelectableByMouse);
    row(tr("State"), m_layerStatus, true);
    page->addSpacing(6);
    auto *listBox = new QWidget(block);
    auto *listLayout = new QGridLayout(listBox);
    listLayout->setContentsMargins(0, 0, 0, 0);
    listLayout->setHorizontalSpacing(8);
    m_blacklist = new QListWidget(listBox);
    m_blacklist->setFixedSize(300, QFontMetrics(font()).height() * 5 + 12);
    auto *add = new QPushButton(tr("Add"), listBox);
    auto *remove = new QPushButton(tr("Remove"), listBox);
    listLayout->addWidget(add, 0, 1);
    listLayout->addWidget(remove, 1, 1);
    listLayout->setRowStretch(2, 1);
    auto listed = [this]() {
        std::vector<std::string> names;
        for (int i = 0; i < m_blacklist->count(); ++i) {
            const QString name = m_blacklist->item(i)->text().trimmed();
            if (!name.isEmpty())
                names.push_back(name.toStdString());
        }
        return join(names);
    };
    listLayout->addWidget(
        settingsField(
            "layer/blacklist", m_blacklist,
            [this, listed](const std::string &v) {
                // Not while a name is being edited in it.
                QWidget *focus = QApplication::focusWidget();
                if (listed() == v || (focus && focus != m_blacklist && m_blacklist->isAncestorOf(focus)))
                    return;
                const QSignalBlocker block(m_blacklist);
                m_blacklist->clear();
                for (const std::string &name : split(v)) {
                    auto *item = new QListWidgetItem(QString::fromStdString(name), m_blacklist);
                    item->setFlags(item->flags() | Qt::ItemIsEditable);
                }
            },
            [this](const std::string &v) {
                return v.empty() ? tr("an empty list") : QString::fromStdString(join(split(v))).replace(
                                                             QLatin1Char('\n'), QStringLiteral(", "));
            }),
        0, 0, 3, 1);
    // Under the list, as a field's note: what is left out anyway.
    auto *builtIn = new QLabel(tr("Executables or process names (comm). Known launchers and their browsers are "
                                  "left out anyway; the README lists them and how to let one in."),
                               listBox);
    builtIn->setWordWrap(true);
    builtIn->setFixedWidth(m_blacklist->width() + 8 + add->sizeHint().width());
    setTone(builtIn, Tone::Muted);
    listLayout->addWidget(builtIn, 3, 0, 1, 2);
    listLayout->setVerticalSpacing(4);
    row(tr("Left out"), listBox, true);
    m_blacklistHint = makeHint(block);
    page->addWidget(formRow(block, nullptr, m_blacklistHint));
    connect(add, &QPushButton::clicked, this, [this]() {
        auto *item = new QListWidgetItem(QString(), m_blacklist);
        item->setFlags(item->flags() | Qt::ItemIsEditable);
        m_blacklist->setCurrentItem(item);
        m_blacklist->editItem(item);
    });
    connect(remove, &QPushButton::clicked, this, [this, listed]() {
        delete m_blacklist->currentItem();
        editSetting("layer/blacklist", listed());
    });
    connect(m_blacklist, &QListWidget::itemChanged, this,
            [this, listed]() { editSetting("layer/blacklist", listed()); });

    page->addStretch(1);
    scroll->setWidget(content);
    syncSettingsPage();
    updateLayerStatus();
    retintSettings();
    layoutSettingsForm();
    return scroll;
}

void GpuView::showSettings(const QString &section)
{
    if (m_settingsPage < 0)
        return;
    showPage(m_settingsPage);
    QWidget *head = m_settingsSections.value(section);
    if (!head)
        return;
    // Once the page is laid out: its heading at the top.
    QTimer::singleShot(0, this, [this, head]() {
        const QPoint at = head->mapTo(m_settingsScroll->widget(), QPoint(0, 0));
        m_settingsScroll->verticalScrollBar()->setValue(at.y() - 8);
    });
}

void GpuView::settingsPageShown(bool shown)
{
    // Entering the page: what to revert to; leaving it keeps every change.
    if (shown && !m_undo.active()) {
        m_undo.start(settingsValues(false));
    } else if (!shown && m_undo.active()) {
        m_undo.clear();
        rebuildSensorSettings();    // removed entries go
    }
    syncSettingsPage();
}

void GpuView::syncSettingsPage()
{
    if (!m_settingsScroll || !m_revertAll)
        return;
    m_settingsNow = settingsValues(false);
    const SettingsUndo::Values &now = m_settingsNow;
    auto value = [&now](const std::string &key) {
        const auto it = now.find(key);
        return it == now.end() ? std::string() : it->second;
    };
    // Set in the header while the page is open: the user's change too.
    for (const auto &[key, v] : now) {
        if (startsWith(key, "app/") && m_undo.active() && v != m_undo.value(key))
            m_undo.set(key, v);
    }
    for (const SettingsField &f : m_settingsFields) {
        if (!f.revert)
            continue;
        f.show(value(f.key));
        const bool changed = m_undo.changed(f.key);
        f.revert->setVisible(changed);
        if (changed) {
            const QString was = f.describe ? f.describe(m_undo.base(f.key)) : QString();
            f.revert->setToolTip(was.isEmpty() ? tr("Back to the value when this page was opened")
                                               : tr("Back to “%1”, as when this page was opened").arg(was));
        }
    }
    m_revertAll->setVisible(m_undo.anyChanged());
    const bool client = value("app/decorations") != "server";
    m_frameHint->setText(m_options.serverDecorations ? tr("--server-decorations sets it for this run")
                         : client != m_clientDecorations ? tr("Applies at the next start")
                                                         : QString());
}

void GpuView::rebuildSensorSettings()
{
    if (!m_sensorRows)
        return;
    // Anew from the configuration, which may have changed outside; the
    // field being edited keeps the focus.
    const FieldFocus focus(m_sensorRows, "gpuwatchKey");
    m_settingsFields.erase(std::remove_if(m_settingsFields.begin(), m_settingsFields.end(),
                                          [](const SettingsField &f) { return startsWith(f.key, kSensors); }),
                           m_settingsFields.end());
    while (QLayoutItem *item = m_sensorRows->takeAt(0)) {
        if (QWidget *w = item->widget()) {
            w->hide();
            m_formLefts.erase(std::remove_if(m_formLefts.begin(), m_formLefts.end(),
                                             [w](const auto &l) { return !l.first || w->isAncestorOf(l.first); }),
                              m_formLefts.end());
            m_formRights.erase(std::remove_if(m_formRights.begin(), m_formRights.end(),
                                              [w](const QPointer<QWidget> &r) { return !r || w->isAncestorOf(r); }),
                               m_formRights.end());
            for (QWidget *child : w->findChildren<QWidget *>())
                child->setProperty("gpuwatchKey", QVariant());
            w->setProperty("gpuwatchKey", QVariant());
            w->deleteLater();
        }
        delete item;
    }
    m_sensorValues.clear();
    QWidget *parent = m_sensorRows->parentWidget();
    // A table on the form: sensor and value before the anchor, name,
    // shown, group and the hint after it; a column as wide as its widest
    // cell.
    enum { Id, Value, Name, Show, Group, Hint, kColumns };
    std::vector<QWidget *> columns[kColumns];
    auto addRow = [&](std::array<QWidget *, kColumns> cells) {
        auto *left = new QWidget(parent);
        auto *right = new QWidget(parent);
        for (QWidget *w : {left, right}) {
            auto *h = new QHBoxLayout(w);
            h->setContentsMargins(0, 0, 0, 0);
            h->setSpacing(16);
        }
        for (int c = 0; c < kColumns; ++c) {
            QWidget *cell = cells[size_t(c)] ? cells[size_t(c)] : new QWidget(parent);
            (c <= Value ? left : right)->layout()->addWidget(cell);
            columns[c].push_back(cell);
        }
        m_sensorRows->addWidget(formRow(parent, left, right));
    };
    const std::string text = m_sensorsConfig.toStdString();
    const ConfigLines config(text);
    // What the configuration would make of the temperatures: they are
    // chosen at the start, so a difference applies then.
    const SystemTemps wanted("/sys/class/hwmon", text);

    {
        std::array<QWidget *, kColumns> heads{};
        const QString names[] = {tr("Sensor"), tr("Now"), tr("Name"), tr("Show"), tr("Group")};
        for (int c = 0; c < 5; ++c) {
            auto *head = new QLabel(names[c], parent);
            // Before the anchor right-aligned, as the form's labels.
            head->setAlignment((c <= Value ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter);
            setTone(head, Tone::Muted);
            heads[size_t(c)] = head;
        }
        addRow(heads);
    }
    std::vector<std::string> present;
    auto add = [&](const std::string &prefix, const QString &id, const QString &fallback, bool fan,
                   const QString &later, const QString &autoGroup, std::function<int()> shows, int group) {
        present.push_back(prefix);
        const std::string key = kSensors + prefix;
        std::array<QWidget *, kColumns> cells{};
        auto *idLabel = new QLabel(id, parent);
        idLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        cells[Id] = idLabel;
        auto *value = new QLabel(QStringLiteral("–"), parent);
        value->setMinimumWidth(QFontMetrics(value->font()).horizontalAdvance(QStringLiteral("8888 rpm")));
        value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        cells[Value] = value;
        m_sensorValues.push_back(value);

        // The name; cleared, the sensor goes by its own name again.
        auto *name = new QLineEdit(parent);
        name->setProperty("gpuwatchKey", QString::fromStdString(key));
        name->setPlaceholderText(fallback);
        name->setClearButtonEnabled(true);
        name->setFixedWidth(200);
        connect(name, &QLineEdit::editingFinished, this, [this, key, name]() {
            const std::string now = name->text().trimmed().toStdString();
            const std::string was = m_undo.active() ? m_undo.value(key) : std::string();
            if (now != (was == "-" ? std::string() : was))
                editSetting(key, now);
        });
        cells[Name] = (
            settingsField(
                key, name,
                [name](const std::string &v) {
                    const QString text = v == "-" ? QString() : QString::fromStdString(v);
                    if (name->text() != text && !name->hasFocus())
                        name->setText(text);
                },
                [this](const std::string &v) {
                    return v.empty() || v == "-" ? tr("no name") : QString::fromStdString(v);
                }));

        // Shown: by default once a fan turned or a temperature is
        // plausible. The old "= -" hides as well.
        const QString automatic = fan ? tr("Automatic: shown once it turned")
                                      : tr("Automatic: shown if its first reading is plausible (10 to 120 °C)");
        cells[Show] = segments(parent, key + ".show",
                               {{"", tr("Auto"), nullptr, automatic},
                                {"always", tr("Always"), "view-visible", tr("Always shown")},
                                {"hide", tr("Hidden"), "view-hidden", tr("Hidden")}},
                               [this, key](const std::string &v) {
                                   const auto it = m_settingsNow.find(key);
                                   const bool dash = it != m_settingsNow.end() && it->second == "-";
                                   return v == "always" ? 1 : v == "hide" || dash ? 2 : 0;
                               },
                               shows);
        if (!fan) {
            cells[Group] = segments(parent, key + ".group",
                                    {{"", tr("Auto"), nullptr, tr("Automatic: %1").arg(autoGroup)},
                                     {"chips", tr("Chips"), "gpuwatch-chip", tr("Chips: beside GPU and CPU package")},
                                     {"board", tr("Board"), "gpuwatch-board", tr("Board: the mainboard's other sensors")},
                                     {"drives", tr("Drives"), "drive-harddisk", tr("Drives")}},
                                    {}, [group]() { return group; });
        }
        auto *hint = makeHint(parent);
        hint->setText(later);
        hint->setToolTip(later);
        const QFontMetrics fm(hint->font());
        hint->setFixedWidth(std::max(fm.horizontalAdvance(tr("Applies at the next start")),
                                     fm.horizontalAdvance(tr("Line stays until the next start")))
                            + 4);
        hint->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        cells[Hint] = hint;
        addRow(cells);
    };
    for (size_t i = 0; i < m_recorder->fans().fans().fans().size(); ++i) {
        const SystemFans::Fan &f = m_recorder->fans().fans().fans()[i];
        const std::string id = f.chip + " " + f.channel;
        // A line once drawn stays until the next start; names and figures
        // follow at once.
        const bool stays = i < m_systemFanShown.size() && m_systemFanShown[i] && !f.visible();
        add("fan." + f.chip + "." + f.channel,
            QString::fromStdString(f.label.empty() ? id : id + " (" + f.label + ")"),
            QString::fromStdString(f.label.empty() ? id : f.label), true,
            stays ? tr("Line stays until the next start") : QString(), QString(), [this, i]() {
                const auto &fans = m_recorder->fans().fans().fans();
                return i < fans.size() && fans[i].visible() ? 1 : 2;
            }, -1);
    }
    const QString groupNames[] = {tr("Chips"), tr("Board"), tr("Drives")};
    // Without configuration: their own names and groups.
    const SystemTemps plain("/sys/class/hwmon", std::string());
    for (const SystemTemps::Sensor &s : m_recorder->fans().temps().sensors()) {
        bool differs = false;
        QString autoGroup, ownName = QString::fromStdString(s.chip + " " + s.channel);
        int group = -1;
        for (const SystemTemps::Sensor &w : wanted.sensors()) {
            if (w.chip == s.chip && w.channel == s.channel)
                differs = w.name != s.name || w.group != s.group || w.hidden != s.hidden
                          || w.configured != s.configured;
        }
        for (const SystemTemps::Sensor &p : plain.sensors()) {
            if (p.chip == s.chip && p.channel == s.channel) {
                autoGroup = groupNames[int(p.group)];
                group = int(p.group) + 1;   // after Auto
                ownName = QString::fromStdString(p.name);
            }
        }
        add("temp." + s.chip + "." + s.channel, QString::fromStdString(s.chip + " " + s.channel), ownName, false,
            differs ? tr("Applies at the next start") : QString(), autoGroup,
            [sensor = &s]() { return sensor->visible ? 1 : 2; }, group);
    }

    // Entries of sensors that are not present: unknown, removable; a
    // removed one stays struck out, to be restored, until the page is left.
    std::vector<std::string> unknown;
    auto consider = [&](const std::string &key) {
        if (!startsWith(key, "fan.") && !startsWith(key, "temp."))
            return;
        std::string base = key;
        for (const std::string s : {".show", ".group"}) {
            if (base.size() > s.size() && base.compare(base.size() - s.size(), s.size(), s) == 0)
                base.erase(base.size() - s.size());
        }
        if (std::find(present.begin(), present.end(), base) == present.end()
            && std::find(unknown.begin(), unknown.end(), base) == unknown.end())
            unknown.push_back(base);
    };
    for (const auto &entry : config.entries())
        consider(entry.first);
    for (const std::string &key : m_undo.changedKeys()) {
        if (startsWith(key, kSensors))
            consider(key.substr(kSensors.size()));
    }
    for (const std::string &base : unknown) {
        const std::string keys[] = {kSensors + base, kSensors + base + ".show", kSensors + base + ".group"};
        bool removed = true;
        for (const std::string &k : keys)
            removed = removed && config.value(k.substr(kSensors.size())).empty();
        const std::string name = removed ? m_undo.base(keys[0]) : config.value(base);
        QString id = QString::fromStdString(base.substr(base.find('.') + 1));
        id.replace(QLatin1Char('.'), QLatin1Char(' '));
        auto *idLabel = new QLabel(id, parent);
        idLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        auto *state = new QLabel(tr("unknown"), parent);
        state->setToolTip(tr("Not present on this system"));
        setTone(state, Tone::Muted);
        if (removed) {
            for (QLabel *l : {idLabel, state}) {
                QFont f = l->font();
                f.setStrikeOut(true);
                l->setFont(f);
            }
        }
        std::array<QWidget *, kColumns> cells{};
        cells[Id] = idLabel;
        cells[Value] = state;
        state->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        if (!name.empty() && name != "-") {
            auto *old = new QLabel(QStringLiteral("“%1”").arg(QString::fromStdString(name)), parent);
            setTone(old, Tone::Muted);
            old->setFont(state->font());
            cells[Name] = old;
        }
        auto *button = new QPushButton(removed ? tr("Restore") : tr("Remove"), parent);
        button->setToolTip(removed ? tr("Puts its lines back into the file") : tr("Removes its lines from the file"));
        connect(button, &QPushButton::clicked, this, [this, keys, removed]() {
            for (const std::string &k : keys) {
                if (removed) {
                    writeSetting(k, m_undo.revert(k), true);
                } else {
                    m_undo.set(k, std::string());
                    writeSetting(k, std::string(), true);
                }
            }
            syncSettingsPage();
        });
        auto *buttonBox = new QWidget(parent);
        auto *bl = new QHBoxLayout(buttonBox);
        bl->setContentsMargins(0, 0, 0, 0);
        bl->addWidget(button);
        bl->addStretch(1);
        cells[Show] = buttonBox;
        addRow(cells);
    }
    if (m_recorder->fans().fans().fans().empty() && m_recorder->fans().temps().sensors().empty() && unknown.empty()) {
        auto *none = new QLabel(tr("No fans or temperatures in /sys/class/hwmon."), parent);
        setTone(none, Tone::Muted);
        m_sensorRows->addWidget(formRow(parent, nullptr, none));
    }
    for (auto &column : columns) {
        int width = 0;
        for (QWidget *cell : column)
            width = std::max(width, cell->sizeHint().width());
        for (QWidget *cell : column)
            cell->setFixedWidth(width);
    }
    layoutSettingsForm();
    m_sensorValuesShown = false;
    updateSensorSettingValues();
    syncSettingsPage();
    retintSettings();
    focus.restore(m_sensorRows);
}

void GpuView::updateSensorSettingValues()
{
    // Only while the page shows, but once after a rebuild.
    if (m_sensorValues.empty() || (m_sensorValuesShown && m_pages->currentIndex() != m_settingsPage))
        return;
    m_sensorValuesShown = true;
    updateIntakeChoices();
    size_t i = 0;
    for (size_t f = 0; f < m_recorder->fans().fans().fans().size() && i < m_sensorValues.size(); ++f, ++i)
        m_sensorValues[i]->setText(f < m_recorder->fans().rpm().size() && !std::isnan(m_recorder->fans().rpm()[f])
                                       ? tr("%1 rpm").arg(fixed(m_recorder->fans().rpm()[f], 0))
                                       : QStringLiteral("–"));
    for (size_t t = 0; t < m_recorder->fans().temps().sensors().size() && i < m_sensorValues.size(); ++t, ++i)
        m_sensorValues[i]->setText(t < m_recorder->fans().celsius().size() && !std::isnan(m_recorder->fans().celsius()[t])
                                       ? tr("%1 °C").arg(fixed(m_recorder->fans().celsius()[t], 1))
                                       : QStringLiteral("–"));
}

void GpuView::updateLayerStatus()
{
    if (!m_layerStatus)
        return;
    // The layer's manifest in the implicit layer directories.
    QStringList dirs;
    dirs << QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
                + QStringLiteral("/vulkan/implicit_layer.d");
    for (const QString &d : QStandardPaths::standardLocations(QStandardPaths::GenericDataLocation))
        dirs << d + QStringLiteral("/vulkan/implicit_layer.d");
    dirs << QStringLiteral("/etc/vulkan/implicit_layer.d");
    QStringList manifests;
    for (const QString &d : dirs) {
        for (const QFileInfo &f : QDir(d).entryInfoList({QStringLiteral("*gpuwatch*.json")}, QDir::Files)) {
            const QString path = QDir::toNativeSeparators(f.absoluteFilePath());
            if (!manifests.contains(path))
                manifests << path;
        }
    }
    QStringList lines;
    lines << (manifests.isEmpty() ? tr("Not installed: no manifest in the implicit layer directories.")
                                  : tr("Installed: %1").arg(manifests.join(QStringLiteral(", ")).toHtmlEscaped()));
    QStringList running;
    for (const auto &c : m_frames->clients()) {
        if (!c->ended)
            running << QString::fromStdString(c->name()).toHtmlEscaped();
    }
    QStringList other;
    for (const auto &o : m_frames->incompatible()) {
        if (o.version && o.running())
            other << tr("%1 (version %2)").arg(QString::fromStdString(o.comm).toHtmlEscaped()).arg(o.version);
    }
    lines << (running.isEmpty()
                  ? tr("Protocol version %1; no application presents with it now.").arg(GPUWATCH_SHM_VERSION)
                  : tr("Protocol version %1; presenting now: %2")
                        .arg(GPUWATCH_SHM_VERSION)
                        .arg(running.join(QStringLiteral(", "))));
    if (!other.isEmpty()) {
        const QColor warn = Theme::fromPalette(palette()).color(Category::Pressure);
        lines << QStringLiteral("<span style=\"color:%1\">%2</span>")
                     .arg(warn.name(), tr("Running with a layer of another protocol version, not read: %1. "
                                          "Rebuild the layer and gpuwatch together.")
                                           .arg(other.join(QStringLiteral(", "))));
    }
    const QString text = lines.join(QStringLiteral("<br>"));
    if (m_layerStatus->text() != text)
        m_layerStatus->setText(text);
    // The list applies to applications started after it changed.
    const auto &clients = m_frames->clients();
    for (auto it = m_blacklistStale.begin(); it != m_blacklistStale.end();) {
        const int pid = *it;
        const bool runs =
            std::any_of(clients.begin(), clients.end(), [pid](const auto &c) { return c->pid == pid && !c->ended; });
        it = runs ? std::next(it) : m_blacklistStale.erase(it);
    }
    m_blacklistHint->setText(m_blacklistStale.empty() ? QString()
                                                      : tr("Applies to applications started from now on"));
}

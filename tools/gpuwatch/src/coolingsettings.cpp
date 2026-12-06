// SPDX-License-Identifier: MIT
// The Settings page's Cooling section (experimental): the intake air
// sensor that the temperature rises and thermal resistances of CPU and
// GPU are measured against.
#include "gpuview.h"

#include <QComboBox>
#include <QLabel>
#include <QSignalBlocker>

#include <cmath>

#include "cooling.h"

namespace {

constexpr int kSensorRole = Qt::UserRole + 1;   // index in SystemTemps, -1 for none

QString sensorText(const SystemTemps::Sensor &s, double celsius)
{
    const QString id = QString::fromStdString(s.chip + " " + s.channel);
    const QString name = QString::fromStdString(s.name);
    const QString what = name == id ? id : QStringLiteral("%1 (%2)").arg(name, id);
    return std::isnan(celsius) ? what : QStringLiteral("%1 · %2 °C").arg(what, QString::number(celsius, 'f', 1));
}

} // namespace

QWidget *GpuView::intakeField(QWidget *parent)
{
    auto *box = new QComboBox(parent);
    m_intakeBox = box;
    box->setSizeAdjustPolicy(QComboBox::AdjustToContentsOnFirstShow);
    box->setToolTip(tr("A board sensor in the air the coolers draw in, e.g. at the front intake. The "
                       "temperature rises of CPU and GPU are measured against it."));
    box->addItem(tr("None"), QString());
    box->setItemData(0, -1, kSensorRole);
    const auto &sensors = m_recorder->fans().temps().sensors();
    for (size_t i : cooling::intakeChoices(sensors, m_recorder->fans().celsius())) {
        box->addItem(QString(), QString::fromStdString(cooling::sensorKey(sensors[i])));
        box->setItemData(box->count() - 1, int(i), kSensorRole);
    }
    updateIntakeChoices();
    connect(box, &QComboBox::activated, this, [this, box](int index) {
        const std::string key = box->itemData(index).toString().toStdString();
        if (key != m_undo.value("cooling/intake") || !m_undo.active())
            editSetting("cooling/intake", key);
    });
    return settingsField(
        "cooling/intake", box,
        [box](const std::string &v) {
            const QSignalBlocker block(box);
            int index = box->findData(QString::fromStdString(v));
            if (index < 0) {
                // Named in the file, but not present here.
                box->addItem(tr("%1 (not present)").arg(QString::fromStdString(v)), QString::fromStdString(v));
                index = box->count() - 1;
                box->setItemData(index, -1, kSensorRole);
            }
            box->setCurrentIndex(index);
        },
        [box](const std::string &v) {
            const int index = box->findData(QString::fromStdString(v));
            return v.empty() ? tr("None") : index < 0 ? QString::fromStdString(v) : box->itemText(index);
        });
}

void GpuView::updateIntakeChoices()
{
    if (!m_intakeBox)
        return;
    const auto &sensors = m_recorder->fans().temps().sensors();
    const auto &celsius = m_recorder->fans().celsius();
    for (int i = 0; i < m_intakeBox->count(); ++i) {
        const int s = m_intakeBox->itemData(i, kSensorRole).toInt();
        if (s >= 0 && size_t(s) < sensors.size())
            m_intakeBox->setItemText(i, sensorText(sensors[size_t(s)], size_t(s) < celsius.size() ? celsius[size_t(s)]
                                                                                                    : NAN));
    }
}

QString GpuView::coolingNote() const
{
    const QString star = QStringLiteral("<span style=\"color:%1\">*</span>")
                             .arg(Theme::fromPalette(palette()).color(Category::Power).name());
    return tr("The temperature rise of CPU and GPU over the intake air (ΔT) and their thermal resistance, on "
              "the Temperature page. Off until an intake air sensor is chosen; gpuwatch does not guess it. "
              "Charts with a coloured %1 after their title show experimental functions.")
        .arg(star);
}

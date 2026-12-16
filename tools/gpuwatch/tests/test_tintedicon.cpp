// SPDX-License-Identifier: MIT
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <QTemporaryDir>
#include <QTest>

#include "tintedicon.h"

// An icon theme laid out as Breeze's "devices": a monochrome outline
// icon in a fixed 22 px directory (and its @2x) and a full-colour one in a
// scalable directory from 24 px up, as Breeze's camera-photo. Which one
// QIcon takes depends on the size and the device pixel ratio asked for.
class TestTintedIcon : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;

    static void writeFile(const QString &path, const QByteArray &data)
    {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(data);
    }

    // The monochrome one: a frame with an empty middle.
    static QImage outline(int scale)
    {
        QImage image(22 * scale, 22 * scale, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter p(&image);
        p.scale(scale, scale);
        p.setPen(QPen(QColor(0x23, 0x26, 0x29), 1));
        p.drawRect(2, 5, 17, 12);
        return image;
    }

    // The colour one: a filled body.
    static QImage colourful()
    {
        QImage image(64, 64, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter p(&image);
        p.fillRect(QRect(6, 14, 52, 36), QColor(0xc6, 0xcd, 0xd1));
        p.fillRect(QRect(22, 22, 20, 20), QColor(0x1b, 0x92, 0xf4));
        return image;
    }

    static bool middleIsEmpty(const QPixmap &pm)
    {
        const QImage image = pm.toImage();
        return qAlpha(image.pixel(image.width() / 2, image.height() / 2)) == 0;
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        const QString theme = m_dir.path() + QStringLiteral("/test");
        writeFile(theme + QStringLiteral("/index.theme"),
                  "[Icon Theme]\nName=Test\nDirectories=devices/22,devices/22@2x,devices/64\n\n"
                  "[devices/22]\nSize=22\nType=Fixed\n\n"
                  "[devices/22@2x]\nSize=22\nScale=2\nType=Fixed\n\n"
                  "[devices/64]\nSize=64\nType=Scalable\nMinSize=24\nMaxSize=256\n");
        QDir().mkpath(theme + QStringLiteral("/devices/22"));
        QDir().mkpath(theme + QStringLiteral("/devices/22@2x"));
        QDir().mkpath(theme + QStringLiteral("/devices/64"));
        QVERIFY(outline(1).save(theme + QStringLiteral("/devices/22/camera-photo.png")));
        QVERIFY(outline(2).save(theme + QStringLiteral("/devices/22@2x/camera-photo.png")));
        QVERIFY(colourful().save(theme + QStringLiteral("/devices/64/camera-photo.png")));
        QIcon::setThemeSearchPaths({m_dir.path()});
        QIcon::setThemeName(QStringLiteral("test"));
        QVERIFY(!QIcon::fromTheme(QStringLiteral("camera-photo")).isNull());
    }

    void nullStaysNull()
    {
        QVERIFY(tintedIcon(QIcon(), Qt::white).isNull());
    }

    // The header's buttons draw their icons at 20 px, e.g. at a
    // scale of 1.25. Tinted into pixmaps while the window's device pixel
    // ratio was 1 (it was tinted again on every palette change), the
    // icon showed the full-colour artwork as a filled block there: its 24
    // and 32 px pixmaps came from the scalable directory, and QIcon took
    // the 32 px one for 25 px.
    void sameArtworkAsTheIcon_data()
    {
        QTest::addColumn<int>("size");
        QTest::addColumn<qreal>("dpr");
        for (int size : {16, 20, 22})
            for (qreal dpr : {1.0, 1.25, 1.5, 2.0})
                QTest::addRow("%d@%g", size, dpr) << size << dpr;
    }

    void sameArtworkAsTheIcon()
    {
        QFETCH(int, size);
        QFETCH(qreal, dpr);
        const QIcon icon = QIcon::fromTheme(QStringLiteral("camera-photo"));
        const QIcon tinted = tintedIcon(icon, Qt::white, Qt::red);
        const QPixmap expected = icon.pixmap(QSize(size, size), dpr);
        const QPixmap pm = tinted.pixmap(QSize(size, size), dpr);
        QVERIFY(middleIsEmpty(expected));
        QVERIFY(middleIsEmpty(pm));
        QCOMPARE(pm.size(), expected.size());
        QCOMPARE(pm.devicePixelRatio(), expected.devicePixelRatio());
        // The same shape: the alpha channel unchanged.
        const QImage a = pm.toImage().convertToFormat(QImage::Format_Alpha8);
        const QImage b = expected.toImage().convertToFormat(QImage::Format_Alpha8);
        QCOMPARE(a, b);
    }

    void coloursByStateAndMode()
    {
        const QIcon icon = QIcon::fromTheme(QStringLiteral("camera-photo"));
        const QIcon tinted = tintedIcon(icon, Qt::white, Qt::red, Qt::gray);
        auto colourOf = [&](QIcon::Mode mode, QIcon::State state) {
            const QImage image = tinted.pixmap(QSize(22, 22), 1.0, mode, state).toImage();
            for (int y = 0; y < image.height(); ++y)
                for (int x = 0; x < image.width(); ++x)
                    if (qAlpha(image.pixel(x, y)) == 255)
                        return QColor(image.pixel(x, y));
            return QColor();
        };
        QCOMPARE(colourOf(QIcon::Normal, QIcon::Off), QColor(Qt::white));
        QCOMPARE(colourOf(QIcon::Normal, QIcon::On), QColor(Qt::red));
        QCOMPARE(colourOf(QIcon::Active, QIcon::Off), QColor(Qt::white));
        QCOMPARE(colourOf(QIcon::Disabled, QIcon::Off), QColor(Qt::gray));
        // Without a colour for On or Disabled: the one for Off.
        const QIcon plain = tintedIcon(icon, Qt::white);
        const QImage on = plain.pixmap(QSize(22, 22), 1.0, QIcon::Normal, QIcon::On).toImage();
        QCOMPARE(QColor(on.pixel(2, 5)), QColor(Qt::white));
    }
};

QTEST_MAIN(TestTintedIcon)
#include "test_tintedicon.moc"

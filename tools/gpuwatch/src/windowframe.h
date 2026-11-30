// SPDX-License-Identifier: MIT
#pragma once

#include <QAbstractButton>
#include <QObject>
#include <QWidget>

#include <vector>

class QMainWindow;

// Client-side window decorations: the header is the title bar.

// A flat round title bar button with a painted glyph in the text colour;
// the close button turns red under the mouse.
class WindowButton : public QAbstractButton
{
public:
    enum class Kind { Minimize, Maximize, Restore, Close };

    WindowButton(Kind kind, QWidget *parent = nullptr);
    void setKind(Kind kind);
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    Kind m_kind;
    bool m_hover = false;
};

// A thin vertical separator, exactly one device pixel wide on a whole
// pixel column, so it shows at fractional scales too.
class Separator : public QWidget
{
public:
    explicit Separator(QWidget *parent = nullptr);
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
};

// Makes a frameless window behave like a decorated one: dragging the given
// areas moves it, a double click there toggles maximised, invisible grips
// on the outer 6 px (12 in the corners) resize it with matching
// cursors, and a 1 px border with rounded top corners is drawn over it
// while it is neither maximised nor fullscreen.
class WindowFrame : public QObject
{
public:
    WindowFrame(QMainWindow *window, std::vector<QWidget *> dragAreas);

    // Corner radius of the window, logical px.
    static constexpr double kRadius = 10;
    // Whether the window shows its border and rounded corners now.
    bool isFramed() const;
    // More areas that move the window, e.g. of a view added later.
    void addDragAreas(const std::vector<QWidget *> &areas);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void updateOverlay();

    QMainWindow *m_window;
    std::vector<QWidget *> m_dragAreas;
    // A press on a drag area: the window moves once the mouse went the
    // drag distance, so a double click still reaches it.
    QWidget *m_pressed = nullptr;
    QPointF m_pressAt;
    QWidget *m_overlay;
    std::vector<QWidget *> m_grips;
};

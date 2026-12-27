#pragma once
// A layout that places its widgets left to right and wraps to a new line when the width runs out.
#include <QLayout>
#include <QVector>

class FlowLayout : public QLayout {
public:
    explicit FlowLayout(QWidget *parent = nullptr, int spacing = 6) : QLayout(parent), m_spacing(spacing) {}
    ~FlowLayout() override {
        while (QLayoutItem *i = takeAt(0)) delete i;
    }
    void addItem(QLayoutItem *item) override { m_items << item; }
    int count() const override { return m_items.size(); }
    QLayoutItem *itemAt(int i) const override { return m_items.value(i); }
    QLayoutItem *takeAt(int i) override { return i >= 0 && i < m_items.size() ? m_items.takeAt(i) : nullptr; }
    Qt::Orientations expandingDirections() const override { return {}; }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int w) const override { return place(QRect(0, 0, w, 0), false); }
    void setGeometry(const QRect &r) override {
        QLayout::setGeometry(r);
        place(r, true);
    }
    QSize sizeHint() const override { return minimumSize(); }
    QSize minimumSize() const override {
        QSize s;
        for (QLayoutItem *i : m_items) s = s.expandedTo(i->minimumSize());
        const QMargins m = contentsMargins();
        return s + QSize(m.left() + m.right(), m.top() + m.bottom());
    }

private:
    int place(const QRect &r, bool apply) const {
        const QMargins m = contentsMargins();
        const QRect a = r.marginsRemoved(m);
        int x = a.x(), y = a.y(), line = 0;
        for (QLayoutItem *i : m_items) {
            const QSize s = i->sizeHint();
            if (x + s.width() > a.right() + 1 && line > 0) {
                x = a.x();
                y += line + m_spacing;
                line = 0;
            }
            if (apply) i->setGeometry(QRect(QPoint(x, y), s));
            x += s.width() + m_spacing;
            line = std::max(line, s.height());
        }
        return y + line - r.y() + m.bottom();
    }
    QVector<QLayoutItem *> m_items;
    int m_spacing;
};

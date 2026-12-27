#include "gui/flowchart.h"

#include "app/theme.h"

#include <QHelpEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QToolTip>
#include <functional>

#include <QSet>

namespace {
constexpr double kBoxH = 46, kGapY = 46, kGapX = 14, kGapFree = 12, kMargin = 6, kMinW = 118, kMaxW = 210;
}

FlowChart::FlowChart(QWidget *parent) : QWidget(parent) {
    setFocusPolicy(Qt::StrongFocus);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
}

void FlowChart::setComponent(const lm::Component *c) {
    boxes_.clear();
    levels_ = 0;
    columns_ = 1;
    const int n = c ? int(c->stages.size()) : 0;
    for (int i = 0; i < n; ++i) {
        const lm::Stage &s = c->stages[i];
        Box b;
        b.name = s.name;
        b.how = s.treatment;
        if (s.parent >= 0 && s.parent < i) b.from << s.parent;
        for (int k : s.mixedWith) if (k >= 0 && k < i && !b.from.contains(k)) b.from << k;
        for (int k : b.from) b.level = std::max(b.level, boxes_[k].level + 1);
        for (const auto &sp : s.specimens) b.rows += int(sp.measurements.size());
        QStringList tip{s.name};
        if (!s.treatment.isEmpty()) tip << s.treatment;
        for (const auto &p : s.parameters) tip << p.name + QStringLiteral(": ") + p.value;
        b.tip = tip.join(QLatin1Char('\n'));
        levels_ = std::max(levels_, b.level + 1);
        boxes_ << b;
    }
    // columns: every branch end gets its own, a parent sits over the middle of what was made from it
    double next = 0;
    QVector<bool> placed(n, false);
    std::function<void(int)> place = [&](int i) {
        if (placed[i]) return;
        placed[i] = true;
        double lo = 1e9, hi = -1;
        for (int k = i + 1; k < n; ++k)
            if (!boxes_[k].from.isEmpty() && boxes_[k].from.first() == i) {
                place(k);
                lo = std::min(lo, boxes_[k].column), hi = std::max(hi, boxes_[k].column);
            }
        boxes_[i].column = hi < 0 ? next++ : (lo + hi) / 2;
    };
    QVector<int> free;   // samples nothing connects: not side by side for ever, but in rows below the rest
    QSet<int> used;
    for (const Box &b : boxes_) for (int k : b.from) used << k;
    for (int i = 0; i < n; ++i) if (boxes_[i].from.isEmpty() && !used.contains(i)) free << i, placed[i] = true;
    for (int i = 0; i < n; ++i) if (boxes_[i].from.isEmpty()) place(i);
    for (int i = 0; i < n; ++i) place(i);
    columns_ = std::max(1.0, next);
    // no two boxes of one level on top of each other (a sample mixed from different branches can land there)
    for (int l = 0; l < levels_; ++l) {
        QVector<int> row;
        for (int i = 0; i < n; ++i) if (boxes_[i].level == l && !free.contains(i)) row << i;
        std::stable_sort(row.begin(), row.end(), [&](int a, int b) { return boxes_[a].column < boxes_[b].column; });
        for (int k = 1; k < row.size(); ++k)
            boxes_[row[k]].column = std::max(boxes_[row[k]].column, boxes_[row[k - 1]].column + 1);
        if (!row.isEmpty()) columns_ = std::max(columns_, boxes_[row.last()].column + 1);
    }
    for (Box &b : boxes_) b.y = b.level * (kBoxH + kGapY);
    height_ = free.size() == n ? 0 : levels_ * kBoxH + (levels_ - 1) * kGapY + kGapFree;
    if (!free.isEmpty()) {
        const int across = std::max(int(columns_), std::min(2, int(free.size())));
        columns_ = std::max(columns_, double(across));
        for (int k = 0; k < free.size(); ++k) boxes_[free[k]].column = k % across, boxes_[free[k]].y = height_ + k / across * (kBoxH + kGapFree);
        height_ += (free.size() + across - 1) / across * (kBoxH + kGapFree);
    }
    height_ = std::max(kBoxH, height_ - kGapFree);
    current_ = std::min(current_, std::max(0, n - 1));
    updateGeometry();
    update();
}

void FlowChart::setCurrent(int stage) {
    current_ = stage;
    update();
}

QSize FlowChart::minimumSizeHint() const {
    return QSize(int(2 * kMargin + columns_ * kMinW + (columns_ - 1) * kGapX), int(2 * kMargin + height_));
}

QRectF FlowChart::rect(int i) const {
    const double w = std::min(kMaxW, (width() - 2 * kMargin - (columns_ - 1) * kGapX) / columns_);
    const double all = columns_ * w + (columns_ - 1) * kGapX, x0 = (width() - all) / 2;
    return QRectF(x0 + boxes_[i].column * (w + kGapX), kMargin + boxes_[i].y, w, kBoxH);
}

void FlowChart::paintEvent(QPaintEvent *) {
    const Theme &th = Theme::current();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    for (int i = 0; i < boxes_.size(); ++i) {   // arrows first, below the boxes
        const QRectF to = rect(i);
        const int m = int(boxes_[i].from.size());
        for (int k = 0; k < m; ++k) {
            const QRectF from = rect(boxes_[i].from[k]);
            const QPointF a(from.center().x(), from.bottom()), b(to.center().x() + (k - (m - 1) / 2.0) * 16, to.top() - 1);
            QPainterPath path(a);
            path.cubicTo(QPointF(a.x(), a.y() + kGapY * 0.45), QPointF(b.x(), b.y() - kGapY * 0.6), b);
            p.setPen(QPen(th.muted, 1.4));
            p.setBrush(Qt::NoBrush);
            p.drawPath(path);
            p.setPen(Qt::NoPen);
            p.setBrush(th.muted);
            p.drawPolygon(QPolygonF{b, b + QPointF(-4, -7), b + QPointF(4, -7)});
        }
    }
    for (int i = 0; i < boxes_.size(); ++i) {
        const Box &b = boxes_[i];
        const QRectF r = rect(i);
        const bool cur = i == current_;
        if (!b.how.isEmpty() && !b.from.isEmpty()) {   // what was done, on the arrow
            p.setFont(Theme::ui(11));
            const QFontMetricsF fm(p.font());
            const QString t = fm.elidedText(b.how, Qt::ElideRight, r.width() - 4);
            QRectF lr(0, 0, fm.horizontalAdvance(t) + 6, fm.height());
            lr.moveCenter(QPointF(r.center().x(), r.top() - 17));
            p.fillRect(lr, th.bg);
            p.setPen(th.muted);
            p.drawText(lr, Qt::AlignCenter, t);
        }
        p.setPen(QPen(cur ? th.accent : th.border2, cur ? 2 : 1));
        p.setBrush(cur ? th.panel2 : th.panel);
        p.drawRoundedRect(r.adjusted(1, 1, -1, -1), 7, 7);
        p.setFont(Theme::ui(13, QFont::DemiBold));
        p.setPen(th.text);
        const QRectF in = r.adjusted(8, 4, -8, -4);
        p.drawText(in, Qt::AlignHCenter | Qt::AlignTop, QFontMetricsF(p.font()).elidedText(b.name, Qt::ElideRight, in.width()));
        p.setFont(Theme::ui(11));
        p.setPen(th.muted);
        p.drawText(in, Qt::AlignHCenter | Qt::AlignBottom, b.rows ? QStringLiteral("%1 measurement%2").arg(b.rows).arg(b.rows == 1 ? "" : "s") : QStringLiteral("no data"));
    }
}

void FlowChart::mousePressEvent(QMouseEvent *e) {
    for (int i = 0; i < boxes_.size(); ++i)
        if (rect(i).contains(e->position())) {
            emit clicked(i);
            return;
        }
}

void FlowChart::keyPressEvent(QKeyEvent *e) {
    const int d = e->key() == Qt::Key_Down || e->key() == Qt::Key_Right ? 1 : e->key() == Qt::Key_Up || e->key() == Qt::Key_Left ? -1 : 0;
    if (!d) return QWidget::keyPressEvent(e);
    if (const int k = current_ + d; k >= 0 && k < boxes_.size()) emit clicked(k);
}

bool FlowChart::event(QEvent *e) {
    if (e->type() == QEvent::ToolTip) {
        auto *h = static_cast<QHelpEvent *>(e);
        for (int i = 0; i < boxes_.size(); ++i)
            if (rect(i).contains(h->pos())) {
                QToolTip::showText(h->globalPos(), boxes_[i].tip, this);
                return true;
            }
        QToolTip::hideText();
        return true;
    }
    return QWidget::event(e);
}

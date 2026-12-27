#pragma once
// Provenance as a flow chart: a box per sample, an arrow for what was done to it. Several arrows into one box: mixed
// or assembled from several samples. Click a box to see that sample's table.
#include "core/samplemodel.h"

#include <QWidget>

class FlowChart : public QWidget {
    Q_OBJECT
public:
    explicit FlowChart(QWidget *parent = nullptr);
    void setComponent(const lm::Component *c);   // copied: names, arrows and the number of measurements
    void setCurrent(int stage);
    QSize sizeHint() const override { return minimumSizeHint(); }
    QSize minimumSizeHint() const override;

signals:
    void clicked(int stage);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    bool event(QEvent *e) override;   // tooltips

private:
    struct Box { QString name, how, tip; int rows = 0; int level = 0; double column = 0, y = 0; QVector<int> from; };
    QRectF rect(int i) const;
    QVector<Box> boxes_;
    int current_ = 0, levels_ = 0;
    double columns_ = 1, height_ = 0;
};

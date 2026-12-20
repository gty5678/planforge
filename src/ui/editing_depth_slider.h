#pragma once
#include <QSlider>

namespace pf::ui {
// Six-tick horizontal editing depth slider. Dragging only previews; release
// commits once. Esc, focus loss, window deactivation or project switch cancel
// the gesture and ignore any late release event.
class EditingDepthSlider final : public QSlider {
    Q_OBJECT
public:
    explicit EditingDepthSlider(QWidget *parent = nullptr);
    int appliedValue() const { return applied_; }
    void setAppliedValue(int value);
    void setCustomMode(bool custom);
    bool customMode() const { return custom_; }
    bool gestureActive() const { return gesture_; }
    int hoveredValue() const { return hoverValue_; }
    QRect sliderArea() const;
    int tickX(int value) const;
public slots:
    void cancelGesture();
signals:
    void previewRequested(int value);
    void commitRequested(int value);
    void cancelRequested();
    void hovered(int value);
protected:
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    bool event(QEvent *event) override;
private:
    int valueAt(qreal x) const;
    qreal dragPosition(qreal x) const;
    void beginGesture(const QPointF &pos);
    void updateHover(int value);
    int applied_ = 1;
    int preview_ = -1;
    int hoverValue_ = -1;
    qreal dragX_ = 0;
    qreal grabOffset_ = 0;
    bool gesture_ = false;
    bool cancelled_ = false;
    bool custom_ = false;
};
}

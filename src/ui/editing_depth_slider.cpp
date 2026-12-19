#include "editing_depth_slider.h"
#include "editing_depth.h"
#include <QFocusEvent>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QStyle>
#include <QToolTip>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

namespace pf::ui {
namespace {
// Custom painted track metrics. The label band below the track holds the
// six fixed preset codes; everything above it is the interactive slider area.
constexpr int LabelBand = 20;
constexpr int SideMargin = 14;
constexpr int TrackHeight = 6;
constexpr qreal ThumbRadius = 8.0;
QColor withAlpha(QColor color, int alpha){
    color.setAlpha(alpha);
    return color;
}
}

EditingDepthSlider::EditingDepthSlider(QWidget *parent) : QSlider(Qt::Horizontal, parent){
    setObjectName("editingDepthSlider");
    setRange(0, int(EditingDepth::L5));
    setSingleStep(1);
    setPageStep(1);
    setTickInterval(1);
    setTickPosition(QSlider::TicksBelow);
    setTracking(false);
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setCursor(Qt::PointingHandCursor);
    setMinimumHeight(44);
    setMinimumWidth(230);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    setAccessibleName("编辑深度");
    setAccessibleDescription("六档编辑深度滑条，左右键切换档位，拖动仅预览，松开后应用。");
    setToolTip("切换只改变界面显示，已设置的条件仍参与排程。");
    setValue(applied_);
}
void EditingDepthSlider::setAppliedValue(int value){
    value = std::clamp(value, minimum(), maximum());
    const bool changed = applied_ != value || preview_ >= 0 || gesture_ || cancelled_ ||
        sliderPosition() != value || QSlider::value() != value;
    applied_ = value;
    preview_ = -1;
    gesture_ = false;
    cancelled_ = false;
    setSliderDown(false);
    if(QSlider::value() != value) setValue(value);
    if(sliderPosition() != value) setSliderPosition(value);
    setAccessibleDescription(QString("当前 %1；切换只改变界面显示，已设置的条件仍参与排程。")
        .arg(value >= 0 && value <= 5 ? editingDepthDisplayName(static_cast<EditingDepth>(value)) : QString()));
    if(!changed) return;
    update();
}
void EditingDepthSlider::setCustomMode(bool custom){
    if(custom_ == custom) return;
    custom_ = custom;
    update();
}
QRect EditingDepthSlider::sliderArea() const{
    return QRect(0, 0, width(), std::max(24, height() - LabelBand));
}
int EditingDepthSlider::tickX(int value) const{
    const int left = SideMargin;
    const int right = std::max(left + 1, width() - SideMargin);
    const int span = right - left;
    const int count = std::max(1, maximum() - minimum());
    const int clamped = std::clamp(value, minimum(), maximum());
    return left + int(std::lround(double(span * (clamped - minimum())) / double(count)));
}
int EditingDepthSlider::valueAt(const QPoint &pos) const{
    const int left = SideMargin;
    const int right = std::max(left + 1, width() - SideMargin);
    const int span = std::max(1, right - left);
    const int x = std::clamp(pos.x(), left, right);
    return QStyle::sliderValueFromPosition(minimum(), maximum(), x - left, span, false);
}
void EditingDepthSlider::beginGesture(int value){
    value = std::clamp(value, minimum(), maximum());
    setFocus(Qt::MouseFocusReason);
    QToolTip::hideText();
    hoverValue_ = -1;
    gesture_ = true;
    cancelled_ = false;
    preview_ = value;
    setSliderDown(true);
    setSliderPosition(value);
    setCursor(Qt::ClosedHandCursor);
    emit previewRequested(value);
    update();
}
void EditingDepthSlider::cancelGesture(){
    if(gesture_){
        gesture_ = false;
        cancelled_ = true;
        preview_ = -1;
        setSliderDown(false);
        setSliderPosition(applied_);
        setValue(applied_);
        setCursor(Qt::PointingHandCursor);
        emit cancelRequested();
        update();
    } else if(preview_ >= 0){
        preview_ = -1;
        update();
    }
}
void EditingDepthSlider::mousePressEvent(QMouseEvent *event){
    if(event->button() != Qt::LeftButton){
        event->ignore();
        return;
    }
    // Track, ticks and labels all snap to the nearest tick immediately.
    beginGesture(valueAt(event->pos()));
    event->accept();
}
void EditingDepthSlider::mouseMoveEvent(QMouseEvent *event){
    if(!gesture_){
        // Hovering explains each tick without touching applied/preview state.
        const int value=valueAt(event->pos());
        updateHover(value,event->globalPosition().toPoint());
        event->accept();
        return;
    }
    const int value = valueAt(event->pos());
    if(value != preview_){
        preview_ = value;
        setSliderPosition(value);
        emit previewRequested(value);
        update();
    }
    event->accept();
}
QString EditingDepthSlider::tooltipTextFor(int value) const{
    const auto &preset=editingDepthPreset(static_cast<EditingDepth>(std::clamp(value,minimum(),maximum())));
    return QString("%1\n用途：%2\n新增：%3")
        .arg(editingDepthDisplayName(preset.depth),preset.summary,preset.additions.join("、"));
}
void EditingDepthSlider::updateHover(int value,const QPoint &globalPos){
    value=std::clamp(value,minimum(),maximum());
    if(value!=hoverValue_){
        hoverValue_=value;
        emit hovered(value);
        update();
    }
    if(hoverValue_>=0){
        const QString text=tooltipTextFor(hoverValue_);
        // Re-showing the same tip on every mouse move makes Qt recreate the
        // tooltip window continuously, which reads as constant flicker.
        if(!QToolTip::isVisible() || QToolTip::text() != text)
            QToolTip::showText(globalPos,text,this,QRect(),60000);
        setAccessibleDescription(text);
    }
}
void EditingDepthSlider::leaveEvent(QEvent *event){
    if(!gesture_){
        hoverValue_=-1;
        QToolTip::hideText();
        update();
    }
    QSlider::leaveEvent(event);
}
void EditingDepthSlider::mouseReleaseEvent(QMouseEvent *event){
    if(event->button() != Qt::LeftButton){
        event->ignore();
        return;
    }
    if(!gesture_){
        // Late release after Esc/cancel/focus loss must never commit.
        cancelled_ = false;
        event->accept();
        return;
    }
    const int value = valueAt(event->pos());
    gesture_ = false;
    cancelled_ = false;
    preview_ = -1;
    setSliderDown(false);
    setSliderPosition(value);
    setValue(value);
    setCursor(Qt::PointingHandCursor);
    emit commitRequested(value);
    update();
    event->accept();
}
void EditingDepthSlider::keyPressEvent(QKeyEvent *event){
    const int current = std::clamp(sliderPosition(), minimum(), maximum());
    int target = -1;
    switch(event->key()){
        case Qt::Key_Escape:
            if(gesture_ || preview_ >= 0){
                cancelGesture();
                event->accept();
                return;
            }
            break;
        case Qt::Key_Left:
        case Qt::Key_Down: target = std::max(minimum(), current - 1); break;
        case Qt::Key_Right:
        case Qt::Key_Up: target = std::min(maximum(), current + 1); break;
        case Qt::Key_Home: target = minimum(); break;
        case Qt::Key_End: target = maximum(); break;
        case Qt::Key_PageUp: target = std::max(minimum(), current - 1); break;
        case Qt::Key_PageDown: target = std::min(maximum(), current + 1); break;
        case Qt::Key_Return:
        case Qt::Key_Enter: target = applied_; break;
        default: break;
    }
    if(target < 0){
        QSlider::keyPressEvent(event);
        return;
    }
    if(custom_ && event->key() != Qt::Key_Return && event->key() != Qt::Key_Enter && target == applied_){
        // Arrow at the boundary of the nearest preset: stay in custom mode.
        event->accept();
        return;
    }
    gesture_ = false;
    preview_ = -1;
    emit commitRequested(target);
    event->accept();
}
void EditingDepthSlider::wheelEvent(QWheelEvent *event){
    // Wheel fly-over must not change the depth.
    event->ignore();
}
void EditingDepthSlider::focusOutEvent(QFocusEvent *event){
    if(gesture_) cancelGesture();
    QSlider::focusOutEvent(event);
}
bool EditingDepthSlider::event(QEvent *event){
    if(event->type() == QEvent::ToolTip){
        // Qt delivers a delayed ToolTip request after the cursor rests on the
        // widget. Answer it with the same per-tick text as immediate hover;
        // letting QWidget show the static toolTip() property would replace the
        // tick hint after every pause and alternate between two tooltips.
        auto *help = static_cast<QHelpEvent *>(event);
        const int value = valueAt(help->pos());
        if(!gesture_ && value != hoverValue_){
            hoverValue_ = value;
            emit hovered(value);
            update();
        }
        const QString text = tooltipTextFor(value);
        if(!QToolTip::isVisible() || QToolTip::text() != text)
            QToolTip::showText(help->globalPos(), text, this, QRect(), 60000);
        setAccessibleDescription(text);
        help->accept();
        return true;
    }
    if(event->type() == QEvent::WindowDeactivate || event->type() == QEvent::Hide || event->type() == QEvent::UngrabMouse){
        if(gesture_) cancelGesture();
    }
    if(event->type() == QEvent::EnabledChange && !isEnabled()){
        // The control is never disabled for custom mode, but guard external callers.
        if(gesture_) cancelGesture();
    }
    return QSlider::event(event);
}
void EditingDepthSlider::paintEvent(QPaintEvent *){
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    const bool enabled = isEnabled();
    const bool previewing = preview_ >= 0;
    // While previewing a preset the thumb and fills use the regular preset
    // styling even if the committed mode is custom.
    const bool customLook = custom_ && !previewing;
    const QColor background = palette().color(QPalette::Window);
    // Always repaint the whole (opaque) widget so hover/press repaints never
    // leave remnants of the previous thumb or labels behind.
    painter.fillRect(rect(), background);

    const QColor accent = enabled
        ? (customLook ? QColor("#67879c") : palette().color(QPalette::Highlight))
        : QColor("#9aa5ab");
    const QColor trackOff = enabled
        ? QColor(customLook ? "#e1e8ed" : "#dbe4ea")
        : QColor("#e6eaed");
    const QColor tickOff = enabled ? QColor("#9db0bd") : QColor("#b8c2c9");
    const QColor mutedText = enabled ? QColor("#66798a") : QColor("#a1abb2");
    const QColor hoverText = enabled ? QColor("#17324d") : QColor("#8c979e");
    const QColor activeText = enabled ? accent : QColor("#8c979e");

    const int shown = previewing ? preview_ : applied_;
    const int clampedShown = std::clamp(shown, minimum(), maximum());
    const QRect area = sliderArea();
    const qreal centerY = area.top() + area.height() / 2.0;
    const qreal firstX = tickX(minimum());
    const qreal lastX = tickX(maximum());
    const qreal shownX = tickX(clampedShown);

    const QRectF track(firstX, centerY - TrackHeight / 2.0, lastX - firstX, TrackHeight);
    painter.setPen(Qt::NoPen);
    painter.setBrush(trackOff);
    painter.drawRoundedRect(track, TrackHeight / 2.0, TrackHeight / 2.0);

    // Filled portion up to the shown tick, like a model-strength meter.
    if(shownX > firstX){
        const QRectF fill(firstX, track.top(), shownX - firstX, track.height());
        painter.setBrush(accent);
        painter.drawRoundedRect(fill, TrackHeight / 2.0, TrackHeight / 2.0);
    }

    // Hover halos sit under the tick dots.
    if(!gesture_ && hoverValue_ >= minimum() && hoverValue_ <= maximum() && hoverValue_ != clampedShown){
        const qreal hoverX = tickX(hoverValue_);
        painter.setPen(Qt::NoPen);
        painter.setBrush(withAlpha(accent, enabled ? 36 : 18));
        painter.drawEllipse(QPointF(hoverX, centerY), 6.0, 6.0);
    }

    // Discrete tick dots; ticks already covered by the fill become light.
    for(int value = minimum(); value <= maximum(); ++value){
        const qreal x = tickX(value);
        const bool onFilled = value <= clampedShown;
        QColor dot = onFilled ? QColor(255, 255, 255, customLook ? 190 : 235) : tickOff;
        if(!gesture_ && value == hoverValue_ && value != clampedShown) dot = accent;
        painter.setPen(Qt::NoPen);
        painter.setBrush(dot);
        painter.drawEllipse(QPointF(x, centerY), 1.9, 1.9);
    }

    // Thumb with a soft two-step shadow and optional focus halo.
    const qreal radius = gesture_ ? ThumbRadius + 0.8 : (hoverValue_ >= 0 ? ThumbRadius + 0.4 : ThumbRadius);
    if(gesture_ || hasFocus()){
        painter.setPen(Qt::NoPen);
        painter.setBrush(withAlpha(accent, gesture_ ? 44 : 30));
        painter.drawEllipse(QPointF(shownX, centerY), radius + 5.0, radius + 5.0);
    }
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(15, 35, 50, 20));
    painter.drawEllipse(QPointF(shownX, centerY + 1.6), radius + 2.4, radius + 2.4);
    painter.setBrush(QColor(15, 35, 50, 26));
    painter.drawEllipse(QPointF(shownX, centerY + 0.9), radius + 1.1, radius + 1.1);
    painter.setBrush(enabled ? QColor("#ffffff") : QColor("#f0f3f5"));
    painter.setPen(QPen(accent, gesture_ ? 2.4 : 2.0));
    painter.drawEllipse(QPointF(shownX, centerY), radius, radius);

    // Preset labels under each tick. Active and hovered ticks use stronger type.
    QFont labelFont = font();
    if(labelFont.pixelSize() > 0)
        labelFont.setPixelSize(std::max(10, labelFont.pixelSize() - 3));
    else
        labelFont.setPointSizeF(std::max(7.0, labelFont.pointSizeF() - 1.5));
    const qreal labelTop = height() - LabelBand + 1.0;
    for(int value = minimum(); value <= maximum(); ++value){
        const qreal x = tickX(value);
        const bool active = value == clampedShown;
        const bool hovered = !gesture_ && value == hoverValue_;
        QFont fontForValue = labelFont;
        fontForValue.setBold(active || hovered);
        painter.setFont(fontForValue);
        QColor color = mutedText;
        if(customLook){
            if(active) color = enabled ? QColor("#405a6b") : mutedText;
            else if(hovered) color = hoverText;
        }else{
            if(active) color = activeText;
            else if(hovered) color = hoverText;
        }
        painter.setPen(color);
        const QRectF band(x - 18.0, labelTop, 36.0, LabelBand - 4.0);
        const QString label = editingDepthPreset(static_cast<EditingDepth>(value)).code;
        painter.drawText(band, Qt::AlignHCenter | Qt::AlignVCenter, label);
        if(active){
            painter.setPen(Qt::NoPen);
            painter.setBrush(withAlpha(color, customLook ? 150 : 220));
            painter.drawRoundedRect(QRectF(x - 6.0, height() - 3.5, 12.0, 2.0), 1.0, 1.0);
        }else if(hovered){
            painter.setPen(Qt::NoPen);
            painter.setBrush(withAlpha(accent, 110));
            painter.drawRoundedRect(QRectF(x - 4.0, height() - 3.0, 8.0, 1.5), 0.75, 0.75);
        }
    }
}
}

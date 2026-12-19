#include "editing_depth_slider.h"
#include "editing_depth.h"
#include <QFocusEvent>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QStyleOptionSlider>
#include <QStylePainter>
#include <QToolTip>
#include <QWheelEvent>
#include <algorithm>

namespace pf::ui {
namespace {
constexpr int LabelBand = 18;
QStyleOptionSlider optionFor(const QSlider *slider, int position, bool down){
    QStyleOptionSlider opt;
    opt.initFrom(const_cast<QSlider *>(slider));
    opt.rect = QRect(0, 0, slider->width(), std::max(18, slider->height() - LabelBand));
    opt.sliderPosition = position;
    opt.sliderValue = position;
    opt.minimum = slider->minimum();
    opt.maximum = slider->maximum();
    opt.singleStep = 1;
    opt.pageStep = 1;
    opt.tickInterval = 1;
    opt.tickPosition = QSlider::TicksBelow;
    opt.orientation = Qt::Horizontal;
    opt.upsideDown = false;
    opt.activeSubControls = down ? QStyle::SC_SliderHandle : QStyle::SC_None;
    return opt;
}
QRect handleTravel(const QSlider *slider, const QStyleOptionSlider &opt, int *sliderMin, int *sliderMax){
    const QRect groove = slider->style()->subControlRect(QStyle::CC_Slider, &opt, QStyle::SC_SliderGroove, slider);
    const QRect handle = slider->style()->subControlRect(QStyle::CC_Slider, &opt, QStyle::SC_SliderHandle, slider);
    const int half = std::max(1, handle.width() / 2);
    if(sliderMin) *sliderMin = groove.x() + half;
    if(sliderMax) *sliderMax = std::max(groove.x() + half, groove.right() + 1 - half);
    return groove;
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
    setMinimumHeight(44);
    setMinimumWidth(210);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    setAccessibleName("编辑深度");
    setAccessibleDescription("六档编辑深度滑条，左右键切换档位，拖动仅预览，松开后应用。");
    setToolTip("切换只改变界面显示，已设置的条件仍参与排程。");
    setValue(applied_);
}
void EditingDepthSlider::setAppliedValue(int value){
    value = std::clamp(value, minimum(), maximum());
    applied_ = value;
    preview_ = -1;
    gesture_ = false;
    cancelled_ = false;
    setSliderDown(false);
    setValue(value);
    setSliderPosition(value);
    setAccessibleDescription(QString("当前 %1；切换只改变界面显示，已设置的条件仍参与排程。")
        .arg(value >= 0 && value <= 5 ? editingDepthDisplayName(static_cast<EditingDepth>(value)) : QString()));
    update();
}
void EditingDepthSlider::setCustomMode(bool custom){
    custom_ = custom;
    update();
}
QRect EditingDepthSlider::sliderArea() const{
    return QRect(0, 0, width(), std::max(18, height() - LabelBand));
}
int EditingDepthSlider::tickX(int value) const{
    const auto opt = optionFor(this, value, false);
    int sliderMin = 0, sliderMax = 0;
    handleTravel(this, opt, &sliderMin, &sliderMax);
    const int span = std::max(0, sliderMax - sliderMin);
    return sliderMin + QStyle::sliderPositionFromValue(minimum(), maximum(),
        std::clamp(value, minimum(), maximum()), span, false);
}
int EditingDepthSlider::valueAt(const QPoint &pos) const{
    const auto opt = optionFor(this, sliderPosition(), gesture_);
    int sliderMin = 0, sliderMax = 0;
    handleTravel(this, opt, &sliderMin, &sliderMax);
    const int span = std::max(1, sliderMax - sliderMin);
    const int x = std::clamp(pos.x(), sliderMin, sliderMax);
    return QStyle::sliderValueFromPosition(minimum(), maximum(), x - sliderMin, span, false);
}
void EditingDepthSlider::beginGesture(int value){
    value = std::clamp(value, minimum(), maximum());
    setFocus(Qt::MouseFocusReason);
    gesture_ = true;
    cancelled_ = false;
    preview_ = value;
    setSliderDown(true);
    setSliderPosition(value);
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
        QToolTip::showText(globalPos,text,this);
        setAccessibleDescription(text);
    }
}
void EditingDepthSlider::leaveEvent(QEvent *event){
    if(!gesture_){
        hoverValue_=-1;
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
    emit commitRequested(value);
    update();
    event->accept();
}
void EditingDepthSlider::keyPressEvent(QKeyEvent *event){
    const int count = maximum() - minimum() + 1;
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
    Q_UNUSED(count);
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
        QToolTip::showText(help->globalPos(), text, this);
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
    QStylePainter painter(this);
    const int shown = preview_ >= 0 ? preview_ : applied_;
    auto opt = optionFor(this, gesture_ ? std::clamp(preview_, minimum(), maximum()) : std::clamp(sliderPosition(), minimum(), maximum()), gesture_);
    opt.rect = sliderArea();
    opt.tickPosition = QSlider::TicksBelow;
    opt.tickInterval = 1;
    painter.drawComplexControl(QStyle::CC_Slider, opt);
    // Keep the track clearly visible in custom mode without disabling the control.
    if(custom_){
        QColor soft = palette().color(QPalette::Mid);
        soft.setAlpha(90);
        const int y = height() - LabelBand / 2 + 4;
        painter.setPen(QPen(soft, 1));
        painter.drawLine(4, y, width() - 4, y);
    }
    QFont font = painter.font();
    font.setPointSizeF(std::max(7.0, font.pointSizeF() - 1.5));
    painter.setFont(font);
    const QColor normal = palette().color(isEnabled() ? QPalette::Active : QPalette::Disabled, QPalette::WindowText);
    for(int value = minimum(); value <= maximum(); ++value){
        const int x = tickX(value);
        const QString label = editingDepthPreset(static_cast<EditingDepth>(value)).code;
        const QRect band(x - 16, height() - LabelBand + 2, 32, LabelBand - 2);
        QFont labelFont = font;
        labelFont.setBold(value == shown || value == hoverValue_ || (custom_ && value == applied_ && preview_ < 0));
        painter.setFont(labelFont);
        QColor color = normal;
        if(value == shown && !custom_) color = palette().color(QPalette::Highlight);
        else if(custom_) color = palette().color(QPalette::Mid);
        painter.setPen(color);
        painter.drawText(band, Qt::AlignHCenter | Qt::AlignVCenter, label);
        if(value == shown && !custom_){
            painter.setPen(QPen(palette().color(QPalette::Highlight), 2));
            painter.drawLine(x - 5, height() - 1, x + 5, height() - 1);
        }else if(value == hoverValue_ && value != shown){
            painter.setPen(QPen(palette().color(QPalette::Highlight), 1, Qt::DotLine));
            painter.drawLine(x - 4, height() - 2, x + 4, height() - 2);
        }
    }
}
}

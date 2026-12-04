#pragma once

#include <QPointF>
#include <QString>
#include <Qt>

#include <functional>
#include <optional>

#include "sa/map/MapFacade.h"

namespace sa::app {

class MapInteraction {
public:
    virtual ~MapInteraction() = default;

    virtual QString prompt() const = 0;
    virtual void click(const map::GeoPoint& at, const QPointF& screen, Qt::KeyboardModifiers modifiers) = 0;
    virtual void hover(const std::optional<map::GeoPoint>& at) { (void)at; }
    virtual bool contextClick(const map::GeoPoint& at) {
        (void)at;
        return false;
    }
    virtual bool canUndo() const { return false; }
    virtual void undo() {}
    virtual bool showsFinish() const { return false; }
    virtual bool canFinish() const { return false; }
    virtual void finish() {}
    virtual void cancel() {}
    virtual bool capturesDrag() const { return false; }
    virtual void drag(const QPointF& from, const QPointF& to, bool released, Qt::KeyboardModifiers modifiers) {
        (void)from;
        (void)to;
        (void)released;
        (void)modifiers;
    }
    virtual bool finished() const { return false; }

    std::function<void()> changed;

protected:
    void notify() {
        if (changed) {
            changed();
        }
    }
};

class DropInteraction : public MapInteraction {
public:
    DropInteraction(std::function<void(const map::GeoPoint&)> drop, std::function<void()> gone,
                    QString prompt = QStringLiteral("Click map to place points"),
                    std::function<void()> rightClick = {})
        : drop_(std::move(drop)), gone_(std::move(gone)), prompt_(std::move(prompt)), rightClick_(std::move(rightClick)) {}

    QString prompt() const override { return prompt_; }

    void click(const map::GeoPoint& at, const QPointF&, Qt::KeyboardModifiers) override {
        if (drop_) {
            drop_(at);
        }
        notify();
    }

    bool contextClick(const map::GeoPoint&) override {
        if (!rightClick_) {
            return false;
        }
        rightClick_();
        return true;
    }

    void cancel() override {
        if (gone_) {
            gone_();
        }
    }

private:
    std::function<void(const map::GeoPoint&)> drop_;
    std::function<void()> gone_;
    QString prompt_;
    std::function<void()> rightClick_;
};

}

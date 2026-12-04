#pragma once

#include <QObject>
#include <QString>
#include <QTimer>

#include <array>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "LiveLayers.h"

class QAction;
class QToolButton;
class QWidget;

namespace sa::app {

struct PointerHooks {
    std::function<QString()> selfUid;
    std::function<QString()> callsign;
    std::function<std::optional<std::pair<double, double>>()> selfPosition;
    std::function<void(const QString& prompt, std::function<void(double lat, double lon)> click, std::function<void()> gone,
                       std::function<void()> rightClick)> arm;
    std::function<void()> disarm;
    std::function<bool(const std::string& xml)> send;
    std::function<std::optional<std::pair<double, double>>(const QString& uid)> contactPosition;
    std::function<void(const std::vector<LivePoint>&, const std::vector<LiveLine>&)> show;
    std::function<void(double lat, double lon, const QString& name)> dropRed;
    std::function<void(double lat, double lon)> goTo;
    std::function<std::optional<std::pair<double, double>>(const QString& text)> parseCoordinate;
    std::function<void(const QString& line)> log;
    QWidget* window = nullptr;
};

class DigitalPointer : public QObject {
    Q_OBJECT

public:
    static constexpr const char* kLayerName = "Digital Pointer";
    static constexpr int kSendMs = 5000;
    static constexpr int kSweepMs = 1000;

    enum class Mode { None, Mark, Pointer1, Pointer2, Pointer3, Reds };

    explicit DigitalPointer(PointerHooks hooks, QObject* parent = nullptr);
    ~DigitalPointer() override;

    QAction* actMark = nullptr;
    std::array<QAction*, 3> actPointer{};
    QAction* actReds = nullptr;
    QAction* actLocal = nullptr;
    QAction* actRemove = nullptr;

    void attach(QAction* action, QToolButton* button);
    void received(const QByteArray& bytes);
    bool removable(std::size_t index) const;
    void removeAt(std::size_t index);
    void removePointer(int index);
    void clearMark();
    void clearLocal();
    void removeAll();
    void placeLocal();

private:
    struct Remote {
        std::string uid;
        QString callsign;
        QString ownerUid;
        double lat = 0.0;
        double lon = 0.0;
        qint64 staleMs = 0;
        int index = 0;
        bool hidden = false;
    };

    void activate(Mode mode);
    void finish();
    void removeActive();
    void clicked(double lat, double lon);
    void send(int index, std::pair<double, double> at, bool remove);
    void tick();
    void sweep();
    void refresh();
    void refreshIcons();

    PointerHooks hooks_;
    Mode mode_ = Mode::None;
    int token_ = 0;
    std::array<std::optional<std::pair<double, double>>, 3> pointers_{};
    std::optional<std::pair<double, double>> local_;
    std::optional<std::pair<double, double>> mark_;
    std::map<std::string, Remote> remote_;
    std::vector<int> shown_;
    std::vector<std::string> shownUids_;
    QTimer sendTimer_;
    QTimer sweepTimer_;
};

}  // namespace sa::app

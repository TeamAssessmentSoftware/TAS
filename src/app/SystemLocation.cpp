#include "SystemLocation.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QGeoCoordinate>
#include <QGeoPositionInfo>
#include <QGeoPositionInfoSource>
#include <QPointer>

#ifdef Q_OS_LINUX
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#endif

#ifdef Q_OS_WIN
#include <winrt/Windows.Devices.Geolocation.h>
#include <winrt/Windows.Foundation.h>

#include <chrono>
#include <functional>
#endif

namespace sa::app {
namespace {

constexpr int kOneShotTimeoutMs = 20000;
constexpr int kFollowIntervalMs = 2000;

#ifdef Q_OS_LINUX
void ensureGeoclueAgent() {
    const QString desktop = qEnvironmentVariable("XDG_CURRENT_DESKTOP").toLower();
    for (const char* own : {"gnome", "phosh", "pantheon", "lipstick"}) {
        if (desktop.contains(QLatin1String(own))) {
            return;
        }
    }
    QString agent;
    for (const char* path : {"/usr/lib/geoclue-2.0/demos/agent", "/usr/libexec/geoclue-2.0/demos/agent"}) {
        if (QFileInfo(QString::fromLatin1(path)).isExecutable()) {
            agent = QFileInfo(QString::fromLatin1(path)).canonicalFilePath();
            break;
        }
    }
    if (agent.isEmpty()) {
        return;
    }
    const QStringList pids = QDir(QStringLiteral("/proc")).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString& pid : pids) {
        if (QFileInfo(QStringLiteral("/proc/%1/exe").arg(pid)).canonicalFilePath() == agent) {
            return;
        }
    }
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.remove(QStringLiteral("LD_LIBRARY_PATH"));
    QProcess process;
    process.setProgram(agent);
    process.setProcessEnvironment(env);
    process.setStandardOutputFile(QProcess::nullDevice());
    process.setStandardErrorFile(QProcess::nullDevice());
    process.startDetached();
}
#endif

}  // namespace

#ifdef Q_OS_WIN

namespace geo = winrt::Windows::Devices::Geolocation;
using winrt::Windows::Foundation::AsyncStatus;
using winrt::Windows::Foundation::IAsyncOperation;

struct SystemLocation::Native {
    geo::Geolocator locator{nullptr};
    winrt::event_token positionToken{};
    winrt::event_token statusToken{};
    bool subscribed = false;
};

namespace {

void postError(const QPointer<SystemLocation>& self, QGeoPositionInfoSource::Error error) {
    QMetaObject::invokeMethod(
        qApp,
        [self, error] {
            if (self) {
                self->failedFromNative(static_cast<int>(error));
            }
        },
        Qt::QueuedConnection);
}

}  // namespace

#else

struct SystemLocation::Native {};

#endif

SystemLocation::SystemLocation(QObject* parent) : QObject(parent) {
#ifdef Q_OS_WIN
    try {
        auto native = std::make_unique<Native>();
        native->locator = geo::Geolocator();
        native->locator.DesiredAccuracy(geo::PositionAccuracy::Default);
        native_ = std::move(native);
        return;
    } catch (...) {
        native_.reset();
    }
#endif
#ifdef Q_OS_LINUX
    ensureGeoclueAgent();
#endif
    source_ = QGeoPositionInfoSource::createDefaultSource(this);
    if (source_ == nullptr) {
        return;
    }
    source_->setPreferredPositioningMethods(QGeoPositionInfoSource::AllPositioningMethods);
    connect(source_, &QGeoPositionInfoSource::positionUpdated, this, &SystemLocation::onUpdate);
    connect(source_, &QGeoPositionInfoSource::errorOccurred, this,
            [this](QGeoPositionInfoSource::Error error) { onError(static_cast<int>(error)); });
}

SystemLocation::~SystemLocation() {
#ifdef Q_OS_WIN
    if (native_ && native_->subscribed) {
        try {
            native_->locator.PositionChanged(native_->positionToken);
            native_->locator.StatusChanged(native_->statusToken);
        } catch (...) {
        }
    }
#endif
}

#ifdef Q_OS_WIN

namespace {

void deliver(const QPointer<SystemLocation>& self, const geo::Geoposition& position,
             const std::function<void(SystemLocation*, double, double, std::optional<double>)>& accept) {
    const auto coordinate = position.Coordinate();
    const auto point = coordinate.Point().Position();
    const double lat = point.Latitude;
    const double lon = point.Longitude;
    const double accuracy = coordinate.Accuracy();
    QMetaObject::invokeMethod(
        qApp,
        [self, lat, lon, accuracy, accept] {
            if (self) {
                accept(self.data(), lat, lon, accuracy > 0.0 ? std::optional<double>(accuracy) : std::nullopt);
            }
        },
        Qt::QueuedConnection);
}

}  // namespace

#endif

void SystemLocation::requestOnce() {
#ifdef Q_OS_WIN
    if (native_) {
        const QPointer<SystemLocation> self(this);
        const geo::Geolocator locator = native_->locator;
        const auto accept = [](SystemLocation* s, double lat, double lon, std::optional<double> acc) {
            s->acceptFix(lat, lon, acc);
        };
        try {
            auto access = geo::Geolocator::RequestAccessAsync();
            access.Completed([self, locator, accept](const IAsyncOperation<geo::GeolocationAccessStatus>& op, AsyncStatus status) {
                try {
                    if (status != AsyncStatus::Completed || op.GetResults() != geo::GeolocationAccessStatus::Allowed) {
                        postError(self, QGeoPositionInfoSource::AccessError);
                        return;
                    }
                    auto fix = locator.GetGeopositionAsync(std::chrono::seconds(30), std::chrono::milliseconds(kOneShotTimeoutMs));
                    fix.Completed([self, accept](const IAsyncOperation<geo::Geoposition>& result, AsyncStatus done) {
                        try {
                            if (done == AsyncStatus::Completed) {
                                deliver(self, result.GetResults(), accept);
                            } else {
                                postError(self, QGeoPositionInfoSource::UpdateTimeoutError);
                            }
                        } catch (...) {
                            postError(self, QGeoPositionInfoSource::UpdateTimeoutError);
                        }
                    });
                } catch (...) {
                    postError(self, QGeoPositionInfoSource::UnknownSourceError);
                }
            });
        } catch (...) {
            emit failed(QStringLiteral("The computer's location service is not available."));
        }
        return;
    }
#endif
    if (source_ == nullptr) {
        emit failed(QStringLiteral("This computer has no location service Qt can use."));
        return;
    }
    source_->requestUpdate(kOneShotTimeoutMs);
}

void SystemLocation::startFollowing() {
    if (!available() || following_) {
        return;
    }
    following_ = true;
#ifdef Q_OS_WIN
    if (native_) {
        const QPointer<SystemLocation> self(this);
        const auto accept = [](SystemLocation* s, double lat, double lon, std::optional<double> acc) {
            s->acceptFix(lat, lon, acc);
        };
        try {
            native_->locator.ReportInterval(kFollowIntervalMs);
            native_->positionToken = native_->locator.PositionChanged(
                [self, accept](const geo::Geolocator&, const geo::PositionChangedEventArgs& args) {
                    try {
                        deliver(self, args.Position(), accept);
                    } catch (...) {
                    }
                });
            native_->statusToken = native_->locator.StatusChanged(
                [self](const geo::Geolocator&, const geo::StatusChangedEventArgs& args) {
                    if (args.Status() == geo::PositionStatus::Disabled) {
                        postError(self, QGeoPositionInfoSource::AccessError);
                    }
                });
            native_->subscribed = true;
        } catch (...) {
            following_ = false;
            emit failed(QStringLiteral("The computer's location service is not available."));
            return;
        }
        requestOnce();
        return;
    }
#endif
    source_->setUpdateInterval(kFollowIntervalMs);
    source_->startUpdates();
}

void SystemLocation::stopFollowing() {
    if (!available() || !following_) {
        return;
    }
    following_ = false;
#ifdef Q_OS_WIN
    if (native_) {
        if (native_->subscribed) {
            try {
                native_->locator.PositionChanged(native_->positionToken);
                native_->locator.StatusChanged(native_->statusToken);
            } catch (...) {
            }
            native_->subscribed = false;
        }
        return;
    }
#endif
    source_->stopUpdates();
}

void SystemLocation::forget() {
    stopFollowing();
    last_.reset();
}

std::optional<SystemFix> SystemLocation::last(std::int64_t maxAgeMs) const {
    if (!last_ || QDateTime::currentMSecsSinceEpoch() - last_->timestampMs > maxAgeMs) {
        return std::nullopt;
    }
    return last_;
}

void SystemLocation::acceptFix(double lat, double lon, std::optional<double> accuracyM) {
    SystemFix fix;
    fix.lat = lat;
    fix.lon = lon;
    fix.accuracyM = accuracyM;
    fix.timestampMs = QDateTime::currentMSecsSinceEpoch();
    last_ = fix;
    emit positionChanged();
}

void SystemLocation::onUpdate(const QGeoPositionInfo& info) {
    if (!info.isValid() || !info.coordinate().isValid()) {
        return;
    }
    std::optional<double> accuracy;
    if (info.hasAttribute(QGeoPositionInfo::HorizontalAccuracy)) {
        accuracy = info.attribute(QGeoPositionInfo::HorizontalAccuracy);
    }
    acceptFix(info.coordinate().latitude(), info.coordinate().longitude(), accuracy);
}

void SystemLocation::failedFromNative(int code) {
    onError(code);
}

void SystemLocation::onError(int code) {
    switch (static_cast<QGeoPositionInfoSource::Error>(code)) {
        case QGeoPositionInfoSource::AccessError:
#ifdef Q_OS_WIN
            emit failed(QStringLiteral("Location is off for desktop apps. Turn it on in Settings ▸ Privacy & security ▸ Location."));
#else
            emit failed(QStringLiteral("Location access was refused. Check that the location service (GeoClue) is enabled."));
#endif
            break;
        case QGeoPositionInfoSource::UpdateTimeoutError:
            emit failed(QStringLiteral("The computer could not work out where it is. Try again, or connect a receiver."));
            break;
        case QGeoPositionInfoSource::ClosedError:
            emit failed(QStringLiteral("The location service closed. Try again."));
            break;
        case QGeoPositionInfoSource::NoError:
            break;
        default:
            emit failed(QStringLiteral("The computer's location service is not available."));
            break;
    }
}

}  // namespace sa::app

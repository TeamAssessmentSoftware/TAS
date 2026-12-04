// The elevation profile of a line on the globe.

#pragma once

#include <QString>
#include <QWidget>

#include <optional>

#include "sa/terrain/ElevationProfile.h"

namespace sa::app {

class ProfilePanel : public QWidget {
    Q_OBJECT

public:
    explicit ProfilePanel(QWidget* parent = nullptr);

    QSize sizeHint() const override;
    // While a profile is shown, tall enough for its figures under the smallest chart.
    QSize minimumSizeHint() const override;

public slots:
    // Heights are being read along the line called `name`.
    void showLoading(const QString& name);
    void showProfile(const QString& name, const sa::terrain::ProfileSummary& summary);
    // Why the line called `name` has no profile, in words.
    void showReason(const QString& name, const QString& reason);
    // No line, so no profile.
    void clear();
    // Shows metric first.
    void setMetricFirst(bool on);

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    QString name_;
    QString text_;  // the loading line, or the reason there is no chart
    std::optional<terrain::ProfileSummary> summary_;
    bool metricFirst_ = false;
};

}  // namespace sa::app

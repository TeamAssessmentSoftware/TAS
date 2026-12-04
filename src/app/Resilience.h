#pragma once

#include <QString>

#include <functional>

class QWidget;

namespace sa::app::resilience {

inline constexpr int kGraphicsExitCode = 75;
inline constexpr int kHangExitCode = 76;

enum class Recovery { None, Crash, Graphics, Hang };

int supervise(int argc, char** argv);

bool supervised();

void keepForExec();

Recovery recoveredFrom();

QString recoveryNotice(Recovery recovery);

void noteMessage(const QString& message);

void watch(QWidget* window, std::function<void()> saveState);

}  // namespace sa::app::resilience

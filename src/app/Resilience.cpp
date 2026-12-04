#include "Resilience.h"

#include "AppLog.h"
#include "Product.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QGuiApplication>
#include <QMetaObject>
#include <QPointer>
#include <QTimer>
#include <QWidget>
#include <QtGlobal>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#else
#include <cerrno>
#include <climits>
#include <csignal>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace sa::app::resilience {
namespace {

constexpr const char* kSupervisedVar = "SA_SUPERVISED";
constexpr const char* kRecoveredVar = "SA_RECOVERED";
constexpr std::int64_t kHangMs = 30000;
constexpr std::int64_t kLeaveGraceMs = 15000;
constexpr std::int64_t kFailureGapMs = 3000;
constexpr std::int64_t kFailureSpanMs = 4000;
constexpr int kFailureCount = 5;

std::int64_t nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

#if !defined(__APPLE__)

constexpr int kMaxRestarts = 3;
constexpr auto kRestartWindow = std::chrono::minutes(10);

const char* reasonName(Recovery r) {
    switch (r) {
        case Recovery::Crash: return "crash";
        case Recovery::Graphics: return "graphics";
        case Recovery::Hang: return "hang";
        case Recovery::None: break;
    }
    return "";
}

bool wantsSupervisor(int argc, char** argv) {
    if (qEnvironmentVariableIsSet(kSupervisedVar) || qEnvironmentVariableIsSet("SA_NO_SUPERVISOR")) {
        return false;
    }
    for (int i = 1; i < argc; ++i) {
        if (argv[i] != nullptr && argv[i][0] == '-') {
            return false;
        }
    }
    return true;
}

struct Restarts {
    std::vector<std::chrono::steady_clock::time_point> times;

    bool allow() {
        const auto now = std::chrono::steady_clock::now();
        std::erase_if(times, [now](auto t) { return now - t > kRestartWindow; });
        if (static_cast<int>(times.size()) >= kMaxRestarts) {
            return false;
        }
        times.push_back(now);
        return true;
    }
};

#endif

#if defined(_WIN32)

Recovery classify(DWORD code) {
    if (code == static_cast<DWORD>(kGraphicsExitCode)) return Recovery::Graphics;
    if (code == static_cast<DWORD>(kHangExitCode)) return Recovery::Hang;
    if (code == 3) return Recovery::Crash;
    if (code >= 0xC0000000UL && code != 0xC000013AUL) return Recovery::Crash;
    return Recovery::None;
}

int superviseChild(int argc, char** argv) {
    if (!wantsSupervisor(argc, argv)) {
        return -1;
    }
    std::wstring self(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, self.data(), static_cast<DWORD>(self.size()));
    if (length == 0 || length >= self.size()) {
        return -1;
    }
    self.resize(length);
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job != nullptr) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags =
            JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_SILENT_BREAKAWAY_OK;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof limits);
    }
    std::wstring command = GetCommandLineW();
    Restarts restarts;
    Recovery reason = Recovery::None;
    for (;;) {
        SetEnvironmentVariableW(L"SA_SUPERVISED", L"1");
        if (reason == Recovery::None) {
            SetEnvironmentVariableW(L"SA_RECOVERED", nullptr);
        } else {
            const std::string name = reasonName(reason);
            SetEnvironmentVariableW(L"SA_RECOVERED", std::wstring(name.begin(), name.end()).c_str());
        }
        STARTUPINFOW startup{};
        startup.cb = sizeof startup;
        GetStartupInfoW(&startup);
        PROCESS_INFORMATION process{};
        std::wstring line = command;
        if (!CreateProcessW(self.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_SUSPENDED, nullptr, nullptr,
                            &startup, &process)) {
            return reason == Recovery::None ? -1 : 1;
        }
        if (job != nullptr) {
            AssignProcessToJobObject(job, process.hProcess);
        }
        ResumeThread(process.hThread);
        CloseHandle(process.hThread);
        WaitForSingleObject(process.hProcess, INFINITE);
        DWORD code = 0;
        GetExitCodeProcess(process.hProcess, &code);
        CloseHandle(process.hProcess);
        reason = classify(code);
        if (reason == Recovery::None || !restarts.allow()) {
            return static_cast<int>(code);
        }
        command = L"\"" + self + L"\"";
        Sleep(1000);
    }
}

#elif defined(__APPLE__)

int superviseChild(int argc, char** argv) {
    static_cast<void>(argc);
    static_cast<void>(argv);
    return -1;
}

#else

volatile pid_t gChild = 0;

void forwardSignal(int sig) {
    const pid_t child = gChild;
    if (child > 0) {
        kill(child, sig);
    }
}

std::string selfPath(const char* argv0) {
#if defined(__linux__)
    char buffer[PATH_MAX];
    const ssize_t n = readlink("/proc/self/exe", buffer, sizeof buffer - 1);
    if (n > 0) {
        buffer[n] = '\0';
        return buffer;
    }
#endif
    return argv0 != nullptr ? std::string(argv0) : std::string();
}

Recovery classify(int status) {
    if (WIFSIGNALED(status)) {
        switch (WTERMSIG(status)) {
            case SIGSEGV:
            case SIGABRT:
            case SIGBUS:
            case SIGFPE:
            case SIGILL:
            case SIGTRAP:
            case SIGSYS: return Recovery::Crash;
            default: return Recovery::None;
        }
    }
    if (WIFEXITED(status)) {
        if (WEXITSTATUS(status) == kGraphicsExitCode) return Recovery::Graphics;
        if (WEXITSTATUS(status) == kHangExitCode) return Recovery::Hang;
    }
    return Recovery::None;
}

int exitCodeOf(int status) {
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    if (WIFSIGNALED(status)) return 128 + WTERMSIG(status);
    return 1;
}

int superviseChild(int argc, char** argv) {
    if (!wantsSupervisor(argc, argv)) {
        return -1;
    }
    const std::string self = selfPath(argv[0]);
    if (self.empty()) {
        return -1;
    }
    std::vector<char*> first(argv, argv + argc);
    first.push_back(nullptr);
    std::vector<char*> again{argv[0], nullptr};
    for (const int sig : {SIGTERM, SIGINT, SIGHUP, SIGQUIT}) {
        struct sigaction action {};
        action.sa_handler = forwardSignal;
        sigemptyset(&action.sa_mask);
        action.sa_flags = SA_RESTART;
        sigaction(sig, &action, nullptr);
    }
    Restarts restarts;
    Recovery reason = Recovery::None;
    for (;;) {
        const pid_t pid = fork();
        if (pid < 0) {
            return reason == Recovery::None ? -1 : 1;
        }
        if (pid == 0) {
            setenv(kSupervisedVar, "1", 1);
            if (reason == Recovery::None) {
                unsetenv(kRecoveredVar);
            } else {
                setenv(kRecoveredVar, reasonName(reason), 1);
            }
            execv(self.c_str(), reason == Recovery::None ? first.data() : again.data());
            _exit(127);
        }
        gChild = pid;
        int status = 0;
        while (waitpid(pid, &status, 0) < 0) {
            if (errno != EINTR) {
                gChild = 0;
                return 1;
            }
        }
        gChild = 0;
        reason = classify(status);
        if (reason == Recovery::None || !restarts.allow()) {
            return exitCodeOf(status);
        }
        std::fprintf(stderr, SA_PRODUCT_SHORT ": restarting after a %s\n", reasonName(reason));
        sleep(1);
    }
}

#endif

struct Inherited {
    bool supervised = false;
    std::string recovered;
};

Inherited& inherited() {
    static Inherited i;
    return i;
}

void setVariable(const char* name, const char* value) {
#if defined(_WIN32)
    _putenv_s(name, value != nullptr ? value : "");
#else
    if (value != nullptr) {
        setenv(name, value, 1);
    } else {
        unsetenv(name);
    }
#endif
}

void adoptInherited() {
    Inherited& i = inherited();
    i.supervised = qEnvironmentVariableIsSet(kSupervisedVar);
    i.recovered = qgetenv(kRecoveredVar).toStdString();
    setVariable(kSupervisedVar, nullptr);
    setVariable(kRecoveredVar, nullptr);
}

struct Watch {
    std::atomic<std::int64_t> beat{0};
    std::atomic<std::int64_t> leavingSince{0};
    std::atomic<int> leavingCode{0};
    std::atomic<bool> active{false};
    std::mutex mutex;
    std::int64_t streakStart = 0;
    std::int64_t lastFailure = 0;
    int streak = 0;
    bool triggered = false;
    QPointer<QWidget> window;
    std::function<void()> save;
    std::string logPath;
};

Watch& watchState() {
    static Watch* w = new Watch();
    return *w;
}

void appendLog(const char* text) {
    const std::string& path = watchState().logPath;
    if (path.empty()) {
        return;
    }
    QFile file(QString::fromStdString(path));
    if (file.open(QIODevice::Append | QIODevice::Text)) {
        const QString line = QStringLiteral("%1 critical %2\n")
                                 .arg(QDateTime::currentDateTimeUtc().toString(Qt::ISODate), QString::fromUtf8(text));
        file.write(line.toUtf8());
    }
}

void leave(int code) {
    Watch& w = watchState();
    w.leavingCode = code;
    w.leavingSince = nowMs();
    if (w.save) {
        w.save();
    }
    QCoreApplication::exit(code);
}

void recoverGraphics() {
    if (!supervised()) {
        qCritical("the map window can no longer draw; close and reopen " SA_PRODUCT_SHORT " to recover");
        return;
    }
    qCritical("the map window can no longer draw; restarting " SA_PRODUCT_SHORT " to recover");
    leave(kGraphicsExitCode);
}

bool isPresentFailure(const QString& message) {
    return message.startsWith(QLatin1String("QRhiGles2: Failed to make context current")) ||
           message.startsWith(QLatin1String("QRhiGles2: Context is lost")) ||
           message.startsWith(QLatin1String("Failed to create swapchain")) ||
           message.contains(QLatin1String("Failed to create RHI swapchain"));
}

void monitor() {
    Watch& w = watchState();
    std::int64_t last = nowMs();
    for (;;) {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        const std::int64_t now = nowMs();
        if (now - last > 5000) {
            w.beat = now;
        }
        last = now;
        const std::int64_t since = w.leavingSince;
        if (since != 0 && now - since > kLeaveGraceMs) {
            appendLog("shutting down for a restart took too long; ending the process");
            std::fflush(nullptr);
            _exit(w.leavingCode);
        }
        const std::int64_t beat = w.beat;
        if (since == 0 && beat != 0 && now - beat > kHangMs && supervised()) {
            appendLog("the interface stopped responding for 30 s; restarting to recover");
            std::fflush(nullptr);
            _exit(kHangExitCode);
        }
    }
}

}  // namespace

int supervise(int argc, char** argv) {
    const int code = superviseChild(argc, argv);
    if (code < 0) {
        adoptInherited();
    }
    return code;
}

bool supervised() { return inherited().supervised; }

void keepForExec() {
    const Inherited& i = inherited();
    setVariable(kSupervisedVar, i.supervised ? "1" : nullptr);
    setVariable(kRecoveredVar, i.recovered.empty() ? nullptr : i.recovered.c_str());
}

Recovery recoveredFrom() {
    const std::string& value = inherited().recovered;
    if (value == "crash") return Recovery::Crash;
    if (value == "graphics") return Recovery::Graphics;
    if (value == "hang") return Recovery::Hang;
    return Recovery::None;
}

QString recoveryNotice(Recovery recovery) {
    switch (recovery) {
        case Recovery::Crash:
            return QStringLiteral(SA_PRODUCT_SHORT " closed unexpectedly and was restarted. The last saved session was restored.");
        case Recovery::Graphics:
            return QStringLiteral(SA_PRODUCT_SHORT " restarted to recover from a graphics driver fault. The last saved session was restored.");
        case Recovery::Hang:
            return QStringLiteral(SA_PRODUCT_SHORT " stopped responding and was restarted. The last saved session was restored.");
        case Recovery::None: break;
    }
    return {};
}

void noteMessage(const QString& message) {
    Watch& w = watchState();
    if (!w.active || !isPresentFailure(message)) {
        return;
    }
    const std::int64_t now = nowMs();
    std::lock_guard lock(w.mutex);
    if (w.streak == 0 || now - w.lastFailure > kFailureGapMs) {
        w.streakStart = now;
        w.streak = 0;
    }
    ++w.streak;
    w.lastFailure = now;
    if (!w.triggered && w.streak >= kFailureCount && now - w.streakStart >= kFailureSpanMs) {
        w.triggered = true;
        QMetaObject::invokeMethod(qApp, &recoverGraphics, Qt::QueuedConnection);
    }
}

void watch(QWidget* window, std::function<void()> saveState) {
    Watch& w = watchState();
    w.window = window;
    w.save = std::move(saveState);
    w.logPath = logFilePath().toStdString();
    w.beat = nowMs();
    w.active = true;
    auto* heartbeat = new QTimer(qApp);
    QObject::connect(heartbeat, &QTimer::timeout, qApp, [] { watchState().beat = nowMs(); });
    heartbeat->start(500);
    QObject::connect(qApp, &QCoreApplication::aboutToQuit, qApp, [] {
        Watch& state = watchState();
        if (state.leavingSince == 0) {
            state.leavingCode = 0;
            state.leavingSince = nowMs();
        }
    });
    if (!qEnvironmentVariableIsSet("SA_NO_WATCHDOG")) {
        std::thread(monitor).detach();
    }
}

}  // namespace sa::app::resilience

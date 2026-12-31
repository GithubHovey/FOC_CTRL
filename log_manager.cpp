#include "log_manager.h"
#include <QDateTime>
#include <QMutexLocker>
#include <cstdio>

namespace {

const char *levelName(int level)
{
    switch (level) {
    case LogManager::LevelDebug: return "DEBUG";
    case LogManager::LevelInfo: return "INFO";
    case LogManager::LevelWarning: return "WARN";
    case LogManager::LevelError: return "ERROR";
    default: return "INFO";
    }
}

void focMessageHandler(QtMsgType type, const QMessageLogContext &context, const QString &msg)
{
    Q_UNUSED(context)
    int level = LogManager::LevelInfo;
    switch (type) {
    case QtDebugMsg: level = LogManager::LevelDebug; break;
    case QtInfoMsg: level = LogManager::LevelInfo; break;
    case QtWarningMsg: level = LogManager::LevelWarning; break;
    case QtCriticalMsg:
    case QtFatalMsg: level = LogManager::LevelError; break;
    }
    LogManager::getInstance()->append(level, msg);
    // 可选：设置环境变量 FOC_CTRL_LOG_STDERR=1 时同步输出到 stderr，便于命令行/自动化排查
    static const bool teeToStderr = qEnvironmentVariableIsSet("FOC_CTRL_LOG_STDERR");
    if (teeToStderr) {
        std::fprintf(stderr, "[%s] %s\n", levelName(level), msg.toLocal8Bit().constData());
        std::fflush(stderr);
    }
}

} // namespace

LogManager *LogManager::getInstance()
{
    static LogManager instance;
    return &instance;
}

LogManager::LogManager(QObject *parent)
    : QObject(parent)
    , m_errorCount(0)
{
}

void LogManager::installHandler()
{
    qInstallMessageHandler(focMessageHandler);
}

int LogManager::errorCount() const
{
    QMutexLocker locker(&m_mutex);
    return m_errorCount;
}

void LogManager::append(int level, const QString &message)
{
    const QString time = QDateTime::currentDateTime().toString("hh:mm:ss.zzz");
    {
        QMutexLocker locker(&m_mutex);
        Entry entry;
        entry.level = level;
        entry.time = time;
        entry.message = message;
        m_entries.append(entry);
        if (level == LevelError) {
            ++m_errorCount;
        }
        while (m_entries.size() > MAX_ENTRIES) {
            const Entry removed = m_entries.takeFirst();
            if (removed.level == LevelError && m_errorCount > 0) {
                --m_errorCount;
            }
        }
    }
    if (level == LevelError) {
        emit errorCountChanged();
    }
    emit entryAdded(QString::fromLatin1(levelName(level)), time, message);
}

void LogManager::clear()
{
    {
        QMutexLocker locker(&m_mutex);
        m_entries.clear();
        m_errorCount = 0;
    }
    emit errorCountChanged();
    emit cleared();
}

QString LogManager::text(bool debug, bool info, bool warning, bool error) const
{
    QStringList lines;
    {
        QMutexLocker locker(&m_mutex);
        for (const Entry &entry : m_entries) {
            bool enabled = false;
            switch (entry.level) {
            case LevelDebug: enabled = debug; break;
            case LevelInfo: enabled = info; break;
            case LevelWarning: enabled = warning; break;
            case LevelError: enabled = error; break;
            }
            if (!enabled) {
                continue;
            }
            lines.append(QString("[%1] [%2] %3")
                             .arg(entry.time, QString::fromLatin1(levelName(entry.level)), entry.message));
        }
    }
    return lines.join('\n');
}

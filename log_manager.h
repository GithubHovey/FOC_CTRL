#ifndef LOG_MANAGER_H
#define LOG_MANAGER_H

#include <QObject>
#include <QString>
#include <QVector>
#include <QMutex>
#include <QtGlobal>

/**
 * @brief 日志管理器（单例）
 *
 * 通过 qInstallMessageHandler 捕获 qDebug/qInfo/qWarning/qCritical/qFatal 输出，
 * 保存最近若干条记录供界面日志窗口显示，并统计 Error 数量。
 */
class LogManager : public QObject
{
    Q_OBJECT
    Q_PROPERTY(int errorCount READ errorCount NOTIFY errorCountChanged)

public:
    enum Level {
        LevelDebug = 0,
        LevelInfo = 1,
        LevelWarning = 2,
        LevelError = 3
    };

    static LogManager *getInstance();

    int errorCount() const;

    // 供 message handler 调用（可在任意线程调用）
    void append(int level, const QString &message);

    Q_INVOKABLE void clear();
    Q_INVOKABLE QString text(bool debug, bool info, bool warning, bool error) const;

    void installHandler();

signals:
    void entryAdded(const QString &level, const QString &time, const QString &message);
    void errorCountChanged();
    void cleared();

private:
    explicit LogManager(QObject *parent = nullptr);
    ~LogManager() override = default;
    LogManager(const LogManager &) = delete;
    LogManager &operator=(const LogManager &) = delete;

    struct Entry {
        int level;
        QString time;
        QString message;
    };

    static const int MAX_ENTRIES = 2000;

    QVector<Entry> m_entries;
    int m_errorCount;
    mutable QMutex m_mutex;
};

#endif // LOG_MANAGER_H

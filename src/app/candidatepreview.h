#pragma once

#include <QObject>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

class CandidatePreview : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString frame READ frame NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(double seconds READ seconds NOTIFY changed)

public:
    QString frame() const { return m_frame; }
    QString error() const { return m_error; }
    double seconds() const { return m_seconds; }
    Q_INVOKABLE void start(const QVariantMap &media, const QString &tool, const QString &proxy);
    Q_INVOKABLE void cancel();

signals:
    void changed();

private:
    struct Job;
    Job *m_job = nullptr;
    QString m_frame, m_error;
    double m_seconds = 0;
};

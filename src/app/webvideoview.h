#pragma once

#include <QQuickItem>
#include <QJsonObject>

class WebVideoView : public QQuickItem
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString address MEMBER m_address NOTIFY addressChanged)
    Q_PROPERTY(QString errorText MEMBER m_error NOTIFY errorTextChanged)
    Q_PROPERTY(QString proxyUrl MEMBER m_proxy NOTIFY proxyUrlChanged)
    Q_PROPERTY(bool fullScreen MEMBER m_fullScreen NOTIFY fullScreenChanged)
    Q_PROPERTY(bool recovering MEMBER m_recovering)

public:
    explicit WebVideoView(QQuickItem *parent = nullptr);
    ~WebVideoView() override;

    Q_INVOKABLE void navigate(const QString &url);
    Q_INVOKABLE void back();
    Q_INVOKABLE void forward();
    Q_INVOKABLE void reload();
    Q_INVOKABLE void readEpisodes();
    Q_INVOKABLE void openEpisode(int attempt, const QString &page, const QString &href);
    Q_INVOKABLE void switchEpisode(int attempt, const QString &page, const QString &label,
                                   const QVariantMap &row, const QString &show);
    Q_INVOKABLE void sampleEpisode(int attempt);
    Q_INVOKABLE void releaseEpisode();
    Q_INVOKABLE void discardPending(const QString &source, const QString &url);
    Q_INVOKABLE void shutdown();

signals:
    void addressChanged();
    void errorTextChanged();
    void proxyUrlChanged();
    void fullScreenChanged();
    void metadataChanged(QString source, QString url, double duration, QString restricted, int attempt);
    void interrupted(int attempt);
    void playbackRead(int attempt, QVariantMap info, QVariantList groups);
    void discovered(QVariantMap candidate);
    void episodesRead(QString page, QString site, QString show, QVariantList groups);

private:
    struct Session;
    Session *m_session = nullptr;
    QString m_address, m_error, m_proxy;
    bool m_fullScreen = false;
    bool m_recovering = false;
    bool m_comReady = false;
    void setError(const QString &message);
    void readPage(int attempt, const QJsonObject &action = {});
};

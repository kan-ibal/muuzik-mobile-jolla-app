#ifndef THEAUDIODBSERVICE_H
#define THEAUDIODBSERVICE_H

#include <QJsonArray>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QObject>
#include <QSet>
#include <qqml.h>

#define THEAUDIODBSERVICE_QML_NAME "TheAudioDbService"

class TheAudioDbService : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool enCours READ estEnCours NOTIFY enCoursChanged)

public:
    static TheAudioDbService& getInstance();
    static void init(QQmlContext *context, QString name = THEAUDIODBSERVICE_QML_NAME);

    Q_INVOKABLE bool estEnCours() const {
        return raf;
    }

    Q_INVOKABLE void annuler();
    Q_INVOKABLE QString biographie(QString const &nom);
    Q_INVOKABLE void effacerBio(QString const &nom);

signals:
    void enCoursChanged();
    void trouveBio(QString donnee);

private slots:
    void reponseNet(QNetworkReply *reply);

private:
    explicit TheAudioDbService(QObject *parent = 0);

    struct PendingFetch {
        int requestId;
        QString cacheKey;
        QString queryName;
        QJsonObject artistObj;
        QJsonArray albumsArray;

        PendingFetch() : requestId(0) {}
    };

    bool raf;
    int currentRequestId;
    QNetworkAccessManager *manager;
    PendingFetch activeFetch;
    QSet<QNetworkReply *> activeReplies;

    void startFetchAlbums(const QJsonObject &artistObj);
    void finalizeFetch();
    void failFetch();
    QString buildNormalizedJson() const;

    static QString sanitizeCacheKey(QString const &nom);
    static QString lireBio(QString const &cacheKey);
    static void ecrireBio(QString const &cacheKey, QString const &data);
    static QString lire(QString const &path);
    static void ecrire(QString const &path, QString const &data);
};

#endif // THEAUDIODBSERVICE_H

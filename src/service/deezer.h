#ifndef DEEZERSERVICE_H
#define DEEZERSERVICE_H

#include <QObject>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSet>
#include <qqml.h>

#define DEEZERSERVICE_QML_NAME "DeezerService"

class DeezerService : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool enCours READ estEnCours NOTIFY enCoursChanged)

public:
    static DeezerService& getInstance();
    static void init(QQmlContext *context, QString name = DEEZERSERVICE_QML_NAME);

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
    explicit DeezerService(QObject *parent = 0);

    struct PendingFetch {
        int requestId;
        QString cacheKey;
        QString queryName;
        QJsonObject artistObj;
        QJsonArray albumsArray;
        QJsonArray relatedArray;
        QJsonArray topTracksArray;
        QList<int> genreIds;
        int pendingCount;

        PendingFetch() : requestId(0), pendingCount(0) {}
    };

    bool raf;
    int currentRequestId;
    QNetworkAccessManager *manager;
    PendingFetch activeFetch;
    QHash<int, QString> genreCache;
    QSet<QNetworkReply *> activeReplies;

    void startFetchDetails(const QJsonObject &artistObj);
    void finalizeFetch();
    void failFetch();
    QString buildNormalizedJson() const;

    static QString sanitizeCacheKey(QString const &nom);
    static QString lireBio(QString const &cacheKey);
    static void ecrireBio(QString const &cacheKey, QString const &data);
    static QString lire(QString const &path);
    static void ecrire(QString const &path, QString const &data);
};

#endif // DEEZERSERVICE_H

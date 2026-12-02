#include "deezer.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QLocale>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTextStream>
#include <QUrl>

#include "config.h"
#include "../qdownloader/qdownloaderservice.h"
#include "../qnetworkwatcher/qnetworkwatcher.h"
#include "../vi18n/vi18n.h"

#include <nemonotifications-qt5/notification.h>

#define LOCALBIO ".bio"
#define LOCALIMG ".img"
#define DATAIMGURL "data://.img"

#define DEEZER_REQ_ID "dz_req_id"
#define DEEZER_REQ_TYPE "dz_req_type"
#define DEEZER_REQ_CACHEKEY "dz_cache_key"
#define DEEZER_REQ_QUERY "dz_query"
#define DEEZER_REQ_GENRE_ID "dz_genre_id"

#define DEEZER_TYPE_SEARCH "search"
#define DEEZER_TYPE_ALBUMS "albums"
#define DEEZER_TYPE_RELATED "related"
#define DEEZER_TYPE_TOP "top"
#define DEEZER_TYPE_GENRE "genre"

#define DEEZER_SEARCH_URL "https://api.deezer.com/search/artist?q=%1&limit=5"
#define DEEZER_ALBUMS_URL "https://api.deezer.com/artist/%1/albums?limit=20"
#define DEEZER_RELATED_URL "https://api.deezer.com/artist/%1/related?limit=20"
#define DEEZER_TOP_URL "https://api.deezer.com/artist/%1/top?limit=10"
#define DEEZER_GENRE_URL "https://api.deezer.com/genre/%1"

static QString formatDuration(int seconds) {
    if (seconds <= 0) {
        return QString();
    }
    const int mins = seconds / 60;
    const int secs = seconds % 60;
    return QString("%1:%2").arg(mins).arg(secs, 2, 10, QLatin1Char('0'));
}

static QString pickArtistImage(const QJsonObject &obj) {
    const QStringList keys = QStringList()
            << QStringLiteral("picture_xl")
            << QStringLiteral("picture_big")
            << QStringLiteral("picture_medium")
            << QStringLiteral("picture_small")
            << QStringLiteral("picture");
    foreach (const QString &key, keys) {
        const QString val = obj.value(key).toString();
        if (!val.isEmpty()) {
            return val;
        }
    }
    return QString();
}

static QString pickAlbumCover(const QJsonObject &obj) {
    const QStringList keys = QStringList()
            << QStringLiteral("cover_big")
            << QStringLiteral("cover_medium")
            << QStringLiteral("cover_xl")
            << QStringLiteral("cover_small")
            << QStringLiteral("cover");
    foreach (const QString &key, keys) {
        const QString val = obj.value(key).toString();
        if (!val.isEmpty()) {
            return val;
        }
    }
    return QString();
}

static QString escapeHtml(const QString &text) {
    QString escaped = text;
    escaped.replace(QLatin1Char('&'), QStringLiteral("&amp;"));
    escaped.replace(QLatin1Char('<'), QStringLiteral("&lt;"));
    escaped.replace(QLatin1Char('>'), QStringLiteral("&gt;"));
    return escaped;
}

DeezerService::DeezerService(QObject *parent) :
    QObject(parent), raf(false), currentRequestId(0), manager(new QNetworkAccessManager(this)) {

    QDir d(QString(QStandardPaths::writableLocation(QStandardPaths::DataLocation)));
    d.mkpath(LOCALBIO);
    d.mkpath(LOCALIMG);

    manager->setNetworkAccessible(QNetworkAccessManager::Accessible);
    connect(manager, SIGNAL(finished(QNetworkReply *)), this, SLOT(reponseNet(QNetworkReply*)));
}

DeezerService& DeezerService::getInstance() {
    static DeezerService instance;
    return instance;
}

void DeezerService::init(QQmlContext *context, QString name) {
    context->setContextProperty(name, &DeezerService::getInstance());
}

void DeezerService::annuler() {
    ++currentRequestId;
    QList<QNetworkReply *> replies = activeReplies.toList();
    activeReplies.clear();
    foreach (QNetworkReply *reply, replies) {
        if (reply) {
            reply->abort();
            reply->deleteLater();
        }
    }
    activeFetch = PendingFetch();
    if (raf) {
        raf = false;
        emit enCoursChanged();
    }
}

QString DeezerService::sanitizeCacheKey(QString const &nom) {
    QString key = nom.trimmed().toLower();
    key.replace(QRegularExpression("[/\\\\:*?\"<>|]"), QStringLiteral("_"));
    return QStringLiteral("dz_") + key;
}

QString DeezerService::biographie(QString const &nom) {
    const QString trimmed = nom.trimmed();
    if (trimmed.isEmpty()) {
        return QString();
    }

    const QString cacheKey = sanitizeCacheKey(trimmed);
    const QString cached = lireBio(cacheKey);
    if (!cached.isEmpty()) {
        return cached;
    }

    if (QNWI.getNetwork() == NetworkType::NONE) {
        return QString();
    }

    if (configService::getInstance().getWifi() && !QNWI.getWifi()) {
        return QString();
    }

    if (raf) {
        annuler();
    }

    ++currentRequestId;
    activeFetch = PendingFetch();
    activeFetch.requestId = currentRequestId;
    activeFetch.cacheKey = cacheKey;
    activeFetch.queryName = trimmed;

    const QByteArray encodedQuery = QUrl::toPercentEncoding(trimmed);
    const QUrl url(QStringLiteral(DEEZER_SEARCH_URL).arg(QString::fromLatin1(encodedQuery)));
    QNetworkRequest request(url);
    request.setRawHeader("User-Agent", "Muuzik SailfishOS");

    QNetworkReply *reply = manager->get(request);
    reply->setProperty(DEEZER_REQ_ID, currentRequestId);
    reply->setProperty(DEEZER_REQ_TYPE, QStringLiteral(DEEZER_TYPE_SEARCH));
    reply->setProperty(DEEZER_REQ_CACHEKEY, cacheKey);
    reply->setProperty(DEEZER_REQ_QUERY, trimmed);
    activeReplies.insert(reply);

    raf = true;
    emit enCoursChanged();

    return QString();
}

void DeezerService::effacerBio(QString const &nom) {
    const QString cacheKey = sanitizeCacheKey(nom);
    QFile f(QStandardPaths::writableLocation(QStandardPaths::DataLocation)
            + "/" + LOCALBIO + "/" + cacheKey + ".json");
    f.remove();
}

void DeezerService::reponseNet(QNetworkReply *reply) {
    activeReplies.remove(reply);

    const int reqId = reply->property(DEEZER_REQ_ID).toInt();
    const QString reqType = reply->property(DEEZER_REQ_TYPE).toString();

    const int statusCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (statusCode == 301 || statusCode == 302) {
        const QUrl newUrl = reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
        if (reqId == currentRequestId && newUrl.isValid()) {
            QNetworkRequest request(newUrl);
            request.setRawHeader("User-Agent", "Muuzik SailfishOS");
            QNetworkReply *redirReply = manager->get(request);
            redirReply->setProperty(DEEZER_REQ_ID, reqId);
            redirReply->setProperty(DEEZER_REQ_TYPE, reqType);
            redirReply->setProperty(DEEZER_REQ_CACHEKEY, reply->property(DEEZER_REQ_CACHEKEY));
            redirReply->setProperty(DEEZER_REQ_QUERY, reply->property(DEEZER_REQ_QUERY));
            redirReply->setProperty(DEEZER_REQ_GENRE_ID, reply->property(DEEZER_REQ_GENRE_ID));
            activeReplies.insert(redirReply);
        }
        reply->close();
        reply->deleteLater();
        return;
    }

    if (reqId != currentRequestId) {
        reply->close();
        reply->deleteLater();
        return;
    }

    QJsonObject rootObj;
    if (reply->error() == QNetworkReply::NoError) {
        const QByteArray payload = reply->readAll();
        const QJsonDocument doc = QJsonDocument::fromJson(payload);
        if (doc.isObject()) {
            const QJsonObject obj = doc.object();
            if (!obj.contains(QStringLiteral("error"))) {
                rootObj = obj;
            }
        }
    }

    const int genreIdProp = reply->property(DEEZER_REQ_GENRE_ID).toInt();

    reply->close();
    reply->deleteLater();

    if (reqType == QStringLiteral(DEEZER_TYPE_SEARCH)) {
        const QJsonArray results = rootObj.value(QStringLiteral("data")).toArray();
        if (results.isEmpty()) {
            failFetch();
            return;
        }

        QJsonObject chosen = results.first().toObject();
        const QString queryLower = activeFetch.queryName.toLower();
        for (int i = 0; i < results.size(); ++i) {
            const QJsonObject candidate = results.at(i).toObject();
            if (candidate.value(QStringLiteral("name")).toString().trimmed().toLower() == queryLower) {
                chosen = candidate;
                break;
            }
        }

        if (chosen.value(QStringLiteral("id")).toVariant().toLongLong() <= 0) {
            failFetch();
            return;
        }

        startFetchDetails(chosen);
        return;
    }

    if (reqType == QStringLiteral(DEEZER_TYPE_ALBUMS)) {
        activeFetch.albumsArray = rootObj.value(QStringLiteral("data")).toArray();
        for (int i = 0; i < activeFetch.albumsArray.size(); ++i) {
            const int gid = activeFetch.albumsArray.at(i).toObject().value(QStringLiteral("genre_id")).toInt();
            if (gid > 0 && !activeFetch.genreIds.contains(gid) && activeFetch.genreIds.size() < 3) {
                activeFetch.genreIds.append(gid);
                if (!genreCache.contains(gid)) {
                    const QUrl gUrl(QStringLiteral(DEEZER_GENRE_URL).arg(gid));
                    QNetworkRequest gReq(gUrl);
                    gReq.setRawHeader("User-Agent", "Muuzik SailfishOS");
                    QNetworkReply *gReply = manager->get(gReq);
                    gReply->setProperty(DEEZER_REQ_ID, reqId);
                    gReply->setProperty(DEEZER_REQ_TYPE, QStringLiteral(DEEZER_TYPE_GENRE));
                    gReply->setProperty(DEEZER_REQ_GENRE_ID, gid);
                    activeReplies.insert(gReply);
                    activeFetch.pendingCount++;
                }
            }
        }
    } else if (reqType == QStringLiteral(DEEZER_TYPE_RELATED)) {
        activeFetch.relatedArray = rootObj.value(QStringLiteral("data")).toArray();
    } else if (reqType == QStringLiteral(DEEZER_TYPE_TOP)) {
        activeFetch.topTracksArray = rootObj.value(QStringLiteral("data")).toArray();
    } else if (reqType == QStringLiteral(DEEZER_TYPE_GENRE)) {
        const int gid = genreIdProp;
        const QString gName = rootObj.value(QStringLiteral("name")).toString().trimmed();
        if (gid > 0 && !gName.isEmpty()) {
            genreCache.insert(gid, gName);
        }
    }

    activeFetch.pendingCount--;
    if (activeFetch.pendingCount <= 0) {
        finalizeFetch();
    }
}

void DeezerService::startFetchDetails(const QJsonObject &artistObj) {
    activeFetch.artistObj = artistObj;
    activeFetch.pendingCount = 3;

    const QString artistId = QString::number(artistObj.value(QStringLiteral("id")).toVariant().toLongLong());

    const QStringList urls = QStringList()
            << QStringLiteral(DEEZER_ALBUMS_URL).arg(artistId)
            << QStringLiteral(DEEZER_RELATED_URL).arg(artistId)
            << QStringLiteral(DEEZER_TOP_URL).arg(artistId);
    const QStringList types = QStringList()
            << QStringLiteral(DEEZER_TYPE_ALBUMS)
            << QStringLiteral(DEEZER_TYPE_RELATED)
            << QStringLiteral(DEEZER_TYPE_TOP);

    for (int i = 0; i < urls.size(); ++i) {
        QNetworkRequest request{QUrl(urls.at(i))};
        request.setRawHeader("User-Agent", "Muuzik SailfishOS");
        QNetworkReply *subReply = manager->get(request);
        subReply->setProperty(DEEZER_REQ_ID, activeFetch.requestId);
        subReply->setProperty(DEEZER_REQ_TYPE, types.at(i));
        activeReplies.insert(subReply);
    }
}

void DeezerService::failFetch() {
    activeFetch = PendingFetch();
    if (raf) {
        raf = false;
        emit enCoursChanged();
    }
    emit trouveBio(QString());
}

void DeezerService::finalizeFetch() {
    const QString json = buildNormalizedJson();
    const QString cacheKey = activeFetch.cacheKey;

    if (!json.isEmpty() && !cacheKey.isEmpty()) {
        ecrireBio(cacheKey, json);
    }

    activeFetch = PendingFetch();
    if (raf) {
        raf = false;
        emit enCoursChanged();
    }
    emit trouveBio(json);
}

QString DeezerService::buildNormalizedJson() const {
    const QJsonObject &artist = activeFetch.artistObj;
    if (artist.isEmpty()) {
        return QString();
    }

    const qint64 artistId = artist.value(QStringLiteral("id")).toVariant().toLongLong();
    const QString artistName = artist.value(QStringLiteral("name")).toString().trimmed();
    QString artistUrl = artist.value(QStringLiteral("link")).toString().trimmed();
    if (artistUrl.isEmpty() && artistId > 0) {
        artistUrl = QStringLiteral("https://www.deezer.com/artist/%1").arg(artistId);
    }

    const int nbAlbum = artist.value(QStringLiteral("nb_album")).toInt();
    const qint64 nbFan = artist.value(QStringLiteral("nb_fan")).toVariant().toLongLong();
    const QString artistPic = pickArtistImage(artist);

    // Tags from resolved genres
    QJsonArray tagArray;
    QStringList genreNames;
    foreach (int gid, activeFetch.genreIds) {
        const QString gName = genreCache.value(gid);
        if (!gName.isEmpty() && !genreNames.contains(gName)) {
            genreNames.append(gName);
            QJsonObject t;
            t.insert(QStringLiteral("name"), gName);
            tagArray.append(t);
        }
    }

    // Build styled text overview from Deezer artist metadata & top tracks
    QStringList bioLines;
    const QLocale loc;
    QString statsLine;
    if (nbAlbum > 0) {
        statsLine += QStringLiteral("<b>%1:</b> %2")
                .arg(escapeHtml(vI18n::getInstance().get(QStringLiteral("bio.deezer.albums"))),
                     loc.toString(nbAlbum));
    }
    if (nbFan > 0) {
        if (!statsLine.isEmpty()) {
            statsLine += QStringLiteral(" &nbsp;&bull;&nbsp; ");
        }
        statsLine += QStringLiteral("<b>%1:</b> %2")
                .arg(escapeHtml(vI18n::getInstance().get(QStringLiteral("bio.deezer.fans"))),
                     loc.toString(nbFan));
    }
    if (!statsLine.isEmpty()) {
        bioLines.append(statsLine);
    }

    if (!activeFetch.topTracksArray.isEmpty()) {
        QString tracksHtml = QStringLiteral("<b>%1:</b>")
                .arg(escapeHtml(vI18n::getInstance().get(QStringLiteral("bio.deezer.toptracks"))));
        const int count = qMin(activeFetch.topTracksArray.size(), 10);
        for (int i = 0; i < count; ++i) {
            const QJsonObject tr = activeFetch.topTracksArray.at(i).toObject();
            const QString title = tr.value(QStringLiteral("title")).toString().trimmed();
            if (title.isEmpty()) {
                continue;
            }
            const QString albumTitle = tr.value(QStringLiteral("album")).toObject().value(QStringLiteral("title")).toString().trimmed();
            const QString dur = formatDuration(tr.value(QStringLiteral("duration")).toInt());
            QString line = QStringLiteral("<br/>%1. %2").arg(i + 1).arg(escapeHtml(title));
            if (!albumTitle.isEmpty()) {
                line += QStringLiteral(" <i>(%1)</i>").arg(escapeHtml(albumTitle));
            }
            if (!dur.isEmpty()) {
                line += QStringLiteral(" &mdash; %1").arg(dur);
            }
            tracksHtml += line;
        }
        bioLines.append(tracksHtml);
    }

    if (bioLines.isEmpty()) {
        bioLines.append(escapeHtml(artistName));
    }

    QJsonObject bioObj;
    bioObj.insert(QStringLiteral("content"), bioLines.join(QStringLiteral("<br/><br/>")));

    QJsonArray artistImages;
    if (!artistPic.isEmpty()) {
        QJsonObject img;
        img.insert(QStringLiteral("size"), QStringLiteral("extralarge"));
        img.insert(QStringLiteral("#text"), artistPic);
        artistImages.append(img);
    }

    QJsonArray similarArtists;
    for (int i = 0; i < activeFetch.relatedArray.size(); ++i) {
        const QJsonObject rel = activeFetch.relatedArray.at(i).toObject();
        const QString relName = rel.value(QStringLiteral("name")).toString().trimmed();
        if (relName.isEmpty()) {
            continue;
        }
        QJsonObject relEntry;
        relEntry.insert(QStringLiteral("name"), relName);
        relEntry.insert(QStringLiteral("url"), rel.value(QStringLiteral("link")).toString());
        QJsonArray relImgs;
        const QString relPic = pickArtistImage(rel);
        if (!relPic.isEmpty()) {
            QJsonObject img;
            img.insert(QStringLiteral("size"), QStringLiteral("extralarge"));
            img.insert(QStringLiteral("#text"), relPic);
            relImgs.append(img);
        }
        relEntry.insert(QStringLiteral("image"), relImgs);
        similarArtists.append(relEntry);
    }

    QJsonArray albumEntries;
    for (int i = 0; i < activeFetch.albumsArray.size(); ++i) {
        const QJsonObject alb = activeFetch.albumsArray.at(i).toObject();
        QString albTitle = alb.value(QStringLiteral("title")).toString().trimmed();
        if (albTitle.isEmpty()) {
            continue;
        }
        const QString relDate = alb.value(QStringLiteral("release_date")).toString();
        if (relDate.length() >= 4) {
            albTitle += QStringLiteral(" (%1)").arg(relDate.left(4));
        }
        QJsonObject albEntry;
        albEntry.insert(QStringLiteral("name"), albTitle);
        albEntry.insert(QStringLiteral("url"), alb.value(QStringLiteral("link")).toString());
        QJsonArray albImgs;
        const QString albCover = pickAlbumCover(alb);
        if (!albCover.isEmpty()) {
            QJsonObject img;
            img.insert(QStringLiteral("size"), QStringLiteral("extralarge"));
            img.insert(QStringLiteral("#text"), albCover);
            albImgs.append(img);
        }
        albEntry.insert(QStringLiteral("image"), albImgs);
        albumEntries.append(albEntry);
    }

    QJsonObject tagsObj;
    tagsObj.insert(QStringLiteral("tag"), tagArray);

    QJsonObject similarObj;
    similarObj.insert(QStringLiteral("artist"), similarArtists);

    QJsonObject normalizedArtist;
    normalizedArtist.insert(QStringLiteral("mbid"), QStringLiteral("dz_%1").arg(artistId));
    normalizedArtist.insert(QStringLiteral("name"), artistName);
    normalizedArtist.insert(QStringLiteral("url"), artistUrl);
    normalizedArtist.insert(QStringLiteral("image"), artistImages);
    normalizedArtist.insert(QStringLiteral("tags"), tagsObj);
    normalizedArtist.insert(QStringLiteral("bio"), bioObj);
    normalizedArtist.insert(QStringLiteral("similar"), similarObj);

    QJsonObject topAlbumsObj;
    topAlbumsObj.insert(QStringLiteral("album"), albumEntries);

    QJsonObject root;
    root.insert(QStringLiteral("source"), QStringLiteral("deezer"));
    root.insert(QStringLiteral("artist"), normalizedArtist);
    root.insert(QStringLiteral("topalbums"), topAlbumsObj);

    return QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact));
}

QString DeezerService::lireBio(QString const &cacheKey) {
    return lire(QStandardPaths::writableLocation(QStandardPaths::DataLocation)
                + "/" + LOCALBIO + "/" + cacheKey + ".json");
}

void DeezerService::ecrireBio(QString const &cacheKey, QString const &data) {
    ecrire(QStandardPaths::writableLocation(QStandardPaths::DataLocation)
           + "/" + LOCALBIO + "/" + cacheKey + ".json", data);
}

QString DeezerService::lire(QString const &path) {
    QString res;
    QFile f(path.toUtf8());
    if (f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QTextStream stream(&f);
        stream.setCodec("UTF-8");
        res = stream.readAll();
        f.close();

        const QString imgDirUrl(
                    "file://" +
                    QStandardPaths::writableLocation(QStandardPaths::DataLocation)
                    + "/" + LOCALIMG);
        res.replace(DATAIMGURL, imgDirUrl);
    }
    return res;
}

void DeezerService::ecrire(QString const &path, QString const &data) {
    if (configService::getInstance().getPasDecache()) {
        return;
    }

    QFile f(path.toUtf8());
    if (f.exists()) {
        return;
    }

    QString cachedData(data);
    const QString imgDir = QStandardPaths::writableLocation(QStandardPaths::DataLocation)
            + "/" + LOCALIMG;

    static const QRegularExpression dzImgRegex(
                QStringLiteral("https://[a-z0-9.-]*dzcdn\\.net/images/[^\"\\s]+\\.(?:jpg|jpeg|png)"));
    QRegularExpressionMatchIterator it = dzImgRegex.globalMatch(data);
    QSet<QString> seenUrls;
    while (it.hasNext()) {
        const QRegularExpressionMatch match = it.next();
        if (!match.hasMatch()) {
            continue;
        }
        const QString imgUrl = match.captured(0);
        if (seenUrls.contains(imgUrl)) {
            continue;
        }
        seenUrls.insert(imgUrl);

        const QString hash = QString::fromLatin1(
                    QCryptographicHash::hash(imgUrl.toUtf8(), QCryptographicHash::Md5).toHex());
        const QString ext = imgUrl.endsWith(QStringLiteral(".png"), Qt::CaseInsensitive)
                ? QStringLiteral(".png")
                : QStringLiteral(".jpg");
        const QString fileName = QStringLiteral("dz_%1%2").arg(hash, ext);
        const QString target = imgDir + "/" + fileName;

        if (!QFile::exists(target)) {
            QDOWNSERVICE.start(imgUrl, target);
        }

        cachedData.replace(imgUrl, QStringLiteral(DATAIMGURL) + "/" + fileName);
    }

    if (!f.open(QIODevice::WriteOnly)) {
        Notification n;
        n.setPreviewBody(vI18n::getInstance().get("bio.erreur.ecriture"));
        n.setHintValue("x-nemo-icon", "image://theme/icon-s-high-importance");
        n.publish();
        return;
    }

    QTextStream stream(&f);
    stream.setCodec("UTF-8");
    stream << cachedData << endl;
    f.close();
}

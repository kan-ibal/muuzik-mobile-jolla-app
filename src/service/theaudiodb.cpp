#include "theaudiodb.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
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

#define TADB_REQ_ID "tadb_req_id"
#define TADB_REQ_TYPE "tadb_req_type"

#define TADB_TYPE_SEARCH "search"
#define TADB_TYPE_ALBUMS "albums"

#define TADB_API_KEY "123"
#define TADB_SEARCH_URL "https://www.theaudiodb.com/api/v1/json/" TADB_API_KEY "/search.php?s=%1"
#define TADB_ALBUMS_URL "https://www.theaudiodb.com/api/v1/json/" TADB_API_KEY "/album.php?i=%1"

static QString escapeHtml(const QString &text) {
    QString escaped = text;
    escaped.replace(QLatin1Char('&'), QStringLiteral("&amp;"));
    escaped.replace(QLatin1Char('<'), QStringLiteral("&lt;"));
    escaped.replace(QLatin1Char('>'), QStringLiteral("&gt;"));
    return escaped;
}

static QString jsonStr(const QJsonObject &obj, const QString &key) {
    const QJsonValue val = obj.value(key);
    if (val.isNull() || val.isUndefined()) {
        return QString();
    }
    const QString s = val.toString().trimmed();
    if (s == QStringLiteral("0") || s.compare(QStringLiteral("null"), Qt::CaseInsensitive) == 0) {
        return QString();
    }
    return s;
}

static QString pickArtistThumb(const QJsonObject &obj) {
    const QStringList keys = QStringList()
            << QStringLiteral("strArtistThumb")
            << QStringLiteral("strArtistWideThumb")
            << QStringLiteral("strArtistFanart")
            << QStringLiteral("strArtistLogo");
    foreach (const QString &key, keys) {
        const QString val = jsonStr(obj, key);
        if (!val.isEmpty()) {
            return val;
        }
    }
    return QString();
}

static QString pickLocalizedBiography(const QJsonObject &obj) {
    QString lang = vI18n::getInstance().getLanguage().trimmed().toLower();
    if (lang.contains(QLatin1Char('-'))) {
        lang = lang.section(QLatin1Char('-'), 0, 0);
    } else if (lang.contains(QLatin1Char('_'))) {
        lang = lang.section(QLatin1Char('_'), 0, 0);
    }

    QString field;
    if (lang == QStringLiteral("de")) {
        field = QStringLiteral("strBiographyDE");
    } else if (lang == QStringLiteral("fr")) {
        field = QStringLiteral("strBiographyFR");
    } else if (lang == QStringLiteral("zh")) {
        field = QStringLiteral("strBiographyCN");
    } else if (lang == QStringLiteral("it")) {
        field = QStringLiteral("strBiographyIT");
    } else if (lang == QStringLiteral("ja")) {
        field = QStringLiteral("strBiographyJP");
    } else if (lang == QStringLiteral("ru")) {
        field = QStringLiteral("strBiographyRU");
    } else if (lang == QStringLiteral("es")) {
        field = QStringLiteral("strBiographyES");
    } else if (lang == QStringLiteral("pt")) {
        field = QStringLiteral("strBiographyPT");
    } else if (lang == QStringLiteral("sv")) {
        field = QStringLiteral("strBiographySE");
    } else if (lang == QStringLiteral("nl")) {
        field = QStringLiteral("strBiographyNL");
    } else if (lang == QStringLiteral("hu")) {
        field = QStringLiteral("strBiographyHU");
    } else if (lang == QStringLiteral("no") || lang == QStringLiteral("nb") || lang == QStringLiteral("nn")) {
        field = QStringLiteral("strBiographyNO");
    } else if (lang == QStringLiteral("he") || lang == QStringLiteral("iw")) {
        field = QStringLiteral("strBiographyIL");
    } else if (lang == QStringLiteral("pl")) {
        field = QStringLiteral("strBiographyPL");
    }

    if (!field.isEmpty()) {
        const QString localized = jsonStr(obj, field);
        if (!localized.isEmpty()) {
            return localized;
        }
    }

    const QString en = jsonStr(obj, QStringLiteral("strBiographyEN"));
    if (!en.isEmpty()) {
        return en;
    }
    return jsonStr(obj, QStringLiteral("strBiography"));
}

TheAudioDbService::TheAudioDbService(QObject *parent) :
    QObject(parent), raf(false), currentRequestId(0), manager(new QNetworkAccessManager(this)) {

    QDir d(QString(QStandardPaths::writableLocation(QStandardPaths::DataLocation)));
    d.mkpath(LOCALBIO);
    d.mkpath(LOCALIMG);

    manager->setNetworkAccessible(QNetworkAccessManager::Accessible);
    connect(manager, SIGNAL(finished(QNetworkReply *)), this, SLOT(reponseNet(QNetworkReply*)));
}

TheAudioDbService& TheAudioDbService::getInstance() {
    static TheAudioDbService instance;
    return instance;
}

void TheAudioDbService::init(QQmlContext *context, QString name) {
    context->setContextProperty(name, &TheAudioDbService::getInstance());
}

void TheAudioDbService::annuler() {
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

QString TheAudioDbService::sanitizeCacheKey(QString const &nom) {
    QString key = nom.trimmed().toLower();
    key.replace(QRegularExpression("[/\\\\:*?\"<>|]"), QStringLiteral("_"));
    return QStringLiteral("tadb_") + key;
}

QString TheAudioDbService::biographie(QString const &nom) {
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
    const QUrl url(QStringLiteral(TADB_SEARCH_URL).arg(QString::fromLatin1(encodedQuery)));
    QNetworkRequest request(url);
    request.setRawHeader("User-Agent", "Muuzik SailfishOS");

    QNetworkReply *reply = manager->get(request);
    reply->setProperty(TADB_REQ_ID, currentRequestId);
    reply->setProperty(TADB_REQ_TYPE, QStringLiteral(TADB_TYPE_SEARCH));
    activeReplies.insert(reply);

    raf = true;
    emit enCoursChanged();

    return QString();
}

void TheAudioDbService::effacerBio(QString const &nom) {
    const QString cacheKey = sanitizeCacheKey(nom);
    QFile f(QStandardPaths::writableLocation(QStandardPaths::DataLocation)
            + "/" + LOCALBIO + "/" + cacheKey + ".json");
    f.remove();
}

void TheAudioDbService::reponseNet(QNetworkReply *reply) {
    activeReplies.remove(reply);

    const int reqId = reply->property(TADB_REQ_ID).toInt();
    const QString reqType = reply->property(TADB_REQ_TYPE).toString();

    const int statusCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (statusCode == 301 || statusCode == 302) {
        const QUrl newUrl = reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
        if (reqId == currentRequestId && newUrl.isValid()) {
            QNetworkRequest request(newUrl);
            request.setRawHeader("User-Agent", "Muuzik SailfishOS");
            QNetworkReply *redirReply = manager->get(request);
            redirReply->setProperty(TADB_REQ_ID, reqId);
            redirReply->setProperty(TADB_REQ_TYPE, reqType);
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
            rootObj = doc.object();
        }
    }

    reply->close();
    reply->deleteLater();

    if (reqType == QStringLiteral(TADB_TYPE_SEARCH)) {
        const QJsonValue artistsVal = rootObj.value(QStringLiteral("artists"));
        if (!artistsVal.isArray()) {
            failFetch();
            return;
        }
        const QJsonArray results = artistsVal.toArray();
        if (results.isEmpty()) {
            failFetch();
            return;
        }

        QJsonObject chosen = results.first().toObject();
        const QString queryLower = activeFetch.queryName.toLower();
        for (int i = 0; i < results.size(); ++i) {
            const QJsonObject candidate = results.at(i).toObject();
            if (candidate.value(QStringLiteral("strArtist")).toString().trimmed().toLower() == queryLower) {
                chosen = candidate;
                break;
            }
        }

        if (chosen.value(QStringLiteral("idArtist")).toString().trimmed().isEmpty()) {
            failFetch();
            return;
        }

        startFetchAlbums(chosen);
        return;
    }

    if (reqType == QStringLiteral(TADB_TYPE_ALBUMS)) {
        const QJsonValue albumVal = rootObj.value(QStringLiteral("album"));
        if (albumVal.isArray()) {
            activeFetch.albumsArray = albumVal.toArray();
        }
        finalizeFetch();
    }
}

void TheAudioDbService::startFetchAlbums(const QJsonObject &artistObj) {
    activeFetch.artistObj = artistObj;

    const QString artistId = artistObj.value(QStringLiteral("idArtist")).toString().trimmed();
    const QUrl url(QStringLiteral(TADB_ALBUMS_URL).arg(QString::fromLatin1(QUrl::toPercentEncoding(artistId))));
    QNetworkRequest request(url);
    request.setRawHeader("User-Agent", "Muuzik SailfishOS");

    QNetworkReply *subReply = manager->get(request);
    subReply->setProperty(TADB_REQ_ID, activeFetch.requestId);
    subReply->setProperty(TADB_REQ_TYPE, QStringLiteral(TADB_TYPE_ALBUMS));
    activeReplies.insert(subReply);
}

void TheAudioDbService::failFetch() {
    activeFetch = PendingFetch();
    if (raf) {
        raf = false;
        emit enCoursChanged();
    }
    emit trouveBio(QString());
}

void TheAudioDbService::finalizeFetch() {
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

QString TheAudioDbService::buildNormalizedJson() const {
    const QJsonObject &artist = activeFetch.artistObj;
    if (artist.isEmpty()) {
        return QString();
    }

    const QString artistId = jsonStr(artist, QStringLiteral("idArtist"));
    const QString artistName = jsonStr(artist, QStringLiteral("strArtist"));
    QString artistUrl;
    if (!artistId.isEmpty()) {
        artistUrl = QStringLiteral("https://www.theaudiodb.com/artist/%1").arg(artistId);
    } else {
        const QString website = jsonStr(artist, QStringLiteral("strWebsite"));
        if (!website.isEmpty()) {
            artistUrl = website.startsWith(QStringLiteral("http"), Qt::CaseInsensitive)
                    ? website
                    : QStringLiteral("https://") + website;
        }
    }

    const QString mbid = jsonStr(artist, QStringLiteral("strMusicBrainzID"));
    const QString artistPic = pickArtistThumb(artist);

    // Tags from style / genre / mood
    QJsonArray tagArray;
    QStringList tagValues;
    const QStringList tagKeys = QStringList()
            << QStringLiteral("strStyle")
            << QStringLiteral("strGenre")
            << QStringLiteral("strMood");
    foreach (const QString &key, tagKeys) {
        const QString val = jsonStr(artist, key);
        if (!val.isEmpty() && !tagValues.contains(val, Qt::CaseInsensitive)) {
            tagValues.append(val);
            QJsonObject t;
            t.insert(QStringLiteral("name"), val);
            tagArray.append(t);
        }
    }

    // Build styled text biography
    QStringList bioParts;
    QStringList headerFacts;
    const QString formedYear = jsonStr(artist, QStringLiteral("intFormedYear"));
    const QString country = jsonStr(artist, QStringLiteral("strCountry"));
    const QString label = jsonStr(artist, QStringLiteral("strLabel"));

    if (!formedYear.isEmpty()) {
        headerFacts.append(QStringLiteral("<b>%1:</b> %2")
                           .arg(escapeHtml(vI18n::getInstance().get(QStringLiteral("bio.theaudiodb.formed"))),
                                escapeHtml(formedYear)));
    }
    if (!country.isEmpty()) {
        headerFacts.append(QStringLiteral("<b>%1:</b> %2")
                           .arg(escapeHtml(vI18n::getInstance().get(QStringLiteral("bio.theaudiodb.country"))),
                                escapeHtml(country)));
    }
    if (!label.isEmpty()) {
        headerFacts.append(QStringLiteral("<b>%1:</b> %2")
                           .arg(escapeHtml(vI18n::getInstance().get(QStringLiteral("bio.theaudiodb.label"))),
                                escapeHtml(label)));
    }
    if (!headerFacts.isEmpty()) {
        bioParts.append(headerFacts.join(QStringLiteral(" &nbsp;&bull;&nbsp; ")));
    }

    QString bioText = pickLocalizedBiography(artist);
    if (!bioText.isEmpty()) {
        QString formattedBio = escapeHtml(bioText);
        formattedBio.replace(QStringLiteral("\r\n"), QStringLiteral("<br/>"));
        formattedBio.replace(QLatin1Char('\n'), QStringLiteral("<br/>"));
        bioParts.append(formattedBio);
    } else if (bioParts.isEmpty()) {
        bioParts.append(escapeHtml(artistName));
    }

    QJsonObject bioObj;
    bioObj.insert(QStringLiteral("content"), bioParts.join(QStringLiteral("<br/><br/>")));

    QJsonArray artistImages;
    if (!artistPic.isEmpty()) {
        QJsonObject img;
        img.insert(QStringLiteral("size"), QStringLiteral("extralarge"));
        img.insert(QStringLiteral("#text"), artistPic);
        artistImages.append(img);
    }

    QJsonArray albumEntries;
    for (int i = 0; i < activeFetch.albumsArray.size(); ++i) {
        const QJsonObject alb = activeFetch.albumsArray.at(i).toObject();
        QString albTitle = jsonStr(alb, QStringLiteral("strAlbum"));
        if (albTitle.isEmpty()) {
            continue;
        }
        const QString relYear = jsonStr(alb, QStringLiteral("intYearReleased"));
        if (!relYear.isEmpty()) {
            albTitle += QStringLiteral(" (%1)").arg(relYear);
        }

        const QString idAlbum = jsonStr(alb, QStringLiteral("idAlbum"));
        const QString albUrl = !idAlbum.isEmpty()
                ? QStringLiteral("https://www.theaudiodb.com/album/%1").arg(idAlbum)
                : artistUrl;

        QString albCover = jsonStr(alb, QStringLiteral("strAlbumThumb"));
        if (albCover.isEmpty()) {
            albCover = jsonStr(alb, QStringLiteral("strAlbumThumbHQ"));
        }

        QJsonObject albEntry;
        albEntry.insert(QStringLiteral("name"), albTitle);
        albEntry.insert(QStringLiteral("url"), albUrl);
        QJsonArray albImgs;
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
    similarObj.insert(QStringLiteral("artist"), QJsonArray());

    QJsonObject normalizedArtist;
    normalizedArtist.insert(QStringLiteral("mbid"), !mbid.isEmpty() ? mbid : QStringLiteral("tadb_%1").arg(artistId));
    normalizedArtist.insert(QStringLiteral("name"), artistName);
    normalizedArtist.insert(QStringLiteral("url"), artistUrl);
    normalizedArtist.insert(QStringLiteral("image"), artistImages);
    normalizedArtist.insert(QStringLiteral("tags"), tagsObj);
    normalizedArtist.insert(QStringLiteral("bio"), bioObj);
    normalizedArtist.insert(QStringLiteral("similar"), similarObj);

    QJsonObject topAlbumsObj;
    topAlbumsObj.insert(QStringLiteral("album"), albumEntries);

    QJsonObject root;
    root.insert(QStringLiteral("source"), QStringLiteral("theaudiodb"));
    root.insert(QStringLiteral("artist"), normalizedArtist);
    root.insert(QStringLiteral("topalbums"), topAlbumsObj);

    return QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact));
}

QString TheAudioDbService::lireBio(QString const &cacheKey) {
    return lire(QStandardPaths::writableLocation(QStandardPaths::DataLocation)
                + "/" + LOCALBIO + "/" + cacheKey + ".json");
}

void TheAudioDbService::ecrireBio(QString const &cacheKey, QString const &data) {
    ecrire(QStandardPaths::writableLocation(QStandardPaths::DataLocation)
           + "/" + LOCALBIO + "/" + cacheKey + ".json", data);
}

QString TheAudioDbService::lire(QString const &path) {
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

void TheAudioDbService::ecrire(QString const &path, QString const &data) {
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

    static const QRegularExpression tadbImgRegex(
                QStringLiteral("https://[a-z0-9.-]*theaudiodb\\.com/images/[^\"\\s]+\\.(?:jpg|jpeg|png)"),
                QRegularExpression::CaseInsensitiveOption);
    QRegularExpressionMatchIterator it = tadbImgRegex.globalMatch(data);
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
        const QString fileName = QStringLiteral("tadb_%1%2").arg(hash, ext);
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

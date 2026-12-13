#include "replaygainutil.h"

#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QtGlobal>

#include <cmath>

#include <taglib/fileref.h>
#include <taglib/tfile.h>
#include <taglib/tpropertymap.h>
#include <taglib/mpegfile.h>
#include <taglib/id3v2tag.h>
#include <taglib/relativevolumeframe.h>
#include <taglib/mp4file.h>
#include <taglib/mp4tag.h>
#include <taglib/opusfile.h>
#include <taglib/flacfile.h>
#include <taglib/wavfile.h>
#include <taglib/aifffile.h>

namespace {

bool parseGainDbString(const QString &raw, double &outDb) {
    QString s = raw.trimmed();
    if (s.isEmpty()) {
        return false;
    }

    s.replace(',', '.');
    static const QRegularExpression unitRx(QStringLiteral("\\s*(dB|LUFS|LU)\\s*$"),
                                           QRegularExpression::CaseInsensitiveOption);
    s.remove(unitRx);
    s = s.trimmed();

    bool ok = false;
    const double val = s.toDouble(&ok);
    if (!ok || !std::isfinite(val) || val < -60.0 || val > 60.0) {
        return false;
    }
    outDb = val;
    return true;
}

bool parsePeakString(const QString &raw, double &outPeak) {
    QString s = raw.trimmed();
    if (s.isEmpty()) {
        return false;
    }

    s.replace(',', '.');
    bool ok = false;
    const double val = s.toDouble(&ok);
    if (!ok || !std::isfinite(val) || val <= 0.0 || val > 64.0) {
        return false;
    }
    outPeak = val;
    return true;
}

bool parseR128GainToRg2Db(const QString &raw, double &outDb) {
    const QString s = raw.trimmed();
    if (s.isEmpty()) {
        return false;
    }

    // RFC 7845 / EBU R128 Opus tags are signed Q7.8 integers (1/256 dB) relative to -23 LUFS.
    // ReplayGain v2 targets -18 LUFS (+5.0 dB relative to -23 LUFS).
    static const QRegularExpression intRx(QStringLiteral("^[+-]?\\d+$"));
    if (intRx.match(s).hasMatch()) {
        bool ok = false;
        const int q7_8 = s.toInt(&ok);
        if (!ok || q7_8 < -32768 || q7_8 > 32767) {
            return false;
        }
        outDb = (static_cast<double>(q7_8) / 256.0) + 5.0;
        return true;
    }

    // Fallback if a tagger wrote R128 gain as floating-point dB/LU string.
    double dbRelMinus23 = 0.0;
    if (!parseGainDbString(s, dbRelMinus23)) {
        return false;
    }
    outDb = dbRelMinus23 + 5.0;
    return true;
}

bool parseReferenceLoudnessOffsetDb(const QString &raw, double &outOffsetDb) {
    const QString trimmed = raw.trimmed();
    if (trimmed.isEmpty()) {
        return false;
    }

    const bool isLufs = trimmed.contains(QLatin1String("LU"), Qt::CaseInsensitive);
    double refVal = 0.0;
    if (!parseGainDbString(trimmed, refVal)) {
        return false;
    }

    if (isLufs || refVal < 0.0) {
        // ReplayGain v2 standard reference is -18.0 LUFS
        outOffsetDb = -18.0 - refVal;
    } else {
        // ReplayGain v1 SPL reference is 89.0 dB (equivalent to -18.0 LUFS)
        outOffsetDb = 89.0 - refVal;
    }
    return true;
}

void applyTagKeyValue(const QString &upperKey, const QString &value, bool isOpus, ReplayGainInfo &info) {
    if (upperKey == QLatin1String("REPLAYGAIN_TRACK_GAIN")) {
        double val = 0.0;
        if ((!info.hasTrackGain || !info.trackFromR128 || !isOpus) && parseGainDbString(value, val)) {
            info.hasTrackGain = true;
            info.trackGainDb = val;
            info.trackFromR128 = false;
        }
    } else if (upperKey == QLatin1String("REPLAYGAIN_ALBUM_GAIN")) {
        double val = 0.0;
        if ((!info.hasAlbumGain || !info.albumFromR128 || !isOpus) && parseGainDbString(value, val)) {
            info.hasAlbumGain = true;
            info.albumGainDb = val;
            info.albumFromR128 = false;
        }
    } else if (upperKey == QLatin1String("REPLAYGAIN_TRACK_PEAK")) {
        double val = 0.0;
        if (!info.hasTrackPeak && parsePeakString(value, val)) {
            info.hasTrackPeak = true;
            info.trackPeak = val;
        }
    } else if (upperKey == QLatin1String("REPLAYGAIN_ALBUM_PEAK")) {
        double val = 0.0;
        if (!info.hasAlbumPeak && parsePeakString(value, val)) {
            info.hasAlbumPeak = true;
            info.albumPeak = val;
        }
    } else if (upperKey == QLatin1String("REPLAYGAIN_REFERENCE_LOUDNESS")) {
        double offset = 0.0;
        if (!info.hasReferenceLoudness && parseReferenceLoudnessOffsetDb(value, offset)) {
            info.hasReferenceLoudness = true;
            info.referenceOffsetDb = offset;
        }
    } else if (upperKey == QLatin1String("R128_TRACK_GAIN")) {
        double val = 0.0;
        if ((isOpus || !info.hasTrackGain) && parseR128GainToRg2Db(value, val)) {
            info.hasTrackGain = true;
            info.trackGainDb = val;
            info.trackFromR128 = true;
        }
    } else if (upperKey == QLatin1String("R128_ALBUM_GAIN")) {
        double val = 0.0;
        if ((isOpus || !info.hasAlbumGain) && parseR128GainToRg2Db(value, val)) {
            info.hasAlbumGain = true;
            info.albumGainDb = val;
            info.albumFromR128 = true;
        }
    }
}

void extractFromPropertyMap(const TagLib::PropertyMap &props, bool isOpus, ReplayGainInfo &info) {
    for (auto it = props.begin(); it != props.end(); ++it) {
        const QString key = QString::fromUtf8(it->first.toCString(true)).trimmed().toUpper();
        if (key.isEmpty() || it->second.isEmpty()) {
            continue;
        }
        if (!key.startsWith(QLatin1String("REPLAYGAIN_")) &&
                !key.startsWith(QLatin1String("R128_"))) {
            continue;
        }

        for (auto vit = it->second.begin(); vit != it->second.end(); ++vit) {
            const QString val = QString::fromUtf8(vit->toCString(true)).trimmed();
            if (!val.isEmpty()) {
                applyTagKeyValue(key, val, isOpus, info);
                break;
            }
        }
    }
}

void extractFromMp4Tag(const TagLib::MP4::Tag *mp4Tag, ReplayGainInfo &info) {
    if (!mp4Tag) {
        return;
    }

    const TagLib::MP4::ItemMap &items = mp4Tag->itemMap();
    for (auto it = items.begin(); it != items.end(); ++it) {
        QString key = QString::fromUtf8(it->first.toCString(true)).trimmed();
        const int lastColon = key.lastIndexOf(QLatin1Char(':'));
        if (lastColon >= 0) {
            key = key.mid(lastColon + 1);
        }
        const QString upperKey = key.trimmed().toUpper();
        if (!upperKey.startsWith(QLatin1String("REPLAYGAIN_")) &&
                !upperKey.startsWith(QLatin1String("R128_"))) {
            continue;
        }

        QString val;
        const TagLib::StringList sl = it->second.toStringList();
        if (!sl.isEmpty()) {
            val = QString::fromUtf8(sl.front().toCString(true)).trimmed();
        } else {
            const TagLib::ByteVectorList bvl = it->second.toByteVectorList();
            if (!bvl.isEmpty()) {
                val = QString::fromUtf8(bvl.front().data(), bvl.front().size()).trimmed();
            }
        }

        if (!val.isEmpty()) {
            applyTagKeyValue(upperKey, val, false, info);
        }
    }
}

void extractFromId3v2Fallback(const TagLib::ID3v2::Tag *id3Tag, ReplayGainInfo &info) {
    if (!id3Tag || (info.hasTrackGain && info.hasAlbumGain)) {
        return;
    }

    const TagLib::ID3v2::FrameList &rva2Frames = id3Tag->frameList("RVA2");
    for (const auto *frame : rva2Frames) {
        const auto *rva2 = dynamic_cast<const TagLib::ID3v2::RelativeVolumeFrame *>(frame);
        if (!rva2) {
            continue;
        }

        const TagLib::List<TagLib::ID3v2::RelativeVolumeFrame::ChannelType> channels = rva2->channels();
        if (channels.isEmpty()) {
            continue;
        }

        TagLib::ID3v2::RelativeVolumeFrame::ChannelType ch = TagLib::ID3v2::RelativeVolumeFrame::MasterVolume;
        if (!channels.contains(ch)) {
            ch = channels.front();
        }

        const double gainDb = static_cast<double>(rva2->volumeAdjustment(ch));
        if (!std::isfinite(gainDb) || gainDb < -60.0 || gainDb > 60.0) {
            continue;
        }

        const QString ident = QString::fromUtf8(rva2->identification().toCString(true)).trimmed().toUpper();
        if (ident.contains(QLatin1String("ALBUM"))) {
            if (!info.hasAlbumGain) {
                info.hasAlbumGain = true;
                info.albumGainDb = gainDb;
                info.albumFromR128 = false;
            }
        } else {
            if (!info.hasTrackGain) {
                info.hasTrackGain = true;
                info.trackGainDb = gainDb;
                info.trackFromR128 = false;
            }
        }
    }
}

} // namespace

ReplayGainInfo ReplayGainUtil::readFromFile(const QString &localPath) {
    ReplayGainInfo info;
    if (localPath.isEmpty()) {
        return info;
    }

    TagLib::FileRef fr(QFile::encodeName(localPath).constData(), false, TagLib::AudioProperties::Fast);
    if (fr.isNull() || !fr.file()) {
        return info;
    }

    const bool isOpus = (dynamic_cast<TagLib::Ogg::Opus::File *>(fr.file()) != nullptr) ||
            (QFileInfo(localPath).suffix().compare(QLatin1String("opus"), Qt::CaseInsensitive) == 0);

    extractFromPropertyMap(fr.file()->properties(), isOpus, info);

    if (const auto *mp4File = dynamic_cast<TagLib::MP4::File *>(fr.file())) {
        extractFromMp4Tag(mp4File->tag(), info);
    }

    if (!info.hasTrackGain || !info.hasAlbumGain) {
        if (auto *mpegFile = dynamic_cast<TagLib::MPEG::File *>(fr.file())) {
            extractFromId3v2Fallback(mpegFile->ID3v2Tag(false), info);
        } else if (auto *flacFile = dynamic_cast<TagLib::FLAC::File *>(fr.file())) {
            extractFromId3v2Fallback(flacFile->ID3v2Tag(false), info);
        } else if (auto *wavFile = dynamic_cast<TagLib::RIFF::WAV::File *>(fr.file())) {
            if (wavFile->hasID3v2Tag()) {
                extractFromId3v2Fallback(wavFile->ID3v2Tag(), info);
            }
        } else if (auto *aiffFile = dynamic_cast<TagLib::RIFF::AIFF::File *>(fr.file())) {
            if (aiffFile->hasID3v2Tag()) {
                extractFromId3v2Fallback(aiffFile->tag(), info);
            }
        }
    }

    return info;
}

double ReplayGainUtil::computeTargetGainDb(const ReplayGainInfo &info,
                                           int mode,
                                           bool isRandomPlayback,
                                           int preampDb,
                                           int fallbackDb,
                                           bool preventClipping,
                                           bool *usedReplayGain,
                                           QString *modeUsed) {
    // mode: 0 = Auto (Album unless random playback), 1 = Track, 2 = Album
    const bool preferAlbum = (mode == 2) || (mode == 0 && !isRandomPlayback);

    bool hasGain = false;
    double gain = 0.0;
    double peak = 0.0;
    bool fromR128 = false;
    QString selectedMode;

    if (preferAlbum && info.hasAlbumGain) {
        hasGain = true;
        gain = info.albumGainDb;
        peak = info.hasAlbumPeak ? info.albumPeak : (info.hasTrackPeak ? info.trackPeak : 0.0);
        fromR128 = info.albumFromR128;
        selectedMode = QStringLiteral("Album");
    } else if (info.hasTrackGain) {
        hasGain = true;
        gain = info.trackGainDb;
        peak = info.hasTrackPeak ? info.trackPeak : (info.hasAlbumPeak ? info.albumPeak : 0.0);
        fromR128 = info.trackFromR128;
        selectedMode = QStringLiteral("Track");
    } else if (info.hasAlbumGain) {
        hasGain = true;
        gain = info.albumGainDb;
        peak = info.hasAlbumPeak ? info.albumPeak : (info.hasTrackPeak ? info.trackPeak : 0.0);
        fromR128 = info.albumFromR128;
        selectedMode = QStringLiteral("Album");
    }

    if (hasGain) {
        if (!fromR128 && info.hasReferenceLoudness) {
            gain += info.referenceOffsetDb;
        }
        gain += static_cast<double>(preampDb);
        if (preventClipping && peak > 0.0) {
            const double maxSafeGainDb = -20.0 * std::log10(peak);
            if (gain > maxSafeGainDb) {
                gain = maxSafeGainDb;
            }
        }
        if (usedReplayGain) {
            *usedReplayGain = true;
        }
        if (modeUsed) {
            *modeUsed = selectedMode;
        }
        return gain;
    }

    if (usedReplayGain) {
        *usedReplayGain = false;
    }
    if (modeUsed) {
        *modeUsed = QStringLiteral("Fallback");
    }
    return static_cast<double>(fallbackDb);
}

int ReplayGainUtil::gainDbToPlayerVolume(double gainDb) {
    // QMediaPlayer volume is [0..100] mapped via GStreamer GST_STREAM_VOLUME_FORMAT_CUBIC:
    // linear_gain = (volume / 100)^3  =>  dB = 60 * log10(volume / 100)
    const double clampedDb = qMin(gainDb, 0.0);
    if (clampedDb <= -60.0) {
        return 1;
    }
    const int percent = qRound(100.0 * std::pow(10.0, clampedDb / 60.0));
    return qBound(1, percent, 100);
}

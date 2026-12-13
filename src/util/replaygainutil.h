#ifndef REPLAYGAINUTIL_H
#define REPLAYGAINUTIL_H

#include <QString>

struct ReplayGainInfo {
    bool hasTrackGain;
    double trackGainDb;
    bool trackFromR128;

    bool hasTrackPeak;
    double trackPeak;

    bool hasAlbumGain;
    double albumGainDb;
    bool albumFromR128;

    bool hasAlbumPeak;
    double albumPeak;

    bool hasReferenceLoudness;
    double referenceOffsetDb;

    ReplayGainInfo()
        : hasTrackGain(false)
        , trackGainDb(0.0)
        , trackFromR128(false)
        , hasTrackPeak(false)
        , trackPeak(0.0)
        , hasAlbumGain(false)
        , albumGainDb(0.0)
        , albumFromR128(false)
        , hasAlbumPeak(false)
        , albumPeak(0.0)
        , hasReferenceLoudness(false)
        , referenceOffsetDb(0.0) {}

    bool isValid() const {
        return hasTrackGain || hasAlbumGain;
    }
};

class ReplayGainUtil {
public:
    static ReplayGainInfo readFromFile(const QString &localPath);

    static double computeTargetGainDb(const ReplayGainInfo &info,
                                      int mode,
                                      bool isRandomPlayback,
                                      int preampDb,
                                      int fallbackDb,
                                      bool preventClipping,
                                      bool *usedReplayGain = nullptr,
                                      QString *modeUsed = nullptr);

    static int gainDbToPlayerVolume(double gainDb);
};

#endif // REPLAYGAINUTIL_H

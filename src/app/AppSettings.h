#pragma once

#include <QString>
#include <QStringList>

#include "audio/DspProcessor.h"

struct AppSettings
{
    QStringList folders;
    bool autoplay = true;
    double volume = 1.0;
    int coverSize = 133;
    bool showTrackNumbers = true;
    bool showTrackArtists = true;
    bool showTrackHeader = true;
    QStringList trackFormat = { QStringLiteral("cover"), QStringLiteral("artist"), QStringLiteral("track") };
    bool showCoverWindow = true;
    bool showVisualizer = true;
    bool showAlbumCovers = true;
    int albumCoverSize = 30;
    bool fillBackground = true;
    bool restoreQueue = true;
    bool preferPauseOverPlay = false;
    bool scanOnStart = true;
    bool useGaplessQueue = true;
    bool watchMountedVolumes = true;
    bool showPlaybackErrors = true;
    bool includeIncompleteMetadata = false;
    bool extendedSearch = false;
    bool absoluteCoverCache = true;
    QString downloadLocation;
    bool checkForUpdates = true;
    bool discordRichPresence = true;
    bool lyricsUseMl = true;
    int visualizerRefreshMs = 33;
    double visualizerSlopeDbPerOctave = 4.5;
    double visualizerFactor = 1.0;
    QString visualizerWeighting = QStringLiteral("none");
    int progressBarRefreshMs = 33;
    bool gpuAnimatedBackground = true;
    bool lowEndSaveMode = true;
    QString savedInterfaceMode = QStringLiteral("gui");
    QString outputDeviceName;
    int outputSampleRate = 48000;
    int outputChannels = 2;
    int drivePollIntervalMs = 2000;
    int rescanDebounceMs = 800;
    QString skinName = QStringLiteral("classic");
    QString albumSortMode = QStringLiteral("alphabetical");
    QString backgroundImagePath;
    QStringList extraSkinDirs;
    QString lastfmUsername;
    QString lastfmSessionKey;
    DspSettings dsp;

    void load();
    void save() const;
};

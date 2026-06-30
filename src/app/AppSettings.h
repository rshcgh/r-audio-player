#pragma once

#include <QString>
#include <QStringList>

#include "audio/DspProcessor.h"

struct AppSettings
{
    QStringList folders;
    bool autoplay = true;
    double volume = 1.0;
    int coverSize = 70;
    bool showTrackNumbers = true;
    bool showTrackArtists = true;
    bool showTrackHeader = true;
    QStringList trackFormat = { QStringLiteral("cover"), QStringLiteral("artist"), QStringLiteral("track") };
    bool showCoverWindow = true;
    bool showVisualizer = true;
    bool showAlbumCovers = true;
    int albumCoverSize = 28;
    bool fillBackground = true;
    bool restoreQueue = true;
    bool scanOnStart = true;
    bool useGaplessQueue = true;
    bool watchMountedVolumes = true;
    bool showPlaybackErrors = true;
    bool includeIncompleteMetadata = false;
    bool absoluteCoverCache = true;
    QString downloadLocation;
    bool checkForUpdates = true;
    int visualizerRefreshMs = 90;
    double visualizerSlopeDbPerOctave = 4.5;
    QString visualizerWeighting = QStringLiteral("none");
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

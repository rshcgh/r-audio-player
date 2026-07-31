#include "app/AppSettings.h"

#include <QSettings>

#include <algorithm>

namespace
{
    constexpr const char* kFolders = "library/folders";
    constexpr const char* kAutoplay = "playback/autoplay";
    constexpr const char* kVolume = "playback/volume";
    constexpr const char* kCoverSize = "appearance/coverSize";
    constexpr const char* kShowTrackNumbers = "library/showTrackNumbers";
    constexpr const char* kShowTrackArtists = "library/showTrackArtists";
    constexpr const char* kShowTrackHeader = "appearance/showTrackHeader";
    constexpr const char* kTrackFormat = "appearance/trackFormat";
    constexpr const char* kShowCoverWindow = "appearance/showCoverWindow";
    constexpr const char* kShowVisualizer = "appearance/showVisualizer";
    constexpr const char* kShowAlbumCovers = "appearance/showAlbumCovers";
    constexpr const char* kAlbumCoverSize = "appearance/albumCoverSize";
    constexpr const char* kFillBackground = "appearance/fillBackground";
    constexpr const char* kRestoreQueue = "queue/restore";
    constexpr const char* kPreferPauseOverPlay = "queue/preferPauseOverPlay";
    constexpr const char* kScanOnStart = "library/scanOnStart";
    constexpr const char* kUseGaplessQueue = "playback/gaplessQueue";
    constexpr const char* kWatchMountedVolumes = "advanced/watchMountedVolumes";
    constexpr const char* kShowPlaybackErrors = "advanced/showPlaybackErrors";
    constexpr const char* kIncludeIncompleteMetadata = "advanced/includeIncompleteMetadata";
    constexpr const char* kExtendedSearch = "library/extendedSearch";
    constexpr const char* kAbsoluteCoverCache = "advanced/absoluteCoverCache";
    constexpr const char* kDownloadLocation = "downloads/location";
    constexpr const char* kCheckForUpdates = "downloads/checkForUpdates";
    constexpr const char* kDiscordRichPresence = "discord/richPresence";
    constexpr const char* kLyricsUseMl = "advanced/lyricsUseMl";
    constexpr const char* kVisualizerRefreshMs = "advanced/visualizerRefreshMs";
    constexpr const char* kVisualizerSlope = "advanced/visualizerSlopeDbPerOctave";
    constexpr const char* kVisualizerFactor = "advanced/visualizerFactor";
    constexpr const char* kVisualizerWeighting = "advanced/visualizerWeighting";
    constexpr const char* kProgressBarRefreshMs = "advanced/progressBarRefreshMs";
    constexpr const char* kGpuAnimatedBackground = "advanced/gpuAnimatedBackground";
    constexpr const char* kLowEndSaveMode = "lowend/saveMode";
    constexpr const char* kSavedInterfaceMode = "lowend/savedInterfaceMode";
    constexpr const char* kOutputDeviceName = "playback/outputDeviceName";
    constexpr const char* kOutputSampleRate = "playback/outputSampleRate";
    constexpr const char* kOutputChannels = "playback/outputChannels";
    constexpr const char* kDrivePollIntervalMs = "advanced/drivePollIntervalMs";
    constexpr const char* kRescanDebounceMs = "advanced/rescanDebounceMs";
    constexpr const char* kSkinName = "appearance/skin";
    constexpr const char* kAlbumSortMode = "library/albumSortMode";
    constexpr const char* kBackgroundImagePath = "appearance/backgroundImage";
    constexpr const char* kExtraSkinDirs = "appearance/extraSkinDirs";
    constexpr const char* kLastfmUsername = "lastfm/username";
    constexpr const char* kLastfmSessionKey = "lastfm/sessionKey";
    constexpr const char* kDspEnabled = "dsp/enabled";
    constexpr const char* kDspPreamp = "dsp/preamp";
    constexpr const char* kDspBalance = "dsp/balance";
    constexpr const char* kDspLimiter = "dsp/limiter";
    constexpr const char* kDspStereoWidth = "dsp/stereoWidth";
    constexpr const char* kDspCrossfeed = "dsp/crossfeed";
    constexpr const char* kDspMidGain = "dsp/midGain";
    constexpr const char* kDspSideGain = "dsp/sideGain";
    constexpr const char* kDspDrive = "dsp/drive";
    constexpr const char* kDspLowCut = "dsp/lowCut";
    constexpr const char* kDspHighCut = "dsp/highCut";
    constexpr const char* kDspBassBoost = "dsp/bassBoost";
    constexpr const char* kDspTrebleBoost = "dsp/trebleBoost";
    constexpr const char* kDspMono = "dsp/mono";
    constexpr const char* kDspInvertPolarity = "dsp/invertPolarity";
    constexpr const char* kDspSoftClip = "dsp/softClip";
    constexpr const char* kDspSwapChannels = "dsp/swapChannels";
    constexpr const char* kDspVocalCut = "dsp/vocalCut";
    constexpr const char* kDspDcBlock = "dsp/dcBlock";
    constexpr const char* kDspEq = "dsp/eq";
}

void AppSettings::load()
{
    QSettings s;
    folders = s.value(kFolders, folders).toStringList();
    autoplay = s.value(kAutoplay, autoplay).toBool();
    volume = std::clamp(s.value(kVolume, volume).toDouble(), 0.0, 1.0);
    coverSize = s.value(kCoverSize, coverSize).toInt();
    showTrackNumbers = s.value(kShowTrackNumbers, showTrackNumbers).toBool();
    showTrackArtists = s.value(kShowTrackArtists, showTrackArtists).toBool();
    showTrackHeader = s.value(kShowTrackHeader, showTrackHeader).toBool();
    trackFormat = s.value(kTrackFormat, trackFormat).toStringList();
    showCoverWindow = s.value(kShowCoverWindow, showCoverWindow).toBool();
    showVisualizer = s.value(kShowVisualizer, showVisualizer).toBool();
    showAlbumCovers = s.value(kShowAlbumCovers, showAlbumCovers).toBool();
    albumCoverSize = std::clamp(s.value(kAlbumCoverSize, albumCoverSize).toInt(), 16, 96);
    fillBackground = s.value(kFillBackground, fillBackground).toBool();
    restoreQueue = s.value(kRestoreQueue, restoreQueue).toBool();
    preferPauseOverPlay = s.value(kPreferPauseOverPlay, preferPauseOverPlay).toBool();
    scanOnStart = s.value(kScanOnStart, scanOnStart).toBool();
    useGaplessQueue = s.value(kUseGaplessQueue, useGaplessQueue).toBool();
    watchMountedVolumes = s.value(kWatchMountedVolumes, watchMountedVolumes).toBool();
    showPlaybackErrors = s.value(kShowPlaybackErrors, showPlaybackErrors).toBool();
    includeIncompleteMetadata = s.value(kIncludeIncompleteMetadata, includeIncompleteMetadata).toBool();
    extendedSearch = s.value(kExtendedSearch, extendedSearch).toBool();
    absoluteCoverCache = s.value(kAbsoluteCoverCache, absoluteCoverCache).toBool();
    downloadLocation = s.value(kDownloadLocation, downloadLocation).toString();
    checkForUpdates = s.value(kCheckForUpdates, checkForUpdates).toBool();
    discordRichPresence = s.value(kDiscordRichPresence, discordRichPresence).toBool();
    lyricsUseMl = s.value(kLyricsUseMl, lyricsUseMl).toBool();
    visualizerRefreshMs = std::clamp(s.value(kVisualizerRefreshMs, visualizerRefreshMs).toInt(), 1, 1000);
    visualizerSlopeDbPerOctave = std::clamp(s.value(kVisualizerSlope, visualizerSlopeDbPerOctave).toDouble(), -24.0, 24.0);
    visualizerFactor = std::clamp(s.value(kVisualizerFactor, visualizerFactor).toDouble(), 0.05, 16.0);
    visualizerWeighting = s.value(kVisualizerWeighting, visualizerWeighting).toString();
    progressBarRefreshMs = std::clamp(s.value(kProgressBarRefreshMs, progressBarRefreshMs).toInt(), 8, 1000);
    gpuAnimatedBackground = s.value(kGpuAnimatedBackground, gpuAnimatedBackground).toBool();
    lowEndSaveMode = s.value(kLowEndSaveMode, lowEndSaveMode).toBool();
    savedInterfaceMode = s.value(kSavedInterfaceMode, savedInterfaceMode).toString().toLower();
    if (savedInterfaceMode != QStringLiteral("lowend")) savedInterfaceMode = QStringLiteral("gui");
    outputDeviceName = s.value(kOutputDeviceName, outputDeviceName).toString();
    outputSampleRate = std::clamp(s.value(kOutputSampleRate, outputSampleRate).toInt(), 8000, 384000);
    outputChannels = std::clamp(s.value(kOutputChannels, outputChannels).toInt(), 1, 8);
    drivePollIntervalMs = std::clamp(s.value(kDrivePollIntervalMs, drivePollIntervalMs).toInt(), 1, 30000);
    rescanDebounceMs = std::clamp(s.value(kRescanDebounceMs, rescanDebounceMs).toInt(), 1, 30000);
    skinName = s.value(kSkinName, skinName).toString();
    if (skinName == QStringLiteral("expired grape")) skinName = QStringLiteral("grape");
    if (skinName == QStringLiteral("solar dusk")) skinName = QStringLiteral("solar");
    albumSortMode = s.value(kAlbumSortMode, albumSortMode).toString();
    backgroundImagePath = s.value(kBackgroundImagePath, backgroundImagePath).toString();
    extraSkinDirs = s.value(kExtraSkinDirs, extraSkinDirs).toStringList();
    lastfmUsername = s.value(kLastfmUsername, lastfmUsername).toString();
    lastfmSessionKey = s.value(kLastfmSessionKey, lastfmSessionKey).toString();
    dsp.enabled = s.value(kDspEnabled, dsp.enabled).toBool();
    dsp.preampDb = s.value(kDspPreamp, dsp.preampDb).toDouble();
    dsp.balance = s.value(kDspBalance, dsp.balance).toDouble();
    dsp.limiter = s.value(kDspLimiter, dsp.limiter).toBool();
    dsp.stereoWidth = s.value(kDspStereoWidth, dsp.stereoWidth).toDouble();
    dsp.crossfeed = s.value(kDspCrossfeed, dsp.crossfeed).toDouble();
    dsp.midGainDb = s.value(kDspMidGain, dsp.midGainDb).toDouble();
    dsp.sideGainDb = s.value(kDspSideGain, dsp.sideGainDb).toDouble();
    dsp.drive = s.value(kDspDrive, dsp.drive).toDouble();
    dsp.lowCutHz = s.value(kDspLowCut, dsp.lowCutHz).toDouble();
    dsp.highCutHz = s.value(kDspHighCut, dsp.highCutHz).toDouble();
    dsp.bassBoostDb = s.value(kDspBassBoost, dsp.bassBoostDb).toDouble();
    dsp.trebleBoostDb = s.value(kDspTrebleBoost, dsp.trebleBoostDb).toDouble();
    dsp.mono = s.value(kDspMono, dsp.mono).toBool();
    dsp.invertPolarity = s.value(kDspInvertPolarity, dsp.invertPolarity).toBool();
    dsp.softClip = s.value(kDspSoftClip, dsp.softClip).toBool();
    dsp.swapChannels = s.value(kDspSwapChannels, dsp.swapChannels).toBool();
    dsp.vocalCut = s.value(kDspVocalCut, dsp.vocalCut).toBool();
    dsp.dcBlock = s.value(kDspDcBlock, dsp.dcBlock).toBool();
    const QVariantList bands = s.value(kDspEq).toList();
    if (!bands.isEmpty())
    {
        dsp.eqDb.clear();

        for (const QVariant& band : bands)
        {
            dsp.eqDb << band.toDouble();
        }
    }
}

void AppSettings::save() const
{
    QSettings s;
    s.setValue(kFolders, folders);
    s.setValue(kAutoplay, autoplay);
    s.setValue(kVolume, volume);
    s.setValue(kCoverSize, coverSize);
    s.setValue(kShowTrackNumbers, showTrackNumbers);
    s.setValue(kShowTrackArtists, showTrackArtists);
    s.setValue(kShowTrackHeader, showTrackHeader);
    s.setValue(kTrackFormat, trackFormat);
    s.setValue(kShowCoverWindow, showCoverWindow);
    s.setValue(kShowVisualizer, showVisualizer);
    s.setValue(kShowAlbumCovers, showAlbumCovers);
    s.setValue(kAlbumCoverSize, albumCoverSize);
    s.setValue(kFillBackground, fillBackground);
    s.setValue(kRestoreQueue, restoreQueue);
    s.setValue(kPreferPauseOverPlay, preferPauseOverPlay);
    s.setValue(kScanOnStart, scanOnStart);
    s.setValue(kUseGaplessQueue, useGaplessQueue);
    s.setValue(kWatchMountedVolumes, watchMountedVolumes);
    s.setValue(kShowPlaybackErrors, showPlaybackErrors);
    s.setValue(kIncludeIncompleteMetadata, includeIncompleteMetadata);
    s.setValue(kExtendedSearch, extendedSearch);
    s.setValue(kAbsoluteCoverCache, absoluteCoverCache);
    s.setValue(kDownloadLocation, downloadLocation);
    s.setValue(kCheckForUpdates, checkForUpdates);
    s.setValue(kDiscordRichPresence, discordRichPresence);
    s.setValue(kLyricsUseMl, lyricsUseMl);
    s.setValue(kVisualizerRefreshMs, visualizerRefreshMs);
    s.setValue(kVisualizerSlope, visualizerSlopeDbPerOctave);
    s.setValue(kVisualizerFactor, visualizerFactor);
    s.setValue(kVisualizerWeighting, visualizerWeighting);
    s.setValue(kProgressBarRefreshMs, progressBarRefreshMs);
    s.setValue(kGpuAnimatedBackground, gpuAnimatedBackground);
    s.setValue(kLowEndSaveMode, lowEndSaveMode);
    s.setValue(kSavedInterfaceMode, savedInterfaceMode);
    s.setValue(kOutputDeviceName, outputDeviceName);
    s.setValue(kOutputSampleRate, outputSampleRate);
    s.setValue(kOutputChannels, outputChannels);
    s.setValue(kDrivePollIntervalMs, drivePollIntervalMs);
    s.setValue(kRescanDebounceMs, rescanDebounceMs);
    s.setValue(kSkinName, skinName);
    s.setValue(kAlbumSortMode, albumSortMode);
    s.setValue(kBackgroundImagePath, backgroundImagePath);
    s.setValue(kExtraSkinDirs, extraSkinDirs);
    s.setValue(kLastfmUsername, lastfmUsername);
    s.setValue(kLastfmSessionKey, lastfmSessionKey);
    s.setValue(kDspEnabled, dsp.enabled);
    s.setValue(kDspPreamp, dsp.preampDb);
    s.setValue(kDspBalance, dsp.balance);
    s.setValue(kDspLimiter, dsp.limiter);
    s.setValue(kDspStereoWidth, dsp.stereoWidth);
    s.setValue(kDspCrossfeed, dsp.crossfeed);
    s.setValue(kDspMidGain, dsp.midGainDb);
    s.setValue(kDspSideGain, dsp.sideGainDb);
    s.setValue(kDspDrive, dsp.drive);
    s.setValue(kDspLowCut, dsp.lowCutHz);
    s.setValue(kDspHighCut, dsp.highCutHz);
    s.setValue(kDspBassBoost, dsp.bassBoostDb);
    s.setValue(kDspTrebleBoost, dsp.trebleBoostDb);
    s.setValue(kDspMono, dsp.mono);
    s.setValue(kDspInvertPolarity, dsp.invertPolarity);
    s.setValue(kDspSoftClip, dsp.softClip);
    s.setValue(kDspSwapChannels, dsp.swapChannels);
    s.setValue(kDspVocalCut, dsp.vocalCut);
    s.setValue(kDspDcBlock, dsp.dcBlock);
    QVariantList bands;

    for (double band : dsp.eqDb)
    {
        bands << band;
    }

    s.setValue(kDspEq, bands);
}

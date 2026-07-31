#pragma once

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QHash>
#include <QLineEdit>
#include <QListWidget>
#include <QNetworkAccessManager>
#include <QSpinBox>
#include <QDoubleSpinBox>
#include <QStackedWidget>

#include "app/AppSettings.h"
#include "ui/DspPanel.h"

class QLabel;

class SettingsDialog : public QDialog
{
    Q_OBJECT
public:
    explicit SettingsDialog(const AppSettings& settings, QWidget* parent = nullptr);

    AppSettings selectedSettings() const;
    void setListenAlongState(const QString& status, const QString& invite = {});

Q_SIGNALS:
    void rescanRequested();
    void skinPreviewRequested(const QString& skinName);
    void backgroundPreviewRequested(const QString& path, bool fill);
    void coverSizePreviewRequested(int size);
    void albumCoverSizePreviewRequested(int size);
    void lowEndRestartRequested(bool saveMode);
    void listenAlongHostRequested();
    void listenAlongStopHostRequested();
    void listenAlongJoinRequested(const QString& invite);
    void listenAlongLeaveRequested();

private:
    AppSettings base;
    QListWidget* categories = nullptr;
    QStackedWidget* pages = nullptr;
    QListWidget* folders = nullptr;
    QComboBox* skin = nullptr;
    QLineEdit* background = nullptr;
    QLineEdit* downloadLocation = nullptr;
    QCheckBox* checkForUpdates = nullptr;
    QSpinBox* coverSize = nullptr;
    QSpinBox* albumCoverSize = nullptr;
    QCheckBox* fillBackground = nullptr;
    QCheckBox* showCoverWindow = nullptr;
    QCheckBox* showVisualizer = nullptr;
    QCheckBox* showAlbumCovers = nullptr;
    QCheckBox* showTrackHeader = nullptr;
    QCheckBox* autoplay = nullptr;
    QCheckBox* useGaplessQueue = nullptr;
    QCheckBox* restoreQueue = nullptr;
    QCheckBox* preferPauseOverPlay = nullptr;
    QComboBox* outputDevice = nullptr;
    QSpinBox* outputSampleRate = nullptr;
    QSpinBox* outputChannels = nullptr;
    QCheckBox* scanOnStart = nullptr;
    QCheckBox* extendedSearch = nullptr;
    QCheckBox* showTrackNumbers = nullptr;
    QCheckBox* showTrackArtists = nullptr;
    QCheckBox* watchMountedVolumes = nullptr;
    QCheckBox* showPlaybackErrors = nullptr;
    QCheckBox* includeIncompleteMetadata = nullptr;
    QCheckBox* absoluteCoverCache = nullptr;
    QCheckBox* lyricsUseMl = nullptr;
    QCheckBox* discordRichPresence = nullptr;
    QCheckBox* lowEndSaveMode = nullptr;
    QSpinBox* visualizerRefresh = nullptr;
    QDoubleSpinBox* visualizerSlope = nullptr;
    QDoubleSpinBox* visualizerFactor = nullptr;
    QComboBox* visualizerWeighting = nullptr;
    QSpinBox* progressBarRefresh = nullptr;
    QCheckBox* gpuAnimatedBackground = nullptr;
    QSpinBox* drivePollInterval = nullptr;
    QSpinBox* rescanDebounce = nullptr;
    QListWidget* skinLocations = nullptr;
    QCheckBox* nowPlayingCover = nullptr;
    QCheckBox* nowPlayingArtist = nullptr;
    QCheckBox* nowPlayingAlbum = nullptr;
    QCheckBox* nowPlayingTrack = nullptr;
    QLineEdit* lastfmUsername = nullptr;
    QLineEdit* lastfmPassword = nullptr;
    QLineEdit* lastfmSessionKey = nullptr;
    QLabel* lastfmStatus = nullptr;
    QLineEdit* listenAlongInvite = nullptr;
    QLabel* listenAlongStatus = nullptr;
    DspPanel* dsp = nullptr;
    QNetworkAccessManager network;
    QHash<QString, QLineEdit*> skinTextFields;
    QHash<QString, QSpinBox*> skinIntFields;

    QWidget* libraryPage();
    QWidget* appearancePage();
    QWidget* playbackPage();
    QWidget* dspPage();
    QWidget* integrationPage();
    QWidget* skinCreatorPage();
    QWidget* downloadsPage();
    QWidget* advancedPage();
    QWidget* releaseNotesPage();
    void addFolder();
    void removeFolder();
    void chooseBackground();
    void chooseDownloadLocation();
    void addSkinLocation();
    void removeSkinLocation();
    void lastfmLogin();
    void lastfmLogout();
    void loadSkinCreator(const QString& name);
    void saveSkinCreator();
    void openDspDialog();
    void openSkinCreatorDialog();
};

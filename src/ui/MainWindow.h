#pragma once

#include <QAbstractItemView>
#include <QCheckBox>
#include <QFont>
#include <QIcon>
#include <QLabel>
#include <QPointer>
#include <QKeySequence>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QNetworkAccessManager>
#include <QPixmap>
#include <QPushButton>
#include <QProgressBar>
#include <QSet>
#include <QSlider>
#include <QSplitter>
#include <QTabWidget>
#include <QTimer>
#include <QTreeWidget>
#include <QComboBox>
#include <QSpinBox>

#include "app/AppSettings.h"
#include "app/Skin.h"
#include "audio/PlaybackEngine.h"
#include "media/LibraryScanner.h"
#include "ui/ClickSlider.h"
#include "ui/DspPanel.h"

class QResizeEvent;
class QDropEvent;
class QScrollArea;

class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(AppSettings* settings, QWidget* parent = nullptr);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    AppSettings* settings = nullptr;
    LibraryScanner library;
    PlaybackEngine player;
    QNetworkAccessManager network;
    QLineEdit* search = nullptr;
    QWidget* albumHost = nullptr;
    QComboBox* albumSort = nullptr;
    QListWidget* albums = nullptr;
    QTreeWidget* tracks = nullptr;
    QTreeWidget* queue = nullptr;
    QComboBox* playlists = nullptr;
    QTreeWidget* playlistTracks = nullptr;
    QTreeWidget* history = nullptr;
    QTreeWidget* vibe = nullptr;
    QPushButton* vibeRerollButton = nullptr;
    QSpinBox* vibeRerollCount = nullptr;
    QLabel* infoLabel = nullptr;
    QSplitter* librarySplitter = nullptr;
    QSplitter* trackToolsSplitter = nullptr;
    QTabWidget* toolsTabs = nullptr;
    QLabel* cover = nullptr;
    QLabel* nowPlaying = nullptr;
    QWidget* nowPlayingContainer = nullptr;
    QWidget* visualizer = nullptr;
    QWidget* nowPlayingBalance = nullptr;
    QWidget* nowPlayingRightBalance = nullptr;
    QLabel* timeText = nullptr;
    ClickSlider* position = nullptr;
    QSlider* volume = nullptr;
    QPushButton* playPause = nullptr;
    QPushButton* queueSelectedButton = nullptr;
    QPushButton* queueRandomButton = nullptr;
    QSpinBox* queueRandomCount = nullptr;
    QPushButton* queueRandomAlbumButton = nullptr;
    QPushButton* downloadAlbumButton = nullptr;
    QPushButton* queueShuffleButton = nullptr;
    QPushButton* queueReverseButton = nullptr;
    QPushButton* queueDedupeButton = nullptr;
    QPushButton* queueClearButton = nullptr;
    QPushButton* newPlaylistButton = nullptr;
    QPushButton* savePlaylistButton = nullptr;
    QPushButton* loadPlaylistButton = nullptr;
    QPushButton* queuePlaylistButton = nullptr;
    QPushButton* playPlaylistButton = nullptr;
    QPushButton* deletePlaylistButton = nullptr;
    QCheckBox* autoplay = nullptr;
    DspPanel* dsp = nullptr;
    QPixmap currentCover;
    int selectedAlbumIndex = -1;
    int currentTrackId = -1;
    bool seeking = false;
    bool scrobbledCurrentTrack = false;
    QTimer drivePollTimer;
    QTimer rescanDebounceTimer;
    QSet<QString> lastMountedRoots;
    QSet<QString> pendingCoverDownloads;
    QSet<QString> pendingAudioDownloads;
    QWidget* fetchingOverlay = nullptr;
    QLabel* fetchingOverlayLabel = nullptr;
    QWidget* updateOverlay = nullptr;
    QWidget* updateCard = nullptr;
    QLabel* updateOverlayLabel = nullptr;
    QProgressBar* updateDownloadProgress = nullptr;
    QScrollArea* updateReleaseNotesScroll = nullptr;
    QLabel* updateReleaseNotesLabel = nullptr;
    QPushButton* updateYesButton = nullptr;
    QPushButton* updateNoButton = nullptr;
    QPushButton* updateAskAgainButton = nullptr;
    QString pendingUpdateTag;
    QString pendingUpdateAssetUrl;
    QString pendingUpdateAssetName;
    QString pendingUpdateNotes;
    QTimer fetchingOverlayTimer;
    int fetchingOverlayDots = 0;
    QVector<int> selectedAlbumOrder;
    QVector<int> selectedTrackOrder;
    int absoluteFetchGeneration = 0;

    void buildUi();
    void connectUi();
    void scanLibrary();
    void populateAlbums();
    void populateTracks(int albumIndex);
    void populateQueue(const QVector<Track>& items);
    void refreshCurrentTrackPresentation();
    void syncCurrentTrackSelection(int trackId);
    void selectAlbum(int albumIndex);
    void playTrackId(int id, bool fillAutoplayQueue = true);
    void enqueueTrackId(int id, bool next);
    void playNextInAlbum();
    void ensureAutoplayQueue();
    void openSettings();
    void applySettings(const AppSettings& value);
    void applySkinAndBackground();
    void refreshBackground(QWidget* target) const;
    void updatePlaybackState(PlaybackEngine::State state);
    void updateNowPlaying(const Track& track);
    void updatePosition(qint64 cursorMs, qint64 lengthMs);
    void showCoverWindow();
    Track selectedTrack() const;
    int selectedTrackId() const;
    int nextTrackIdInCurrentAlbum() const;
    QString trackTitleText(const Track& track, int numberWidth = 0) const;
    QString nowPlayingText(const Track& track) const;
    QString albumTitleText(const Album& album) const;
    void lastfmUpdateNowPlaying(const Track& track);
    void lastfmScrobble(const Track& track);
    void lastfmPost(const QMap<QString, QString>& params);
    void updateResponsiveLayout();
    void refreshNowPlayingBalance();
    void refreshAbsoluteAlbumDownloadButtons();
    void refreshAbsoluteTrackDownloadButtons();
    void refreshTrackHeader();
    void refreshPlayPauseButton();
    void refreshInfoTab(const Track& track);
    void populateVibe();
    void refreshToolButtonLabels();
    bool compactAlbumDownloadButtons() const;
    void tuneAbsoluteDownloadButton(QPushButton* button, bool downloaded) const;
    QVector<int> sortedAlbumIndexes() const;
    void fetchAbsoluteAudio();
    QVector<Track> parseAbsoluteAudioPage(const QByteArray& bytes) const;
    QVector<Track> parseAbsoluteReleasePage(const QByteArray& bytes, const QString& releaseUrl, const QString& releaseTitleFallback, int releaseOrder) const;
    QPixmap albumIconForAlbum(const Album& album);
    QPixmap coverPixmapForTrack(const Track& track);
    QPixmap noCoverPixmap(int size) const;
    QString cachedCoverPathForUrl(const QString& url) const;
    QString fullCoverPathForUrl(const QString& url) const;
    QString absoluteDownloadDir() const;
    QString cachedAudioPathForUrl(const QString& url) const;
    QString remoteTrackLocalPath(const Track& track) const;
    qint64 displayDurationMs(const Track& track) const;
    void saveRemoteTrackDuration(const QString& url, qint64 durationMs) const;
    bool remoteTrackDownloaded(const Track& track) const;
    bool remoteAlbumDownloaded(const Album& album) const;
    Track playableTrack(const Track& track) const;
    bool trackIsLooseLibraryRootFile(const Track& track) const;
    void requestCoverCache(const QString& url);
    void requestFullCoverThenShow(const QString& url);
    void downloadAbsoluteTrack(int id, bool showOverlay = false);
    void removeAbsoluteTrackDownload(int id);
    void toggleAbsoluteTrackDownload(int id);
    void downloadAbsoluteAlbum(int albumIndex);
    void removeAbsoluteAlbumDownload(int albumIndex);
    void toggleAbsoluteAlbumDownload(int albumIndex);
    void setAbsoluteFetching(bool enabled);
    void updateFetchingOverlayGeometry();
    void checkForUpdates();
    void showUpdateOverlay(const QString& tag, const QString& name, const QString& url, const QString& notes);
    void hideUpdateOverlay();
    void setUpdateBackdropBlur(bool enabled);
    void installPendingUpdate();
    void updateUpdateOverlayGeometry();
    void updateNowPlayingChipForSkin(const Skin& skin);
    void createPlaylist();
    void initDriveWatcher();
    void checkMountedVolumes();
    QSet<QString> getLibraryMountRoots() const;
    void playSelectedOrToggle();
    void populatePlaylists();
    void populatePlaylistTracks();
    void saveQueueAsPlaylist();
    void loadSelectedPlaylist();
    QVector<int> orderedSelectedTrackIds() const;
    QVector<int> orderedSelectedAlbumIndexes() const;
    QVector<Track> selectedPlaylistSourceTracks() const;
    QVector<Track> tracksFromPlaylistDrop(const QDropEvent* event) const;
    void appendTracksToSelectedPlaylist(const QVector<Track>& tracks);
    void playTracks(const QVector<Track>& tracks);
    void deleteSelectedPlaylist();
    QString selectedPlaylistPath() const;
    QString playlistDir() const;
    Track trackForPath(const QString& path) const;
    int trackNumberWidth(int albumIndex) const;
    void migrateAbsoluteDownloads(const AppSettings& from, const AppSettings& to) const;
};

#include <QtTest>

#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QScrollArea>
#include <QSettings>
#include <QTemporaryDir>
#include <QWheelEvent>

#include <cmath>
#include <memory>

#include "app/AppSettings.h"
#include "app/BackgroundImage.h"
#include "app/ReleaseNotes.h"
#include "app/Skin.h"
#include "audio/DspProcessor.h"
#include "audio/LyricsSync.h"
#include "lowend/LowEndLexer.h"
#include "lowend/LowEndValue.h"
#include "media/LibraryScanner.h"
#include "media/MediaTypes.h"
#include "ui/DspPanel.h"
#include "ui/ExactRowScroll.h"

class CoreTests final : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir settingsDirectory;

    static void verifyOrderedLyrics(const LyricsSyncResult& result, int expectedLines)
    {
        QVERIFY(result.hasLyrics);
        QCOMPARE(result.lines.size(), expectedLines);

        for (int i = 0; i < result.lines.size(); ++i)
        {
            QVERIFY(result.lines[i].startMs >= 0);
            QVERIFY(result.lines[i].endMs > result.lines[i].startMs);
            QVERIFY(result.lines[i].confidence >= 0.0);
            QVERIFY(result.lines[i].confidence <= 1.0);

            if (i > 0)
            {
                QVERIFY(result.lines[i].startMs > result.lines[i - 1].startMs);
            }
        }
    }

private Q_SLOTS:
    void initTestCase()
    {
        QVERIFY(settingsDirectory.isValid());
        QCoreApplication::setOrganizationName(QStringLiteral("rshc-tests"));
        QCoreApplication::setApplicationName(QStringLiteral("r-audio-player-tests"));
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settingsDirectory.path());
        QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, settingsDirectory.path());
        QSettings().clear();
    }

    void cleanup()
    {
        qunsetenv("R_AUDIO_PLAYER_LYRICSYNC_CACHE_ROOT");
        QSettings().clear();
    }

    void settingsDefaults()
    {
        AppSettings settings;
        settings.load();
        QCOMPARE(settings.coverSize, 133);
        QCOMPARE(settings.albumCoverSize, 30);
        QCOMPARE(settings.visualizerFactor, 1.0);
        QCOMPARE(settings.progressBarRefreshMs, 33);
        QVERIFY(settings.gpuAnimatedBackground);
    }

    void settingsRoundTripAndBounds()
    {
        AppSettings saved;
        saved.folders = { QStringLiteral("C:/music"), QStringLiteral("/Volumes/music") };
        saved.volume = 0.37;
        saved.coverSize = 177;
        saved.albumCoverSize = 42;
        saved.visualizerFactor = 2.5;
        saved.progressBarRefreshMs = 48;
        saved.gpuAnimatedBackground = false;
        saved.outputSampleRate = 96000;
        saved.outputChannels = 6;
        saved.dsp.enabled = true;
        saved.dsp.eqDb[4] = 3.25;
        saved.save();

        AppSettings loaded;
        loaded.load();
        QCOMPARE(loaded.folders, saved.folders);
        QCOMPARE(loaded.volume, saved.volume);
        QCOMPARE(loaded.coverSize, saved.coverSize);
        QCOMPARE(loaded.albumCoverSize, saved.albumCoverSize);
        QCOMPARE(loaded.visualizerFactor, saved.visualizerFactor);
        QCOMPARE(loaded.progressBarRefreshMs, saved.progressBarRefreshMs);
        QCOMPARE(loaded.gpuAnimatedBackground, saved.gpuAnimatedBackground);
        QCOMPARE(loaded.outputSampleRate, saved.outputSampleRate);
        QCOMPARE(loaded.outputChannels, saved.outputChannels);
        QCOMPARE(loaded.dsp.eqDb[4], saved.dsp.eqDb[4]);

        QSettings raw;
        raw.setValue(QStringLiteral("playback/volume"), 5.0);
        raw.setValue(QStringLiteral("appearance/albumCoverSize"), 2);
        raw.setValue(QStringLiteral("advanced/visualizerFactor"), 100.0);
        raw.setValue(QStringLiteral("advanced/progressBarRefreshMs"), 1);
        raw.setValue(QStringLiteral("playback/outputSampleRate"), 999999);
        raw.setValue(QStringLiteral("playback/outputChannels"), 0);
        loaded.load();
        QCOMPARE(loaded.volume, 1.0);
        QCOMPARE(loaded.albumCoverSize, 16);
        QCOMPARE(loaded.visualizerFactor, 16.0);
        QCOMPARE(loaded.progressBarRefreshMs, 8);
        QCOMPARE(loaded.outputSampleRate, 384000);
        QCOMPARE(loaded.outputChannels, 1);
    }

    void backgroundValidation()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString imagePath = directory.filePath(QStringLiteral("background.png"));
        const QString invalidPath = directory.filePath(QStringLiteral("background.txt"));
        QImage image(8, 8, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::magenta);
        QVERIFY(image.save(imagePath));
        QFile invalid(invalidPath);
        QVERIFY(invalid.open(QIODevice::WriteOnly));
        QCOMPARE(invalid.write("not an image"), qint64(12));
        invalid.close();
        QVERIFY(BackgroundImage::isValid(QString()));
        QVERIFY(BackgroundImage::isValid(imagePath));
        QVERIFY(BackgroundImage::isActive(imagePath));
        QVERIFY(!BackgroundImage::isValid(invalidPath));
        QVERIFY(!BackgroundImage::isActive(invalidPath));
        QVERIFY(!BackgroundImage::isValid(directory.filePath(QStringLiteral("missing.png"))));
    }

    void releaseNotesParsing()
    {
        QJsonArray input;
        input.append(QJsonObject{
            { QStringLiteral("tag_name"), QStringLiteral("v2.2.0") },
            { QStringLiteral("name"), QStringLiteral("old") },
            { QStringLiteral("published_at"), QStringLiteral("2026-01-02T00:00:00Z") },
            { QStringLiteral("body"), QStringLiteral("old body") }
        });
        input.append(QJsonObject{
            { QStringLiteral("tag_name"), QStringLiteral("v2.3.0") },
            { QStringLiteral("name"), QStringLiteral("current") },
            { QStringLiteral("published_at"), QStringLiteral("2026-07-30T00:00:00Z") },
            { QStringLiteral("body"), QStringLiteral("new body") }
        });
        input.append(QJsonObject{ { QStringLiteral("name"), QStringLiteral("missing tag") } });
        const QVector<ReleaseNoteItem> notes = parseReleaseNotes(input);
        QCOMPARE(notes.size(), 2);
        QCOMPARE(notes[0].tag, QStringLiteral("v2.3.0"));
        const QString text = releaseNotesPlainText(notes);
        QVERIFY(text.startsWith(QStringLiteral("v2.3.0 - current (2026-07-30)")));
        QVERIFY(text.contains(QStringLiteral("new body")));
        QVERIFY(text.indexOf(QStringLiteral("new body")) < text.indexOf(QStringLiteral("old body")));
    }

    void lowEndLexer()
    {
        LowEndTokens tokens = lowend_lex_line("play \"two words\" escaped\\ value 'single quoted'");
        QVERIFY(tokens.ok);
        QCOMPARE(tokens.count, 4);
        QCOMPARE(QByteArray(tokens.items[0]), QByteArray("play"));
        QCOMPARE(QByteArray(tokens.items[1]), QByteArray("two words"));
        QCOMPARE(QByteArray(tokens.items[2]), QByteArray("escaped value"));
        QCOMPARE(QByteArray(tokens.items[3]), QByteArray("single quoted"));
        lowend_free_tokens(&tokens);

        tokens = lowend_lex_line("\"unfinished");
        QVERIFY(!tokens.ok);
        QVERIFY(tokens.error_offset >= 0);
        lowend_free_tokens(&tokens);
        QVERIFY(lowend_command_matches("PLAY", "play|pause"));
        QVERIFY(!lowend_command_matches("stop", "play|pause"));
    }

    void lowEndValues()
    {
        int integer = 0;
        double number = 0.0;
        QVERIFY(lowend_parse_bool("enabled", &integer));
        QCOMPARE(integer, 1);
        QVERIFY(lowend_parse_bool("OFF", &integer));
        QCOMPARE(integer, 0);
        QVERIFY(!lowend_parse_bool("maybe", &integer));
        QVERIFY(lowend_parse_int_range("-3", -4, 4, &integer));
        QCOMPARE(integer, -3);
        QVERIFY(!lowend_parse_int_range("5", -4, 4, &integer));
        QVERIFY(lowend_parse_double_range("1.25", 0.0, 2.0, &number));
        QCOMPARE(number, 1.25);
        QVERIFY(!lowend_parse_double_range("nan", 0.0, 2.0, &number));
        QCOMPARE(QByteArray(lowend_bool_word(1)), QByteArray("on"));
        QCOMPARE(QByteArray(lowend_bool_word(0)), QByteArray("off"));
    }

    void mediaTypes()
    {
        QCOMPARE(formatDuration(0), QStringLiteral("--:--"));
        QCOMPARE(formatDuration(61000), QStringLiteral("1:01"));
        QCOMPARE(formatDuration(3661000), QStringLiteral("1:01:01"));
        DecodedAudio audio;
        audio.sampleRate = 1000;
        audio.channels = 2;
        audio.samples.fill(0.0f, 5000);
        QVERIFY(audio.valid());
        QCOMPARE(audio.frameCount(), qint64(2500));
        QCOMPARE(audio.durationMs(), qint64(2500));
        audio.error = QStringLiteral("failed");
        QVERIFY(!audio.valid());
    }

    void dspProcessing()
    {
        DspProcessor processor;
        QVector<float> untouched{ 0.2f, -0.3f, 0.7f, -0.8f };
        QVector<float> samples = untouched;
        processor.process(samples.data(), 2);
        QCOMPARE(samples, untouched);

        DspSettings settings;
        settings.enabled = true;
        settings.limiter = true;
        settings.mono = true;
        settings.softClip = true;
        settings.preampDb = 99.0;
        settings.balance = -4.0;
        settings.stereoWidth = 9.0;
        settings.crossfeed = 3.0;
        settings.drive = 2.0;
        settings.eqDb = { 99.0 };
        processor.setSettings(settings);
        const DspSettings bounded = processor.settings();
        QCOMPARE(bounded.preampDb, 12.0);
        QCOMPARE(bounded.balance, -1.0);
        QCOMPARE(bounded.stereoWidth, 2.0);
        QCOMPARE(bounded.crossfeed, 1.0);
        QCOMPARE(bounded.drive, 1.0);
        QCOMPARE(bounded.eqDb.size(), 10);
        QCOMPARE(bounded.eqDb[0], 18.0);
        samples = { 0.9f, -0.9f, 0.4f, 0.2f, -0.2f, 0.5f };
        processor.process(samples.data(), 3);

        for (int i = 0; i < samples.size(); i += 2)
        {
            QVERIFY(std::isfinite(samples[i]));
            QVERIFY(std::isfinite(samples[i + 1]));
            QVERIFY(samples[i] >= -1.0f && samples[i] <= 1.0f);
            QVERIFY(samples[i + 1] >= -1.0f && samples[i + 1] <= 1.0f);
            QCOMPARE(samples[i], samples[i + 1]);
        }
    }

    void dspPanelRoundTrip()
    {
        DspPanel panel;
        DspSettings source;
        source.enabled = true;
        source.limiter = true;
        source.preampDb = -4.2;
        source.balance = 0.25;
        source.stereoWidth = 1.35;
        source.crossfeed = 0.18;
        source.eqDb[2] = 2.4;
        panel.setSettings(source);
        const DspSettings result = panel.settings();
        QCOMPARE(result.enabled, source.enabled);
        QCOMPARE(result.limiter, source.limiter);
        QCOMPARE(result.preampDb, source.preampDb);
        QCOMPARE(result.balance, source.balance);
        QCOMPARE(result.stereoWidth, source.stereoWidth);
        QCOMPARE(result.crossfeed, source.crossfeed);
        QCOMPARE(result.eqDb[2], source.eqDb[2]);
    }

    void skinStyleGeneration()
    {
        Skin skin;
        skin.spacing = 7;
        skin.radius = 5;
        const QString css = SkinManager::styleSheet(skin, false);
        QVERIFY(!css.contains(QLatin1Char('@')));
        QVERIFY(css.contains(QStringLiteral("QScrollArea#dspPanelScroll")));
        QVERIFY(css.contains(QStringLiteral("padding: 7px;")));
        QVERIFY(css.contains(QStringLiteral("QTreeWidget::item:selected")));
    }

    void librarySearchAndRemoteDeduplication()
    {
        Track compressed;
        compressed.album = QStringLiteral("Edge Album");
        compressed.albumArtist = QStringLiteral("Artist");
        compressed.artists = { QStringLiteral("Artist") };
        compressed.title = QStringLiteral("Needle Song");
        compressed.path = QStringLiteral("https://example.invalid/01-same.mp3");
        compressed.trackNo = 1;
        compressed.metadata = { QStringLiteral("genre: secret vapor") };
        compressed.unsyncedLyrics = QStringLiteral("hidden phrase");
        Track lossless = compressed;
        lossless.path = QStringLiteral("https://example.invalid/01-same.flac");
        Track second = compressed;
        second.title = QStringLiteral("Other Song");
        second.path = QStringLiteral("https://example.invalid/02-other.ogg");
        second.trackNo = 2;
        second.metadata = { QStringLiteral("genre: ambient") };
        second.unsyncedLyrics = QStringLiteral("different words");

        LibraryScanner scanner;
        scanner.setRemoteTracks({ compressed, lossless, second });
        QCOMPARE(scanner.tracks().size(), 2);
        QCOMPARE(scanner.albums().size(), 1);
        QVERIFY(scanner.tracks()[0].remoteSite);
        QVERIFY(scanner.tracks()[0].path.endsWith(QStringLiteral(".flac")));
        const QVector<int> albums = scanner.searchAlbums(QStringLiteral("needle"), false);
        QCOMPARE(albums.size(), 1);
        QCOMPARE(scanner.searchAlbums(QStringLiteral("secret vapor"), false).size(), 0);
        QCOMPARE(scanner.searchAlbums(QStringLiteral("secret vapor"), true).size(), 1);
        QCOMPARE(scanner.searchTracksInAlbum(albums[0], QStringLiteral("other"), false).size(), 1);
        QCOMPARE(scanner.searchTracksInAlbum(albums[0], QStringLiteral("hidden phrase"), true).size(), 1);
        QVERIFY(scanner.searchTracksInAlbum(-1, QString(), true).isEmpty());
        scanner.clearTransientTracks();
        QVERIFY(scanner.tracks().isEmpty());
        QVERIFY(scanner.albums().isEmpty());
    }

    void exactScrollAccumulation()
    {
        QScrollArea area;
        area.verticalScrollBar()->setRange(0, 1000);
        area.verticalScrollBar()->setValue(500);
        QWheelEvent halfOne(QPointF(1, 1), QPointF(1, 1), QPoint(), QPoint(0, 60), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QVERIFY(ExactRowScroll::handlePixels(&area, &halfOne, 40));
        QCOMPARE(area.verticalScrollBar()->value(), 500);
        QWheelEvent halfTwo(QPointF(1, 1), QPointF(1, 1), QPoint(), QPoint(0, 60), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QVERIFY(ExactRowScroll::handlePixels(&area, &halfTwo, 40));
        QCOMPARE(area.verticalScrollBar()->value(), 460);
        QWheelEvent reverse(QPointF(1, 1), QPointF(1, 1), QPoint(), QPoint(0, -120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QVERIFY(ExactRowScroll::handlePixels(&area, &reverse, 40));
        QCOMPARE(area.verticalScrollBar()->value(), 500);
    }

    void embeddedLyrics()
    {
        const LyricsSyncResult result = LyricsSync::sync(
            QStringLiteral("[00:01.2][00:02.345]echo\n[01:03]last line"),
            QString(),
            70000,
            false);
        QVERIFY(result.timedFromTags);
        verifyOrderedLyrics(result, 3);
        QCOMPARE(result.lines[0].startMs, qint64(1200));
        QCOMPARE(result.lines[1].startMs, qint64(2345));
        QCOMPARE(result.lines[2].startMs, qint64(63000));
        QCOMPARE(result.lines[0].text, QStringLiteral("echo"));
        QVERIFY(LyricsSync::hasEmbeddedTiming(QStringLiteral("[00:00.01]x"), 1000));
        QVERIFY(!LyricsSync::hasEmbeddedTiming(QStringLiteral("plain text"), 1000));
    }

    void heuristicFallbackAndProgress()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        qputenv("R_AUDIO_PLAYER_LYRICSYNC_CACHE_ROOT", directory.path().toUtf8());
        auto progress = std::make_shared<std::atomic_int>(0);
        const QString lyrics = QStringLiteral("canción rápida\n日本語の歌詞\n\n[chorus]\n(soft ad-lib)\nمرحبا بالعالم");
        const LyricsSyncResult result = LyricsSync::sync(lyrics, QString(), 18000, false, {}, progress);
        verifyOrderedLyrics(result, 4);
        QCOMPARE(progress->load(), 100);
        QVERIFY(LyricsSync::hasCachedSync(lyrics, QString(), 18000, false));
        const LyricsSyncResult cached = LyricsSync::sync(lyrics, QString(), 18000, false);
        verifyOrderedLyrics(cached, 4);
        QVERIFY(cached.status.contains(QStringLiteral("cached")));
        QVERIFY(LyricsSync::deleteAllCachedLyrics() >= 1);
        QVERIFY(!LyricsSync::hasCachedSync(lyrics, QString(), 18000, false));
    }

    void emptyAndCancelledLyrics()
    {
        auto progress = std::make_shared<std::atomic_int>(0);
        const LyricsSyncResult empty = LyricsSync::sync(QString(), QString(), 1000, false, {}, progress);
        QVERIFY(!empty.hasLyrics);
        QVERIFY(empty.lines.isEmpty());
        QCOMPARE(progress->load(), 100);

        auto cancel = std::make_shared<std::atomic_bool>(true);
        const LyricsSyncResult cancelled = LyricsSync::sync(QStringLiteral("line"), QString(), 1000, false, cancel);
        QCOMPARE(cancelled.status, QStringLiteral("lyric sync cancelled"));
        QVERIFY(cancelled.lines.isEmpty());
    }
};

QTEST_MAIN(CoreTests)
#include "CoreTests.moc"

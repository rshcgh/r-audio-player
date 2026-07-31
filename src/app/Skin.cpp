#include "app/Skin.h"
#include "app/PortablePaths.h"

#include <QApplication>
#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QSettings>

namespace
{
    QString readString(const QJsonObject& object, const QString& key, const QString& fallback)
    {
        const QJsonValue value = object.value(key);
        return value.isString() ? value.toString() : fallback;
    }

    int readInt(const QJsonObject& object, const QString& key, int fallback)
    {
        const QJsonValue value = object.value(key);
        return value.isDouble() ? value.toInt() : fallback;
    }

    QString rgba(const QString& color, int alpha)
    {
        QColor c(color);

        if (!c.isValid())
        {
            c = QColor(QStringLiteral("#000000"));
        }

        c.setAlpha(qBound(0, alpha, 255));
        return QStringLiteral("rgba(%1, %2, %3, %4)").arg(c.red()).arg(c.green()).arg(c.blue()).arg(c.alpha());
    }

    QString safeName(QString value)
    {
        value = value.trimmed().toLower();
        value.replace(QRegularExpression(QStringLiteral("[^a-z0-9_-]+")), QStringLiteral("_"));
        value.replace(QRegularExpression(QStringLiteral("_+")), QStringLiteral("_"));
        value = value.trimmed();
        return value.isEmpty() ? QStringLiteral("custom") : value;
    }

    QString oldSkinName(const char* a, const char* b)
    {
        return QString::fromLatin1(a) + QLatin1Char(' ') + QString::fromLatin1(b);
    }

    const QSet<QString>& blockedSkinNames()
    {
        static const QSet<QString> names = { };

        return names;
    }

    bool blockedSkinName(const QString& name)
    {
        return blockedSkinNames().contains(name.trimmed().toLower());
    }
}

QStringList SkinManager::skinDirs()
{
    QStringList dirs;
    dirs << QCoreApplication::applicationDirPath() + QStringLiteral("/skins");
    dirs << writableSkinDir();
    dirs << QCoreApplication::applicationDirPath() + QStringLiteral("/../share/r_audio_player/skins");
    const QStringList custom = QSettings().value(QStringLiteral("appearance/extraSkinDirs")).toStringList();

    for (const QString& dir : custom)
    {
        if (!dir.trimmed().isEmpty())
        {
            dirs << dir.trimmed();
        }
    }
    return dirs;
}

QString SkinManager::writableSkinDir()
{
    return PortablePaths::customSkinsDir();
}

QStringList SkinManager::availableSkins()
{
    QSet<QString> names;
    names.insert(QStringLiteral("classic"));
    names.insert(QStringLiteral("dark"));
    names.insert(QStringLiteral("light"));

    for (const QString& dirPath : skinDirs())
    {
        QDir dir(dirPath);
        const QFileInfoList files = dir.entryInfoList({ QStringLiteral("*.json") }, QDir::Files);

        for (const QFileInfo& file : files)
        {
            const QString baseName = file.completeBaseName();

            if (blockedSkinName(baseName))
            {
                const QString stockDir = QDir(QCoreApplication::applicationDirPath() + QStringLiteral("/skins")).canonicalPath();
                const QString userDir = QDir(writableSkinDir()).canonicalPath();
                const QString currentDir = QFileInfo(dirPath).canonicalFilePath();

                if ((!stockDir.isEmpty() && currentDir == stockDir) || (!userDir.isEmpty() && currentDir == userDir))
                {
                    QFile::remove(file.filePath());
                }

                continue;
            }

            names.insert(baseName);
        }
    }

    QStringList result = names.values();
    result.sort(Qt::CaseInsensitive);
    return result;
}

Skin SkinManager::fallback(const QString& name)
{
    Skin skin;
    skin.name = name;

    if (name == QStringLiteral("light"))
    {
        skin.base = QStringLiteral("#f5f6f8");
        skin.panel = QStringLiteral("#ffffff");
        skin.panelAlt = QStringLiteral("#ecf0f5");
        skin.text = QStringLiteral("#171a20");
        skin.muted = QStringLiteral("#5f6774");
        skin.accent = QStringLiteral("#2f6fed");
        skin.accentText = QStringLiteral("#ffffff");
        skin.border = QStringLiteral("#d7dce5");
        skin.selection = QStringLiteral("#cfe0ff");
        skin.danger = QStringLiteral("#c73548");
        skin.radius = 0;
    }
    else if (name == QStringLiteral("dark"))
    {
        skin.base = QStringLiteral("#101216");
        skin.panel = QStringLiteral("#171a20");
        skin.panelAlt = QStringLiteral("#20242c");
        skin.text = QStringLiteral("#f1f3f6");
        skin.muted = QStringLiteral("#a5adba");
        skin.accent = QStringLiteral("#8fb4ff");
        skin.accentText = QStringLiteral("#0c1018");
        skin.border = QStringLiteral("#2d3340");
        skin.selection = QStringLiteral("#2e4f84");
        skin.danger = QStringLiteral("#ff6b7a");
        skin.radius = 4;
    }

    return skin;
}

Skin SkinManager::load(const QString& name)
{
    const QString requestedName = blockedSkinName(name) ? QStringLiteral("classic") : name;
    Skin skin = fallback(requestedName.isEmpty() ? QStringLiteral("classic") : requestedName);

    for (const QString& dirPath : skinDirs())
    {
        QFile file(QDir(dirPath).filePath(skin.name + QStringLiteral(".json")));

        if (!file.open(QIODevice::ReadOnly))
        {
            continue;
        }

        const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());

        if (!doc.isObject())
        {
            continue;
        }

        const QJsonObject object = doc.object();
        skin.name = readString(object, QStringLiteral("name"), skin.name);

        if (blockedSkinName(skin.name))
        {
            continue;
        }
        skin.base = readString(object, QStringLiteral("base"), skin.base);
        skin.panel = readString(object, QStringLiteral("panel"), skin.panel);
        skin.panelAlt = readString(object, QStringLiteral("panelAlt"), skin.panelAlt);
        skin.text = readString(object, QStringLiteral("text"), skin.text);
        skin.muted = readString(object, QStringLiteral("muted"), skin.muted);
        skin.accent = readString(object, QStringLiteral("accent"), skin.accent);
        skin.accentText = readString(object, QStringLiteral("accentText"), skin.accentText);
        skin.border = readString(object, QStringLiteral("border"), skin.border);
        skin.selection = readString(object, QStringLiteral("selection"), skin.selection);
        skin.danger = readString(object, QStringLiteral("danger"), skin.danger);
        skin.fontFamily = readString(object, QStringLiteral("fontFamily"), skin.fontFamily);
        skin.radius = qBound(0, readInt(object, QStringLiteral("radius"), skin.radius), 64);
        skin.fontSize = qBound(6, readInt(object, QStringLiteral("fontSize"), skin.fontSize), 32);
        skin.spacing = qBound(0, readInt(object, QStringLiteral("spacing"), skin.spacing), 32);
        skin.windowOpacity = qBound(0, readInt(object, QStringLiteral("windowOpacity"), skin.windowOpacity), 255);
        skin.panelOpacity = qBound(0, readInt(object, QStringLiteral("panelOpacity"), skin.panelOpacity), 255);
        skin.controlOpacity = qBound(0, readInt(object, QStringLiteral("controlOpacity"), skin.controlOpacity), 255);
        skin.backgroundPanelOpacity = qBound(0, readInt(object, QStringLiteral("backgroundPanelOpacity"), skin.backgroundPanelOpacity), 255);
        skin.backgroundControlOpacity = qBound(0, readInt(object, QStringLiteral("backgroundControlOpacity"), skin.backgroundControlOpacity), 255);
        skin.backgroundBlurRadius = qBound(0, readInt(object, QStringLiteral("backgroundBlurRadius"), skin.backgroundBlurRadius), 64);
        skin.albumCoverSize = qBound(16, readInt(object, QStringLiteral("albumCoverSize"), skin.albumCoverSize), 96);
        return skin;
    }

    return skin;
}

bool SkinManager::save(const Skin& skin)
{
    const QString dirPath = writableSkinDir();
    QDir().mkpath(dirPath);
    const QString name = safeName(skin.name);
    QFile file(QDir(dirPath).filePath(name + QStringLiteral(".json")));

    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
    {
        return false;
    }

    QJsonObject object;
    object.insert(QStringLiteral("name"), name);
    object.insert(QStringLiteral("base"), skin.base);
    object.insert(QStringLiteral("panel"), skin.panel);
    object.insert(QStringLiteral("panelAlt"), skin.panelAlt);
    object.insert(QStringLiteral("text"), skin.text);
    object.insert(QStringLiteral("muted"), skin.muted);
    object.insert(QStringLiteral("accent"), skin.accent);
    object.insert(QStringLiteral("accentText"), skin.accentText);
    object.insert(QStringLiteral("border"), skin.border);
    object.insert(QStringLiteral("selection"), skin.selection);
    object.insert(QStringLiteral("danger"), skin.danger);
    object.insert(QStringLiteral("fontFamily"), skin.fontFamily);
    object.insert(QStringLiteral("radius"), skin.radius);
    object.insert(QStringLiteral("fontSize"), skin.fontSize);
    object.insert(QStringLiteral("spacing"), skin.spacing);
    object.insert(QStringLiteral("windowOpacity"), skin.windowOpacity);
    object.insert(QStringLiteral("panelOpacity"), skin.panelOpacity);
    object.insert(QStringLiteral("controlOpacity"), skin.controlOpacity);
    object.insert(QStringLiteral("backgroundPanelOpacity"), skin.backgroundPanelOpacity);
    object.insert(QStringLiteral("backgroundControlOpacity"), skin.backgroundControlOpacity);
    object.insert(QStringLiteral("backgroundBlurRadius"), skin.backgroundBlurRadius);
    object.insert(QStringLiteral("albumCoverSize"), skin.albumCoverSize);
    file.write(QJsonDocument(object).toJson(QJsonDocument::Indented));
    return true;
}

QString SkinManager::styleSheet(const Skin& s, bool backgroundActive)
{
    const QString window = rgba(s.base, backgroundActive ? 0 : s.windowOpacity);
    const QString panel = rgba(s.panel, backgroundActive ? s.backgroundPanelOpacity : s.panelOpacity);
    const QString control = rgba(s.panel, backgroundActive ? s.backgroundControlOpacity : s.controlOpacity);
    const QString panelAlt = rgba(s.panelAlt, backgroundActive ? s.backgroundPanelOpacity : s.controlOpacity);
    const QString selection = rgba(s.selection, backgroundActive ? s.backgroundControlOpacity : 255);
    const QString panelSurface = backgroundActive ? panel : QStringLiteral("transparent");
    const QString controlSurface = backgroundActive ? control : QStringLiteral("transparent");
    const QString fontRule = s.fontFamily.trimmed().isEmpty() ? QString() : QStringLiteral("font-family: \"%1\";").arg(s.fontFamily.trimmed());
    const QString labelRule = QStringLiteral("background: transparent; border: 0px; padding: 0px;");
    const QString readableRule = backgroundActive
        ? QStringLiteral("background: %1; border: 0px; border-radius: %2px; padding: %3px;").arg(panel).arg(s.radius).arg(qMax(2, s.spacing))
        : QStringLiteral("background: transparent; border: 0px; padding: 0px;");
    const QString formSignifierRule = backgroundActive
        ? QStringLiteral("background: %1; border: 0px; border-radius: %2px; padding: %3px;").arg(panel).arg(s.radius).arg(qMax(2, s.spacing))
        : QStringLiteral("background: transparent; border: 0px; padding: 0px;");
    const QString sliderRule = QStringLiteral("background: transparent; border: 0px; padding: 0px;");
    QString css = QStringLiteral(R"(
QWidget {
    color: @text@;
    font-size: @fontSize@pt;
    @fontRule@
}
QDialog, QMainWindow, QWidget#root {
    background: @window@;
}
QDialog#ripCdDialog, QDialog#ripCdDialog QWidget#ripCdBody, QDialog#ripCdDialog QWidget#ripCdSection, QDialog#ripCdDialog QScrollArea#ripCdScroll, QDialog#ripCdDialog QScrollArea#ripCdScroll > QWidget > QWidget {
    background: @window@;
    color: @text@;
}
QDialog#ripCdDialog QLineEdit, QDialog#ripCdDialog QTextEdit, QDialog#ripCdDialog QPlainTextEdit, QDialog#ripCdDialog QComboBox, QDialog#ripCdDialog QCheckBox {
    background: @control@;
    color: @text@;
    border: 1px solid @border@;
    border-radius: @radius@px;
    padding: @spacing@px;
}
QListWidget#albums, QTreeWidget#tracks, QTreeWidget#queue, QTreeWidget#playlistTracks, QTreeWidget#history, QTreeWidget#miscSuggestions, QWidget#card, QFrame#card, QGroupBox {
    background: @panel@;
    border: 1px solid @border@;
    border-radius: @radius@px;
}
QWidget#nowPlayingContainer, QWidget#trackHost, QWidget#autoplayWrap, QWidget#visualizer, QWidget#albumTopBar, QWidget#absoluteAlbumRow {
    background: transparent;
    border: 0px;
    padding: 0px;
}
QWidget#fetchingOverlay, QWidget#updateOverlay {
    background: rgba(0, 0, 0, 96);
    border: 0px;
}
QWidget#updateCard {
    background: @panel@;
    border: 1px solid @border@;
    border-radius: @radius@px;
}
QLabel#fetchingOverlayLabel, QLabel#coverCopiedOverlay, QLabel#updateOverlayLabel, QLabel#updateReleaseNotesLabel {
    background: @control@;
    color: @text@;
    border: 1px solid @border@;
    border-radius: @radius@px;
    padding: @wideSpacing@px;
}
QScrollArea#updateReleaseNotesScroll {
    background: transparent;
    border: 0px;
}
QWidget#toolPage, QWidget#settingsPage, QStackedWidget#settingsPages, QWidget#checkboxRow, QWidget#toolSubPanel, QWidget#toolSubPanelButtons, QScrollArea#miscToolsScroll {
    background: transparent;
    border: 0px;
    padding: 0px;
}

QWidget#controlsHost {
    background: transparent;
    border: 0px;
    padding: 0px;
}
QLabel, QCheckBox {
    @labelRule@
}
QLabel#cover, QLabel#nowPlaying {
    background: transparent;
    border: 0px;
    padding: 0px;
}
QLabel#muted, QLabel[muted="true"] {
    color: @muted@;
}
QLabel[readable="true"], QCheckBox[readable="true"] {
    @readableRule@
}
QPlainTextEdit[readable="true"], QTextEdit[readable="true"] {
    background: @panel@;
    color: @text@;
    border: 1px solid @border@;
    border-radius: @radius@px;
    padding: @wideSpacing@px;
}
QPlainTextEdit[readable="true"] QWidget, QTextEdit[readable="true"] QWidget {
    background: transparent;
}
QLabel[formSignifier="true"], QLabel[dspText="true"] {
    @formSignifierRule@
}
QLineEdit, QTextEdit, QPlainTextEdit, QSpinBox, QDoubleSpinBox, QComboBox, QListWidget, QTreeWidget, QTableWidget {
    background: @control@;
    color: @text@;
    border: 1px solid @border@;
    border-radius: @radius@px;
    padding: @spacing@px;
    selection-background-color: @selection@;
}

QComboBox#albumSort QAbstractItemView, QComboBox#skinCombo QAbstractItemView, QComboBox#outputDevice QAbstractItemView, QComboBox#playlists QAbstractItemView, QAbstractItemView#albumSortPopup, QAbstractItemView#skinComboPopup, QAbstractItemView#outputDevicePopup, QAbstractItemView#playlistsPopup {
    background: @panel@;
    color: @text@;
    border: 1px solid @border@;
    selection-background-color: @selection@;
    padding: @spacing@px;
}
QWidget#albumSortPopupViewport, QWidget#skinComboPopupViewport, QWidget#outputDevicePopupViewport, QWidget#playlistsPopupViewport {
    background: @panel@;
    color: @text@;
}
QSpinBox::up-button, QSpinBox::down-button, QDoubleSpinBox::up-button, QDoubleSpinBox::down-button {
    width: 0px;
    height: 0px;
    border: 0px;
}
QListWidget#albums, QTreeWidget#tracks, QTreeWidget#queue, QTreeWidget#playlistTracks, QTreeWidget#history, QTreeWidget#miscSuggestions {
    background: @panel@;
}
QListWidget#settingsCategories, QListWidget#foldersList, QListWidget#skinLocationsList {
    background: transparent;
    border: 0px;
    padding: 0px;
}
QListWidget#settingsCategories::item, QListWidget#foldersList::item, QListWidget#skinLocationsList::item {
    background: @control@;
    color: @text@;
    border: 0px;
    border-radius: @radius@px;
    padding: @spacing@px;
    margin-bottom: @spacing@px;
}
QListWidget#settingsCategories::item:selected, QListWidget#settingsCategories::item:hover, QListWidget#foldersList::item:selected, QListWidget#foldersList::item:hover, QListWidget#skinLocationsList::item:selected, QListWidget#skinLocationsList::item:hover {
    background: @panelAlt@;
    color: @text@;
}
QScrollArea, QAbstractScrollArea, QScrollArea#settingsPageScroll {
    background: transparent;
    border: 0px;
}
QScrollArea#infoScroll, QScrollArea#lyricsScroll {
    background: @panel@;
    border: 1px solid @border@;
    border-radius: @radius@px;
    padding: @spacing@px;
}
QScrollArea#infoScroll > QWidget, QScrollArea#infoScroll > QWidget > QWidget, QScrollArea#lyricsScroll > QWidget, QScrollArea#lyricsScroll > QWidget > QWidget {
    background: transparent;
}
QTextBrowser#releaseNotesList {
    background: @control@;
    color: @text@;
    border: 1px solid @border@;
    border-radius: @radius@px;
    padding: @spacing@px;
}
QWidget#releaseNotesViewport {
    background: @control@;
}
QScrollArea#dspPanelScroll {
    background: @panel@;
    border: 1px solid @border@;
    border-radius: @radius@px;
    padding: @spacing@px;
}
QScrollArea#dspPanelScroll > QWidget, QScrollArea#dspPanelScroll > QWidget > QWidget {
    background: transparent;
}
QScrollArea#dspPanelScroll QCheckBox, QScrollArea#dspPanelScroll QLabel[dspText="true"] {
    background: transparent;
    border: 0px;
    padding: 0px;
}
QHeaderView::section {
    background: @control@;
    color: @muted@;
    border: 0px;
    padding: @spacing@px;
}
QTreeWidget#tracks QHeaderView::section {
    background: transparent;
    color: @text@;
    padding-left: @spacing@px;
    padding-right: @spacing@px;
}
QTreeWidget#tracks::item, QTreeWidget#queue::item, QTreeWidget#playlistTracks::item, QTreeWidget#history::item {
    padding-left: @spacing@px;
    padding-right: @spacing@px;
}
QListWidget::item, QTreeWidget::item {
    padding: @spacing@px;
    border-radius: @radius@px;
}
QListWidget#albums[absoluteMode="true"]::item {
    padding: 0px;
    margin: 0px;
}
QListWidget::item:selected, QTreeWidget::item:selected, QListWidget::item:selected:!active, QTreeWidget::item:selected:!active {
    background: @selection@;
    color: @text@;
}
QListWidget::item:hover, QTreeWidget::item:hover {
    background: @panelAlt@;
}
QPushButton {
    background: @control@;
    color: @text@;
    border: 1px solid @border@;
    border-radius: @radius@px;
    padding: @spacing@px @wideSpacing@px;
}
QPushButton:hover, QPushButton:pressed, QPushButton:checked {
    background: @selection@;
    color: @text@;
}
QPushButton#absoluteDownloadButton, QPushButton#downloadAlbumButton {
    background: transparent;
    padding: @spacing@px;
}
QPushButton#absoluteDownloadButton:hover, QPushButton#absoluteDownloadButton:pressed, QPushButton#absoluteDownloadButton:checked, QPushButton#downloadAlbumButton:hover, QPushButton#downloadAlbumButton:pressed, QPushButton#downloadAlbumButton:checked {
    background: @selection@;
}
QPushButton#miscToolButton {
    background: @control@;
    color: @text@;
    border: 1px solid @border@;
    border-radius: @radius@px;
    padding: @spacing@px @wideSpacing@px;
}
QPushButton#miscToolButton:hover, QPushButton#miscToolButton:pressed {
    background: @selection@;
    color: @text@;
}
QTabWidget::pane {
    top: 0px;
    border: 0px;
    background: transparent;
}
QTabBar {
    background: transparent;
    border: 0px;
}
QTabWidget#toolsTabs::pane {
    background: transparent;
    border: 0px;
    margin-top: @spacing@px;
    padding: 0px;
}
QTabWidget#toolsTabs QTabBar {
    background: transparent;
    border: 0px;
}
QTabBar::tab {
    background: @control@;
    color: @text@;
    border: 1px solid @border@;
    border-bottom: 0px;
    border-top-left-radius: @radius@px;
    border-top-right-radius: @radius@px;
    padding: @spacing@px @wideSpacing@px;
    margin-right: @spacing@px;
}
QTabBar::tab:selected, QTabBar::tab:hover {
    background: @panelAlt@;
}
QTabWidget#toolsTabs QTabBar::tab, QTabWidget#toolsTabs QTabBar::tab:selected {
    background: @control@;
}
QTabWidget#toolsTabs QTabBar::tab:hover, QTabWidget#miscTabs QTabBar::tab:hover {
    background: @panelAlt@;
}
QTabWidget#miscTabs::pane {
    background: transparent;
    border: 0px;
    margin-top: @spacing@px;
    padding: 0px;
}
QTabWidget#miscTabs QTabBar::tab, QTabWidget#miscTabs QTabBar::tab:selected {
    background: @control@;
    color: @text@;
}
QSlider {
    @sliderRule@
}
QSlider[dspPlain="true"] {
    background: transparent;
    border: 0px;
    padding: 0px;
}
QLabel[plainLabel="true"] {
    @labelRule@
}
QSlider::groove:horizontal {
    height: 6px;
    background: @control@;
    border: 1px solid @border@;
    border-radius: 3px;
}
QSlider::handle:horizontal {
    background: @control@;
    width: 12px;
    margin: -4px 0px;
    border: 1px solid @border@;
    border-radius: @radius@px;
}
QSlider::sub-page:horizontal {
    background: @selection@;
    border: 1px solid @border@;
    border-radius: 3px;
}
QCheckBox {
    spacing: @spacing@px;
}
QCheckBox::indicator {
    width: 14px;
    height: 14px;
    border: 1px solid @border@;
    background: @control@;
}
QCheckBox::indicator:checked {
    background: @selection@;
}

QProgressBar {
    background: @control@;
    color: @text@;
    border: 1px solid @border@;
    border-radius: @radius@px;
    padding: 2px;
    min-height: 18px;
    text-align: center;
}
QProgressBar::chunk {
    background: @selection@;
    border-radius: @radius@px;
}
QSplitter::handle {
    background: transparent;
}
QSplitter::handle:horizontal {
    width: @spacing@px;
}
QSplitter::handle:vertical {
    height: @spacing@px;
}
QScrollBar:vertical, QScrollBar:horizontal {
    background: @controlSurface@;
    border: 0px;
    width: 12px;
    height: 12px;
}
QScrollBar::handle:vertical, QScrollBar::handle:horizontal {
    background: @border@;
}
QScrollBar::add-line, QScrollBar::sub-line, QScrollBar::add-page, QScrollBar::sub-page {
    width: 0px;
    height: 0px;
    background: transparent;
}
QMenu {
    background: @panel@;
    color: @text@;
    border: 1px solid @border@;
}
QMenu::item:selected {
    background: @selection@;
}
*:focus {
    outline: none;
}
)");
    css.replace(QStringLiteral("@window@"), window);
    css.replace(QStringLiteral("@panel@"), panel);
    css.replace(QStringLiteral("@control@"), control);
    css.replace(QStringLiteral("@panelAlt@"), panelAlt);
    css.replace(QStringLiteral("@panelSurface@"), panelSurface);
    css.replace(QStringLiteral("@controlSurface@"), controlSurface);
    css.replace(QStringLiteral("@selection@"), selection);
    css.replace(QStringLiteral("@text@"), s.text);
    css.replace(QStringLiteral("@muted@"), s.muted);
    css.replace(QStringLiteral("@border@"), s.border);
    css.replace(QStringLiteral("@radius@"), QString::number(s.radius));
    css.replace(QStringLiteral("@fontSize@"), QString::number(s.fontSize));
    css.replace(QStringLiteral("@fontRule@"), fontRule);
    css.replace(QStringLiteral("@spacing@"), QString::number(qMax(2, s.spacing)));
    css.replace(QStringLiteral("@wideSpacing@"), QString::number(qMax(8, s.spacing * 2)));
    css.replace(QStringLiteral("@labelRule@"), labelRule);
    css.replace(QStringLiteral("@readableRule@"), readableRule);
    css.replace(QStringLiteral("@sliderRule@"), sliderRule);
    css.replace(QStringLiteral("@formSignifierRule@"), formSignifierRule);
    return css;
}

void SkinManager::apply(const Skin& skin, bool backgroundActive)
{
    qApp->setStyleSheet(styleSheet(skin, backgroundActive));
}

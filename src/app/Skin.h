#pragma once

#include <QString>
#include <QStringList>

struct Skin
{
    QString name = QStringLiteral("classic");
    QString base = QStringLiteral("#1a1a1a");
    QString panel = QStringLiteral("#1a1a1a");
    QString panelAlt = QStringLiteral("#333333");
    QString text = QStringLiteral("#e6e6e6");
    QString muted = QStringLiteral("#b4b4b4");
    QString accent = QStringLiteral("#333333");
    QString accentText = QStringLiteral("#e6e6e6");
    QString border = QStringLiteral("#333333");
    QString selection = QStringLiteral("#333333");
    QString danger = QStringLiteral("#e06666");
    QString fontFamily;
    int radius = 0;
    int fontSize = 10;
    int spacing = 6;
    int windowOpacity = 255;
    int panelOpacity = 255;
    int controlOpacity = 255;
    int backgroundPanelOpacity = 128;
    int backgroundControlOpacity = 128;
    int backgroundBlurRadius = 0;
    int albumCoverSize = 29;
};

class SkinManager
{
public:
    static QStringList availableSkins();
    static Skin load(const QString& name);
    static bool save(const Skin& skin);
    static void apply(const Skin& skin, bool backgroundActive = false);
    static QString styleSheet(const Skin& skin, bool backgroundActive = false);
private:
    static QStringList skinDirs();
    static QString writableSkinDir();
    static Skin fallback(const QString& name);
};

#pragma once

#include <QDateTime>
#include <QJsonArray>
#include <QString>
#include <QVector>

struct ReleaseNoteItem
{
    QString tag;
    QString title;
    QString published;
    QDateTime date;
    QString body;
};

QVector<ReleaseNoteItem> parseReleaseNotes(const QJsonArray& array);
QString releaseNotesPlainText(const QVector<ReleaseNoteItem>& notes);

#include "app/ReleaseNotes.h"

#include <QJsonObject>
#include <QJsonValue>
#include <QStringList>

#include <algorithm>

QVector<ReleaseNoteItem> parseReleaseNotes(const QJsonArray& array)
{
    QVector<ReleaseNoteItem> notes;

    for (const QJsonValue& value : array)
    {
        const QJsonObject object = value.toObject();
        ReleaseNoteItem item;
        item.tag = object.value(QStringLiteral("tag_name")).toString().trimmed();
        item.title = object.value(QStringLiteral("name")).toString().trimmed();
        item.published = object.value(QStringLiteral("published_at")).toString().trimmed();

        if (item.published.isEmpty())
        {
            item.published = object.value(QStringLiteral("created_at")).toString().trimmed();
        }

        item.date = QDateTime::fromString(item.published, Qt::ISODate);
        item.body = object.value(QStringLiteral("body")).toString().trimmed();

        if (item.tag.isEmpty())
        {
            continue;
        }

        notes << item;
    }

    std::sort(notes.begin(), notes.end(), [](const ReleaseNoteItem& a, const ReleaseNoteItem& b) {
        if (a.date.isValid() && b.date.isValid() && a.date != b.date)
        {
            return a.date > b.date;
        }

        if (a.date.isValid() != b.date.isValid())
        {
            return a.date.isValid();
        }

        return QString::localeAwareCompare(a.tag, b.tag) > 0;
    });

    return notes;
}

QString releaseNotesPlainText(const QVector<ReleaseNoteItem>& notes)
{
    QStringList out;

    for (const ReleaseNoteItem& item : notes)
    {
        QString heading = item.tag;

        if (!item.title.isEmpty() && item.title != item.tag)
        {
            heading += QStringLiteral(" - ") + item.title;
        }

        if (item.date.isValid())
        {
            heading += QStringLiteral(" (") + item.date.date().toString(Qt::ISODate) + QStringLiteral(")");
        }

        out << heading;
        out << QString();
        QString body = item.body;
        body.replace(QChar(0x2014), QLatin1Char('-'));
        out << (body.isEmpty() ? QStringLiteral("no release notes") : body);
        out << QString();
    }

    return out.join(QLatin1Char('\n')).trimmed();
}

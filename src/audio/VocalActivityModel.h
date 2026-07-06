#pragma once

#include "media/MediaTypes.h"

#include <QtGlobal>
#include <QVector>

struct VocalActivityFrame
{
    qint64 timeMs = 0;
    double score = 0.0;
    double onset = 0.0;
    double energy = 0.0;
};

struct VocalActivityResult
{
    QVector<VocalActivityFrame> frames;
    qint64 durationMs = 0;
    bool valid = false;
};

class VocalActivityModel
{
public:
    static VocalActivityResult analyze(const DecodedAudio& audio);
};

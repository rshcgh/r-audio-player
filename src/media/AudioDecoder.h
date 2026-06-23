#pragma once

#include <QString>

#include "media/MediaTypes.h"

class AudioDecoder
{
public:
    static DecodedAudio decode(const QString& path, int targetSampleRate = 48000, int targetChannels = 2);
};

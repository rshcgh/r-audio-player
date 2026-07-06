#include "RipCore.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <stdint.h>

#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/channel_layout.h>
#include <libavutil/error.h>
#include <libavutil/frame.h>
#include <libavutil/mathematics.h>
#include <libavutil/opt.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>

#if defined(_WIN32)
#include <windows.h>
#include <winioctl.h>
#include <ntddcdrm.h>
#include <ntddscsi.h>
#else
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/types.h>
#if defined(__linux__)
#include <linux/cdrom.h>
#ifndef CDROM_DATA_TRACK
#define CDROM_DATA_TRACK 0x04
#endif
#endif
#endif

#define RAP_CD_SECTOR_BYTES 2352
#define RAP_CD_C2_BYTES 294
#define RAP_CD_MAX_CHUNK 16

static int rap_cd_is_empty(const char* value)
{
    return value == NULL || value[0] == '\0';
}

static void rap_cd_copy(char* out, size_t size, const char* value)
{
    if (out == NULL || size == 0)
    {
        return;
    }

    if (value == NULL)
    {
        out[0] = '\0';
        return;
    }

    snprintf(out, size, "%s", value);
}

static void rap_cd_append(char* out, size_t size, const char* value)
{
    size_t used;

    if (out == NULL || value == NULL || size == 0)
    {
        return;
    }

    used = strlen(out);
    if (used + 1 >= size)
    {
        return;
    }

    snprintf(out + used, size - used, "%s", value);
}

static int rap_cd_add_arg(RapCdRipPlan* plan, const char* value)
{
    if (plan == NULL || plan->argument_count >= 64)
    {
        return 0;
    }

    rap_cd_copy(plan->arguments[plan->argument_count], sizeof(plan->arguments[plan->argument_count]), value);
    plan->argument_count += 1;
    return 1;
}

RAP_CD_API void rap_cd_clear_plan(RapCdRipPlan* plan)
{
    if (plan != NULL)
    {
        memset(plan, 0, sizeof(*plan));
    }
}

RAP_CD_API const char* rap_cd_default_naming_pattern(void)
{
    return "{album artist}/{album}/{track:02} - {title}";
}

RAP_CD_API const char* rap_cd_default_format(void)
{
    return "wav";
}

RAP_CD_API const char* rap_cd_default_error_correction(void)
{
    return "c2";
}

RAP_CD_API const char* rap_cd_default_metadata_provider(void)
{
    return "cd-text/manual";
}

RAP_CD_API const char* rap_cd_backend_name(RapCdBackend backend)
{
    switch (backend)
    {
        case RAP_CD_BACKEND_RCD:
            return "r cd ripper";
        case RAP_CD_BACKEND_CUSTOM:
            return "custom";
        case RAP_CD_BACKEND_AUTO:
        default:
            return "auto";
    }
}

RAP_CD_API RapCdBackend rap_cd_backend_from_name(const char* name)
{
    if (name == NULL)
    {
        return RAP_CD_BACKEND_AUTO;
    }

    if (strcmp(name, "r cd ripper") == 0 || strcmp(name, "rcd") == 0 || strcmp(name, "r_cd_ripper") == 0 || strcmp(name, "auto") == 0)
    {
        return RAP_CD_BACKEND_RCD;
    }

    if (strcmp(name, "custom") == 0)
    {
        return RAP_CD_BACKEND_CUSTOM;
    }

    return RAP_CD_BACKEND_RCD;
}

static const char* rap_cd_metadata(const RapCdRipRequest* request)
{
    if (request == NULL || rap_cd_is_empty(request->metadata_provider))
    {
        return rap_cd_default_metadata_provider();
    }

    return request->metadata_provider;
}

static const char* rap_cd_correction(const RapCdRipRequest* request)
{
    if (request == NULL || rap_cd_is_empty(request->error_correction))
    {
        return rap_cd_default_error_correction();
    }

    return request->error_correction;
}

static const char* rap_cd_pattern(const RapCdRipRequest* request)
{
    if (request == NULL || rap_cd_is_empty(request->naming_pattern))
    {
        return rap_cd_default_naming_pattern();
    }

    return request->naming_pattern;
}

static const char* rap_cd_format(const RapCdRipRequest* request)
{
    const char* value;

    if (request == NULL || rap_cd_is_empty(request->format))
    {
        return rap_cd_default_format();
    }

    value = request->format;

    if (strcmp(value, "wav") == 0 || strcmp(value, "flac") == 0 || strcmp(value, "mp3") == 0 || strcmp(value, "ogg") == 0 || strcmp(value, "m4a") == 0 || strcmp(value, "aac") == 0)
    {
        return value;
    }

    return rap_cd_default_format();
}

static int rap_cd_format_is_wav(const char* format)
{
    return rap_cd_is_empty(format) || strcmp(format, "wav") == 0;
}

static const char* rap_cd_format_extension(const char* format)
{
    if (rap_cd_is_empty(format))
    {
        return "wav";
    }

    if (strcmp(format, "flac") == 0 || strcmp(format, "mp3") == 0 || strcmp(format, "ogg") == 0 || strcmp(format, "m4a") == 0 || strcmp(format, "aac") == 0)
    {
        return format;
    }

    return "wav";
}

static void rap_cd_quote_append(char* out, size_t size, const char* value)
{
    size_t i;

    if (out == NULL || size == 0)
    {
        return;
    }

    rap_cd_append(out, size, "\"");

    for (i = 0; value != NULL && value[i] != '\0'; ++i)
    {
        char tmp[3] = { 0, 0, 0 };

        if (value[i] == '"')
        {
            tmp[0] = '\\';
            tmp[1] = '"';
        }
        else
        {
            tmp[0] = value[i];
        }

        rap_cd_append(out, size, tmp);
    }

    rap_cd_append(out, size, "\"");
}

RAP_CD_API int rap_cd_plan_command_line(const RapCdRipPlan* plan, char* out, size_t out_size)
{
    int i;

    if (plan == NULL || out == NULL || out_size == 0)
    {
        return 0;
    }

    out[0] = '\0';

    if (plan->program[0] == '\0')
    {
        rap_cd_copy(out, out_size, plan->message);
        return plan->message[0] != '\0';
    }

    rap_cd_quote_append(out, out_size, plan->program);

    for (i = 0; i < plan->argument_count; ++i)
    {
        rap_cd_append(out, out_size, " ");
        rap_cd_quote_append(out, out_size, plan->arguments[i]);
    }

    return 1;
}

RAP_CD_API int rap_cd_build_rip_plan(const RapCdRipRequest* request, RapCdRipPlan* plan, RapCdFindExecutable finder, void* user)
{
    char text[1024];
    const char* dest;
    const char* drive;
    const char* format;
    const char* correction;
    const char* metadata;
    (void)finder;
    (void)user;

    if (request == NULL || plan == NULL)
    {
        return 0;
    }

    rap_cd_clear_plan(plan);
    dest = request->destination;
    drive = request->drive;
    format = rap_cd_format(request);
    correction = rap_cd_correction(request);
    metadata = rap_cd_metadata(request);

    if (rap_cd_is_empty(dest))
    {
        rap_cd_copy(plan->message, sizeof(plan->message), "destination is empty");
        return 0;
    }

    if (request->backend == RAP_CD_BACKEND_CUSTOM)
    {
        rap_cd_copy(plan->backend_name, sizeof(plan->backend_name), "custom");
        rap_cd_copy(plan->message, sizeof(plan->message), rap_cd_is_empty(request->custom_command) ? "custom command is empty" : request->custom_command);
        return rap_cd_is_empty(request->custom_command) ? 0 : 2;
    }

    rap_cd_copy(plan->backend_name, sizeof(plan->backend_name), "r cd ripper");
    rap_cd_copy(plan->metadata_provider, sizeof(plan->metadata_provider), metadata);
    rap_cd_copy(plan->error_correction, sizeof(plan->error_correction), correction);
    rap_cd_copy(plan->naming_pattern, sizeof(plan->naming_pattern), rap_cd_pattern(request));
    snprintf(text, sizeof(text), "r cd ripper in-house %s rip from %s to %s using %s correction and %s metadata", format, rap_cd_is_empty(drive) ? "first cd drive" : drive, dest, correction, metadata);
    rap_cd_copy(plan->message, sizeof(plan->message), text);
#if defined(_WIN32)
    rap_cd_copy(plan->program, sizeof(plan->program), "r_cd_ripper.dll");
#elif defined(__APPLE__)
    rap_cd_copy(plan->program, sizeof(plan->program), "libr_cd_ripper.dylib");
#else
    rap_cd_copy(plan->program, sizeof(plan->program), "libr_cd_ripper.so");
#endif
    rap_cd_add_arg(plan, "--dest");
    rap_cd_add_arg(plan, dest);
    rap_cd_add_arg(plan, "--format");
    rap_cd_add_arg(plan, format);
    rap_cd_add_arg(plan, "--correction");
    rap_cd_add_arg(plan, correction);
    rap_cd_add_arg(plan, "--metadata");
    rap_cd_add_arg(plan, metadata);

    if (!rap_cd_is_empty(drive))
    {
        rap_cd_add_arg(plan, "--drive");
        rap_cd_add_arg(plan, drive);
    }

    rap_cd_add_arg(plan, "--pattern");
    rap_cd_add_arg(plan, rap_cd_pattern(request));

    if (!request->verify)
    {
        rap_cd_add_arg(plan, "--no-verify");
    }

    if (request->eject)
    {
        rap_cd_add_arg(plan, "--eject");
    }

    return 1;
}

static unsigned rap_cd_u32_le(unsigned value)
{
    return value;
}

static unsigned short rap_cd_u16_le(unsigned short value)
{
    return value;
}

static int rap_cd_mkdir_one(const char* path)
{
    if (rap_cd_is_empty(path))
    {
        return 0;
    }
#if defined(_WIN32)
    if (CreateDirectoryA(path, NULL) || GetLastError() == ERROR_ALREADY_EXISTS)
    {
        return 1;
    }
    return 0;
#else
    if (mkdir(path, 0775) == 0 || errno == EEXIST)
    {
        return 1;
    }
    return 0;
#endif
}

static int rap_cd_mkdirs(const char* path)
{
    char tmp[2048];
    size_t i;

    if (rap_cd_is_empty(path))
    {
        return 0;
    }

    rap_cd_copy(tmp, sizeof(tmp), path);

    for (i = 0; tmp[i] != '\0'; ++i)
    {
        if ((tmp[i] == '/' || tmp[i] == '\\') && i > 0)
        {
            char saved = tmp[i];
            tmp[i] = '\0';
            if (!(i == 2 && tmp[1] == ':'))
            {
                rap_cd_mkdir_one(tmp);
            }
            tmp[i] = saved;
        }
    }

    return rap_cd_mkdir_one(tmp);
}

static void rap_cd_sanitize(char* text)
{
    size_t i;

    if (text == NULL)
    {
        return;
    }

    for (i = 0; text[i] != '\0'; ++i)
    {
        unsigned char c = (unsigned char)text[i];
        if (c < 32 || text[i] == '<' || text[i] == '>' || text[i] == ':' || text[i] == '"' || text[i] == '|' || text[i] == '?' || text[i] == '*')
        {
            text[i] = '_';
        }
    }
}

static void rap_cd_sanitize_token(char* text)
{
    size_t i;

    rap_cd_sanitize(text);

    if (text == NULL)
    {
        return;
    }

    for (i = 0; text[i] != '\0'; ++i)
    {
        if (text[i] == '/' || text[i] == '\\')
        {
            text[i] = '_';
        }
    }
}

static void rap_cd_number_token(char* out, size_t out_size, int value, int width)
{
    if (out == NULL || out_size == 0)
    {
        return;
    }

    if (width > 1)
    {
        snprintf(out, out_size, "%0*d", width, value);
    }
    else
    {
        snprintf(out, out_size, "%d", value);
    }
}

static void rap_cd_append_pattern_text(char* out, size_t out_size, const char* text)
{
    char tmp[2] = { 0, 0 };
    size_t i;

    if (text == NULL)
    {
        return;
    }

    for (i = 0; text[i] != '\0'; ++i)
    {
        char c = text[i];

        if (c == '\\')
        {
            c = '/';
        }

        if (c == '/')
        {
            size_t len = strlen(out);
            if (len > 0 && out[len - 1] != '/')
            {
                rap_cd_append(out, out_size, "/");
            }
            continue;
        }

        if ((unsigned char)c < 32 || c == '<' || c == '>' || c == ':' || c == '"' || c == '|' || c == '?' || c == '*')
        {
            c = '_';
        }

        tmp[0] = c;
        rap_cd_append(out, out_size, tmp);
    }
}

static void rap_cd_pattern_value(const char* token, const RapCdRipRequest* request, const RapCdDiscInfo* disc, const RapCdTrackInfo* track, const char* album, const char* album_artist, const char* title, char* out, size_t out_size)
{
    int width = 0;
    char name[64];
    const char* colon;

    if (out == NULL || out_size == 0)
    {
        return;
    }

    out[0] = '\0';

    if (token == NULL)
    {
        return;
    }

    colon = strchr(token, ':');
    if (colon != NULL)
    {
        size_t len = (size_t)(colon - token);
        if (len >= sizeof(name))
        {
            len = sizeof(name) - 1;
        }
        memcpy(name, token, len);
        name[len] = '\0';
        width = atoi(colon + 1);
    }
    else
    {
        rap_cd_copy(name, sizeof(name), token);
    }

    if (strcmp(name, "track") == 0 || strcmp(name, "track number") == 0)
    {
        rap_cd_number_token(out, out_size, track != NULL ? track->number : 0, width);
    }
    else if (strcmp(name, "disc") == 0 || strcmp(name, "disc number") == 0)
    {
        rap_cd_number_token(out, out_size, 1, width);
    }
    else if (strcmp(name, "title") == 0)
    {
        rap_cd_copy(out, out_size, title);
    }
    else if (strcmp(name, "album") == 0)
    {
        rap_cd_copy(out, out_size, album);
    }
    else if (strcmp(name, "album artist") == 0 || strcmp(name, "album_artist") == 0)
    {
        rap_cd_copy(out, out_size, album_artist);
    }
    else if (strcmp(name, "artist") == 0)
    {
        if (track != NULL && !rap_cd_is_empty(track->artist))
        {
            rap_cd_copy(out, out_size, track->artist);
        }
        else
        {
            rap_cd_copy(out, out_size, album_artist);
        }
    }
    else if (strcmp(name, "genre") == 0)
    {
        rap_cd_copy(out, out_size, request != NULL ? request->genre : NULL);
    }
    else if (strcmp(name, "year") == 0)
    {
        rap_cd_copy(out, out_size, request != NULL ? request->year : NULL);
    }
    else if (strcmp(name, "disc id") == 0 || strcmp(name, "disc_id") == 0)
    {
        rap_cd_copy(out, out_size, disc != NULL ? disc->disc_id : NULL);
    }
    else if (strcmp(name, "ext") == 0 || strcmp(name, "extension") == 0)
    {
        rap_cd_copy(out, out_size, rap_cd_format_extension(rap_cd_format(request)));
    }

    rap_cd_sanitize_token(out);
}

static void rap_cd_apply_naming_pattern(const RapCdRipRequest* request, const RapCdDiscInfo* disc, const RapCdTrackInfo* track, const char* album, const char* album_artist, const char* title, char* out, size_t out_size)
{
    const char* pattern = rap_cd_pattern(request);
    size_t i;
    const char* ext = rap_cd_format_extension(rap_cd_format(request));

    if (out == NULL || out_size == 0)
    {
        return;
    }

    out[0] = '\0';

    for (i = 0; pattern != NULL && pattern[i] != '\0'; ++i)
    {
        if (pattern[i] == '{')
        {
            const char* close = strchr(pattern + i + 1, '}');

            if (close != NULL)
            {
                char token[128];
                char value[512];
                size_t len = (size_t)(close - (pattern + i + 1));

                if (len >= sizeof(token))
                {
                    len = sizeof(token) - 1;
                }

                memcpy(token, pattern + i + 1, len);
                token[len] = '\0';
                rap_cd_pattern_value(token, request, disc, track, album, album_artist, title, value, sizeof(value));
                rap_cd_append(out, out_size, value);
                i = (size_t)(close - pattern);
                continue;
            }
        }

        {
            char literal[2] = { pattern[i], '\0' };
            rap_cd_append_pattern_text(out, out_size, literal);
        }
    }

    while (out[0] == '/' || out[0] == '\\')
    {
        memmove(out, out + 1, strlen(out));
    }

    while (strstr(out, "../") != NULL)
    {
        char* found = strstr(out, "../");
        memmove(found, found + 3, strlen(found + 3) + 1);
    }

    if (out[0] == '\0')
    {
        rap_cd_copy(out, out_size, "track");
    }

    if (strlen(out) < strlen(ext) + 2 || out[strlen(out) - strlen(ext) - 1] != '.' || strcmp(out + strlen(out) - strlen(ext), ext) != 0)
    {
        rap_cd_append(out, out_size, ".");
        rap_cd_append(out, out_size, ext);
    }
}

static void rap_cd_parent_dir(const char* path, char* out, size_t out_size)
{
    const char* slash;
    const char* backslash;
    size_t len;

    if (out == NULL || out_size == 0)
    {
        return;
    }

    out[0] = '\0';

    if (path == NULL)
    {
        return;
    }

    slash = strrchr(path, '/');
    backslash = strrchr(path, '\\');
    if (backslash != NULL && (slash == NULL || backslash > slash))
    {
        slash = backslash;
    }

    if (slash == NULL)
    {
        return;
    }

    len = (size_t)(slash - path);
    if (len >= out_size)
    {
        len = out_size - 1;
    }

    memcpy(out, path, len);
    out[len] = '\0';
}

static void rap_cd_track_path(const RapCdRipRequest* request, const RapCdDiscInfo* disc, int index, char* out, size_t out_size)
{
    char album[256];
    char artist[256];
    char title[256];
    char number[16];
    char relative[1024];
    const RapCdTrackInfo* track;

    if (out == NULL || out_size == 0)
    {
        return;
    }

    out[0] = '\0';

    if (disc == NULL || index < 0 || index >= disc->track_count)
    {
        return;
    }

    track = &disc->tracks[index];
    rap_cd_copy(album, sizeof(album), rap_cd_is_empty(request->album_title) ? disc->album_title : request->album_title);
    rap_cd_copy(artist, sizeof(artist), rap_cd_is_empty(request->album_artist) ? disc->album_artist : request->album_artist);
    rap_cd_copy(title, sizeof(title), track->title);

    if (rap_cd_is_empty(album))
    {
        rap_cd_copy(album, sizeof(album), "unknown album");
    }

    if (rap_cd_is_empty(artist))
    {
        rap_cd_copy(artist, sizeof(artist), "unknown artist");
    }

    if (rap_cd_is_empty(title))
    {
        snprintf(title, sizeof(title), "track %02d", track->number);
    }

    rap_cd_sanitize_token(album);
    rap_cd_sanitize_token(artist);
    rap_cd_sanitize_token(title);
    (void)number;
    rap_cd_apply_naming_pattern(request, disc, track, album, artist, title, relative, sizeof(relative));
    snprintf(out, out_size, "%s/%s", request->destination, relative);
}

static void rap_cd_write_u32(FILE* file, unsigned value)
{
    unsigned v = rap_cd_u32_le(value);
    fwrite(&v, 1, 4, file);
}

static void rap_cd_write_u16(FILE* file, unsigned short value)
{
    unsigned short v = rap_cd_u16_le(value);
    fwrite(&v, 1, 2, file);
}

static void rap_cd_write_wav_header(FILE* file, unsigned data_bytes)
{
    fwrite("RIFF", 1, 4, file);
    rap_cd_write_u32(file, 36u + data_bytes);
    fwrite("WAVE", 1, 4, file);
    fwrite("fmt ", 1, 4, file);
    rap_cd_write_u32(file, 16);
    rap_cd_write_u16(file, 1);
    rap_cd_write_u16(file, 2);
    rap_cd_write_u32(file, 44100);
    rap_cd_write_u32(file, 44100u * 2u * 16u / 8u);
    rap_cd_write_u16(file, 4);
    rap_cd_write_u16(file, 16);
    fwrite("data", 1, 4, file);
    rap_cd_write_u32(file, data_bytes);
}

static void rap_cd_patch_wav_sizes(FILE* file, unsigned data_bytes, unsigned extra_bytes)
{
    fseek(file, 4, SEEK_SET);
    rap_cd_write_u32(file, 36u + data_bytes + extra_bytes);
    fseek(file, 40, SEEK_SET);
    rap_cd_write_u32(file, data_bytes);
    fseek(file, 0, SEEK_END);
}

static unsigned rap_cd_write_info_pair(FILE* file, const char id[4], const char* value)
{
    unsigned size;

    if (rap_cd_is_empty(value))
    {
        return 0;
    }

    size = (unsigned)strlen(value) + 1u;
    fwrite(id, 1, 4, file);
    rap_cd_write_u32(file, size);
    fwrite(value, 1, size, file);
    if (size & 1u)
    {
        fputc(0, file);
        return 8u + size + 1u;
    }

    return 8u + size;
}

static unsigned rap_cd_write_wav_info(FILE* file, const RapCdRipRequest* request, const RapCdDiscInfo* disc, const RapCdTrackInfo* track)
{
    long start;
    long end;
    unsigned size;
    char track_number[16];
    const char* album;
    const char* artist;

    if (file == NULL || request == NULL || disc == NULL || track == NULL || strcmp(rap_cd_metadata(request), "none") == 0)
    {
        return 0;
    }

    start = ftell(file);
    if (start < 0)
    {
        return 0;
    }

    album = rap_cd_is_empty(request->album_title) ? disc->album_title : request->album_title;
    artist = rap_cd_is_empty(request->album_artist) ? disc->album_artist : request->album_artist;
    snprintf(track_number, sizeof(track_number), "%d", track->number);
    fwrite("LIST", 1, 4, file);
    rap_cd_write_u32(file, 0);
    fwrite("INFO", 1, 4, file);
    rap_cd_write_info_pair(file, "INAM", track->title);
    rap_cd_write_info_pair(file, "IART", rap_cd_is_empty(track->artist) ? artist : track->artist);
    rap_cd_write_info_pair(file, "IPRD", album);
    rap_cd_write_info_pair(file, "IGNR", request->genre);
    rap_cd_write_info_pair(file, "ICRD", request->year);
    rap_cd_write_info_pair(file, "ITRK", track_number);
    end = ftell(file);
    if (end <= start + 12)
    {
        fseek(file, start, SEEK_SET);
        return 0;
    }

    size = (unsigned)(end - start - 8);
    fseek(file, start + 4, SEEK_SET);
    rap_cd_write_u32(file, size);
    fseek(file, end, SEEK_SET);
    return (unsigned)(end - start);
}

static int rap_cd_progress(RapCdProgressCallback callback, void* user, int percent, int track, int track_count, const char* message)
{
    RapCdProgress progress;

    if (callback == NULL)
    {
        return 1;
    }

    progress.percent = percent;
    progress.track = track;
    progress.track_count = track_count;
    progress.message = message;
    return callback(&progress, user);
}

static void rap_cd_ffmpeg_error(char* error, size_t error_size, const char* prefix, int code)
{
    char detail[256];

    if (error == NULL || error_size == 0)
    {
        return;
    }

    detail[0] = '\0';
    av_strerror(code, detail, sizeof(detail));
    snprintf(error, error_size, "%s: %s", prefix, detail[0] != '\0' ? detail : "ffmpeg error");
}

static const char* rap_cd_muxer_name(const char* format)
{
    if (strcmp(format, "flac") == 0)
    {
        return "flac";
    }
    if (strcmp(format, "ogg") == 0)
    {
        return "ogg";
    }
    if (strcmp(format, "mp3") == 0)
    {
        return "mp3";
    }
    if (strcmp(format, "m4a") == 0)
    {
        return "mp4";
    }
    if (strcmp(format, "aac") == 0)
    {
        return "adts";
    }
    return NULL;
}

static enum AVCodecID rap_cd_codec_id(const char* format)
{
    if (strcmp(format, "flac") == 0)
    {
        return AV_CODEC_ID_FLAC;
    }
    if (strcmp(format, "ogg") == 0)
    {
        return AV_CODEC_ID_VORBIS;
    }
    if (strcmp(format, "mp3") == 0)
    {
        return AV_CODEC_ID_MP3;
    }
    if (strcmp(format, "m4a") == 0 || strcmp(format, "aac") == 0)
    {
        return AV_CODEC_ID_AAC;
    }
    return AV_CODEC_ID_NONE;
}

static const AVCodec* rap_cd_find_encoder(const char* format)
{
    const AVCodec* codec = NULL;

    if (strcmp(format, "ogg") == 0)
    {
        codec = avcodec_find_encoder_by_name("libvorbis");
        if (codec != NULL)
        {
            return codec;
        }
    }
    else if (strcmp(format, "mp3") == 0)
    {
        codec = avcodec_find_encoder_by_name("libmp3lame");
        if (codec != NULL)
        {
            return codec;
        }
    }

    return avcodec_find_encoder(rap_cd_codec_id(format));
}

static enum AVSampleFormat rap_cd_select_sample_fmt(const AVCodec* codec)
{
    const enum AVSampleFormat* fmt;

    if (codec == NULL || codec->sample_fmts == NULL)
    {
        return AV_SAMPLE_FMT_FLTP;
    }

    for (fmt = codec->sample_fmts; *fmt != AV_SAMPLE_FMT_NONE; ++fmt)
    {
        if (*fmt == AV_SAMPLE_FMT_S16 || *fmt == AV_SAMPLE_FMT_S16P)
        {
            return *fmt;
        }
    }

    return codec->sample_fmts[0];
}

static int rap_cd_encoder_accepts_rate(const AVCodec* codec, int rate)
{
    const int* rates;

    if (codec == NULL || codec->supported_samplerates == NULL)
    {
        return 1;
    }

    for (rates = codec->supported_samplerates; *rates != 0; ++rates)
    {
        if (*rates == rate)
        {
            return 1;
        }
    }

    return 0;
}

static int rap_cd_frame_channels(const AVCodecContext* ctx)
{
#if LIBAVUTIL_VERSION_MAJOR >= 57
    return ctx->ch_layout.nb_channels;
#else
    return ctx->channels;
#endif
}

static void rap_cd_set_stereo_layout(AVCodecContext* ctx)
{
#if LIBAVUTIL_VERSION_MAJOR >= 57
    av_channel_layout_default(&ctx->ch_layout, 2);
#else
    ctx->channel_layout = AV_CH_LAYOUT_STEREO;
    ctx->channels = 2;
#endif
}

static int rap_cd_setup_swr(SwrContext** swr, const AVCodecContext* ctx)
{
#if LIBAVUTIL_VERSION_MAJOR >= 57
    AVChannelLayout in_layout;
    av_channel_layout_default(&in_layout, 2);
    return swr_alloc_set_opts2(swr, &ctx->ch_layout, ctx->sample_fmt, ctx->sample_rate, &in_layout, AV_SAMPLE_FMT_S16, 44100, 0, NULL);
#else
    *swr = swr_alloc_set_opts(NULL, ctx->channel_layout, ctx->sample_fmt, ctx->sample_rate, AV_CH_LAYOUT_STEREO, AV_SAMPLE_FMT_S16, 44100, 0, NULL);
    return *swr == NULL ? AVERROR(ENOMEM) : 0;
#endif
}

static void rap_cd_set_track_metadata(AVFormatContext* fmt, AVStream* stream, const RapCdRipRequest* request, const RapCdDiscInfo* disc, const RapCdTrackInfo* track)
{
    char track_number[16];
    const char* album;
    const char* artist;

    if (fmt == NULL || request == NULL || disc == NULL || track == NULL || strcmp(rap_cd_metadata(request), "none") == 0)
    {
        return;
    }

    album = rap_cd_is_empty(request->album_title) ? disc->album_title : request->album_title;
    artist = rap_cd_is_empty(track->artist) ? (rap_cd_is_empty(request->album_artist) ? disc->album_artist : request->album_artist) : track->artist;
    snprintf(track_number, sizeof(track_number), "%d", track->number);
    av_dict_set(&fmt->metadata, "album", album, 0);
    av_dict_set(&fmt->metadata, "artist", artist, 0);
    av_dict_set(&fmt->metadata, "album_artist", rap_cd_is_empty(request->album_artist) ? disc->album_artist : request->album_artist, 0);
    av_dict_set(&fmt->metadata, "title", track->title, 0);
    av_dict_set(&fmt->metadata, "track", track_number, 0);
    if (!rap_cd_is_empty(request->genre))
    {
        av_dict_set(&fmt->metadata, "genre", request->genre, 0);
    }
    if (!rap_cd_is_empty(request->year))
    {
        av_dict_set(&fmt->metadata, "date", request->year, 0);
    }
    if (stream != NULL)
    {
        av_dict_copy(&stream->metadata, fmt->metadata, 0);
    }
}

static int rap_cd_encode_ffmpeg(const char* wav_path, const char* out_path, const char* format, unsigned data_bytes, const RapCdRipRequest* request, const RapCdDiscInfo* disc, const RapCdTrackInfo* track, char* error, size_t error_size)
{
    const AVCodec* codec = NULL;
    AVFormatContext* fmt = NULL;
    AVCodecContext* ctx = NULL;
    AVStream* stream = NULL;
    SwrContext* swr = NULL;
    AVFrame* frame = NULL;
    AVPacket* packet = NULL;
    FILE* input = NULL;
    uint8_t* src = NULL;
    int frame_samples;
    unsigned remaining = data_bytes;
    int64_t pts = 0;
    int ret;
    int ok = 0;

    if (rap_cd_format_is_wav(format))
    {
        return 1;
    }

    codec = rap_cd_find_encoder(format);
    if (codec == NULL)
    {
        snprintf(error, error_size, "%s encoder was not found in ffmpeg", format == NULL ? "selected" : format);
        return 0;
    }

    ret = avformat_alloc_output_context2(&fmt, NULL, rap_cd_muxer_name(format), out_path);
    if (ret < 0 || fmt == NULL)
    {
        rap_cd_ffmpeg_error(error, error_size, "could not create ffmpeg output", ret < 0 ? ret : AVERROR_UNKNOWN);
        return 0;
    }

    stream = avformat_new_stream(fmt, NULL);
    if (stream == NULL)
    {
        rap_cd_copy(error, error_size, "could not create ffmpeg audio stream");
        goto done;
    }

    ctx = avcodec_alloc_context3(codec);
    if (ctx == NULL)
    {
        rap_cd_copy(error, error_size, "could not create ffmpeg encoder context");
        goto done;
    }

    ctx->sample_rate = rap_cd_encoder_accepts_rate(codec, 44100) ? 44100 : (codec->supported_samplerates ? codec->supported_samplerates[0] : 44100);
    ctx->sample_fmt = rap_cd_select_sample_fmt(codec);
    ctx->time_base.num = 1;
    ctx->time_base.den = ctx->sample_rate;
    rap_cd_set_stereo_layout(ctx);

    if (strcmp(format, "flac") == 0)
    {
        ctx->compression_level = 8;
    }
    else if (strcmp(format, "mp3") == 0)
    {
        ctx->bit_rate = 245000;
    }
    else if (strcmp(format, "ogg") == 0)
    {
        ctx->bit_rate = 192000;
    }
    else if (strcmp(format, "m4a") == 0 || strcmp(format, "aac") == 0)
    {
        ctx->bit_rate = 256000;
    }

    if (fmt->oformat->flags & AVFMT_GLOBALHEADER)
    {
        ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    }

    ret = avcodec_open2(ctx, codec, NULL);
    if (ret < 0)
    {
        rap_cd_ffmpeg_error(error, error_size, "could not open ffmpeg encoder", ret);
        goto done;
    }

    ret = avcodec_parameters_from_context(stream->codecpar, ctx);
    if (ret < 0)
    {
        rap_cd_ffmpeg_error(error, error_size, "could not copy ffmpeg encoder parameters", ret);
        goto done;
    }
    stream->time_base = ctx->time_base;
    rap_cd_set_track_metadata(fmt, stream, request, disc, track);

    if (!(fmt->oformat->flags & AVFMT_NOFILE))
    {
        ret = avio_open(&fmt->pb, out_path, AVIO_FLAG_WRITE);
        if (ret < 0)
        {
            rap_cd_ffmpeg_error(error, error_size, "could not open encoded output", ret);
            goto done;
        }
    }

    ret = avformat_write_header(fmt, NULL);
    if (ret < 0)
    {
        rap_cd_ffmpeg_error(error, error_size, "could not write encoded header", ret);
        goto done;
    }

    input = fopen(wav_path, "rb");
    if (input == NULL || fseek(input, 44, SEEK_SET) != 0)
    {
        rap_cd_copy(error, error_size, "could not open temporary wav for encoding");
        goto done;
    }

    frame_samples = ctx->frame_size > 0 ? ctx->frame_size : 1024;
    frame = av_frame_alloc();
    packet = av_packet_alloc();
    if (frame == NULL || packet == NULL)
    {
        rap_cd_copy(error, error_size, "could not allocate ffmpeg frame");
        goto done;
    }

    frame->nb_samples = frame_samples;
    frame->format = ctx->sample_fmt;
    frame->sample_rate = ctx->sample_rate;
    ret = 0;
#if LIBAVUTIL_VERSION_MAJOR >= 57
    ret = av_channel_layout_copy(&frame->ch_layout, &ctx->ch_layout);
#else
    frame->channel_layout = ctx->channel_layout;
    frame->channels = ctx->channels;
#endif
    if (ret < 0)
    {
        rap_cd_ffmpeg_error(error, error_size, "could not configure ffmpeg frame", ret);
        goto done;
    }
    ret = av_frame_get_buffer(frame, 0);
    if (ret < 0)
    {
        rap_cd_ffmpeg_error(error, error_size, "could not allocate ffmpeg frame buffer", ret);
        goto done;
    }

    ret = rap_cd_setup_swr(&swr, ctx);
    if (ret < 0 || swr == NULL)
    {
        rap_cd_ffmpeg_error(error, error_size, "could not create ffmpeg resampler", ret < 0 ? ret : AVERROR(ENOMEM));
        goto done;
    }
    ret = swr_init(swr);
    if (ret < 0)
    {
        rap_cd_ffmpeg_error(error, error_size, "could not initialize ffmpeg resampler", ret);
        goto done;
    }

    src = (uint8_t*)malloc((size_t)(frame_samples * 2 * 2));
    if (src == NULL)
    {
        rap_cd_copy(error, error_size, "could not allocate encoder source buffer");
        goto done;
    }

    while (remaining > 0)
    {
        int want_samples = frame_samples;
        int want_bytes = want_samples * 2 * 2;
        int got_bytes;
        int got_samples;
        const uint8_t* input_planes[1];

        if ((unsigned)want_bytes > remaining)
        {
            want_bytes = (int)(remaining - (remaining % 4u));
            want_samples = want_bytes / 4;
        }
        if (want_bytes <= 0)
        {
            break;
        }

        got_bytes = (int)fread(src, 1, (size_t)want_bytes, input);
        if (got_bytes <= 0)
        {
            break;
        }
        got_bytes -= got_bytes % 4;
        got_samples = got_bytes / 4;
        remaining -= (unsigned)got_bytes;

        frame->nb_samples = got_samples;
        ret = av_frame_make_writable(frame);
        if (ret < 0)
        {
            rap_cd_ffmpeg_error(error, error_size, "ffmpeg frame was not writable", ret);
            goto done;
        }

        input_planes[0] = src;
        ret = swr_convert(swr, frame->data, got_samples, input_planes, got_samples);
        if (ret < 0)
        {
            rap_cd_ffmpeg_error(error, error_size, "ffmpeg sample conversion failed", ret);
            goto done;
        }

        frame->pts = pts;
        pts += got_samples;
        ret = avcodec_send_frame(ctx, frame);
        if (ret < 0)
        {
            rap_cd_ffmpeg_error(error, error_size, "ffmpeg encode input failed", ret);
            goto done;
        }

        while (ret >= 0)
        {
            ret = avcodec_receive_packet(ctx, packet);
            if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF)
            {
                break;
            }
            if (ret < 0)
            {
                rap_cd_ffmpeg_error(error, error_size, "ffmpeg packet receive failed", ret);
                goto done;
            }

            av_packet_rescale_ts(packet, ctx->time_base, stream->time_base);
            packet->stream_index = stream->index;
            ret = av_interleaved_write_frame(fmt, packet);
            av_packet_unref(packet);
            if (ret < 0)
            {
                rap_cd_ffmpeg_error(error, error_size, "ffmpeg packet write failed", ret);
                goto done;
            }
        }
    }

    ret = avcodec_send_frame(ctx, NULL);
    if (ret < 0)
    {
        rap_cd_ffmpeg_error(error, error_size, "ffmpeg flush failed", ret);
        goto done;
    }
    while (ret >= 0)
    {
        ret = avcodec_receive_packet(ctx, packet);
        if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF)
        {
            break;
        }
        if (ret < 0)
        {
            rap_cd_ffmpeg_error(error, error_size, "ffmpeg flush receive failed", ret);
            goto done;
        }
        av_packet_rescale_ts(packet, ctx->time_base, stream->time_base);
        packet->stream_index = stream->index;
        ret = av_interleaved_write_frame(fmt, packet);
        av_packet_unref(packet);
        if (ret < 0)
        {
            rap_cd_ffmpeg_error(error, error_size, "ffmpeg flush write failed", ret);
            goto done;
        }
    }

    ret = av_write_trailer(fmt);
    if (ret < 0)
    {
        rap_cd_ffmpeg_error(error, error_size, "ffmpeg trailer write failed", ret);
        goto done;
    }

    ok = 1;

done:
    if (!ok && out_path != NULL)
    {
        remove(out_path);
    }
    if (src != NULL)
    {
        free(src);
    }
    if (input != NULL)
    {
        fclose(input);
    }
    if (packet != NULL)
    {
        av_packet_free(&packet);
    }
    if (frame != NULL)
    {
        av_frame_free(&frame);
    }
    if (swr != NULL)
    {
        swr_free(&swr);
    }
    if (ctx != NULL)
    {
        avcodec_free_context(&ctx);
    }
    if (fmt != NULL)
    {
        if (!(fmt->oformat->flags & AVFMT_NOFILE) && fmt->pb != NULL)
        {
            avio_closep(&fmt->pb);
        }
        avformat_free_context(fmt);
    }
    return ok;
}

static int rap_cd_can_write_format(const char* format, char* error, size_t error_size)
{
    if (rap_cd_format_is_wav(format))
    {
        return 1;
    }

    if (rap_cd_muxer_name(format) == NULL || rap_cd_codec_id(format) == AV_CODEC_ID_NONE)
    {
        snprintf(error, error_size, "%s output is not supported", format == NULL ? "selected format" : format);
        return 0;
    }

    if (rap_cd_find_encoder(format) == NULL)
    {
        snprintf(error, error_size, "%s encoder was not found in ffmpeg", format == NULL ? "selected format" : format);
        return 0;
    }

    return 1;
}


static int rap_cd_verify_file_size(const char* path, unsigned expected)
{
    FILE* file = fopen(path, "rb");
    long size;

    if (file == NULL)
    {
        return 0;
    }

    if (fseek(file, 0, SEEK_END) != 0)
    {
        fclose(file);
        return 0;
    }

    size = ftell(file);
    fclose(file);
    return size >= 44 && (unsigned)(size - 44) >= expected;
}


#if defined(_WIN32)

typedef struct RapCdScsiPacket
{
    SCSI_PASS_THROUGH spt;
    ULONG filler;
    UCHAR sense[64];
    UCHAR data[RAP_CD_MAX_CHUNK * (RAP_CD_SECTOR_BYTES + RAP_CD_C2_BYTES)];
} RapCdScsiPacket;

static void rap_cd_last_error(char* error, size_t error_size, const char* message)
{
    DWORD code;

    if (error == NULL || error_size == 0)
    {
        return;
    }

    code = GetLastError();
    snprintf(error, error_size, "%s (%lu)", message, (unsigned long)code);
}


static int rap_cd_lba_from_msf(const UCHAR address[4])
{
    int minute = (int)address[1];
    int second = (int)address[2];
    int frame = (int)address[3];
    return ((minute * 60 + second) * 75 + frame) - 150;
}

static int rap_cd_find_first_drive(char* out, size_t out_size)
{
    DWORD mask;
    char root[4];
    int i;

    if (out == NULL || out_size == 0)
    {
        return 0;
    }

    mask = GetLogicalDrives();
    for (i = 0; i < 26; ++i)
    {
        if ((mask & (1u << i)) == 0)
        {
            continue;
        }

        root[0] = (char)('A' + i);
        root[1] = ':';
        root[2] = '\\';
        root[3] = '\0';
        if (GetDriveTypeA(root) == DRIVE_CDROM)
        {
            snprintf(out, out_size, "%.2s", root);
            return 1;
        }
    }

    return 0;
}

static int rap_cd_normalize_drive(const char* input, char* out, size_t out_size)
{
    char letter[8];
    const char* value;

    if (out == NULL || out_size == 0)
    {
        return 0;
    }

    out[0] = '\0';
    value = input;
    if (rap_cd_is_empty(value) || strcmp(value, "auto") == 0)
    {
        if (!rap_cd_find_first_drive(letter, sizeof(letter)))
        {
            return 0;
        }
        value = letter;
    }

    if ((strlen(value) >= 4 && value[0] == '\\' && value[1] == '\\' && value[2] == '.' && value[3] == '\\') ||
        (strlen(value) >= 4 && value[0] == '/' && value[1] == '/' && value[2] == '.' && value[3] == '/'))
    {
        snprintf(out, out_size, "%s", value);
        return 1;
    }

    if (((value[0] >= 'A' && value[0] <= 'Z') || (value[0] >= 'a' && value[0] <= 'z')) && value[1] == ':')
    {
        snprintf(out, out_size, "\\\\.\\%c:", value[0]);
        return 1;
    }

    if (((value[0] >= 'A' && value[0] <= 'Z') || (value[0] >= 'a' && value[0] <= 'z')) && value[1] == '\0')
    {
        snprintf(out, out_size, "\\\\.\\%c:", value[0]);
        return 1;
    }

    snprintf(out, out_size, "%s", value);
    return 1;
}

static HANDLE rap_cd_open_drive(const char* input, char* drive, size_t drive_size, char* error, size_t error_size)
{
    char path[64];
    HANDLE handle;

    if (!rap_cd_normalize_drive(input, path, sizeof(path)))
    {
        rap_cd_copy(error, error_size, "no cd drive found");
        return INVALID_HANDLE_VALUE;
    }

    if (drive != NULL && drive_size > 0)
    {
        rap_cd_copy(drive, drive_size, path);
    }

    handle = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (handle == INVALID_HANDLE_VALUE)
    {
        handle = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    }
    if (handle == INVALID_HANDLE_VALUE)
    {
        handle = CreateFileA(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    }

    if (handle == INVALID_HANDLE_VALUE)
    {
        rap_cd_last_error(error, error_size, "could not open cd drive");
    }

    return handle;
}

static int rap_cd_read_toc_handle(HANDLE handle, RapCdDiscInfo* disc, const char* drive, char* error, size_t error_size)
{
    CDROM_TOC toc;
    DWORD returned = 0;
    int first;
    int last;
    int i;
    int out_index = 0;
    unsigned checksum = 0;

    if (handle == INVALID_HANDLE_VALUE || disc == NULL)
    {
        rap_cd_copy(error, error_size, "invalid cd drive handle");
        return 0;
    }

    memset(&toc, 0, sizeof(toc));
    if (!DeviceIoControl(handle, IOCTL_CDROM_READ_TOC, NULL, 0, &toc, sizeof(toc), &returned, NULL))
    {
        rap_cd_last_error(error, error_size, "could not read cd toc");
        return 0;
    }

    memset(disc, 0, sizeof(*disc));
    rap_cd_copy(disc->drive, sizeof(disc->drive), drive);
    rap_cd_copy(disc->album_title, sizeof(disc->album_title), "audio cd");
    rap_cd_copy(disc->album_artist, sizeof(disc->album_artist), "unknown artist");

    first = (int)toc.FirstTrack;
    last = (int)toc.LastTrack;
    if (first <= 0 || last < first)
    {
        rap_cd_copy(error, error_size, "disc has no audio tracks");
        return 0;
    }

    for (i = 0; i <= last - first && out_index < 99; ++i)
    {
        TRACK_DATA* current = &toc.TrackData[i];
        TRACK_DATA* next = &toc.TrackData[i + 1];
        int start_lba;
        int end_lba;
        RapCdTrackInfo* track;

        if ((current->Control & 0x04) != 0)
        {
            continue;
        }

        start_lba = rap_cd_lba_from_msf(current->Address);
        end_lba = rap_cd_lba_from_msf(next->Address);
        if (start_lba < 0)
        {
            start_lba = 0;
        }
        if (end_lba <= start_lba)
        {
            continue;
        }

        track = &disc->tracks[out_index];
        track->number = out_index + 1;
        track->start_lba = start_lba;
        track->end_lba = end_lba;
        track->frames = end_lba - start_lba;
        snprintf(track->title, sizeof(track->title), "track %02d", track->number);
        track->artist[0] = '\0';
        checksum = checksum * 131u + (unsigned)track->start_lba + (unsigned)track->frames + (unsigned)track->number;
        out_index += 1;
    }

    disc->track_count = out_index;
    snprintf(disc->disc_id, sizeof(disc->disc_id), "%08x", checksum ^ (unsigned)(disc->track_count * 0x45d9f3bu));

    if (disc->track_count <= 0)
    {
        rap_cd_copy(error, error_size, "disc has no readable audio tracks");
        return 0;
    }

    return 1;
}

static int rap_cd_read_sectors_scsi(HANDLE handle, int lba, int count, int c2, unsigned char* buffer, DWORD* bytes, char* error, size_t error_size)
{
    RapCdScsiPacket packet;
    DWORD returned = 0;
    DWORD transfer = (DWORD)(count * (RAP_CD_SECTOR_BYTES + (c2 ? RAP_CD_C2_BYTES : 0)));

    memset(&packet, 0, sizeof(packet));
    packet.spt.Length = sizeof(SCSI_PASS_THROUGH);
    packet.spt.CdbLength = 12;
    packet.spt.SenseInfoLength = sizeof(packet.sense);
    packet.spt.DataIn = SCSI_IOCTL_DATA_IN;
    packet.spt.DataTransferLength = transfer;
    packet.spt.TimeOutValue = 45;
    packet.spt.DataBufferOffset = offsetof(RapCdScsiPacket, data);
    packet.spt.SenseInfoOffset = offsetof(RapCdScsiPacket, sense);
    packet.spt.Cdb[0] = 0xBE;
    packet.spt.Cdb[1] = 0x04;
    packet.spt.Cdb[2] = (unsigned char)((lba >> 24) & 0xff);
    packet.spt.Cdb[3] = (unsigned char)((lba >> 16) & 0xff);
    packet.spt.Cdb[4] = (unsigned char)((lba >> 8) & 0xff);
    packet.spt.Cdb[5] = (unsigned char)(lba & 0xff);
    packet.spt.Cdb[6] = (unsigned char)((count >> 16) & 0xff);
    packet.spt.Cdb[7] = (unsigned char)((count >> 8) & 0xff);
    packet.spt.Cdb[8] = (unsigned char)(count & 0xff);
    packet.spt.Cdb[9] = (unsigned char)(c2 ? 0x14 : 0x10);

    if (!DeviceIoControl(handle, IOCTL_SCSI_PASS_THROUGH, &packet, sizeof(packet), &packet, sizeof(packet), &returned, NULL))
    {
        rap_cd_last_error(error, error_size, c2 ? "c2 scsi read failed" : "scsi sector read failed");
        return 0;
    }

    if (packet.spt.ScsiStatus != 0)
    {
        snprintf(error, error_size, c2 ? "c2 scsi read rejected (%u)" : "scsi sector read rejected (%u)", (unsigned)packet.spt.ScsiStatus);
        return 0;
    }

    memcpy(buffer, packet.data, transfer);
    if (bytes != NULL)
    {
        *bytes = transfer;
    }

    return 1;
}

static int rap_cd_read_sectors_raw_ioctl_at(HANDLE handle, LONGLONG offset, int count, unsigned char* buffer, DWORD* bytes, char* error, size_t error_size)
{
    RAW_READ_INFO info;
    DWORD returned = 0;
    DWORD transfer = (DWORD)(count * RAP_CD_SECTOR_BYTES);

    memset(&info, 0, sizeof(info));
    info.DiskOffset.QuadPart = offset;
    info.SectorCount = (ULONG)count;
    info.TrackMode = CDDA;

    if (!DeviceIoControl(handle, IOCTL_CDROM_RAW_READ, &info, sizeof(info), buffer, transfer, &returned, NULL))
    {
        rap_cd_last_error(error, error_size, "raw sector read failed");
        return 0;
    }

    if (returned < transfer)
    {
        snprintf(error, error_size, "raw sector read was short (%lu/%lu)", (unsigned long)returned, (unsigned long)transfer);
        return 0;
    }

    if (bytes != NULL)
    {
        *bytes = returned;
    }

    return 1;
}

static int rap_cd_read_sectors_raw_ioctl(HANDLE handle, int lba, int count, unsigned char* buffer, DWORD* bytes, char* error, size_t error_size)
{
    char saved[256];

    saved[0] = '\0';
    if (error != NULL && error_size > 0)
    {
        rap_cd_copy(saved, sizeof(saved), error);
    }

    if (rap_cd_read_sectors_raw_ioctl_at(handle, (LONGLONG)lba * 2048LL, count, buffer, bytes, error, error_size))
    {
        return 1;
    }

    if (rap_cd_read_sectors_raw_ioctl_at(handle, (LONGLONG)lba * (LONGLONG)RAP_CD_SECTOR_BYTES, count, buffer, bytes, error, error_size))
    {
        return 1;
    }

    if (saved[0] != '\0')
    {
        char combined[512];
        snprintf(combined, sizeof(combined), "%s; %s", saved, error != NULL ? error : "raw fallback failed");
        rap_cd_copy(error, error_size, combined);
    }

    return 0;
}

static int rap_cd_read_sectors_raw(HANDLE handle, int lba, int count, int c2, unsigned char* buffer, DWORD* bytes, char* error, size_t error_size)
{
    char scsi_error[256];
    char raw_error[256];

    scsi_error[0] = '\0';
    raw_error[0] = '\0';

    if (count <= 0 || count > RAP_CD_MAX_CHUNK || buffer == NULL)
    {
        rap_cd_copy(error, error_size, "invalid sector read request");
        return 0;
    }

    if (c2)
    {
        if (rap_cd_read_sectors_scsi(handle, lba, count, 1, buffer, bytes, scsi_error, sizeof(scsi_error)))
        {
            return 1;
        }

        rap_cd_copy(error, error_size, scsi_error[0] != '\0' ? scsi_error : "c2 read failed");
        return 0;
    }

    if (rap_cd_read_sectors_scsi(handle, lba, count, 0, buffer, bytes, scsi_error, sizeof(scsi_error)))
    {
        return 1;
    }

    if (rap_cd_read_sectors_raw_ioctl(handle, lba, count, buffer, bytes, raw_error, sizeof(raw_error)))
    {
        return 1;
    }

    if (scsi_error[0] != '\0' && raw_error[0] != '\0')
    {
        snprintf(error, error_size, "%s; %s", scsi_error, raw_error);
    }
    else if (scsi_error[0] != '\0')
    {
        rap_cd_copy(error, error_size, scsi_error);
    }
    else if (raw_error[0] != '\0')
    {
        rap_cd_copy(error, error_size, raw_error);
    }
    else
    {
        rap_cd_copy(error, error_size, "sector read failed");
    }

    return 0;
}

static int rap_cd_probe_c2(HANDLE handle, int lba)
{
    unsigned char buffer[RAP_CD_SECTOR_BYTES + RAP_CD_C2_BYTES];
    DWORD bytes = 0;
    char error[128];
    memset(buffer, 0, sizeof(buffer));
    return rap_cd_read_sectors_raw(handle, lba, 1, 1, buffer, &bytes, error, sizeof(error));
}

static int rap_cd_read_chunk_secure(HANDLE handle, int lba, int count, int want_c2, unsigned char* audio, char* error, size_t error_size)
{
    int tries;
    unsigned char raw[RAP_CD_MAX_CHUNK * (RAP_CD_SECTOR_BYTES + RAP_CD_C2_BYTES)];
    DWORD bytes = 0;

    for (tries = 0; tries < 6; ++tries)
    {
        int c2 = want_c2 && tries < 4;
        memset(raw, 0, sizeof(raw));
        if (rap_cd_read_sectors_raw(handle, lba, count, c2, raw, &bytes, error, error_size))
        {
            if (c2)
            {
                int sector;
                int bad = 0;
                for (sector = 0; sector < count; ++sector)
                {
                    const unsigned char* c2bytes = raw + sector * (RAP_CD_SECTOR_BYTES + RAP_CD_C2_BYTES) + RAP_CD_SECTOR_BYTES;
                    int j;
                    for (j = 0; j < RAP_CD_C2_BYTES; ++j)
                    {
                        if (c2bytes[j] != 0)
                        {
                            bad = 1;
                            break;
                        }
                    }
                    if (bad)
                    {
                        break;
                    }
                }
                if (bad)
                {
                    continue;
                }
                for (sector = 0; sector < count; ++sector)
                {
                    memcpy(audio + sector * RAP_CD_SECTOR_BYTES, raw + sector * (RAP_CD_SECTOR_BYTES + RAP_CD_C2_BYTES), RAP_CD_SECTOR_BYTES);
                }
                return 1;
            }
            memcpy(audio, raw, (size_t)count * RAP_CD_SECTOR_BYTES);
            return 1;
        }
    }

    return 0;
}





static int rap_cd_rip_windows(const RapCdRipRequest* request, RapCdProgressCallback callback, void* user, char* error, size_t error_size)
{
    HANDLE handle;
    RapCdDiscInfo disc;
    char drive[64];
    int c2_supported = 0;
    int track_index;
    int total_frames = 0;
    int done_frames = 0;
    const char* output_format = rap_cd_format(request);
    unsigned char audio[RAP_CD_MAX_CHUNK * RAP_CD_SECTOR_BYTES];

    handle = rap_cd_open_drive(request->drive, drive, sizeof(drive), error, error_size);
    if (handle == INVALID_HANDLE_VALUE)
    {
        return 0;
    }

    if (!rap_cd_read_toc_handle(handle, &disc, drive, error, error_size))
    {
        CloseHandle(handle);
        return 0;
    }

    if (!rap_cd_mkdirs(request->destination))
    {
        CloseHandle(handle);
        rap_cd_copy(error, error_size, "could not create destination folder");
        return 0;
    }

    if (!rap_cd_can_write_format(output_format, error, error_size))
    {
        CloseHandle(handle);
        return 0;
    }

    for (track_index = 0; track_index < disc.track_count; ++track_index)
    {
        total_frames += disc.tracks[track_index].frames;
    }

    c2_supported = strcmp(rap_cd_correction(request), "c2") == 0 && disc.track_count > 0 && rap_cd_probe_c2(handle, disc.tracks[0].start_lba);

    if (!rap_cd_progress(callback, user, 0, 0, disc.track_count, c2_supported ? "ripping with c2 correction" : "ripping with secure retries"))
    {
        CloseHandle(handle);
        rap_cd_copy(error, error_size, "cancelled");
        return 0;
    }

    for (track_index = 0; track_index < disc.track_count; ++track_index)
    {
        const RapCdTrackInfo* track = &disc.tracks[track_index];
        char path[2048];
        char work_path[2048];
        char parent[2048];
        FILE* file;
        int frame;
        unsigned written = 0;

        rap_cd_track_path(request, &disc, track_index, path, sizeof(path));
        if (rap_cd_format_is_wav(output_format))
        {
            rap_cd_copy(work_path, sizeof(work_path), path);
        }
        else
        {
            snprintf(work_path, sizeof(work_path), "%s.tmp.wav", path);
        }
        rap_cd_parent_dir(path, parent, sizeof(parent));
        rap_cd_mkdirs(parent);
        file = fopen(work_path, "wb");

        if (file == NULL)
        {
            CloseHandle(handle);
            rap_cd_copy(error, error_size, "could not create output file");
            return 0;
        }

        rap_cd_write_wav_header(file, 0);

        for (frame = track->start_lba; frame < track->end_lba; )
        {
            int remaining = track->end_lba - frame;
            int count = remaining > RAP_CD_MAX_CHUNK ? RAP_CD_MAX_CHUNK : remaining;
            int percent;
            char message[128];

            if (!rap_cd_read_chunk_secure(handle, frame, count, c2_supported, audio, error, error_size))
            {
                fclose(file);
                CloseHandle(handle);
                return 0;
            }

            if (fwrite(audio, RAP_CD_SECTOR_BYTES, (size_t)count, file) != (size_t)count)
            {
                fclose(file);
                CloseHandle(handle);
                rap_cd_copy(error, error_size, "could not write output file");
                return 0;
            }

            frame += count;
            written += (unsigned)(count * RAP_CD_SECTOR_BYTES);
            done_frames += count;
            percent = total_frames > 0 ? (done_frames * 100) / total_frames : 0;
            snprintf(message, sizeof(message), "ripping track %d of %d", track_index + 1, disc.track_count);
            if (!rap_cd_progress(callback, user, percent, track_index + 1, disc.track_count, message))
            {
                fclose(file);
                CloseHandle(handle);
                rap_cd_copy(error, error_size, "cancelled");
                return 0;
            }
        }

        {
            unsigned info_bytes = rap_cd_write_wav_info(file, request, &disc, track);
            rap_cd_patch_wav_sizes(file, written, info_bytes);
        }
        fclose(file);

        if (request->verify && !rap_cd_verify_file_size(work_path, written))
        {
            CloseHandle(handle);
            rap_cd_copy(error, error_size, "verification failed");
            return 0;
        }

        if (!rap_cd_format_is_wav(output_format))
        {
            char message[128];
            snprintf(message, sizeof(message), "encoding track %d of %d", track_index + 1, disc.track_count);
            if (!rap_cd_progress(callback, user, ((total_frames > 0 && (done_frames * 100) / total_frames < 99) ? (done_frames * 100) / total_frames : 99), track_index + 1, disc.track_count, message))
            {
                CloseHandle(handle);
                remove(work_path);
                rap_cd_copy(error, error_size, "cancelled");
                return 0;
            }
            if (!rap_cd_encode_ffmpeg(work_path, path, output_format, written, request, &disc, track, error, error_size))
            {
                CloseHandle(handle);
                remove(work_path);
                return 0;
            }
            remove(work_path);
        }
    }

    if (request->eject)
    {
        DWORD returned = 0;
        DeviceIoControl(handle, IOCTL_STORAGE_EJECT_MEDIA, NULL, 0, NULL, 0, &returned, NULL);
    }

    CloseHandle(handle);
    rap_cd_progress(callback, user, 100, disc.track_count, disc.track_count, "rip complete");
    return 1;
}


#endif

#if defined(__linux__)

static int rap_cd_linux_find_first_drive(char* out, size_t out_size)
{
    const char* candidates[] = { "/dev/cdrom", "/dev/sr0", "/dev/sr1", "/dev/dvd", "/dev/cdrw", NULL };
    int i;

    if (out == NULL || out_size == 0)
    {
        return 0;
    }

    for (i = 0; candidates[i] != NULL; ++i)
    {
        int fd = open(candidates[i], O_RDONLY | O_NONBLOCK);
        if (fd >= 0)
        {
            close(fd);
            rap_cd_copy(out, out_size, candidates[i]);
            return 1;
        }
    }

    return 0;
}

static int rap_cd_linux_open_drive(const char* input, char* drive, size_t drive_size, char* error, size_t error_size)
{
    char path[256];
    const char* value = input;
    int fd;

    if (rap_cd_is_empty(value) || strcmp(value, "auto") == 0)
    {
        if (!rap_cd_linux_find_first_drive(path, sizeof(path)))
        {
            rap_cd_copy(error, error_size, "no linux cd drive found");
            return -1;
        }
        value = path;
    }

    fd = open(value, O_RDONLY | O_NONBLOCK);
    if (fd < 0)
    {
        snprintf(error, error_size, "could not open linux cd drive: %s", strerror(errno));
        return -1;
    }

    if (drive != NULL && drive_size > 0)
    {
        rap_cd_copy(drive, drive_size, value);
    }

    return fd;
}

static int rap_cd_linux_read_toc(int fd, RapCdDiscInfo* disc, const char* drive, char* error, size_t error_size)
{
    struct cdrom_tochdr hdr;
    int first;
    int last;
    int i;
    int out_index = 0;
    unsigned checksum = 0;

    if (fd < 0 || disc == NULL)
    {
        rap_cd_copy(error, error_size, "invalid linux cd drive");
        return 0;
    }

    memset(&hdr, 0, sizeof(hdr));
    if (ioctl(fd, CDROMREADTOCHDR, &hdr) != 0)
    {
        snprintf(error, error_size, "could not read linux cd toc: %s", strerror(errno));
        return 0;
    }

    memset(disc, 0, sizeof(*disc));
    rap_cd_copy(disc->drive, sizeof(disc->drive), drive);
    rap_cd_copy(disc->album_title, sizeof(disc->album_title), "audio cd");
    rap_cd_copy(disc->album_artist, sizeof(disc->album_artist), "unknown artist");
    first = hdr.cdth_trk0;
    last = hdr.cdth_trk1;

    for (i = first; i <= last && out_index < 99; ++i)
    {
        struct cdrom_tocentry current;
        struct cdrom_tocentry next;
        int start_lba;
        int end_lba;
        RapCdTrackInfo* track;

        memset(&current, 0, sizeof(current));
        current.cdte_track = (unsigned char)i;
        current.cdte_format = CDROM_LBA;
        if (ioctl(fd, CDROMREADTOCENTRY, &current) != 0)
        {
            continue;
        }

        memset(&next, 0, sizeof(next));
        next.cdte_track = (i == last) ? CDROM_LEADOUT : (unsigned char)(i + 1);
        next.cdte_format = CDROM_LBA;
        if (ioctl(fd, CDROMREADTOCENTRY, &next) != 0)
        {
            continue;
        }

        if ((current.cdte_ctrl & CDROM_DATA_TRACK) != 0)
        {
            continue;
        }

        start_lba = current.cdte_addr.lba;
        end_lba = next.cdte_addr.lba;
        if (start_lba < 0)
        {
            start_lba = 0;
        }
        if (end_lba <= start_lba)
        {
            continue;
        }

        track = &disc->tracks[out_index];
        track->number = out_index + 1;
        track->start_lba = start_lba;
        track->end_lba = end_lba;
        track->frames = end_lba - start_lba;
        snprintf(track->title, sizeof(track->title), "track %02d", track->number);
        track->artist[0] = '\0';
        checksum = checksum * 131u + (unsigned)track->start_lba + (unsigned)track->frames + (unsigned)track->number;
        out_index += 1;
    }

    disc->track_count = out_index;
    snprintf(disc->disc_id, sizeof(disc->disc_id), "%08x", checksum ^ (unsigned)(disc->track_count * 0x45d9f3bu));

    if (disc->track_count <= 0)
    {
        rap_cd_copy(error, error_size, "disc has no readable audio tracks");
        return 0;
    }

    return 1;
}

static int rap_cd_linux_read_chunk(int fd, int lba, int count, unsigned char* audio, char* error, size_t error_size)
{
    int tries;

    if (fd < 0 || count <= 0 || count > RAP_CD_MAX_CHUNK || audio == NULL)
    {
        rap_cd_copy(error, error_size, "invalid linux sector read request");
        return 0;
    }

    for (tries = 0; tries < 6; ++tries)
    {
        struct cdrom_read_audio read_audio;
        memset(&read_audio, 0, sizeof(read_audio));
        read_audio.addr_format = CDROM_LBA;
        read_audio.addr.lba = lba;
        read_audio.nframes = (unsigned char)count;
        read_audio.buf = audio;
        if (ioctl(fd, CDROMREADAUDIO, &read_audio) == 0)
        {
            return 1;
        }
    }

    snprintf(error, error_size, "linux cd sector read failed: %s", strerror(errno));
    return 0;
}

static int rap_cd_rip_linux(const RapCdRipRequest* request, RapCdProgressCallback callback, void* user, char* error, size_t error_size)
{
    int fd;
    RapCdDiscInfo disc;
    char drive[256];
    int track_index;
    int total_frames = 0;
    int done_frames = 0;
    const char* output_format = rap_cd_format(request);
    unsigned char audio[RAP_CD_MAX_CHUNK * RAP_CD_SECTOR_BYTES];

    fd = rap_cd_linux_open_drive(request->drive, drive, sizeof(drive), error, error_size);
    if (fd < 0)
    {
        return 0;
    }

    if (!rap_cd_linux_read_toc(fd, &disc, drive, error, error_size))
    {
        close(fd);
        return 0;
    }

    if (!rap_cd_mkdirs(request->destination))
    {
        close(fd);
        rap_cd_copy(error, error_size, "could not create destination folder");
        return 0;
    }

    if (!rap_cd_can_write_format(output_format, error, error_size))
    {
        close(fd);
        return 0;
    }

    for (track_index = 0; track_index < disc.track_count; ++track_index)
    {
        total_frames += disc.tracks[track_index].frames;
    }

    if (!rap_cd_progress(callback, user, 0, 0, disc.track_count, strcmp(rap_cd_correction(request), "c2") == 0 ? "linux c2 unavailable, using secure retries" : "ripping with linux secure retries"))
    {
        close(fd);
        rap_cd_copy(error, error_size, "cancelled");
        return 0;
    }

    for (track_index = 0; track_index < disc.track_count; ++track_index)
    {
        const RapCdTrackInfo* track = &disc.tracks[track_index];
        char path[2048];
        char work_path[2048];
        char parent[2048];
        FILE* file;
        int frame;
        unsigned written = 0;

        rap_cd_track_path(request, &disc, track_index, path, sizeof(path));
        if (rap_cd_format_is_wav(output_format))
        {
            rap_cd_copy(work_path, sizeof(work_path), path);
        }
        else
        {
            snprintf(work_path, sizeof(work_path), "%s.tmp.wav", path);
        }
        rap_cd_parent_dir(path, parent, sizeof(parent));
        rap_cd_mkdirs(parent);
        file = fopen(work_path, "wb");
        if (file == NULL)
        {
            close(fd);
            rap_cd_copy(error, error_size, "could not create output file");
            return 0;
        }

        rap_cd_write_wav_header(file, 0);
        for (frame = track->start_lba; frame < track->end_lba; )
        {
            int remaining = track->end_lba - frame;
            int count = remaining > RAP_CD_MAX_CHUNK ? RAP_CD_MAX_CHUNK : remaining;
            int percent;
            char message[128];

            if (!rap_cd_linux_read_chunk(fd, frame, count, audio, error, error_size))
            {
                fclose(file);
                close(fd);
                return 0;
            }
            if (fwrite(audio, RAP_CD_SECTOR_BYTES, (size_t)count, file) != (size_t)count)
            {
                fclose(file);
                close(fd);
                rap_cd_copy(error, error_size, "could not write output file");
                return 0;
            }
            frame += count;
            written += (unsigned)(count * RAP_CD_SECTOR_BYTES);
            done_frames += count;
            percent = total_frames > 0 ? (done_frames * 100) / total_frames : 0;
            snprintf(message, sizeof(message), "ripping track %d of %d", track_index + 1, disc.track_count);
            if (!rap_cd_progress(callback, user, percent, track_index + 1, disc.track_count, message))
            {
                fclose(file);
                close(fd);
                rap_cd_copy(error, error_size, "cancelled");
                return 0;
            }
        }

        {
            unsigned info_bytes = rap_cd_write_wav_info(file, request, &disc, track);
            rap_cd_patch_wav_sizes(file, written, info_bytes);
        }
        fclose(file);

        if (request->verify && !rap_cd_verify_file_size(work_path, written))
        {
            close(fd);
            rap_cd_copy(error, error_size, "verification failed");
            return 0;
        }

        if (!rap_cd_format_is_wav(output_format))
        {
            char message[128];
            snprintf(message, sizeof(message), "encoding track %d of %d", track_index + 1, disc.track_count);
            if (!rap_cd_progress(callback, user, ((total_frames > 0 && (done_frames * 100) / total_frames < 99) ? (done_frames * 100) / total_frames : 99), track_index + 1, disc.track_count, message))
            {
                close(fd);
                remove(work_path);
                rap_cd_copy(error, error_size, "cancelled");
                return 0;
            }
            if (!rap_cd_encode_ffmpeg(work_path, path, output_format, written, request, &disc, track, error, error_size))
            {
                close(fd);
                remove(work_path);
                return 0;
            }
            remove(work_path);
        }
    }

    if (request->eject)
    {
        ioctl(fd, CDROMEJECT, 0);
    }

    close(fd);
    rap_cd_progress(callback, user, 100, disc.track_count, disc.track_count, "rip complete");
    return 1;
}

#endif


struct RapCdAudioStream
{
#if defined(_WIN32)
    HANDLE handle;
#elif defined(__linux__)
    int fd;
#endif
    RapCdDiscInfo disc;
    int track_index;
    int start_lba;
    int end_lba;
    int current_frame;
    int cached_lba;
    int cached_sector_count;
    int c2;
    unsigned char sector[RAP_CD_SECTOR_BYTES];
    unsigned char sectors[RAP_CD_MAX_CHUNK * RAP_CD_SECTOR_BYTES];
};

static int rap_cd_find_stream_track(const RapCdDiscInfo* disc, int track_number)
{
    int i;

    if (disc == NULL || disc->track_count <= 0)
    {
        return -1;
    }

    for (i = 0; i < disc->track_count; ++i)
    {
        if (disc->tracks[i].number == track_number)
        {
            return i;
        }
    }

    if (track_number <= 0)
    {
        return 0;
    }

    if (track_number > 0 && track_number <= disc->track_count)
    {
        return track_number - 1;
    }

    return -1;
}

static void rap_cd_stream_set_track(RapCdAudioStream* stream, int track_index)
{
    const RapCdTrackInfo* track = &stream->disc.tracks[track_index];
    stream->track_index = track_index;
    stream->start_lba = track->start_lba;
    stream->end_lba = track->end_lba;
    stream->current_frame = 0;
    stream->cached_lba = -1;
    stream->cached_sector_count = 0;
}

RAP_CD_API RapCdAudioStream* rap_cd_open_audio_stream(const RapCdRipRequest* request, int track_number, RapCdDiscInfo* disc, char* error, size_t error_size)
{
#if defined(_WIN32)
    HANDLE handle;
    RapCdDiscInfo local_disc;
    char drive[64];
    int track_index;
    RapCdAudioStream* stream;
    RapCdRipRequest local;

    memset(&local, 0, sizeof(local));
    if (request != NULL)
    {
        local = *request;
    }
    local.backend = RAP_CD_BACKEND_RCD;

    handle = rap_cd_open_drive(local.drive, drive, sizeof(drive), error, error_size);
    if (handle == INVALID_HANDLE_VALUE)
    {
        return NULL;
    }

    if (!rap_cd_read_toc_handle(handle, &local_disc, drive, error, error_size))
    {
        CloseHandle(handle);
        return NULL;
    }

    track_index = rap_cd_find_stream_track(&local_disc, track_number);
    if (track_index < 0)
    {
        CloseHandle(handle);
        rap_cd_copy(error, error_size, "cd track was not found");
        return NULL;
    }

    stream = (RapCdAudioStream*)calloc(1, sizeof(RapCdAudioStream));
    if (stream == NULL)
    {
        CloseHandle(handle);
        rap_cd_copy(error, error_size, "could not allocate cd stream");
        return NULL;
    }

    stream->handle = handle;
    stream->disc = local_disc;
    stream->c2 = strcmp(rap_cd_correction(&local), "c2") == 0 && rap_cd_probe_c2(handle, local_disc.tracks[track_index].start_lba);
    rap_cd_stream_set_track(stream, track_index);
    if (disc != NULL)
    {
        *disc = local_disc;
    }
    return stream;
#elif defined(__linux__)
    int fd;
    RapCdDiscInfo local_disc;
    char drive[256];
    int track_index;
    RapCdAudioStream* stream;
    RapCdRipRequest local;

    memset(&local, 0, sizeof(local));
    if (request != NULL)
    {
        local = *request;
    }
    local.backend = RAP_CD_BACKEND_RCD;

    fd = rap_cd_linux_open_drive(local.drive, drive, sizeof(drive), error, error_size);
    if (fd < 0)
    {
        return NULL;
    }

    if (!rap_cd_linux_read_toc(fd, &local_disc, drive, error, error_size))
    {
        close(fd);
        return NULL;
    }

    track_index = rap_cd_find_stream_track(&local_disc, track_number);
    if (track_index < 0)
    {
        close(fd);
        rap_cd_copy(error, error_size, "cd track was not found");
        return NULL;
    }

    stream = (RapCdAudioStream*)calloc(1, sizeof(RapCdAudioStream));
    if (stream == NULL)
    {
        close(fd);
        rap_cd_copy(error, error_size, "could not allocate cd stream");
        return NULL;
    }

    stream->fd = fd;
    stream->disc = local_disc;
    rap_cd_stream_set_track(stream, track_index);
    if (disc != NULL)
    {
        *disc = local_disc;
    }
    return stream;
#else
    (void)request;
    (void)track_number;
    (void)disc;
    rap_cd_copy(error, error_size, "direct cd playback is not implemented on this platform");
    return NULL;
#endif
}

RAP_CD_API int rap_cd_audio_stream_seek(RapCdAudioStream* stream, int frame)
{
    int duration;

    if (stream == NULL)
    {
        return 0;
    }

    duration = rap_cd_audio_stream_duration(stream);
    if (frame < 0)
    {
        frame = 0;
    }
    if (frame > duration)
    {
        frame = duration;
    }

    stream->current_frame = frame;
    stream->cached_lba = -1;
    stream->cached_sector_count = 0;
    return 1;
}

RAP_CD_API int rap_cd_audio_stream_position(const RapCdAudioStream* stream)
{
    if (stream == NULL)
    {
        return 0;
    }

    return stream->current_frame;
}

RAP_CD_API int rap_cd_audio_stream_duration(const RapCdAudioStream* stream)
{
    if (stream == NULL || stream->end_lba <= stream->start_lba)
    {
        return 0;
    }

    return (stream->end_lba - stream->start_lba) * 588;
}

static int rap_cd_audio_stream_read_sector(RapCdAudioStream* stream, int lba, char* error, size_t error_size)
{
    int count;

    if (stream == NULL)
    {
        rap_cd_copy(error, error_size, "cd stream is closed");
        return 0;
    }

    if (stream->cached_lba >= 0 && lba >= stream->cached_lba && lba < stream->cached_lba + stream->cached_sector_count)
    {
        memcpy(stream->sector, stream->sectors + (size_t)(lba - stream->cached_lba) * RAP_CD_SECTOR_BYTES, RAP_CD_SECTOR_BYTES);
        return 1;
    }

    count = stream->end_lba - lba;
    if (count > RAP_CD_MAX_CHUNK)
    {
        count = RAP_CD_MAX_CHUNK;
    }
    if (count <= 0)
    {
        rap_cd_copy(error, error_size, "cd stream reached the end of the track");
        return 0;
    }

#if defined(_WIN32)
    if (!rap_cd_read_chunk_secure(stream->handle, lba, count, stream->c2, stream->sectors, error, error_size))
    {
        return 0;
    }
#elif defined(__linux__)
    if (!rap_cd_linux_read_chunk(stream->fd, lba, count, stream->sectors, error, error_size))
    {
        return 0;
    }
#else
    rap_cd_copy(error, error_size, "direct cd playback is not implemented on this platform");
    return 0;
#endif

    stream->cached_lba = lba;
    stream->cached_sector_count = count;
    memcpy(stream->sector, stream->sectors, RAP_CD_SECTOR_BYTES);
    return 1;
}

RAP_CD_API int rap_cd_audio_stream_read(RapCdAudioStream* stream, short* out, int frames, char* error, size_t error_size)
{
    int written = 0;
    int duration;

    if (stream == NULL || out == NULL || frames <= 0)
    {
        return 0;
    }

    duration = rap_cd_audio_stream_duration(stream);

    while (written < frames && stream->current_frame < duration)
    {
        int sector_index = stream->current_frame / 588;
        int sector_offset = stream->current_frame % 588;
        int lba = stream->start_lba + sector_index;
        int available = 588 - sector_offset;
        int remaining = duration - stream->current_frame;
        int count = frames - written;
        int i;

        if (available > remaining)
        {
            available = remaining;
        }
        if (count > available)
        {
            count = available;
        }

        if (!rap_cd_audio_stream_read_sector(stream, lba, error, error_size))
        {
            return written > 0 ? written : -1;
        }

        for (i = 0; i < count; ++i)
        {
            const unsigned char* p = stream->sector + (sector_offset + i) * 4;
            out[(written + i) * 2] = (short)(int16_t)((unsigned)p[0] | ((unsigned)p[1] << 8));
            out[(written + i) * 2 + 1] = (short)(int16_t)((unsigned)p[2] | ((unsigned)p[3] << 8));
        }

        stream->current_frame += count;
        written += count;
    }

    return written;
}

RAP_CD_API void rap_cd_close_audio_stream(RapCdAudioStream* stream)
{
    if (stream == NULL)
    {
        return;
    }

#if defined(_WIN32)
    if (stream->handle != INVALID_HANDLE_VALUE)
    {
        CloseHandle(stream->handle);
    }
#elif defined(__linux__)
    if (stream->fd >= 0)
    {
        close(stream->fd);
    }
#endif
    free(stream);
}

RAP_CD_API int rap_cd_probe_disc(const RapCdRipRequest* request, RapCdDiscInfo* disc)
{
#if defined(_WIN32)
    HANDLE handle;
    char drive[64];
    char error[256];

    if (request == NULL || disc == NULL)
    {
        return 0;
    }

    handle = rap_cd_open_drive(request->drive, drive, sizeof(drive), error, sizeof(error));
    if (handle == INVALID_HANDLE_VALUE)
    {
        return 0;
    }

    if (!rap_cd_read_toc_handle(handle, disc, drive, error, sizeof(error)))
    {
        CloseHandle(handle);
        return 0;
    }

    CloseHandle(handle);
    return 1;
#elif defined(__linux__)
    int fd;
    char drive[256];
    char error[256];

    if (request == NULL || disc == NULL)
    {
        return 0;
    }

    fd = rap_cd_linux_open_drive(request->drive, drive, sizeof(drive), error, sizeof(error));
    if (fd < 0)
    {
        return 0;
    }

    if (!rap_cd_linux_read_toc(fd, disc, drive, error, sizeof(error)))
    {
        close(fd);
        return 0;
    }

    close(fd);
    return 1;
#else
    (void)request;
    (void)disc;
    return 0;
#endif
}

RAP_CD_API int rap_cd_read_track_pcm(const RapCdRipRequest* request, int track_number, unsigned char* audio, size_t audio_size, size_t* bytes_read, RapCdDiscInfo* disc, char* error, size_t error_size)
{
    if (bytes_read != NULL)
    {
        *bytes_read = 0;
    }

    if (request == NULL || track_number <= 0 || audio == NULL)
    {
        rap_cd_copy(error, error_size, "invalid cd playback request");
        return 0;
    }

#if defined(_WIN32)
    HANDLE handle;
    RapCdDiscInfo local_disc;
    char drive[64];
    int i;
    int frame;
    const RapCdTrackInfo* track = NULL;
    size_t offset = 0;
    unsigned char chunk[RAP_CD_MAX_CHUNK * RAP_CD_SECTOR_BYTES];

    handle = rap_cd_open_drive(request->drive, drive, sizeof(drive), error, error_size);
    if (handle == INVALID_HANDLE_VALUE)
    {
        return 0;
    }

    if (!rap_cd_read_toc_handle(handle, &local_disc, drive, error, error_size))
    {
        CloseHandle(handle);
        return 0;
    }

    for (i = 0; i < local_disc.track_count; ++i)
    {
        if (local_disc.tracks[i].number == track_number)
        {
            track = &local_disc.tracks[i];
            break;
        }
    }

    if (track == NULL)
    {
        CloseHandle(handle);
        rap_cd_copy(error, error_size, "cd track not found");
        return 0;
    }

    if (audio_size < (size_t)track->frames * RAP_CD_SECTOR_BYTES)
    {
        CloseHandle(handle);
        rap_cd_copy(error, error_size, "cd playback buffer is too small");
        return 0;
    }

    for (frame = track->start_lba; frame < track->end_lba; )
    {
        int remaining = track->end_lba - frame;
        int count = remaining > RAP_CD_MAX_CHUNK ? RAP_CD_MAX_CHUNK : remaining;
        if (!rap_cd_read_chunk_secure(handle, frame, count, 0, chunk, error, error_size))
        {
            CloseHandle(handle);
            return 0;
        }
        memcpy(audio + offset, chunk, (size_t)count * RAP_CD_SECTOR_BYTES);
        offset += (size_t)count * RAP_CD_SECTOR_BYTES;
        frame += count;
    }

    if (disc != NULL)
    {
        *disc = local_disc;
    }
    if (bytes_read != NULL)
    {
        *bytes_read = offset;
    }

    CloseHandle(handle);
    return 1;
#elif defined(__linux__)
    int fd;
    RapCdDiscInfo local_disc;
    char drive[256];
    int i;
    int frame;
    const RapCdTrackInfo* track = NULL;
    size_t offset = 0;
    unsigned char chunk[RAP_CD_MAX_CHUNK * RAP_CD_SECTOR_BYTES];

    fd = rap_cd_linux_open_drive(request->drive, drive, sizeof(drive), error, error_size);
    if (fd < 0)
    {
        return 0;
    }

    if (!rap_cd_linux_read_toc(fd, &local_disc, drive, error, error_size))
    {
        close(fd);
        return 0;
    }

    for (i = 0; i < local_disc.track_count; ++i)
    {
        if (local_disc.tracks[i].number == track_number)
        {
            track = &local_disc.tracks[i];
            break;
        }
    }

    if (track == NULL)
    {
        close(fd);
        rap_cd_copy(error, error_size, "cd track not found");
        return 0;
    }

    if (audio_size < (size_t)track->frames * RAP_CD_SECTOR_BYTES)
    {
        close(fd);
        rap_cd_copy(error, error_size, "cd playback buffer is too small");
        return 0;
    }

    for (frame = track->start_lba; frame < track->end_lba; )
    {
        int remaining = track->end_lba - frame;
        int count = remaining > RAP_CD_MAX_CHUNK ? RAP_CD_MAX_CHUNK : remaining;
        if (!rap_cd_linux_read_chunk(fd, frame, count, chunk, error, error_size))
        {
            close(fd);
            return 0;
        }
        memcpy(audio + offset, chunk, (size_t)count * RAP_CD_SECTOR_BYTES);
        offset += (size_t)count * RAP_CD_SECTOR_BYTES;
        frame += count;
    }

    if (disc != NULL)
    {
        *disc = local_disc;
    }
    if (bytes_read != NULL)
    {
        *bytes_read = offset;
    }

    close(fd);
    return 1;
#else
    (void)request;
    (void)track_number;
    (void)audio;
    (void)audio_size;
    (void)disc;
    rap_cd_copy(error, error_size, "cd playback is not available on this platform");
    return 0;
#endif
}

RAP_CD_API int rap_cd_rip_disc(const RapCdRipRequest* request, RapCdProgressCallback progress, void* user, char* error, size_t error_size)
{
    RapCdRipRequest local;

    if (error != NULL && error_size > 0)
    {
        error[0] = '\0';
    }

    if (request == NULL)
    {
        rap_cd_copy(error, error_size, "rip request is empty");
        return 0;
    }

    local = *request;
    local.backend = RAP_CD_BACKEND_RCD;
    if (rap_cd_is_empty(local.destination))
    {
        rap_cd_copy(error, error_size, "destination is empty");
        return 0;
    }

#if defined(_WIN32)
    return rap_cd_rip_windows(&local, progress, user, error, error_size);
#elif defined(__linux__)
    return rap_cd_rip_linux(&local, progress, user, error, error_size);
#else
    rap_cd_copy(error, error_size, "in-house cd ripping is currently implemented for windows mmc and experimental linux cdrom drives");
    (void)progress;
    (void)user;
    return 0;
#endif
}

RAP_CD_API int rap_cd_parse_args(int argc, const char** argv, RapCdRipRequest* request, RapCdRipPlan* plan)
{
    int i;

    if (request == NULL)
    {
        return 0;
    }

    memset(request, 0, sizeof(*request));
    request->backend = RAP_CD_BACKEND_RCD;
    request->format = rap_cd_default_format();
    request->metadata_provider = rap_cd_default_metadata_provider();
    request->error_correction = rap_cd_default_error_correction();
    request->naming_pattern = rap_cd_default_naming_pattern();
    request->verify = 1;
    request->accurate = 1;

    for (i = 1; i < argc; ++i)
    {
        const char* key = argv[i];
        const char* next = (i + 1 < argc) ? argv[i + 1] : NULL;

        if (strcmp(key, "--dest") == 0 && next != NULL)
        {
            request->destination = next;
            ++i;
        }
        else if (strcmp(key, "--drive") == 0 && next != NULL)
        {
            request->drive = next;
            ++i;
        }
        else if (strcmp(key, "--format") == 0 && next != NULL)
        {
            request->format = next;
            ++i;
        }
        else if (strcmp(key, "--metadata") == 0 && next != NULL)
        {
            request->metadata_provider = next;
            ++i;
        }
        else if (strcmp(key, "--correction") == 0 && next != NULL)
        {
            request->error_correction = next;
            ++i;
        }
        else if (strcmp(key, "--pattern") == 0 && next != NULL)
        {
            request->naming_pattern = next;
            ++i;
        }
        else if (strcmp(key, "--album") == 0 && next != NULL)
        {
            request->album_title = next;
            ++i;
        }
        else if (strcmp(key, "--artist") == 0 && next != NULL)
        {
            request->album_artist = next;
            ++i;
        }
        else if (strcmp(key, "--genre") == 0 && next != NULL)
        {
            request->genre = next;
            ++i;
        }
        else if (strcmp(key, "--year") == 0 && next != NULL)
        {
            request->year = next;
            ++i;
        }
        else if (strcmp(key, "--verify") == 0)
        {
            request->verify = 1;
        }
        else if (strcmp(key, "--no-verify") == 0)
        {
            request->verify = 0;
        }
        else if (strcmp(key, "--eject") == 0)
        {
            request->eject = 1;
        }
        else if (strcmp(key, "--help") == 0 || strcmp(key, "-h") == 0)
        {
            if (plan != NULL)
            {
                rap_cd_clear_plan(plan);
                rap_cd_copy(plan->message, sizeof(plan->message), "--dest path [--drive D:] [--format wav|flac|mp3|ogg|m4a|aac] [--metadata cd-text/manual|manual|none] [--correction c2|secure|burst] [--album name] [--artist name] [--genre name] [--year yyyy] [--pattern pattern] [--verify|--no-verify] [--eject]");
            }
            return 2;
        }
    }

    if (plan != NULL)
    {
        return rap_cd_build_rip_plan(request, plan, NULL, NULL);
    }

    return 1;
}

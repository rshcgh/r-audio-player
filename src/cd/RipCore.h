#ifndef RAP_CD_RIP_CORE_H
#define RAP_CD_RIP_CORE_H

#include <stddef.h>

#if defined(_WIN32)
#if defined(RAP_CD_RIPPER_BUILD)
#define RAP_CD_API __declspec(dllexport)
#else
#define RAP_CD_API __declspec(dllimport)
#endif
#elif defined(__GNUC__) && defined(RAP_CD_RIPPER_BUILD)
#define RAP_CD_API __attribute__((visibility("default")))
#else
#define RAP_CD_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef enum RapCdBackend
{
    RAP_CD_BACKEND_AUTO = 0,
    RAP_CD_BACKEND_RCD = 1,
    RAP_CD_BACKEND_CUSTOM = 2
} RapCdBackend;

typedef struct RapCdRipRequest
{
    RapCdBackend backend;
    const char* destination;
    const char* format;
    const char* drive;
    int accurate;
    const char* custom_command;
    const char* metadata_provider;
    const char* error_correction;
    const char* naming_pattern;
    int verify;
    int eject;
    const char* album_title;
    const char* album_artist;
    const char* genre;
    const char* year;
} RapCdRipRequest;

typedef struct RapCdRipPlan
{
    char program[1024];
    char arguments[64][1024];
    int argument_count;
    char backend_name[64];
    char message[1024];
    char metadata_provider[64];
    char error_correction[64];
    char naming_pattern[512];
} RapCdRipPlan;

typedef struct RapCdTrackInfo
{
    int number;
    int start_lba;
    int end_lba;
    int frames;
    char title[256];
    char artist[256];
} RapCdTrackInfo;

typedef struct RapCdDiscInfo
{
    int track_count;
    char drive[64];
    char disc_id[64];
    char album_title[256];
    char album_artist[256];
    RapCdTrackInfo tracks[99];
} RapCdDiscInfo;

typedef struct RapCdProgress
{
    int percent;
    int track;
    int track_count;
    const char* message;
} RapCdProgress;

typedef struct RapCdAudioStream RapCdAudioStream;

typedef int (*RapCdFindExecutable)(const char* name, char* out_path, size_t out_size, void* user);
typedef int (*RapCdProgressCallback)(const RapCdProgress* progress, void* user);

RAP_CD_API void rap_cd_clear_plan(RapCdRipPlan* plan);
RAP_CD_API const char* rap_cd_backend_name(RapCdBackend backend);
RAP_CD_API RapCdBackend rap_cd_backend_from_name(const char* name);
RAP_CD_API int rap_cd_build_rip_plan(const RapCdRipRequest* request, RapCdRipPlan* plan, RapCdFindExecutable finder, void* user);
RAP_CD_API int rap_cd_plan_command_line(const RapCdRipPlan* plan, char* out, size_t out_size);
RAP_CD_API const char* rap_cd_default_naming_pattern(void);
RAP_CD_API int rap_cd_parse_args(int argc, const char** argv, RapCdRipRequest* request, RapCdRipPlan* plan);
RAP_CD_API int rap_cd_probe_disc(const RapCdRipRequest* request, RapCdDiscInfo* disc);
RAP_CD_API int rap_cd_read_track_pcm(const RapCdRipRequest* request, int track_number, unsigned char* audio, size_t audio_size, size_t* bytes_read, RapCdDiscInfo* disc, char* error, size_t error_size);
RAP_CD_API RapCdAudioStream* rap_cd_open_audio_stream(const RapCdRipRequest* request, int track_number, RapCdDiscInfo* disc, char* error, size_t error_size);
RAP_CD_API int rap_cd_audio_stream_read(RapCdAudioStream* stream, short* out, int frames, char* error, size_t error_size);
RAP_CD_API int rap_cd_audio_stream_seek(RapCdAudioStream* stream, int frame);
RAP_CD_API int rap_cd_audio_stream_position(const RapCdAudioStream* stream);
RAP_CD_API int rap_cd_audio_stream_duration(const RapCdAudioStream* stream);
RAP_CD_API void rap_cd_close_audio_stream(RapCdAudioStream* stream);
RAP_CD_API int rap_cd_rip_disc(const RapCdRipRequest* request, RapCdProgressCallback progress, void* user, char* error, size_t error_size);
RAP_CD_API const char* rap_cd_default_format(void);
RAP_CD_API const char* rap_cd_default_error_correction(void);
RAP_CD_API const char* rap_cd_default_metadata_provider(void);

#ifdef __cplusplus
}
#endif

#endif

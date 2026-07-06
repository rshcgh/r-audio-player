local function usage()
    io.write([[r cd ripper lua frontend
--dest path [--drive d:] [--format wav] [--metadata cd-text/manual|manual|none] [--correction c2|secure|burst] [--album name] [--artist name] [--genre name] [--year yyyy] [--no-verify] [--eject] [--dry-run]
]])
end

local destination = "."
local format = "wav"
local drive = ""
local metadata = "cd-text/manual"
local correction = "c2"
local pattern = "{album artist}/{album}/{track:02} - {title}"
local album = ""
local artist = ""
local genre = ""
local year = ""
local verify = true
local eject = false
local dry = false

local i = 1
while i <= #arg do
    local key = arg[i]
    if key == "--dest" and arg[i + 1] then destination = arg[i + 1] i = i + 2
    elseif key == "--drive" and arg[i + 1] then drive = arg[i + 1] i = i + 2
    elseif key == "--format" and arg[i + 1] then format = arg[i + 1] i = i + 2
    elseif key == "--metadata" and arg[i + 1] then metadata = arg[i + 1] i = i + 2
    elseif key == "--correction" and arg[i + 1] then correction = arg[i + 1] i = i + 2
    elseif key == "--pattern" and arg[i + 1] then pattern = arg[i + 1] i = i + 2
    elseif key == "--album" and arg[i + 1] then album = arg[i + 1] i = i + 2
    elseif key == "--artist" and arg[i + 1] then artist = arg[i + 1] i = i + 2
    elseif key == "--genre" and arg[i + 1] then genre = arg[i + 1] i = i + 2
    elseif key == "--year" and arg[i + 1] then year = arg[i + 1] i = i + 2
    elseif key == "--no-verify" then verify = false i = i + 1
    elseif key == "--eject" then eject = true i = i + 1
    elseif key == "--dry-run" then dry = true i = i + 1
    elseif key == "--help" or key == "-h" then usage() os.exit(0)
    else i = i + 1 end
end

local ok, ffi = pcall(require, "ffi")
if not ok then
    io.stderr:write("luajit ffi is required to use r_cd_ripper as a dll\n")
    os.exit(1)
end

ffi.cdef[[
typedef enum RapCdBackend { RAP_CD_BACKEND_AUTO = 0, RAP_CD_BACKEND_RCD = 1, RAP_CD_BACKEND_CUSTOM = 2 } RapCdBackend;
typedef struct RapCdRipRequest { RapCdBackend backend; const char* destination; const char* format; const char* drive; int accurate; const char* custom_command; const char* metadata_provider; const char* error_correction; const char* naming_pattern; int verify; int eject; const char* album_title; const char* album_artist; const char* genre; const char* year; } RapCdRipRequest;
typedef struct RapCdRipPlan { char program[1024]; char arguments[64][1024]; int argument_count; char backend_name[64]; char message[1024]; char metadata_provider[64]; char error_correction[64]; char naming_pattern[512]; } RapCdRipPlan;
void rap_cd_clear_plan(RapCdRipPlan* plan);
int rap_cd_build_rip_plan(const RapCdRipRequest* request, RapCdRipPlan* plan, void* finder, void* user);
int rap_cd_rip_disc(const RapCdRipRequest* request, void* progress, void* user, char* error, size_t error_size);
]]

local lib
for _, name in ipairs({"r_cd_ripper", "r_cd_ripper.dll", "libr_cd_ripper.so", "libr_cd_ripper.dylib"}) do
    local loaded, value = pcall(ffi.load, name)
    if loaded then lib = value break end
end
if not lib then
    io.stderr:write("r_cd_ripper dll was not found\n")
    os.exit(1)
end

local req = ffi.new("RapCdRipRequest")
req.backend = 1
req.destination = destination
req.format = format
req.drive = drive
req.accurate = correction ~= "burst" and 1 or 0
req.metadata_provider = metadata
req.error_correction = correction
req.naming_pattern = pattern
req.verify = verify and 1 or 0
req.eject = eject and 1 or 0
req.album_title = album
req.album_artist = artist
req.genre = genre
req.year = year

if dry then
    local plan = ffi.new("RapCdRipPlan")
    if lib.rap_cd_build_rip_plan(req, plan, nil, nil) == 1 then
        print(ffi.string(plan.message))
        os.exit(0)
    end
    io.stderr:write(ffi.string(plan.message) .. "\n")
    os.exit(1)
end

local error = ffi.new("char[1024]")
if lib.rap_cd_rip_disc(req, nil, nil, error, 1024) ~= 1 then
    io.stderr:write(ffi.string(error) .. "\n")
    os.exit(1)
end
print("cd rip complete")

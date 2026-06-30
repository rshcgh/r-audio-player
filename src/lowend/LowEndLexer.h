#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct LowEndTokens
{
    char** items;
    int count;
    int ok;
    int error_offset;
} LowEndTokens;

LowEndTokens lowend_lex_line(const char* text);
void lowend_free_tokens(LowEndTokens* tokens);
int lowend_command_matches(const char* command, const char* names);

#ifdef __cplusplus
}
#endif

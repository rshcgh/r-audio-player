#include "lowend/LowEndLexer.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

static int lowend_ascii_equal_ci(const char* a, const char* b, size_t n)
{
    size_t i;

    for (i = 0; i < n; ++i)
    {
        unsigned char ca = (unsigned char)a[i];
        unsigned char cb = (unsigned char)b[i];

        if ((char)tolower(ca) != (char)tolower(cb))
        {
            return 0;
        }
    }

    return 1;
}

static void lowend_tokens_fail(LowEndTokens* tokens, int offset)
{
    tokens->ok = 0;
    tokens->error_offset = offset;
}

static int lowend_push_token(LowEndTokens* tokens, char* token)
{
    char** next = (char**)realloc(tokens->items, sizeof(char*) * (size_t)(tokens->count + 1));

    if (!next)
    {
        free(token);
        return 0;
    }

    tokens->items = next;
    tokens->items[tokens->count] = token;
    tokens->count += 1;
    return 1;
}

LowEndTokens lowend_lex_line(const char* text)
{
    LowEndTokens tokens;
    size_t i = 0;
    size_t len;

    tokens.items = NULL;
    tokens.count = 0;
    tokens.ok = 1;
    tokens.error_offset = -1;

    if (!text)
    {
        return tokens;
    }

    len = strlen(text);

    while (i < len)
    {
        char quote = 0;
        int closed_quote = 0;
        char* token;
        size_t token_cap = 16;
        size_t token_len = 0;

        while (i < len && isspace((unsigned char)text[i]))
        {
            ++i;
        }

        if (i >= len)
        {
            break;
        }

        token = (char*)malloc(token_cap);

        if (!token)
        {
            lowend_tokens_fail(&tokens, (int)i);
            return tokens;
        }

        if (text[i] == '\'' || text[i] == '"')
        {
            quote = text[i];
            ++i;
        }

        while (i < len)
        {
            char ch = text[i];

            if (quote)
            {
                if (ch == quote)
                {
                    ++i;
                    closed_quote = 1;
                    break;
                }
            }
            else if (isspace((unsigned char)ch))
            {
                break;
            }

            if (ch == '\\' && i + 1 < len)
            {
                ++i;
                ch = text[i];
            }

            if (token_len + 1 >= token_cap)
            {
                char* next;
                token_cap *= 2;
                next = (char*)realloc(token, token_cap);

                if (!next)
                {
                    free(token);
                    lowend_tokens_fail(&tokens, (int)i);
                    return tokens;
                }

                token = next;
            }

            token[token_len++] = ch;
            ++i;
        }

        if (quote && !closed_quote)
        {
            free(token);
            lowend_tokens_fail(&tokens, (int)i);
            return tokens;
        }

        token[token_len] = '\0';

        if (!lowend_push_token(&tokens, token))
        {
            lowend_tokens_fail(&tokens, (int)i);
            return tokens;
        }
    }

    return tokens;
}

void lowend_free_tokens(LowEndTokens* tokens)
{
    int i;

    if (!tokens)
    {
        return;
    }

    for (i = 0; i < tokens->count; ++i)
    {
        free(tokens->items[i]);
    }

    free(tokens->items);
    tokens->items = NULL;
    tokens->count = 0;
    tokens->ok = 1;
    tokens->error_offset = -1;
}

int lowend_command_matches(const char* command, const char* names)
{
    const char* start;
    const char* end;
    size_t command_len;

    if (!command || !names)
    {
        return 0;
    }

    command_len = strlen(command);
    start = names;

    while (*start)
    {
        while (*start == '|')
        {
            ++start;
        }

        end = start;

        while (*end && *end != '|')
        {
            ++end;
        }

        if ((size_t)(end - start) == command_len && lowend_ascii_equal_ci(command, start, command_len))
        {
            return 1;
        }

        start = end;
    }

    return 0;
}

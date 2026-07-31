#include "lowend/LowEndValue.h"

#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static int eq_ci(const char* a, const char* b)
{
    if (!a || !b)
    {
        return 0;
    }

    while (*a && *b)
    {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
        {
            return 0;
        }

        ++a;
        ++b;
    }

    return *a == 0 && *b == 0;
}

int lowend_parse_bool(const char* text, int* value)
{
    if (!text || !value)
    {
        return 0;
    }

    if (eq_ci(text, "1") || eq_ci(text, "on") || eq_ci(text, "yes") || eq_ci(text, "true") || eq_ci(text, "y") || eq_ci(text, "enabled") || eq_ci(text, "enable"))
    {
        *value = 1;
        return 1;
    }

    if (eq_ci(text, "0") || eq_ci(text, "off") || eq_ci(text, "no") || eq_ci(text, "false") || eq_ci(text, "n") || eq_ci(text, "disabled") || eq_ci(text, "disable"))
    {
        *value = 0;
        return 1;
    }

    return 0;
}

int lowend_parse_int_range(const char* text, int min_value, int max_value, int* value)
{
    char* end = NULL;
    long parsed;

    if (!text || !value)
    {
        return 0;
    }

    parsed = strtol(text, &end, 10);

    if (!end || *end != 0 || parsed < min_value || parsed > max_value)
    {
        return 0;
    }

    *value = (int)parsed;
    return 1;
}

int lowend_parse_double_range(const char* text, double min_value, double max_value, double* value)
{
    char* end = NULL;
    double parsed;

    if (!text || !value)
    {
        return 0;
    }

    parsed = strtod(text, &end);

    if (!end || *end != 0 || !isfinite(parsed) || parsed < min_value || parsed > max_value)
    {
        return 0;
    }

    *value = parsed;
    return 1;
}

const char* lowend_bool_word(int value)
{
    return value ? "on" : "off";
}

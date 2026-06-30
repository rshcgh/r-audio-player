#pragma once

#ifdef __cplusplus
extern "C" {
#endif

int lowend_parse_bool(const char* text, int* value);
int lowend_parse_int_range(const char* text, int min_value, int max_value, int* value);
int lowend_parse_double_range(const char* text, double min_value, double max_value, double* value);
const char* lowend_bool_word(int value);

#ifdef __cplusplus
}
#endif

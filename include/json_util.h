#ifndef ZBAR_JSON_UTIL_H
#define ZBAR_JSON_UTIL_H

// Tiny JSON field extraction for the flat objects Zurin returns over
// its line-based IPC. No external dependency.

// Returns a newly allocated, decoded string value, or NULL when the key
// is missing. Caller frees.
char *json_get_string(const char *json, const char *key);

// Returns the integer value, or 0 when the key is missing.
int json_get_int(const char *json, const char *key);

// Returns 1 for true, 0 for false or missing.
int json_get_bool(const char *json, const char *key);

// Counts how many times `key` appears as an object key.
int json_count_key(const char *json, const char *key);

// Returns a newly allocated JSON string body with ", \, control characters
// and \uXXXX escaped (without the surrounding quotes). Caller frees.
char *json_escape(const char *s);

#endif // ZBAR_JSON_UTIL_H

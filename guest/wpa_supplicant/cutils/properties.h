#ifndef GOYA_CUTILS_PROPERTIES_H
#define GOYA_CUTILS_PROPERTIES_H
#include <string.h>
#define PROPERTY_KEY_MAX 32
#define PROPERTY_VALUE_MAX 92
static inline int property_get(const char *k, char *v, const char *d)
{
    (void)k;
    if (d) { strncpy(v, d, PROPERTY_VALUE_MAX - 1); v[PROPERTY_VALUE_MAX - 1] = 0; return strlen(v); }
    v[0] = 0; return 0;
}
static inline int property_set(const char *k, const char *v) { (void)k; (void)v; return 0; }
#endif

#ifndef GOYA_CUTILS_SOCKETS_H
#define GOYA_CUTILS_SOCKETS_H
#include <stdlib.h>
#include <stdio.h>
#define ANDROID_SOCKET_ENV_PREFIX "ANDROID_SOCKET_"
#define ANDROID_SOCKET_DIR "/dev/socket"
static inline int android_get_control_socket(const char *name)
{
    char key[64];
    const char *v;
    snprintf(key, sizeof(key), ANDROID_SOCKET_ENV_PREFIX "%s", name);
    v = getenv(key);
    return v ? atoi(v) : -1;
}
#endif

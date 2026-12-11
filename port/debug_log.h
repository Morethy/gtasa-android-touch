#ifndef GTASA_PORT_DEBUG_LOG_H
#define GTASA_PORT_DEBUG_LOG_H

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#if defined(__ANDROID__)
#include <android/log.h>
#endif

static inline void PortLogV(char level, const char *tag, const char *format, va_list args)
{
    char line[2048];
    struct timespec now;
    long tid = 0;
    int prefix;
    size_t used;
    int body;

    clock_gettime(CLOCK_MONOTONIC, &now);
#ifdef SYS_gettid
    tid = (long)syscall(SYS_gettid);
#endif
    prefix = snprintf(line, sizeof(line), "[%ld.%03ld tid=%ld] [%c/%s] ",
                      (long)now.tv_sec, (long)(now.tv_nsec / 1000000L), tid, level, tag);
    if (prefix < 0)
        return;
    used = (size_t)prefix;
    if (used >= sizeof(line))
        used = sizeof(line) - 1;
    if (used + 2 < sizeof(line)) {
        body = vsnprintf(line + used, sizeof(line) - used - 2, format, args);
        if (body > 0) {
            size_t add = (size_t)body;
            if (add > sizeof(line) - used - 2)
                add = sizeof(line) - used - 2;
            used += add;
        }
    }
    line[used++] = '\n';
    if (write(STDERR_FILENO, line, used) < 0) {
    }
#if defined(__ANDROID__)
    {
        int priority = ANDROID_LOG_INFO;
        if (level == 'W')
            priority = ANDROID_LOG_WARN;
        else if (level == 'E')
            priority = ANDROID_LOG_ERROR;
        __android_log_print(priority, "gtasa-port", "%s", line);
    }
#endif
}

static inline void PortLogInfo(const char *tag, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    PortLogV('I', tag, format, args);
    va_end(args);
}

static inline void PortLogWarn(const char *tag, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    PortLogV('W', tag, format, args);
    va_end(args);
}

static inline void PortLogError(const char *tag, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    PortLogV('E', tag, format, args);
    va_end(args);
}

static inline void PortLogHex(const char *tag, const char *what, const void *data, int length)
{
    const unsigned char *bytes = (const unsigned char *)data;
    char hex[3 * 32 + 1];
    int offset;

    if (!bytes || length <= 0) {
        PortLogInfo(tag, "%s: no bytes", what);
        return;
    }
    for (offset = 0; offset < length; offset += 32) {
        const int count = length - offset < 32 ? length - offset : 32;
        int index;
        for (index = 0; index < count; index++)
            snprintf(hex + index * 3, 4, "%02x ", bytes[offset + index]);
        hex[count * 3] = 0;
        PortLogInfo(tag, "%s [%d..%d/%d]: %s", what, offset, offset + count, length, hex);
    }
}

#endif

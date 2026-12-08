/*
 * android/log.h on the Linux host build (android/host): the log goes to stderr.
 */
#ifndef DK_HOST_ANDROID_LOG_H
#define DK_HOST_ANDROID_LOG_H

#include <stdarg.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum android_LogPriority
{
    ANDROID_LOG_UNKNOWN = 0,
    ANDROID_LOG_DEFAULT,
    ANDROID_LOG_VERBOSE,
    ANDROID_LOG_DEBUG,
    ANDROID_LOG_INFO,
    ANDROID_LOG_WARN,
    ANDROID_LOG_ERROR,
    ANDROID_LOG_FATAL,
    ANDROID_LOG_SILENT
} android_LogPriority;

static inline int __android_log_write(int prio, const char *tag, const char *text)
{
    (void)prio;
    return fprintf(stderr, "[%s] %s\n", tag ? tag : "", text ? text : "");
}

static inline int __android_log_vprint(int prio, const char *tag, const char *fmt, va_list ap)
{
    int written;

    (void)prio;
    written = fprintf(stderr, "[%s] ", tag ? tag : "");
    written += vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    return written + 1;
}

__attribute__((format(printf, 3, 4)))
static inline int __android_log_print(int prio, const char *tag, const char *fmt, ...)
{
    va_list ap;
    int written;

    va_start(ap, fmt);
    written = __android_log_vprint(prio, tag, fmt, ap);
    va_end(ap);
    return written;
}

#ifdef __cplusplus
}
#endif

#endif /* DK_HOST_ANDROID_LOG_H */

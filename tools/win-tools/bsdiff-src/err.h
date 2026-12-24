#ifndef ERR_H_COMPAT_
#define ERR_H_COMPAT_

#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <errno.h>
#include <string.h>

static void verr(int eval, const char *fmt, va_list ap)
{
    int saved = errno;
    fprintf(stderr, "%s: ", "qTox-updater");
    if (fmt)
        vfprintf(stderr, fmt, ap);
    if (saved)
        fprintf(stderr, ": %s", strerror(saved));
    fprintf(stderr, "\n");
    exit(eval);
}

static void err(int eval, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    verr(eval, fmt, ap);
    va_end(ap);
}

static void errx(int eval, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "%s: ", "qTox-updater");
    if (fmt)
        vfprintf(stderr, fmt, ap);
    fprintf(stderr, "\n");
    va_end(ap);
    exit(eval);
}

static void warn(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int saved = errno;
    fprintf(stderr, "%s: ", "qTox-updater");
    if (fmt)
        vfprintf(stderr, fmt, ap);
    if (saved)
        fprintf(stderr, ": %s", strerror(saved));
    fprintf(stderr, "\n");
    va_end(ap);
}

static void warnx(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "%s: ", "qTox-updater");
    if (fmt)
        vfprintf(stderr, fmt, ap);
    fprintf(stderr, "\n");
    va_end(ap);
}

#endif
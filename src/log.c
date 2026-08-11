#include "log.h"

#include <stdio.h>
#include <stdarg.h>
#include <string.h>

static FILE *logFile = NULL;
int logEnabled = 0;
int logLevel = INFO;

void printLog(errorLevel_t level, const char *format, ...) {
    va_list args;
    va_start(args, format);

    if (level < logLevel) return;

    char strBuf[20] = "[LOG ";

    switch (level) {
        case VERBOSE:{
            strcat(strBuf, "VERBOSE] ");
            break;
        }

        case INFO: {
            strcat(strBuf, "INFO] ");
            break;
        }

        case WARNING: {
            strcat(strBuf, "WARNING] ");
            break;
        }

        case FATAL: {
            strcat(strBuf, "FATAL] ");
            break;
        }

        default: {
            strcat(strBuf, "] ");
            break;
        }
    }


    printf("%s", strBuf);
    vprintf(format, args);
    printf("\n");

    va_end(args);
}

void initLogFile() {
    // open the file in write mode (overwrites old logs)
    logFile = fopen("log.log", "w");
    if (!logFile) {
        perror("Failed to open log.log");
    }
}

void log2File(const char *format, ...) {
    if (!logFile) return; // avoid crashes if file not initialized
    if (!logEnabled) return;

    va_list args;
    va_start(args, format);
    vfprintf(logFile, format, args);
    va_end(args);

    fflush(logFile); // ensure logs are written immediately
}

void setLog(errorLevel_t level) {
    logLevel = level;
}
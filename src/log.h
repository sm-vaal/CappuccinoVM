//
// Created by sergi on 29/10/2025.
//

#ifndef CAPPUCCINOVM_DEBUG_H
#define CAPPUCCINOVM_DEBUG_H

typedef enum {
    VERBOSE = 0,
    INFO = 1,
    WARNING = 2,
    FATAL = 3,
} errorLevel_t;

void printLog(errorLevel_t level, const char *format, ...);
void initLogFile();
void log2File(const char *format, ...);
void setLog(errorLevel_t level);

#endif 
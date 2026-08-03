//
// Created by sergi on 29/10/2025.
//

#ifndef CAPPUCCINOVM_DEBUG_H
#define CAPPUCCINOVM_DEBUG_H

typedef enum {
    INFO = 0,
    WARNING = 1,
    FATAL = 2,
} errorLevel_t;

void printLog(errorLevel_t level, const char *format, ...);
void initLogFile();
void log2File(const char *format, ...);
void setLog(errorLevel_t level);

#endif 
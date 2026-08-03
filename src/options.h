#ifndef CAPPUCCINOVM_OPTIONS_H 
#define CAPPUCCINOVM_OPTIONS_H

#include <stdint.h>
#include "log.h"

typedef struct {
    uint8_t verbose; // 0-3 (no verbose - fully verbose)
    uint8_t dump_only;
    uint8_t show_stack;
    errorLevel_t loglevel;
    char* class_file;
} cli_options;

cli_options parseOptions(int argc, char** argv);

#endif
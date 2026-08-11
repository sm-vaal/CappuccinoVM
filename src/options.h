#ifndef CAPPUCCINOVM_OPTIONS_H 
#define CAPPUCCINOVM_OPTIONS_H

#include <stdint.h>
#include "log.h"

typedef struct {
    uint8_t dump_only;
    uint8_t show_stack;
    uint32_t max_heap_objects;
    uint32_t gc_threshold;
    errorLevel_t loglevel;
    char* class_file;
} cli_options;

cli_options parseOptions(int argc, char** argv);

#endif
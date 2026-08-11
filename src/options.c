#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "options.h"

void showUsage(char** argv);
int dump_fn(int argc, char** argv, int current_index, cli_options* opt);
int show_stack_fn(int argc, char** argv, int current_index, cli_options* opt);
int log_fn(int argc, char** argv, int current_index, cli_options* opt);
int help_fn(int argc, char** argv, int current_index, cli_options* opt);
int max_objects_fn(int argc, char** argv, int current_index, cli_options* opt);
int gc_threshold_fn(int argc, char** argv, int current_index, cli_options* opt);


typedef struct {
    const char* sh; // short (-v)
    const char* lg; // long  (--verbose)
    int taken;      // # args it takes

    // function to be ran (argc, argv, current_index). 0 if correct, -1 if couldn't parse
    int (*fn)(int, char**, int, cli_options*); 
} argtype;

const static argtype argtable[] = {
    {"-d", "--dump",          0, dump_fn},
    {"-s", "--show-stack",    0, show_stack_fn},
    {"-l", "--log",           1, log_fn},
    {"-h", "--help",          0, help_fn},
    {"-m", "--max-objects",   1, max_objects_fn},
    {"-g", "--gc-threshold",  1, gc_threshold_fn}
};

const size_t argtable_size = sizeof(argtable) / sizeof(argtable[0]);

cli_options parseOptions(int argc, char** argv) {
    if (argc == 1) {
        printf("No arguments provided\n");
        showUsage(argv);
        exit(0);
    }

    cli_options opt = {
        .dump_only = 0,
        .show_stack = 0,
        .max_heap_objects = 10000,
        .gc_threshold = 9000,
        .class_file = NULL,
        .loglevel = WARNING
    };

    for (int i = 1; i < argc; i++) {
        int found = 0;
        if (argv[i][0] != '-') {
            if (opt.class_file != NULL) {
                fprintf(stderr, "Only 1 .class file can be specified\n");
                exit(1);
            }
            opt.class_file = argv[i];
            continue;
        } else for (int j = 0; j < argtable_size; j++) {
            if (strcmp(argv[i], argtable[j].sh) == 0 ||
                strcmp(argv[i], argtable[j].lg) == 0) {
                    found = 1;
                    if (argtable[j].fn(argc, argv, i, &opt)) {
                        exit(1);
                    }
                    i += argtable[j].taken;
                    break;
            }
        }

        if (!found && argv[i][0] == '-') {
            fprintf(stderr, "Unknown option '%s'\n", argv[i]);
        }
    }

    if (opt.max_heap_objects < opt.gc_threshold) {
        fprintf(stderr, "Number of max heap objects (%d) can't be lower than GC threshold (%d)\n", 
            opt.max_heap_objects, opt.gc_threshold);
        exit(1);
    }

    return opt;

}

int dump_fn(int argc, char** argv, int current_index, cli_options* opt) {
    opt->dump_only = 1;
    return 0;
}

int show_stack_fn(int argc, char** argv, int current_index, cli_options* opt) {
    opt->show_stack = 1;
    return 0;
}

int log_fn(int argc, char** argv, int current_index, cli_options* opt) {
    if (argc <= current_index + 1) {
        printf("-l / --log: argument required. Use [VERBOSE | INFO | WARNING | FATAL]\n");
        return -1;
    }
    if (strcmp(argv[current_index + 1], "INFO") == 0) opt->loglevel = INFO;
    else if (strcmp(argv[current_index + 1], "WARNING") == 0) opt->loglevel = WARNING;
    else if (strcmp(argv[current_index + 1], "FATAL") == 0) opt->loglevel = FATAL;
    else if (strcmp(argv[current_index + 1], "VERBOSE") == 0) opt->loglevel = VERBOSE;
    else {
        printf("-l / --log : unrecognized option. Use [VERBOSE | INFO | WARNING | FATAL]\n");
        return -1;
    }
    return 0;
}

int help_fn(int argc, char** argv, int current_index, cli_options* opt) {
    showUsage(argv);
    exit(0);
}

void showUsage(char** argv) {
    printf("USAGE: %s path/to/your/file.class [options]\n"
           "OPTIONS:\n"
           "\t-h         / --help              : show this message\n"
           "\t-d         / --dump              : show the parsed .class file contents and exit\n"
           "\t-s         / --show-stack        : prints the stack info on every step\n"
           "\t-l <level> / --log <level>       : choose logs printed. level = [VERBOSE | INFO | WARNING | FATAL]. default: FATAL\n"
           "\t-m <n>     / --max-objects <n>   : maximum number of objects in the heap. Default: 10000\n"
           "\t-g <n>     / --gc-threshold <n>  : number of objects in heap for GC to trigger. Default: 9000\n",
            argv[0]);
}

int max_objects_fn(int argc, char** argv, int current_index, cli_options* opt) {
    if (argc <= current_index + 1) {
        printf("-m / --max-objects: argument required. Use a number\n");
        return -1;
    }
    uint32_t max_obj;
    int status = sscanf(argv[current_index + 1], "%d", &max_obj);
    if (status != 1) {
        printf("-m / --max-objects: invalid argument. Use a number\n");
        return -1;
    }

    opt->max_heap_objects = max_obj;
    return 0;
}

int gc_threshold_fn(int argc, char** argv, int current_index, cli_options* opt) {
    if (argc <= current_index + 1) {
        printf("-g / --gc-threshold: argument required. Use a number\n");
        return -1;
    }
    uint32_t thresh;
    int status = sscanf(argv[current_index + 1], "%d", &thresh);
    if (status != 1) {
        printf("-g / --gc-threshold: invalid argument. Use a number\n");
        return -1;
    }

    opt->gc_threshold = thresh;
    return 0;
}
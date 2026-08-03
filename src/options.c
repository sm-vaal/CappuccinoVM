#include <stdio.h>
#include <string.h>
#include "options.h"
#include <stdlib.h>

void showUsage(char** argv);
int verbose_fn(int argc, char** argv, int current_index, cli_options* opt);
int dump_fn(int argc, char** argv, int current_index, cli_options* opt);
int show_stack_fn(int argc, char** argv, int current_index, cli_options* opt);

typedef struct {
    const char* sh; // short (-v)
    const char* lg; // long  (--verbose)
    int taken;      // # args it takes

    // function to be ran (argc, argv, current_index). 0 if correct, -1 if couldn't parse
    int (*fn)(int, char**, int, cli_options*); 
} argtype;

const static argtype argtable[] = {
    {"-v", "--verbose", 0, verbose_fn},
    {"-d", "--dump",    0, dump_fn},
    {"-s", "--show-stack", 0, show_stack_fn}
};

const size_t argtable_size = sizeof(argtable) / sizeof(argtable[0]);

cli_options parseOptions(int argc, char** argv) {
    if (argc == 1) {
        printf("No arguments provided\n");
        showUsage(argv);
        exit(0);
    }

    cli_options opt = {
        .verbose = 0,
        .dump_only = 0,
        .show_stack = 0,
        .class_file = NULL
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
        } else for (int j = 0; j < argtable_size; j++) { // SIZE OF ARGTABLE!!!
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

    return opt;

}

int verbose_fn(int argc, char** argv, int current_index, cli_options* opt) {
    opt->verbose = 1;
    return 0;
}

int dump_fn(int argc, char** argv, int current_index, cli_options* opt) {
    opt->dump_only = 1;
    return 0;
}

int show_stack_fn(int argc, char** argv, int current_index, cli_options* opt) {
    opt->show_stack = 1;
    return 0;
}

void showUsage(char** argv) {
    printf("USAGE: %s path/to/your/file.class [options]\n"
           "OPTIONS:\n"
           "\t-v / --verbose : more printing\n"
           "\t-d / --dump    : show the parsed .class file contents and exit\n",
            argv[0]);
}

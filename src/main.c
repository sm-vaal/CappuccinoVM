#include <stdio.h>
#include "log.h"
#include "class_parser/parsing.h"
#include "options.h"
#include "runtime/vm.h"
#include "runtime/structures.h"



int main(int argc, char** argv) {

    cli_options opt = parseOptions(argc, argv);

    ClassFile* cf = parseClassFile(opt.class_file);

    if (cf == NULL) {
        return -1;
    }

    if (opt.dump_only) {
        printClassFile(cf);
        return 0;
    } 

    // search main method
    method_info* main_method = findMainMethod(cf);
    if (main_method == NULL) {
        printLog(FATAL, "Main method not found in class %s", opt.class_file);
        freeClassFile(cf);
        return 1;
    }

    // load entry point
    code_attribute* entry_point = getCodeAttribute(cf, main_method);
    if (entry_point == NULL) {
        printLog(FATAL, "Method main() has no Code attribute!");
        freeClassFile(cf);
        return 1;
    }

    // Initialize VM
    Thread* main_thread = createThread();
    Frame* entry_point_frame = createFrame(cf, entry_point);
    pushFrame(main_thread, entry_point_frame);

    Exception main_thread_exception;

    int status = 0;
    while (status == 0) {
        printThread(main_thread);
        status = stepThread(main_thread, &main_thread_exception);
    }

    if (status == 2) {
        printLog(INFO, "--- EXECUTION FINISHED (CLEAN EXIT) ---");
    } else if (status == -1) {
        printLog(FATAL, "--- VM HALTED DUE TO FATAL ERROR ---");
    }

    freeThread(main_thread);
    freeCodeAttribute(entry_point);

    freeClassFile(cf);
    cf = NULL;
    return 0;
}

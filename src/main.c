#include <stdio.h>
#include <stdlib.h>

#include "log.h"
#include "class_parser/parsing.h"
#include "class_parser/hash.h"
#include "options.h"
#include "runtime/vm.h"
#include "runtime/structures.h"
#include "runtime/objects.h"



int main(int argc, char** argv) {

    // TODO: read from cli options. for now, fatal only, to prevent crap
    setLog(INFO);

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

    // first, thread
    Thread* main_thread = createThread();
    Frame* entry_point_frame = createFrame(cf, entry_point, main_method->name_index);
    pushFrame(main_thread, entry_point_frame);

    StackTraceElement* stack_trace = malloc(sizeof(StackTraceElement) * MAX_STACK_FRAMES);
    if (stack_trace == NULL) {
        printLog(FATAL, "Unable to allocate memory for stack trace");
        return 1;
    }

    // second, exception
    Exception main_thread_exception = {
        .backtrace_depth = 0,
        .backtrace = stack_trace
    };

    // third, allocate heap
    Heap* heap = allocateHeap(256, 128); // TODO: READ FROM A FILE / COMMAND LINE

    // fourth, allocate dictionary for loaded classes
    ClassFileHashTable* dict = create_hash_table(32768); // TODO: READ FROM A FILE / COMMAND LINE

    int status = 0;
    while (status == 0) {
        if (opt.show_stack) printThread(main_thread);
        status = stepThread(main_thread, &main_thread_exception, heap, dict);
    }

    if (status == 2) {
        printLog(INFO, "--- EXECUTION FINISHED (CLEAN EXIT) ---");
    } else if (status == -1) {
        printLog(FATAL, "--- VM HALTED DUE TO FATAL ERROR ---");
    } else if (status == 1) {
        printLog(INFO, "--- EXCEPTION CAUGHT ---");
        printException(&main_thread_exception);
    }

    freeThread(main_thread);
    freeCodeAttribute(entry_point);

    freeClassFile(cf);
    cf = NULL;
    return 0;
}

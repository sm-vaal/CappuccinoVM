#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "log.h"
#include "class_parser/parsing.h"
#include "class_parser/hash.h"
#include "options.h"
#include "runtime/vm.h"
#include "runtime/structures.h"
#include "runtime/objects.h"


int main(int argc, char** argv) {

    cli_options opt = parseOptions(argc, argv);
    setLog(opt.loglevel);

    if (opt.class_file == NULL) {
        printf(".class file not specified\n");
    }
    // TODO: for now I just warn the user. Should implement a proper GC supress later
    if (opt.gc_threshold < 4170) {
        printLog(WARNING, "GC threshold was under 4170. You need that many objects without ANY GC \n"
                          "for proper java/lang/System boot. Be warned, stuff WILL break if its <clinit> runs.");
    }

    ClassFile* cf = parseClassFile(opt.class_file);

    // if the file was not found, we try with "[fileName].class"
    if (cf == NULL) {
        printLog(INFO, "Class file \"%s\" not found. Trying to append \".class\"\n", opt.class_file);
        int file_str_len = strlen(opt.class_file);
        char* append_class = malloc(file_str_len + 7);
        memcpy(append_class, opt.class_file, file_str_len);
        append_class[file_str_len] = '.';
        append_class[file_str_len + 1] = 'c';
        append_class[file_str_len + 2] = 'l';
        append_class[file_str_len + 3] = 'a';
        append_class[file_str_len + 4] = 's'; 
        append_class[file_str_len + 5] = 's'; 
        append_class[file_str_len + 6] = '\0'; 
        cf = parseClassFile(append_class);
        if (cf == NULL) {
            fprintf(stderr, "File %s or %s not found or is not a valid classfile\n",
                    opt.class_file, append_class);
            free(append_class);
            return 1;
        } 
        free(append_class);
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
        printLog(FATAL, "Method main() has no Code attribute");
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
    Heap* heap = allocateHeap(opt.max_heap_objects, opt.gc_threshold);

    // fourth, allocate dictionary for loaded classes
    // TODO: READ FROM A FILE / COMMAND LINE
    // (but I REALLY doubt the programs you'd run here will load this many classes)
    ClassFileHashTable* dict = createHashTable(32768); 

    // execution loop
    int status = 0;
    while (status == 0) {
        // if (opt.show_stack) printThread(main_thread); // not great for larger programs
        if (opt.show_stack) printThreadShort(main_thread);
        status = stepThread(main_thread, &main_thread_exception, heap, dict);
    }

    if (status == 2) {
        printLog(INFO, "--- EXECUTION FINISHED (CLEAN EXIT) ---");
    } else if (status == -1) {
        printLog(FATAL, "--- VM HALTED DUE TO FATAL ERROR ---");
    } else if (status == 1) {
        printLog(WARNING, "--- EXCEPTION WENT UNCAUGHT ---");
        printException(&main_thread_exception);
    }

    // last GC of every object
    for (int i = 0; i < heap->max_objects; i++) {
        if (heap->objects[i] != NULL) {
            // free fields
            if (heap->objects[i]->kind == OBJ_INSTANCE) {
                free(heap->objects[i]->as.instance.fields);
            } else if (heap->objects[i]->kind == OBJ_ARRAY) {
                free(heap->objects[i]->as.array.data);
            }
            // free object struct itself
            free(heap->objects[i]);
        }
    }

    freeHashTable(dict);
    freeThread(main_thread);
    freeClassFile(cf);
    freeHeap(heap);
    free(stack_trace);

    cf = NULL;
    return 0;
}

#ifndef CAPPUCCINOVM_VM_H
#define CAPPUCCINOVM_VM_H

#include "structures.h"
#include "objects.h"


// To handle exceptions this is interesting at first
typedef struct {
    const char* class_name;
    const char* method_name;
    uint32_t pc;
} StackTraceElement;

typedef struct {
    char name[256];        // "java/lang/ArithmeticException"
    char message[256];     // "/ by zero"

    
    uint32_t obj_handle;   // Handle to the live Throwable object being thrown.

    uint32_t throw_pc;     // where was it thrown? 
                           // to search "exception_table"

    // snapshot of the Thread's frame stack when thrown
    StackTraceElement* backtrace; // size [MAX_STACK_FRAMES];
    int backtrace_depth;
} Exception;

// Takes:
//      -target_class_file: class to initialize
// Returns:
//      -pointer to the frame with the <clinit> method
//      -NULL if not found
// Does: 
//      finds <clinit> and runs it if it's there. Returns
// 
Frame* tryPrepareClinit(ClassFile* target_class_file);

// Takes:
//      - class_file: the classfile of the class to <clinit>
//      - t: thread to step
//      - e: exception buffer (where to store)
//      - h: pre-allocated object heap
//      - ht: classfile hash table
// Returns:
//      0 if successful
//      -1 if not
// Does:
//      runs the <clinit> of the class and all superclasses in
//      top-down order (parent before child)
int recursiveTryPrepareClinit(ClassFile* class_file, Thread* t, Exception* e, Heap* h, ClassFileHashTable* ht);


// Takes:
//      - t: thread to step
//      - e: exception buffer (where to store)
//      - h: pre-allocated object heap
//      - ht: classfile hash table
// Returns:
//      2 if the thread has finished running
//      1 if an exception propagated all the way out uncaught (thread is
//        terminated - every frame has already been popped/freed)
//      0 if not (this now ALSO covers "an exception was thrown but caught
//        by a try/catch, so execution continues at the handler")
//      -1 for VERY fatal VM errors (eg, overflows)
// Does:
//      Runs a single bytecode instruction from "t"
//      (via interpreter) and checks for exceptions
int stepThread(Thread* t, Exception* e, Heap* h, ClassFileHashTable* ht);


// Takes:
//      -t: thread the fault occurred on
//      -e: exception buffer to write to
//      -h: heap (to materialize a real exception object)
//      -ht: class dictionary (to load the exception's class)
//      -name: fully-qualified internal class name to throw, e.g.
//             "java/lang/NullPointerException"
//      -message: diagnostic text. best-effort stashed into a "detailMessage" attribute
// Returns:
//      0 if a try/catch handler was found and the current frame's pc was
//        redirected there. Caller should just "return 0;" and let the
//        VM loop continue normally
//      1 if truly uncaught (every frame was unwound with no match)
//      -1 for VM-fatal errors (e.g. the object handle turned out invalid)
// Does:
//      Resolves "name" to a loaded class, allocates a real instance of it
//      (best-effort setting a String "detailMessage" field), and throws it via
//      throwObjectHandle. If "name" isn't a loadable class on the
//      classpath, it throws but is uncatchable.
//      (useful for debugging, as we get the stack trace)
int raiseException(Thread* t, Exception* e, Heap* h, ClassFileHashTable* ht, const char* name, const char* message);


// Takes:
//      -t: thread the throw occurred on
//      -e: exception buffer to write to
//      -h: heap the object lives in
//      -ht: class dictionary
//      -obj_handle: handle to a live Throwable-kind object to throw
// Returns:
//      0 if caught (current frame's pc redirected to the handler)
//      1 if uncaught (every frame unwound, thread should terminate)
//      -1 if obj_handle isn't actually a valid object
// Does:
//      Used directly by ATHROW, and internally by raiseException(). Walks
//      frames from the top of the stack down, searching each one's
//      exception_table for a matching handler. Frames with no match get popped
int throwObjectHandle(Thread* t, Exception* e, Heap* h, ClassFileHashTable* ht, uint32_t obj_handle);


// Takes:
//      -e: pointer to an exception
// Does:
//      print info about it
void printException(Exception* e);


#endif
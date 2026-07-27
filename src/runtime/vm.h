#ifndef CAPPUCCINOVM_VM_H
#define CAPPUCCINOVM_VM_H

#include "structures.h"

// To handle exceptions this is interesting at first
typedef struct {
    const char* class_name;
    const char* method_name;
    uint32_t pc;
} StackTraceElement;

typedef struct {
    char name[256];        // "java/lang/ArithmeticException"
    char message[256];     // "div by zero"
    
    uint32_t throw_pc;     // where was it thrown? 
                           // to search "exception_table"

    // snapshot of the Thread's frame stack when thrown
    StackTraceElement backtrace[MAX_STACK_FRAMES];
    int backtrace_depth;
} Exception;

// Takes:
//      - t: thread to step
//      - e: exception buffer (where to store)
// Returns:
//      2 if the thread has finished running
//      1 if there is an exception pending,
//      0 if not
//      -1 for VERY fatal VM errors (eg, overflows)
// Does:
//      Runs a single bytecode instruction from "t"
//      (via interpreter) and checks for exceptions
int stepThread(Thread* t, Exception* e);

#endif
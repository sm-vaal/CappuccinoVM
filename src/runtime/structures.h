#ifndef CAPPUCCINOVM_STRUCTURES_H
#define CAPPUCCINOVM_STRUCTURES_H

#include <stdint.h>
#include "../class_parser/parsing.h"

// arbitrary, can change it later
#define MAX_STACK_FRAMES 2048

typedef struct Frame {
    uint8_t* code;            // pointer to the method's bytecode array
    uint32_t code_length;     // byte codes
    uint32_t pc;              
    
    // memory in the stack frame
    uint16_t max_locals;      // JUST FOR PRINTING!!! unused in VM
    int32_t* local_variables; // size max_locals

    uint16_t max_stack;
    int32_t* operand_stack;   // size max_stack
    int stack_pointer;        // current top of the operand stack
    
    // reference back to the class (so the method can resolve constant pool references)
    ClassFile* clazz;         

    // to know which method it is in exceptions
    uint16_t method_index;
    
    // to track the code_attributes on calls and free them
    code_attribute* frame_code;  

    // link to the previous frame to return from calls
    struct Frame* prev;
} Frame;

typedef struct {
    Frame* current_frame;
    int frame_depth; // current # of frames
    int max_frames;  // max # of frames
} Thread;

// ##########################
// ### THREADS AND FRAMES ###
// ##########################

// Returns:
//      pointer to the created thread
Thread* createThread();

// Returns:
//      0 if freed successfully, -1 if not
int freeThread(Thread* t);


// Takes:
//      - cf: the class whose method is used in the frame
//      - ca: the parsed code attribute (from the cf)
//      - method_name_index: the OWNING METHOD's name_index (method_info->name_index),
//        NOT ca->index (that's the constant-pool index of the string "Code" itself,
//        since that's what parseCodeAttribute uses to confirm it found a Code attribute --
//        it has nothing to do with the method's actual name)
// Returns:
//      pointer to the created frame
Frame* createFrame(ClassFile* cf, code_attribute* ca, uint16_t method_name_index);


// Returns:
//       0 if successful, -1 if not
int freeFrame(Frame* f);


// Takes:
//      - thread: where to push
//      - frame: what to push
// Returns:
//      0 if successful, -1 if not (Stack Overflow!!!)
int pushFrame(Thread* thread, Frame* frame);

// Takes:
//      - thread: where to pop
// Returns:
//      - pointer to the popped frame (to free it!!!) or NULL
//        if the thread is empty
Frame* popFrame(Thread* thread); 

// Does:
//      prints thread info for debugging
void printThread(const Thread* t);


// Does:
//      prints thread info for debugging (just the top)
void printThreadShort(const Thread* t);



// #########################
// ### BASIC STACK STUFF ###
// #########################

// Takes:
//      -f : frame whose stack to push onto
//      -val: what to push
// Returns
void push(Frame* f, int32_t val);

// Takes: 
//      -f : frame to pop from
// Returns:
//      popped value from the stack
int32_t pop(Frame* f);

#endif
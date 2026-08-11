#include "structures.h"
#include "../log.h"
#include <stdlib.h>
#include <stdio.h>

Thread* createThread() {
    Thread* th = malloc(sizeof(Thread));
    if (th == NULL) {
        printLog(FATAL, "Could not allocate space for thread");
    }
    th->current_frame = NULL;
    th->frame_depth = 0;
    th->max_frames = MAX_STACK_FRAMES;
    return th;
}


int freeThread(Thread* t) {
    if (t == NULL) return -1;
    free(t);
    return 0;
}

Frame* createFrame(ClassFile* cf, code_attribute* ca, uint16_t method_name_index) {
    Frame* frame = malloc(sizeof(Frame));
    frame->code = ca->code;
    frame->code_length = ca->code_length;
    frame->pc = 0;
    frame->method_index = method_name_index;
 
    frame->local_variables = calloc(ca->max_locals , sizeof(uint32_t));
    if (frame->local_variables == NULL) {
        printLog(FATAL, "Could not allocate space for local variables");
        exit(1);
    }
    frame->max_locals = ca->max_locals;
 
    frame->operand_stack = malloc(ca->max_stack * sizeof(uint32_t));
    if (frame ->operand_stack == NULL) {
        printLog(FATAL, "Could not allocate space for operand stack");
        exit(1);
    }
    frame->max_stack = ca->max_stack;
 
    frame->stack_pointer = 0;
    frame->clazz = cf;
    frame->frame_code = ca;
 
    frame->prev = NULL;
 
    return frame;
}


int freeFrame(Frame* f) {
    if (f == NULL) return -1;
    if (f->local_variables != NULL) free(f->local_variables);
    if (f->operand_stack != NULL)   free(f->operand_stack);
    if (f->frame_code != NULL)      freeCodeAttribute(f->frame_code);
    free(f);
    return 0;
} 


int pushFrame(Thread* thread, Frame* frame) {
    if (thread->frame_depth == thread->max_frames) {
        return -1;
    }

    frame->prev = thread->current_frame;
    thread->frame_depth++;
    thread->current_frame = frame;
    return 0;
}

Frame* popFrame(Thread* thread) {
    if (thread->current_frame == NULL ||
        thread->frame_depth == 0) {
            return NULL;
    }
    Frame* popped = thread->current_frame;
    thread->current_frame = popped->prev;

    popped->prev = NULL; // just in case, remove reference
    thread->frame_depth--;
    return popped;
}

void push(Frame* f, int32_t val) {
    if (f->stack_pointer == f->max_stack) {
        printLog(FATAL, "Tried to push over stack size");
        exit(1);
    }
    f->operand_stack[f->stack_pointer] = val;
    f->stack_pointer++;
}

int32_t pop(Frame* f) {
    if (f->stack_pointer == 0) {
        printLog(FATAL, "Tried to pop empty stack");
        exit(1);
    }
    f->stack_pointer--;
    return f->operand_stack[f->stack_pointer];
}

void printThread(const Thread* t) {
    if (t == NULL || t->current_frame == NULL) {
        printf("\n=== THREAD STATE: [EMPTY] ===\n");
        return;
    }

    printf("\n=== THREAD STATE (Depth: %d) ===\n", t->frame_depth);
    
    Frame* f = t->current_frame;
    int depth = t->frame_depth;

    while (f != NULL) {
        printf("  [Frame %d] PC: %04d / %04d", depth, f->pc, f->code_length);
        
        // sneak peek at the NEXT opcode to be executed
        if (f->pc < f->code_length) {
            printf(" | Next Opcode: 0x%02X\n", f->code[f->pc]);
        } else {
            printf(" | (End of Code)\n");
        }

        // print Operand Stack (up to stack_pointer)
        printf("    Operand Stack (SP: %d): [", f->stack_pointer);
        for (int i = 0; i < f->stack_pointer; i++) {
            printf("%d", f->operand_stack[i]);
            if (i < f->stack_pointer - 1) printf(", ");
        }
        printf("]\n");

        // print Local Variables (up to max_locals)
        printf("    Local Variables:        [");
        for (int i = 0; i < f->max_locals; i++) {
            printf("%d", f->local_variables[i]);
            if (i < f->max_locals - 1) printf(", ");
        }
        printf("]\n");

        f = f->prev;
        depth--;
    }
    printf("=================================\n");
}

void printThreadShort(const Thread* t) {
     if (t == NULL || t->current_frame == NULL) {
        printf("\n=== THREAD STATE: [EMPTY] ===\n");
        return;
    }

    printf("\n=== THREAD STATE (Depth: %d) ===\n", t->frame_depth);
    
    Frame* f = t->current_frame;
    int depth = t->frame_depth;
    printf("  [Frame %d] PC: %04d / %04d", depth, f->pc, f->code_length);
    
    if (f->pc < f->code_length) {
        printf(" | Next Opcode: 0x%02X\n", f->code[f->pc]);
    } else {
        printf(" | (End of Code)\n");
    }

    // print Operand Stack (up to stack_pointer)
    printf("    Operand Stack (SP: %d): [", f->stack_pointer);
    for (int i = 0; i < f->stack_pointer; i++) {
        printf("%d", f->operand_stack[i]);
        if (i < f->stack_pointer - 1) printf(", ");
    }
    printf("]\n");

    // print Local Variables (up to max_locals)
    printf("    Local Variables:        [");
    for (int i = 0; i < f->max_locals; i++) {
        printf("%d", f->local_variables[i]);
        if (i < f->max_locals - 1) printf(", ");
    }
    printf("]\n");

    f = f->prev;
    depth--;
    printf("=================================\n");
}
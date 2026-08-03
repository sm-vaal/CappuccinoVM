#ifndef CAPPUCCINOVM_OBJECTS_H
#define CAPPUCCINOVM_OBJECTS_H

#include <stdint.h>
#include "../class_parser/parsing.h"
#include "structures.h"

typedef enum { OBJ_INSTANCE, OBJ_ARRAY } ObjectKind;

typedef enum {
    ARR_BOOLEAN = 4, ARR_CHAR = 5, ARR_FLOAT = 6, ARR_DOUBLE = 7,
    ARR_BYTE = 8, ARR_SHORT = 9, ARR_INT = 10, ARR_LONG = 11,
    ARR_REFERENCE = 12  //tag for object/array-of-object arrays
} ArrayElementType;

typedef struct JavaObject {
    ObjectKind kind;
    uint32_t handle_index;
    union {
        struct {
            ClassFile* clazz;
            int32_t* fields;        // true objects
        } instance;
        struct {
            ArrayElementType elem_type;
            int32_t length;
            void* data;             // raw buffer, width depends on elem_type
        } array;
    } as;
} JavaObject;


typedef struct {
    uint32_t max_objects;
    uint32_t next_object_index;

    // Number of objects that need to be allocated to call GC().
    // The GC also compacts
    uint32_t gc_threshold; 

    // Instead of raw pointers, we use indices in the index table for objects.

    // We store objects in the stack as indices in this table, and the table
    // itself contains the index in the "objects" table.

    // This way we CAN compact the heap without losing the references in
    // the stack.

    // To guarantee O(1) new object allocation, we also need a "free" list (circular)

    uint32_t* object_index_table;

    uint32_t* free_list;     // stores the indices of the index table that are free
    uint32_t free_list_pop;  // where to pop (extract free indices on alloc) next
    uint32_t free_list_push; // where to push (insert free indices on GC) next

    JavaObject** objects;
} Heap;



// Takes:
//      -max_objects: maximum # of objects allowed
//      -gc_threshold: when to execute GC in # objects allocated
// Returns:
//      pointer to the created Heap. Fully allocated in memory
Heap* allocateHeap(uint32_t max_objects, uint32_t gc_threshold);


// Takes:
//      -h: heap to free
void freeHeap(Heap* h);


// Takes:
//      -index: index IN THE OBJECT INDEX TABLE, stored in the stack.
//      -h: pointer to the heap the object is in
// Returns: 
//      pointer to the object
JavaObject* getObject(uint32_t index, Heap* h);


// Takes:
//      -clazz: pointer to the class file of the object
//      -h: pointer to the heap to put it into
//      -active_thread: the current thread, for GC
// Returns:
//      the index IN THE OBJECT INDEX TABLE of the allocated object
uint32_t allocateObject(ClassFile* clazz, Heap* h, Thread* active_thread);


// Takes:
//      -h: pointer to the heap to put it into
//      -active_thread: the current thread, for GC
//      -atype: type of array
//      -count: # of elements
// Returns:
//      the index IN THE OBJECT INDEX TABLE of the allocated object
uint32_t allocateArray(Heap* h, Thread* active_thread, uint8_t atype, int32_t count);


// Takes:
//      -utf8_bytes: the bytes of the string
//      -length: string length
//      -h: heap to put it into
//      -t: thread it's created in
//      -ht: hash table to load String if not loaded, or don't if it is.
// Returns:
//      handle to the String object created
// Does:
//      TO BE USED IN THE "ldc" OPCODE!!!
//      Instantiates a String in a raw way, not using "new + <init>"
uint32_t createStringObject(const char* utf8_bytes, uint16_t length, Heap* h, Thread* t, ClassFileHashTable* ht);



// Takes:
//      -h: heap to perform GC on
//      -active_thread: thread with the lifetime info to GC on
// Returns:
//      0 if done succesfully
//      -1 if not
// Does:
//      compaction, class freeing... basically, anti-allocateObjects
int garbageCollection(Heap* h, Thread* active_thread);


#endif
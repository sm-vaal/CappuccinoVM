#ifndef CAPPUCCINOVM_OBJECTS_H
#define CAPPUCCINOVM_OBJECTS_H

#include <stdint.h>
#include "../class_parser/parsing.h"
#include "structures.h"

typedef struct {
    ClassFile* clazz;
    int32_t* fields;

    // where it is in the object_index_table, for GC/compaction
    uint32_t handle_index; 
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
//      -t: the current thread, for GC
// Returns:
//      the index IN THE OBJECT INDEX TABLE of the allocated object
uint32_t allocateObject(ClassFile* clazz, Heap* h, Thread* active_thread);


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
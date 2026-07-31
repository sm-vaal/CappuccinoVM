#include "objects.h"
#include <stdlib.h>
#include "../log.h"


Heap* allocateHeap(uint32_t max_objects, uint32_t gc_threshold) {
    Heap* h = malloc(sizeof(Heap));
    if (h == NULL) goto heap_oom;

    h->max_objects = max_objects;
    h->gc_threshold = gc_threshold;

    h->free_list_pop = 0;
    h->free_list_push = 0;

    h->free_list = malloc(sizeof(uint32_t) * max_objects);
    if (h->free_list == NULL) goto heap_oom;
    for (int i = 0; i < max_objects; i++) {
        h->free_list[i] = i; // the free slots are 0, 1, ..., max_objects: ALL
    }

    h->object_index_table = malloc(sizeof(uint32_t) * max_objects);
    if (h->object_index_table == NULL) goto heap_oom;

    h->objects = malloc(sizeof(JavaObject) * max_objects);
    if (h->objects == NULL) goto heap_oom;
    h->next_object_index = 0;

    return h;

    // I SHOULD free and all, but realistically
    // we can just exit when out of memory.
    heap_oom: 
        printLog(FATAL, "Could not allocate memory for object heap");
        exit(1);
}


void freeHeap(Heap* h) {
    if (h == NULL          || h->free_list == NULL ||
        h->objects == NULL || h->object_index_table == NULL ) {
            printLog(FATAL, "TRIED TO FREE UNALLOCATED HEAP");
            exit(1);
    }
    free(h->free_list);
    free(h->objects);
    free(h->object_index_table);
    free(h);
}


JavaObject* getObject(uint32_t index, Heap* h) {
    if (index >= h->max_objects) return NULL; 
    uint32_t true_index = h->object_index_table[index];
    JavaObject* obj = &h->objects[true_index];
    return obj;
}


// i'm absolutely aware that this doesn't really use a fixed-size heap, as each object
// is allocated using malloc, not a common heap. Still, fine enough. 
// We limit the number of objects

uint32_t allocateObject(ClassFile* clazz, Heap* h, Thread* active_thread) {

    if (h->next_object_index == h->gc_threshold) {
        garbageCollection(h, active_thread);
    }

    if (h->next_object_index == h->max_objects) {
        printLog(FATAL, "Failed to allocate object: out of heap memory (GC issue?)");
        exit(1);
    }

    // TODO: check superclasses for size. For now this is fineee
    int32_t* class_fields = calloc(clazz->fields_count, sizeof(int32_t));
    if (class_fields == NULL) {
        printLog(FATAL, "Failed to allocate object: could not allocate memory for fields");
        exit(1);
    }

    uint32_t handle_index = h->free_list[h->free_list_pop];
    h->free_list_pop = (h->free_list_pop + 1) % h->max_objects;

    h->object_index_table[handle_index] = h->next_object_index;
    
    h->objects[h->next_object_index] = (JavaObject) {
        .clazz = clazz,
        .fields = class_fields,
        .handle_index = handle_index
    };

    h->next_object_index++;

    return handle_index;
}





// TODO: garbage collection comes WAAAY later. Now it's a pain
int garbageCollection(Heap* h, Thread* active_thread) {
    
}
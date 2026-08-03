#include "objects.h"
#include <stdlib.h>
#include "../log.h"

#include <string.h>


Heap* allocateHeap(uint32_t max_objects, uint32_t gc_threshold) {
    Heap* h = malloc(sizeof(Heap));
    if (h == NULL) goto heap_oom;

    h->max_objects = max_objects;
    h->gc_threshold = gc_threshold;

    h->free_list_pop = 0;
    h->free_list_push = 0;

    h->free_list = malloc(sizeof(uint32_t) * max_objects - 1);
    if (h->free_list == NULL) goto heap_oom;
    for (int i = 0; i < max_objects - 1; i++) {
        h->free_list[i] = i + 1; // the free slots are 0, 1, 2, ..., max_objects: ALL
    }

    h->object_index_table = calloc(max_objects, sizeof(uint32_t));
    if (h->object_index_table == NULL) goto heap_oom;

    h->objects = calloc(max_objects, sizeof(JavaObject*));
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
    JavaObject* obj = h->objects[true_index];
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
    h->free_list_pop = (h->free_list_pop + 1) % (h->max_objects - 1);

    h->object_index_table[handle_index] = handle_index;

    h->objects[handle_index] = malloc(sizeof(JavaObject));
    h->objects[handle_index]->as.instance.fields = class_fields;
    h->objects[handle_index]->handle_index = handle_index;
    h->objects[handle_index]->as.instance.clazz = clazz;

    h->next_object_index++;

    return handle_index;
}

uint32_t allocateArray(Heap* h, Thread* active_thread, uint8_t atype, int32_t count) {
    if (h->next_object_index == h->gc_threshold) {
        garbageCollection(h, active_thread);
    }

    if (h->next_object_index == h->max_objects) {
        printLog(FATAL, "Failed to allocate array: out of heap memory (GC issue?)");
        exit(1);
    }

    Frame* f = active_thread->current_frame;
    if (count < 0) {
        printLog(FATAL, "Tried to allocate a <=0 size array");
        exit(1);
    }

    int elem_size_bytes = 0;

    switch (atype) {
        case ARR_BOOLEAN:
        case ARR_CHAR:
        case ARR_BYTE:
            elem_size_bytes = 1;
            break;
        case ARR_SHORT:
            elem_size_bytes = 2;
            break;
        case ARR_FLOAT:
        case ARR_INT:
        case ARR_REFERENCE:
            elem_size_bytes = 4;
            break;
        case ARR_LONG:
        case ARR_DOUBLE:
            elem_size_bytes = 8;
            break;
        default:
            printLog(FATAL, "Unknown arraytype %d on allocation", atype);
            exit(1);
    }

    void* data = calloc(elem_size_bytes, count);
    if (data == NULL) {
        printLog(FATAL, "Could not allocate space for array");
        exit(1);
    }

    uint32_t handle_index = h->free_list[h->free_list_pop];
    h->free_list_pop = (h->free_list_pop + 1) % (h->max_objects - 1);

    h->object_index_table[handle_index] = handle_index;

    h->objects[handle_index] = malloc(sizeof(JavaObject));

    h->objects[handle_index]->as.array.elem_type = atype;
    h->objects[handle_index]->as.array.length = count;
    h->objects[handle_index]->as.array.data = data;

    h->next_object_index++;

    return handle_index;
}

// To know where the string is...
typedef struct {
    int value_slot;
    int count_slot;
    int offset_slot;
    int cached;
} StringLayout;

static StringLayout resolve_string_layout(ClassFile* string_class) {
    StringLayout layout = { -1, -1, -1, 1 };
    for (int i = 0; i < string_class->fields_count; i++) {
        if (string_class->fields[i].access_flags & ACC_STATIC) continue;

        const char* name = cpGetUtf8(string_class, string_class->fields[i].name_index);

        if (strcmp(name, "value") == 0)  layout.value_slot  = i;
        if (strcmp(name, "count") == 0)  layout.count_slot  = i;
        if (strcmp(name, "offset") == 0) layout.offset_slot = i;
    }
    if (layout.value_slot == -1 || layout.count_slot == -1 || layout.offset_slot == -1) {
        printLog(FATAL, "java/lang/String layout doesn't match expected fields — Classpath version mismatch?");
        exit(1);
    }
    return layout;
}

uint32_t createStringObject(const char* utf8_bytes, uint16_t length, Heap* h, Thread* t, ClassFileHashTable* ht) {
    ClassFile* string_class = get_class_file_symbolic("java/lang/String", ht);
    if (string_class == NULL) return 0;

    // the backing char array
    static StringLayout cached_layout = {0, 0, 0, 0};
    if (!cached_layout.cached) cached_layout = resolve_string_layout(string_class);

    uint32_t array_handle = allocateArray(h, t, ARR_CHAR, length);
    JavaObject* array_obj = getObject(array_handle, h);
    memcpy(array_obj->as.array.data, utf8_bytes, length); // or decode, ASCII fast path fine for now

    //  String instance
    uint32_t str_handle = allocateObject(string_class, h, t);
    JavaObject* str_obj = getObject(str_handle, h);

    // I can't ensure it will work if the String implementation uses longs
    // GNU classpath doesn't so, fine
    str_obj->as.instance.fields[cached_layout.value_slot]  = array_handle;
    str_obj->as.instance.fields[cached_layout.count_slot]  = length;
    str_obj->as.instance.fields[cached_layout.offset_slot] = 0;

    return str_handle;
}




// TODO: garbage collection comes WAAAY later. Now it's a pain
int garbageCollection(Heap* h, Thread* active_thread) {
    
}
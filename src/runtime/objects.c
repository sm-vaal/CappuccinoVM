#include "objects.h"
#include "vm.h"
#include "../log.h"

#include <stdlib.h>
#include <string.h>


Heap* allocateHeap(uint32_t max_objects, uint32_t gc_threshold) {
    Heap* h = malloc(sizeof(Heap));
    if (h == NULL) goto heap_oom;

    h->max_objects = max_objects;
    h->gc_threshold = gc_threshold;

    h->free_list_pop = 0;
    h->free_list_push = 0;

    h->free_list = malloc(sizeof(uint32_t) * max_objects);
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

    // SHOULD free and all, but realistically we can just exit when out of memory.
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


// i'm aware that this doesn't really use a fixed-size heap, as each object
// is allocated with stdlib's malloc(), not a common heap.
// We limit the number of objects, NOT the memory usage itself

uint32_t allocateObject(ClassFile* clazz, Heap* h, Thread* active_thread, ClassFileHashTable* ht) {

    if (h->next_object_index >= h->gc_threshold) {
        printLog(INFO, "Performing GC on OBJECT alloc - # objects in heap reached threshold %d", h->gc_threshold);
        garbageCollection(h, active_thread, ht);
        printLog(INFO, "GC done - %d objects in heap", h->next_object_index - 1);
    }

    if (h->next_object_index == h->max_objects) {
        printLog(FATAL, "Failed to allocate object: out of heap memory (GC issue?)");
        exit(1);
    }

    int total_fields = clazz->fields_count + totalAncestorInstanceFields(clazz, ht);
    int32_t* class_fields = calloc(total_fields, sizeof(int32_t));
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

    h->objects[handle_index]->kind = OBJ_INSTANCE;
    h->objects[handle_index]->marked = 0;

    h->next_object_index++;

    return handle_index;
}

uint32_t allocateArray(Heap* h, Thread* active_thread, uint8_t atype, int32_t count, ClassFileHashTable* ht) {
    if (h->next_object_index >= h->gc_threshold) {
        printLog(INFO, "Performing GC on ARRAY alloc - # objects in heap reached threshold %d", h->gc_threshold);
        garbageCollection(h, active_thread, ht);
        printLog(INFO, "GC done - %d objects in heap", h->next_object_index - 1);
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
        case ARR_BYTE:
            elem_size_bytes = 1;
            break;
        case ARR_SHORT:
        case ARR_CHAR:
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
    h->objects[handle_index]->as.array.elem_size_bytes = elem_size_bytes;

    h->objects[handle_index]->kind = OBJ_ARRAY;
    h->objects[handle_index]->marked = 0;
    h->objects[handle_index]->handle_index = handle_index;

    h->next_object_index++;

    return handle_index;
}

// basically, a compressed resolveInstanceField
StringLayout resolveStringLayout(ClassFile* string_class) {
    // TODO: adapt this to allow Object superclass attributes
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
    ClassFile* string_class = getClassFileSymbolic("java/lang/String", ht);
    if (string_class == NULL) return 0;

    // the backing char array
    static StringLayout cached_layout = {0, 0, 0, 0};
    if (!cached_layout.cached) cached_layout = resolveStringLayout(string_class);

    uint32_t array_handle = allocateArray(h, t, ARR_CHAR, length, ht);
    JavaObject* array_obj = getObject(array_handle, h);
    
    // cast the raw void* data to a 16-bit integer pointer
    uint16_t* java_chars = (uint16_t*) array_obj->as.array.data;
    
    // zero-extend each 8-bit C-char into a 16-bit Java utf-16 char
    for (int i = 0; i < length; i++) {
        java_chars[i] = (uint16_t) utf8_bytes[i];
    }

    //  String instance
    uint32_t str_handle = allocateObject(string_class, h, t, ht);
    JavaObject* str_obj = getObject(str_handle, h);

    // I can't ensure it will work if the String implementation uses longs
    // GNU classpath doesn't so, fine
    str_obj->as.instance.fields[cached_layout.value_slot]  = array_handle;
    str_obj->as.instance.fields[cached_layout.count_slot]  = length;
    str_obj->as.instance.fields[cached_layout.offset_slot] = 0;

    printLog(VERBOSE, "String created: %s", utf8_bytes);

    return str_handle;
}


int resolveMethodRef(Frame* f, uint16_t index, ClassFileHashTable* ht, ResolvedMethod* out) {
    cp_info* method_ref = &f->clazz->constant_pool[index];
    cp_info* name_and_type = &f->clazz->constant_pool[method_ref->info.ref_info.name_and_type_index];

    out->name = cpGetUtf8(f->clazz, name_and_type->info.name_and_type_info.name_index);
    out->desc = cpGetUtf8(f->clazz, name_and_type->info.name_and_type_info.descriptor_index);

    cp_info* class_entry = &f->clazz->constant_pool[method_ref->info.ref_info.class_index];
    out->class_name = cpGetUtf8(f->clazz, class_entry->info.class_info.name_index);

    out->class_file = getClassFileSymbolic(out->class_name, ht);
    if (out->class_file == NULL) return -1;

    out->method = NULL;
    for (int i = 0; i < out->class_file->methods_count; i++) {
        const char* check_name = cpGetUtf8(out->class_file, out->class_file->methods[i].name_index);
        const char* check_desc = cpGetUtf8(out->class_file, out->class_file->methods[i].descriptor_index);
        if (strcmp(out->name, check_name) == 0 && strcmp(out->desc, check_desc) == 0) {
            out->method = &out->class_file->methods[i];
            break;
        }
    }
    if (out->method == NULL) return -1;

    out->code = NULL;
    for (int i = 0; i < out->method->attributes_count; i++) {
        out->code = parseCodeAttribute(out->class_file, &out->method->attributes[i]);
        if (out->code != NULL) break;
    }
    if (out->code == NULL) return -1;

    return 0;
}


int resolveVirtualMethod(ClassFile* start, const char* name, const char* desc,
                            ClassFileHashTable* ht, ResolvedMethod* out) {
    ClassFile* current = start;

    while (current != NULL) {
        for (int i = 0; i < current->methods_count; i++) {
            const char* check_name = cpGetUtf8(current, current->methods[i].name_index);
            const char* check_desc = cpGetUtf8(current, current->methods[i].descriptor_index);
            if (strcmp(name, check_name) == 0 && strcmp(desc, check_desc) == 0) {
                out->class_file = current;
                out->method = &current->methods[i];
                out->name = name;
                out->desc = desc;

                // find Code attribute
                out->code = NULL;
                for (int j = 0; j < out->method->attributes_count; j++) {
                    out->code = parseCodeAttribute(current, &out->method->attributes[j]);
                    if (out->code != NULL) break;
                }
                return 0; // may be NULL code if native. caller checks ACC_NATIVE first
            }
        }

        if (current->super_class == 0) break;
        cp_info* super_entry = &current->constant_pool[current->super_class];
        const char* super_name = cpGetUtf8(current, super_entry->info.class_info.name_index);
        current = getClassFileSymbolic(super_name, ht);
        if (current == NULL) return -1;
    }

    return -1;
}


int totalAncestorInstanceFields(ClassFile* clazz, ClassFileHashTable* ht) {
    if (clazz->super_class == 0) return 0; // this class IS Object, or has no resolvable super

    cp_info* super_entry = &clazz->constant_pool[clazz->super_class];
    const char* super_name = cpGetUtf8(clazz, super_entry->info.class_info.name_index);
    ClassFile* super = getClassFileSymbolic(super_name, ht);
    if (super == NULL) return 0; // shouldn't happen if class loaded successfully

    return super->fields_count + totalAncestorInstanceFields(super, ht);
}


int resolveInstanceField(ClassFile* start, const char* name, const char* desc,
                            ClassFileHashTable* ht, ResolvedInstanceField* out) {
    ClassFile* current = start;

    while (current != NULL) {
        for (int i = 0; i < current->fields_count; i++) {
            if (current->fields[i].access_flags & ACC_STATIC) continue;

            const char* check_name = cpGetUtf8(current, current->fields[i].name_index);
            const char* check_desc = cpGetUtf8(current, current->fields[i].descriptor_index);

            if (strcmp(name, check_name) == 0 && strcmp(desc, check_desc) == 0) {
                out->owner = current;
                out->absolute_offset = totalAncestorInstanceFields(current, ht)
                                      + i;
                return 0;
            }
        }

        if (current->super_class == 0) break;
        cp_info* super_entry = &current->constant_pool[current->super_class];
        const char* super_name = cpGetUtf8(current, super_entry->info.class_info.name_index);
        current = getClassFileSymbolic(super_name, ht);
        if (current == NULL) return -1;
    }

    return -1;
}

// Helper for interface instanceof
static int interface_matches(ClassFile* iface, const char* target_name, ClassFileHashTable* ht) {
    cp_info* class_entry = &iface->constant_pool[iface->this_class];
    const char* iface_name = cpGetUtf8(iface, class_entry->info.class_info.name_index);
    if (strcmp(iface_name, target_name) == 0) {
        return 1;
    }
    for (int i = 0; i < iface->interfaces_count; i++) {
        cp_info* super_iface_entry = &iface->constant_pool[iface->interfaces[i]];
        const char* super_iface_name = cpGetUtf8(iface, super_iface_entry->info.class_info.name_index);
        ClassFile* super_iface = getClassFileSymbolic(super_iface_name, ht);
        if (super_iface != NULL && interface_matches(super_iface, target_name, ht)) {
            return 1;
        }
    }
    return 0;
}

int isInstanceOf(ClassFile* source, const char* target_class_name, ClassFileHashTable* ht) {
    ClassFile* current = source;

    while (current != NULL) {
        cp_info* class_entry = &current->constant_pool[current->this_class];
        const char* current_name = cpGetUtf8(current, class_entry->info.class_info.name_index);

        if (strcmp(current_name, target_class_name) == 0) {
            return 1;
        }

        // check every interface this class implements, and anything those interfaces extend
        for (int i = 0; i < current->interfaces_count; i++) {
            cp_info* iface_entry = &current->constant_pool[current->interfaces[i]];
            const char* iface_name = cpGetUtf8(current, iface_entry->info.class_info.name_index);
            ClassFile* iface = getClassFileSymbolic(iface_name, ht);
            if (iface != NULL && interface_matches(iface, target_class_name, ht)) {
                return 1;
            }
        }

        if (current->super_class == 0) {
            break;
        }

        cp_info* super_entry = &current->constant_pool[current->super_class];
        const char* super_name = cpGetUtf8(current, super_entry->info.class_info.name_index);
        current = getClassFileSymbolic(super_name, ht);
    }

    return 0;
}

// Recursive multidimensional array builder
uint32_t allocateMultiArray(Heap* h, Thread* t, ClassFileHashTable* ht, 
                           int32_t* counts, int current_dim, int total_dims, 
                           ArrayElementType innermost_type) {
                           
    int32_t count = counts[current_dim];

    // base case: we reached the deepest dimension. Allocate the actual primitive (or ref) array.
    if (current_dim == total_dims - 1) {
        return allocateArray(h, t, innermost_type, count, ht);
    }

    // recursive tase: we are at an outer dimension. allocate an array of REFERENCES.
    uint32_t arr_handle = allocateArray(h, t, ARR_REFERENCE, count, ht);
    JavaObject* arr_obj = getObject(arr_handle, h);
    uint32_t* arr_data = (uint32_t*) arr_obj->as.array.data;

    // populate every slot of this array with a sub-array
    for (int32_t i = 0; i < count; i++) {
        arr_data[i] = allocateMultiArray(h, t, ht, counts, current_dim + 1, total_dims, innermost_type);
    }

    return arr_handle;
}

ArrayElementType parseArrayType(const char* descriptor) {
    const char* p = descriptor;
    while (*p == '[') p++; // Skip all the brackets
    
    switch (*p) {
        case 'I': return ARR_INT;
        case 'F': return ARR_FLOAT;
        case 'J': return ARR_LONG;
        case 'D': return ARR_DOUBLE;
        case 'B': return ARR_BYTE; // Also booleans
        case 'Z': return ARR_BOOLEAN;
        case 'C': return ARR_CHAR;
        case 'S': return ARR_SHORT;
        case 'L': return ARR_REFERENCE; // Object array
        default:  return ARR_REFERENCE;
    }
}


// GARBAGE COLLECTOR STUFF AHEAD!!!

// Recursively mark an object and everything it transitively references.
//
// Fields and array slots are raw int32s with no per-slot type tag, 
// so any value is treated as a possible reference.
//
// getObject() safely returns NULL for anything that isn't really a handle,
// so this can never crash on a field that's actually just an int/float/etc.
//
// Guarding on obj->marked both breaks reference cycles and avoids re-walking
// the same subtree multiple times.
static void markObject(uint32_t handle, Heap* h, ClassFileHashTable* ht) {
    if (handle == 0) return; // NULL
 
    JavaObject* obj = getObject(handle, h);
    if (obj == NULL) return; // not a real handle
 
    if (obj->marked) return; // already visited
    obj->marked = 1;
    printLog(VERBOSE, "Object with handle %d was marked", handle);
 
    if (obj->kind == OBJ_INSTANCE) {
        int total_fields = obj->as.instance.clazz->fields_count
                          + totalAncestorInstanceFields(obj->as.instance.clazz, ht);
        for (int i = 0; i < total_fields; i++) {
            markObject((uint32_t) obj->as.instance.fields[i], h, ht);
        }
    } else if (obj->kind == OBJ_ARRAY && obj->as.array.elem_type == ARR_REFERENCE) {
        uint32_t* refs = (uint32_t*) obj->as.array.data;
        for (int i = 0; i < obj->as.array.length; i++) {
            markObject(refs[i], h, ht);
        }
    }
}


int garbageCollection(Heap* h, Thread* t, ClassFileHashTable* ht) {
    // NOTE: 
    // the GC can't know if an entry on a frame's operand stack
    // is an object handle or just an int in range [1 - h->max_objects].
    // This is acceptable, as it will just make our GC more conservative
    // while keeping the stack just being of int32s

    // We need to look at the lifetime roots of the VM, which are:
    //  - For the running thread, the local variables / stack entries of each frame
    //  - For each alive reference array object, its references
    //  - Static fields for every loaded class


    // **************
    // ***  MARK  ***
    // **************

    // mark objects held by all frames
    printLog(VERBOSE, "= MARKING OBJECTS IN STACK FRAMES =");
    Frame* curr_frame = t->current_frame;
    while (curr_frame != NULL) {

        // first, stack objects
        for (int i = 0; i < curr_frame->stack_pointer; i++) {
            uint32_t handle = curr_frame->operand_stack[i];
            markObject(handle, h, ht);
        }
 
        // then, local variable objects
        for (int i = 0; i < curr_frame->max_locals; i++) {
            uint32_t handle = curr_frame->local_variables[i];
            markObject(handle, h, ht);
        }

        // finally, go to next (previous) frame
        curr_frame = curr_frame->prev;
    }

    printLog(VERBOSE, "= MARKING OBJECTS IN STATIC CLASSES =");
    for (int i = 0; i < ht->modulo; i++) {
        ClassFileHashTableEntry* e = &ht->table[i];
        if (e == NULL) continue; // no class at this slot
        if (e->cf == NULL || e->str == NULL) continue; // not allocated?
        ClassFile* cf = e->cf;

        // mark all static fields
        for (int j = 0; j < cf->fields_count; j++) {
            int32_t offset = cf->static_value_offsets[j];
            if (offset < 0) continue; // not static
            uint32_t handle = cf->static_values[(uint32_t) offset];
            markObject(handle, h, ht);
        }
    }

    // ***************
    // ***  SWEEP  ***
    // ***************

    int freed_count = 0;

    // handle 0 is reserved for NULL, so we start at 1
    for (uint32_t i = 1; i < h->max_objects; i++) {
        JavaObject* obj = h->objects[i];
        
        // empty slots
        if (obj == NULL) continue; 

        if (obj->marked == 1) {
            // alive: unmark it to reset for the next GC cycle.
            obj->marked = 0;
        } else {
            // time to free:
            
            // internal buffers based on object kind
            if (obj->kind == OBJ_INSTANCE) {
                free(obj->as.instance.fields);
            } else if (obj->kind == OBJ_ARRAY) {
                free(obj->as.array.data);
            }

            // object struct itself
            free(obj);
            
            // clear the slot in the heap
            h->objects[i] = NULL;
            h->object_index_table[i] = 0; 
            
            // push the freed handle back onto the free list queue
            h->free_list[h->free_list_push] = i;
            h->free_list_push = (h->free_list_push + 1) % (h->max_objects - 1);
            
            // decrement total allocated objects counter
            h->next_object_index--;
            freed_count++;
        }
    }
    
    printLog(INFO, "GC Sweep complete. Freed %d objects", freed_count);
    return 0;
}
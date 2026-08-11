#ifndef CAPPUCCINOVM_OBJECTS_H
#define CAPPUCCINOVM_OBJECTS_H

#include <stdint.h>
#include "../class_parser/parsing.h"
#include "structures.h"

typedef enum { OBJ_INSTANCE, OBJ_ARRAY } ObjectKind;

typedef enum {
    ARR_BOOLEAN = 4, ARR_CHAR = 5, ARR_FLOAT = 6, ARR_DOUBLE = 7,
    ARR_BYTE = 8, ARR_SHORT = 9, ARR_INT = 10, ARR_LONG = 11,
    ARR_REFERENCE = 12 // <-- tag for object/array-of-object arrays
} ArrayElementType;

typedef struct JavaObject {
    ObjectKind kind;        // arr or object
    uint32_t handle_index;  // reference to its own handle
    union {
        struct {
            ClassFile* clazz;   
            int32_t* fields;
        } instance;
        struct {
            ArrayElementType elem_type;
            int32_t length;
            int32_t elem_size_bytes;
            void* data;  // raw buffer, width depends on elem_type
        } array;
    } as;
    uint8_t marked; // for garbage collection
} JavaObject;


typedef struct {
    ClassFile* class_file;
    method_info* method;
    code_attribute* code;
    const char* name;
    const char* desc;
    const char* class_name;
} ResolvedMethod;


typedef struct {
    ClassFile* owner;
    int absolute_offset; // to access a field: obj->as.instance.fields[absolute_offset]
} ResolvedInstanceField;


typedef struct {
    uint32_t max_objects;
    uint32_t next_object_index;

    // Number of objects that need to be allocated to call GC()
    uint32_t gc_threshold; 

    // Instead of raw pointers, we use indices in the index table for objects.

    // We store objects in the stack as indices in this table (handles), and the
    // table itself contains the index in the "objects" table.

    // This way we CAN compact the heap without losing the references in the stack.

    // To guarantee O(1) new object allocation, we also need a "free" list (circular)

    uint32_t* object_index_table;

    uint32_t* free_list;     // stores the indices of the index table that are free
    uint32_t free_list_pop;  // where to pop (extract free indices on alloc) next
    uint32_t free_list_push; // where to push (insert free indices on GC) next

    JavaObject** objects;
} Heap;

// basically ResolvedInstanceField for strings
typedef struct {
    int value_slot;
    int count_slot;
    int offset_slot;
    int cached;
} StringLayout;


// Takes:
//      -max_objects: maximum # of objects allowed
//      -gc_threshold: when to execute GC in # objects allocated
// Returns:
//      pointer to the created Heap. Fully allocated in memory
Heap* allocateHeap(uint32_t max_objects, uint32_t gc_threshold);


// Takes:
//      -h: heap to free
// Does:
//      frees the heap and its structures, but
//      NOT the objects inside it
void freeHeap(Heap* h);


// Takes:
//      -handle: index IN THE OBJECT INDEX TABLE, stored in the stack.
//      -h: pointer to the heap the object is in
// Returns: 
//      pointer to the object
//      NULL if not found
JavaObject* getObject(uint32_t handle, Heap* h);


// Takes:
//      -clazz: pointer to the class file of the object
//      -h: pointer to the heap to put it into
//      -active_thread: the current thread, for GC
//      -ht: class file hash table
// Returns:
//      the index (HANDLE) in the object index table of the allocated object
uint32_t allocateObject(ClassFile* clazz, Heap* h, Thread* active_thread, ClassFileHashTable* ht);


// Takes:
//      -h: pointer to the heap to put it into
//      -active_thread: the current thread, for GC
//      -atype: type of array
//      -count: # of elements
//      -ht: class file hash table
// Returns:
//      the index (HANDLE) in the object index table of the allocated object
uint32_t allocateArray(Heap* h, Thread* active_thread, uint8_t atype, int32_t count, ClassFileHashTable* ht);


// Takes:
//      -h: heap ptr
//      -t: thread ptr
//      -ht: hash table ptr
//      -counts: pointer to the size of each array
//      -current_dim: dimension of this one
//      -total_dims: the total dimensions
//      -innermost_type: primitive type of innermost arrays (rest are refs to arrays)
// Returns:
//      Handle to the created array
// Does:
//      Allocate an array of arrays recursively
uint32_t allocateMultiArray(Heap* h, Thread* t, ClassFileHashTable* ht, 
                           int32_t* counts, int current_dim, int total_dims, 
                           ArrayElementType innermost_type);


// Takes:
//      -utf8_bytes: the bytes of the string
//      -length: string length
//      -h: heap to put it into
//      -t: thread it's created in
//      -ht: hash table to load String if not loaded, or don't if it is.
// Returns:
//      handle to the String object created
// Does:
//      Instantiates a String natively, without <clinit>
uint32_t createStringObject(const char* utf8_bytes, uint16_t length, Heap* h, Thread* t, ClassFileHashTable* ht);


// Takes:
//      -f: current frame
//      -index: method cp_info index
//      -ht: class file hash table ptr
//      -out: output for the resolved method
// Returns:
//      0 if successful
//      -1 if not (classfile not found, invalid method, etc)
int resolveMethodRef(Frame* f, uint16_t index, ClassFileHashTable* ht, ResolvedMethod* out);


// Takes:
//      -start: classfile at the bottom of inheritance tree
//      -name: virtual method name
//      -desc: method descriptor
//      -ht: loaded classfile hash table
//      -out: output for resolved method
// Returns:
//      0 if successful
//      -1 if not (classfile not found, invalid method, etc)
// NOTE:
//      CALLER MUST CHECK ACC_NATIVE BEFORE CALLING
int resolveVirtualMethod(ClassFile* start, const char* name, const char* desc,
                            ClassFileHashTable* ht, ResolvedMethod* out);


// Takes:
//      -clazz: class to start looking on
//      -ht: loaded classfiles
// Returns:
//      TOTAL number of instance fields
int totalAncestorInstanceFields(ClassFile* clazz, ClassFileHashTable* ht);


// Takes:
//      -start: classfile at the bottom of inheritance tree
//      -name: virtual method name
//      -desc: method descriptor
//      -ht: loaded classfile hash table
//      -out: output for resolved instance field
// Returns:
//      0 if successful
//      -1 if not (classfile not found, invalid method, etc)
int resolveInstanceField(ClassFile* start, const char* name, const char* desc,
                            ClassFileHashTable* ht, ResolvedInstanceField* out);


// Takes:
//      -string_class: duh
// Returns:
//      a StringLayout struct to properly read strings natively
StringLayout resolveStringLayout(ClassFile* string_class);


// Takes:
//      -source: pointer to classfile to check
//      -target_class_name: class name to compare to (source instanceof target)
//      -ht: class dictionary
// Returns:
//      0 if not instance of
//      1 if instance of
int isInstanceOf(ClassFile* source, const char* target_class_name, ClassFileHashTable* ht);



// Takes:
//      -descriptor: the descriptor string of the array
// Returns:
//      the type, as the ArrayElementType enum
ArrayElementType parseArrayType(const char* descriptor);                    


// Takes:
//      -h: heap to perform GC on
//      -t thread with the lifetime info to GC on
//      -ht: loaded classes hash table
// Returns:
//      0 if done succesfully
//      -1 if not
// Does:
//      compaction, class freeing... basically, anti-allocateObjects
int garbageCollection(Heap* h, Thread* t, ClassFileHashTable* ht);


#endif
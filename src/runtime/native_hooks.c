#include "native_hooks.h"
#include "../log.h"
#include "../class_parser/hash.h"

#include <string.h>
#include <stdio.h>
#include <stdlib.h>

// TODO: change this approach to a hash table or something with O(1) lookup

// this is a terrible way of dispatching, but it's readable, so, stays for now

// I could even set a NativeHook* field in the methods to make dispatch even faster

typedef struct {
    const char* class_name;
    const char* m_name;
    const char* m_desc;
    int (*methodFunc)(Thread*, Heap*, ClassFileHashTable*); // function to hook on method call
} NativeHook;

int arraycopy(Thread* t, Heap* h, ClassFileHashTable* ht);
int _print(Thread* t, Heap* h, ClassFileHashTable* ht);
int _read(Thread* t, Heap* h, ClassFileHashTable* ht);
int getPrimitiveClass(Thread* t, Heap* h, ClassFileHashTable* ht);
int preInit(Thread* t, Heap* h, ClassFileHashTable* ht);
int fillInStackTrace(Thread* t, Heap* h, ClassFileHashTable* ht);

int runNative(const char* class_name, const char* m_name, const char* m_desc, 
             Thread* t, Heap* h, ClassFileHashTable* ht) {

    static const NativeHook hooks[] = {
        {"java/lang/VMSystem",               "arraycopy",         "(Ljava/lang/Object;ILjava/lang/Object;II)V",       arraycopy},
        {"VMnatives",                        "_print",            "(Ljava/lang/String;)V",                            _print},
        {"VMnatives",                        "_read",             "(I)Ljava/lang/String;",                            _read},
        {"java/lang/VMClassLoader",          "getPrimitiveClass", "(C)Ljava/lang/Class;",                             getPrimitiveClass},
        {"gnu/classpath/VMSystemProperties", "preInit",           "(Ljava/util/Properties;)V",                        preInit},
        {"java/lang/VMThrowable",            "fillInStackTrace",  "(Ljava/lang/Throwable;)Ljava/lang/VMThrowable;",   fillInStackTrace}
    };  

    int native_status = -1;

    for (int i = 0; i < sizeof(hooks) / sizeof(NativeHook); i++) {
        if (strcmp(class_name, hooks[i].class_name) == 0) 
            if (strcmp(m_name, hooks[i].m_name) == 0)
                if (strcmp(m_desc, hooks[i].m_desc) == 0) {
                    printLog(INFO, "Hooked %s %s.%s to native", class_name, m_name, m_desc);
                    native_status = hooks[i].methodFunc(t, h, ht);
        }
    }

    return native_status;
}

int arraycopy(Thread* t, Heap* h, ClassFileHashTable* ht) {
    int32_t  length     = pop(t->current_frame);
    int32_t  dst_pos    = pop(t->current_frame);
    uint32_t dst_handle = pop(t->current_frame);
    int32_t  src_pos    = pop(t->current_frame);
    uint32_t src_handle = pop(t->current_frame);
    
    if (src_handle == 0 || dst_handle == 0) {
        printLog(FATAL, "arraycopy: NullPointerException");
        return -1; // TODO: proper exceptions here
    }

    JavaObject* src = getObject(src_handle, h);
    JavaObject* dst = getObject(dst_handle, h);

    if (src->as.array.elem_type != dst->as.array.elem_type) {
        printLog(FATAL, "System.arraycopy: ArrayStoreException (Type mismatch)");
        return -1;
    }

    if (src_pos < 0 || dst_pos < 0 || length < 0 ||
        src_pos + length > src->as.array.length ||
        dst_pos + length > dst->as.array.length) {
        printLog(FATAL, "System.arraycopy: IndexOutOfBoundsException");
        return -1;
    }

    int size = src->as.array.elem_size_bytes;
    
    // cast the void* data to byte pointers so we can do accurate pointer math
    uint8_t* src_bytes = (uint8_t*) src->as.array.data;
    uint8_t* dst_bytes = (uint8_t*) dst->as.array.data;

    memmove(
        dst_bytes + (dst_pos * size), 
        src_bytes + (src_pos * size), 
        length * size
    );
    
    return 0;
}

// this is a temporary custom placeholder until I can initialize System properly
int _print(Thread* t, Heap* h, ClassFileHashTable* ht) {
    uint32_t str_handle = pop(t->current_frame);

    if (str_handle == 0) {
        printf("(null)");
        return 0;
    } 

    JavaObject* str = getObject(str_handle, h);

    StringLayout str_lay = resolve_string_layout(str->as.instance.clazz);
    JavaObject* str_arr = getObject(str->as.instance.fields[str_lay.value_slot], h);
    
    char* str_ptr = str_arr->as.array.data;

    uint16_t* chars = (uint16_t*) str_arr->as.array.data;
    
    for (int i = 0; i < str_arr->as.array.length; i++) {
        putchar((char) chars[i]); 
    }
    
    return 0;
}

// Same with this
int _read(Thread* t, Heap* h, ClassFileHashTable* ht) {
    int32_t len = pop(t->current_frame);

    char* chars = calloc(len, sizeof(char));
    if (chars == NULL) {
        printLog(FATAL, "Failed to allocate buffer for terminal read");
        exit(1);
    }

    if (chars != fgets(chars, len, stdin)) {
        printLog(WARNING, "fgets() failed in _read hook. String may be garbage");
    }

    chars[strcspn(chars, "\r\n")] = 0;

    uint32_t string_handle = createStringObject(chars, strlen(chars), h, t, ht);

    push(t->current_frame, string_handle);

    free(chars);

    return 0;
}

int getPrimitiveClass(Thread* t, Heap* h, ClassFileHashTable* ht) {
    uint32_t type_char = pop(t->current_frame);

    // TODO: allocate a java/lang/Class object
    // for now, returning null works
    push(t->current_frame, 0);
    return 0;
}

int preInit(Thread* t, Heap* h, ClassFileHashTable* ht) {
    // TODO: actually do the preInit
    printLog(WARNING, "preInit is just a placeholder, did nothing!!!");
    return 0;
}

// for now, does literally nothing
int fillInStackTrace(Thread* t, Heap* h, ClassFileHashTable* ht) {
    return 0;
}
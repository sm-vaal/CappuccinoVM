#include "native_hooks.h"
#include "../log.h"
#include "../class_parser/hash.h"
#include "vm.h"

#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

// UNIX stuff for files
#include <sys/stat.h>

// TODO: change this approach to a hash table or something with O(1) lookup

// this is a terrible way of dispatching, but it's readable, so, stays for now

// I could even set a NativeHook* field in the methods to make dispatch even faster,
// as a form of cache

typedef struct {
    const char* class_name;
    const char* m_name;
    const char* m_desc;
    int (*methodFunc)(Thread*, Heap*, ClassFileHashTable*); // function to hook on method call
} NativeHook;

// TODO: maybe move this into their own .c/.h files
int arraycopy(Thread* t, Heap* h, ClassFileHashTable* ht);
int _print(Thread* t, Heap* h, ClassFileHashTable* ht);
int _read(Thread* t, Heap* h, ClassFileHashTable* ht);
int getPrimitiveClass(Thread* t, Heap* h, ClassFileHashTable* ht);
int preInit(Thread* t, Heap* h, ClassFileHashTable* ht);
int fillInStackTrace(Thread* t, Heap* h, ClassFileHashTable* ht);
int clone(Thread* t, Heap* h, ClassFileHashTable* ht);
int getClassContext(Thread* t, Heap* h, ClassFileHashTable* ht);
int getClassLoader(Thread* t, Heap* h, ClassFileHashTable* ht);
int mapLibraryName(Thread* t, Heap* h, ClassFileHashTable* ht);
int nativeLoad(Thread* t, Heap* h, ClassFileHashTable* ht);
int initIDs(Thread* t, Heap* h, ClassFileHashTable* ht);
int stdin_fd(Thread* t, Heap* h, ClassFileHashTable* ht);
int stdout_fd(Thread* t, Heap* h, ClassFileHashTable* ht);
int stderr_fd(Thread* t, Heap* h, ClassFileHashTable* ht);
int isDirectory(Thread* t, Heap* h, ClassFileHashTable* ht);
int exists(Thread* t, Heap* h, ClassFileHashTable* ht);
int getClass(Thread* t, Heap* h, ClassFileHashTable* ht);
int identityHashCode(Thread* t, Heap* h, ClassFileHashTable* ht);
int currentThread(Thread* t, Heap* h, ClassFileHashTable* ht);
int getName(Thread* t, Heap* h, ClassFileHashTable* ht);
int forName(Thread* t, Heap* h, ClassFileHashTable* ht);
int getDeclaredConstructors(Thread* t, Heap* h, ClassFileHashTable* ht);
int _write(Thread* t, Heap* h, ClassFileHashTable* ht);


int runNative(const char* class_name, const char* m_name, const char* m_desc, 
             Thread* t, Heap* h, ClassFileHashTable* ht) {

    static const NativeHook hooks[] = {
        {"java/lang/VMSystem",               "arraycopy",                  "(Ljava/lang/Object;ILjava/lang/Object;II)V",                     arraycopy},
        {"VMnatives",                        "_print",                     "(Ljava/lang/String;)V",                                           _print},
        {"VMnatives",                        "_read",                      "(I)Ljava/lang/String;",                                          _read},
        {"java/lang/VMClassLoader",          "getPrimitiveClass",          "(C)Ljava/lang/Class;",                                           getPrimitiveClass},
        {"gnu/classpath/VMSystemProperties", "preInit",                    "(Ljava/util/Properties;)V",                                      preInit},
        {"java/lang/VMThrowable",            "fillInStackTrace",           "(Ljava/lang/Throwable;)Ljava/lang/VMThrowable;",                 fillInStackTrace},
        {"java/lang/VMObject",               "clone",                      "(Ljava/lang/Cloneable;)Ljava/lang/Object;",                      clone},
        {"gnu/classpath/VMStackWalker",      "getClassContext",            "()[Ljava/lang/Class;",                                           getClassContext},
        {"gnu/classpath/VMStackWalker",      "getClassLoader",             "(Ljava/lang/Class;)Ljava/lang/ClassLoader;",                     getClassLoader},
        {"java/lang/VMRuntime",              "mapLibraryName",             "(Ljava/lang/String;)Ljava/lang/String;",                         mapLibraryName},
        {"java/lang/VMRuntime",              "nativeLoad",                 "(Ljava/lang/String;Ljava/lang/ClassLoader;)I",                   nativeLoad},
        {"gnu/java/nio/VMChannel",           "initIDs",                    "()V",                                                            initIDs},
        {"gnu/java/nio/VMChannel",           "stdin_fd",                   "()I",                                                            stdin_fd},
        {"java/io/VMFile",                   "isDirectory",                "(Ljava/lang/String;)Z",                                          isDirectory}, 
        {"java/io/VMFile",                   "exists",                     "(Ljava/lang/String;)Z",                                          exists},
        {"java/lang/VMObject",               "getClass",                   "(Ljava/lang/Object;)Ljava/lang/Class;",                          getClass},
        {"java/lang/VMSystem",               "identityHashCode",           "(Ljava/lang/Object;)I",                                          identityHashCode},
        {"java/lang/VMThread",               "currentThread",              "()Ljava/lang/Thread;",                                           currentThread},
        {"java/lang/VMClass",                "getName",                    "(Ljava/lang/Class;)Ljava/lang/String;",                          getName},
        {"java/lang/VMClass",                "forName",                    "(Ljava/lang/String;ZLjava/lang/ClassLoader;)Ljava/lang/Class;",  forName},
        {"java/lang/VMClass",                "getDeclaredConstructors",    "(Ljava/lang/Class;Z)[Ljava/lang/reflect/Constructor;",           getDeclaredConstructors},
        {"gnu/java/nio/VMChannel",           "stdout_fd",                  "()I",                                                            stdout_fd},
        {"gnu/java/nio/VMChannel",           "stderr_fd",                  "()I",                                                            stderr_fd},
        {"gnu/java/nio/VMChannel",           "write",                      "(ILjava/nio/ByteBuffer;)I",                                      _write}
    };  

    int native_status = -1;

    for (int i = 0; i < sizeof(hooks) / sizeof(NativeHook); i++) {
        if (strcmp(m_name, hooks[i].m_name) == 0) 
            if (strcmp(class_name, hooks[i].class_name) == 0)
                if (strcmp(m_desc, hooks[i].m_desc) == 0) {
                    printLog(INFO, "Hooked %s %s.%s to native", class_name, m_name, m_desc);
                    native_status = hooks[i].methodFunc(t, h, ht);
                    return native_status;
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
        return -1; // TODO: proper exceptions in natives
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

// this is a temporary custom native until I can initialize all I/O properly
int _print(Thread* t, Heap* h, ClassFileHashTable* ht) {
    uint32_t str_handle = pop(t->current_frame);

    if (str_handle == 0) {
        printf("(null)");
        return 0;
    } 

    JavaObject* str = getObject(str_handle, h);

    StringLayout str_lay = resolveStringLayout(str->as.instance.clazz);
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
        return 1;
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
    char type_char_conv = type_char * 0xFF;

    ClassFile* type_cf;
    const char* type_class_name;

    switch (type_char) {
        case 'Z':
            type_class_name = "java/lang/Boolean";
            break;
        case 'C':
            type_class_name = "java/lang/Character";
            break;
        case 'D':
            type_class_name = "java/lang/Double";
            break;
        case 'F':
            type_class_name = "java/lang/Float";
            break;
        case 'I': 
            type_class_name = "java/lang/Integer";
            break;
        case 'J': 
            type_class_name = "java/lang/Long";
            break;
        case 'S': 
            type_class_name = "java/lang/Short";
            break;
        case 'V': 
            type_class_name = "java/lang/Void";
            break;
        default:
            printLog(FATAL, "Unknown class char '%c' on getPrimitiveClass() native", type_char);
            return 1;
    }

    type_cf = getClassFileSymbolic(type_class_name, ht);

    ClassFile* class_cf = getClassFileSymbolic("java/lang/Class", ht);
    uint32_t class_obj_handle = allocateObject(class_cf, h, t, ht);
    JavaObject* class_obj = getObject(class_obj_handle, h);
    int32_t vmdata_index = findObjectField(class_cf, "vmdata");
    if (vmdata_index == -1) {
        printLog(FATAL, "VMDATA not found in Class class");
        return 1;
    }
    class_obj->as.instance.fields[vmdata_index] = createStringObject(type_class_name, strlen(type_class_name), h, t, ht);
    
    push(t->current_frame, class_obj_handle);
    return 0;
}

// Helper to make preInit easier.
// Calls bytecode method Properties.setProperty(String, String) to populate
int insert_property(Thread* t, Heap* h, ClassFileHashTable* ht,
                     uint32_t properties_handle, const char* key, const char* val) {

    JavaObject* properties_obj = getObject(properties_handle, h);
    if (properties_obj == NULL || properties_obj->kind != OBJ_INSTANCE) {
        printLog(FATAL, "insert_property: properties_handle %u is not a valid object", properties_handle);
        return 1;
    }
    ClassFile* properties_class = properties_obj->as.instance.clazz;

    uint32_t key_handle = createStringObject(key, (uint16_t) strlen(key), h, t, ht);
    uint32_t val_handle = createStringObject(val, (uint16_t) strlen(val), h, t, ht);

    ResolvedMethod rm;
    if (resolveVirtualMethod(properties_class, "setProperty",
            "(Ljava/lang/String;Ljava/lang/String;)Ljava/lang/Object;", ht, &rm) != 0) {
        printLog(FATAL, "insert_property: setProperty(String,String) not found on Properties or its superclasses");
        return 1;
    }

    if (rm.method->access_flags & ACC_NATIVE) {
        // Not expected for Properties.setProperty in a normal classpath,
        // so rather than guess at wiring that up, fail loudly.
        printLog(FATAL, "insert_property: setProperty resolved to a native method, not supported here");
        return 1;
    }

    if (rm.code == NULL) {
        printLog(FATAL, "insert_property: setProperty has no Code attribute");
        return 1;
    }

    Frame* call_frame = createFrame(rm.class_file, rm.code, rm.method->name_index);
    call_frame->local_variables[0] = properties_handle; // this
    call_frame->local_variables[1] = key_handle;
    call_frame->local_variables[2] = val_handle;

    int target_depth = t->frame_depth; // depth we want to be back at when done

    if (pushFrame(t, call_frame) != 0) {
        printLog(FATAL, "insert_property: stack overflow pushing setProperty frame");
        freeFrame(call_frame);
        return 1;
    }

    // placeholder, should NOT be used
    Exception e = {
        .backtrace_depth = 0,
        .backtrace = malloc(2048 * sizeof(StackTraceElement))
    };

    // Drive the VM until our call (and anything it transitively calls, incl.
    // any <clinit> frames the VM pushes along the way) unwinds back down to
    // where we started.
    int status = 0;
    while (status == 0 && t->frame_depth > target_depth) {
        // printThread(t);
        status = stepThread(t, &e, h, ht);
        // printLog(WARNING, "== RUNNING VM INSIDE NATIVE CALL ==");   
        
    }

    if (status == 1) {
        printLog(WARNING, "insert_property: setProperty(\"%s\", \"%s\") threw an uncaught exception", key, val);
        printException(&e);
        return 1;
    }
    if (status != 0) { // -1 (VM fatal) or 2 (thread ended, shouldn't happen)
        printLog(FATAL, "insert_property: VM halted unexpectedly while running setProperty (status %d)", status);
        return 1;
    }

    pop(t->current_frame); // stuff only works like this for some reason. oops
    free(e.backtrace);
    
    return 0;
}

// TODO: make this use real runtime info, not placeholders
int preInit(Thread* t, Heap* h, ClassFileHashTable* ht) {
    uint32_t properties_object_handle = pop(t->current_frame);
    if (properties_object_handle == 0) {
        printLog(FATAL, "preInit FAILED: unable to find Properties object");
        return 1;
    }

    insert_property(t, h, ht, properties_object_handle, "java.version",                  "1.6.0");
    insert_property(t, h, ht, properties_object_handle, "java.vendor",                   "sm-vaal");
    insert_property(t, h, ht, properties_object_handle, "java.vendor.url",               "http://localhost");
    insert_property(t, h, ht, properties_object_handle, "java.home",                     "/usr/lib/jvm");
    insert_property(t, h, ht, properties_object_handle, "java.vm.specification.version", "1.0.0");
    insert_property(t, h, ht, properties_object_handle, "java.vm.specification.vendor",  "sm-vaal");
    insert_property(t, h, ht, properties_object_handle, "java.vm.specification.name",    "CappucinoVM");
    insert_property(t, h, ht, properties_object_handle, "java.vm.version",               "1.0.0");
    insert_property(t, h, ht, properties_object_handle, "java.vm.vendor",                "sm-vaal");
    insert_property(t, h, ht, properties_object_handle, "java.vm.name",                  "CappuccinoVM");
    insert_property(t, h, ht, properties_object_handle, "java.specification.version",    "1.0.0");
    insert_property(t, h, ht, properties_object_handle, "java.specification.vendor",     "sm-vaal");
    insert_property(t, h, ht, properties_object_handle, "java.specification.name",       "Java SE 6");
    insert_property(t, h, ht, properties_object_handle, "java.class.version",            "52");
    insert_property(t, h, ht, properties_object_handle, "java.class.path",               "gnu_classpath/");
    insert_property(t, h, ht, properties_object_handle, "java.library.path",             "gnu_classpath/");
    insert_property(t, h, ht, properties_object_handle, "java.io.tmpdir",                "/usr/lib/jvm/tmp");
    insert_property(t, h, ht, properties_object_handle, "java.compiler",                 "Pure_interpreted_goodness");
    insert_property(t, h, ht, properties_object_handle, "os.name",                       "TempleOS");
    insert_property(t, h, ht, properties_object_handle, "os.arch",                       "arm64");
    insert_property(t, h, ht, properties_object_handle, "os.version",                    "6.14.1");
    insert_property(t, h, ht, properties_object_handle, "file.separator",                "/");
    insert_property(t, h, ht, properties_object_handle, "path.separator",                ":");
    insert_property(t, h, ht, properties_object_handle, "line.separator",                "\n");
    insert_property(t, h, ht, properties_object_handle, "user.dir",                      ".");
    insert_property(t, h, ht, properties_object_handle, "gnu.cpu.endian",                "little");

    insert_property(t, h, ht, properties_object_handle, "file.encoding",                 "UTF-8");
    insert_property(t, h, ht, properties_object_handle, "java.boot.class.path",          "gnu_classpath/");
    
    printLog(INFO, "preInit done successfully!");
    return 0;
}

// for now, does literally nothing
int fillInStackTrace(Thread* t, Heap* h, ClassFileHashTable* ht) {
    return 0;
}

int clone(Thread* t, Heap* h, ClassFileHashTable* ht) {
    // We only peek at the stack, because if creating the new object 
    // triggers GC, we could technically sweep the one to clone. 
    if (t->current_frame->stack_pointer - 1 < 0) {
        printLog(FATAL, "Tried to peek into empty stack on Object.clone()");
        return 1;
    }
    uint32_t to_clone_handle = t->current_frame->operand_stack[t->current_frame->stack_pointer - 1];

    JavaObject* to_clone_object = getObject(to_clone_handle, h);

    if (to_clone_object == NULL) {
        printLog(FATAL, "Tried to clone null object");
        return 1;
    }

    uint32_t new_object_handle = 0;
    JavaObject* new_object = NULL;

    if (to_clone_object->kind == OBJ_INSTANCE) {
        new_object_handle = allocateObject(to_clone_object->as.instance.clazz, h, t, ht); 
        new_object = getObject(new_object_handle, h);
        // copy attributes
        memcpy(new_object->as.instance.fields, to_clone_object->as.instance.fields,
             totalAncestorInstanceFields(new_object->as.instance.clazz, ht) * sizeof(uint32_t));
    } else {
        new_object_handle = allocateArray(h, t, to_clone_object->as.array.elem_type, 
                                                to_clone_object->as.array.length, ht);
        new_object = getObject(new_object_handle, h);
        // copy values
        memcpy(new_object->as.array.data, to_clone_object->as.array.data, 
            to_clone_object->as.array.elem_size_bytes * to_clone_object->as.array.length);
    }
    pop(t->current_frame); // remove the old reference (not removed earlier, just peeked)
    push(t->current_frame, new_object_handle);
    return 0;
}


int getClassContext(Thread* t, Heap* h, ClassFileHashTable* ht) {
    ClassFile* class_classfile = getClassFileSymbolic("java/lang/Class", ht);
    if (class_classfile == NULL) {
        printLog(FATAL, "getClassContext: couldn't get java/lang/Class classfile");
        return 1;
    }

    uint32_t class_array_handle = allocateArray(h, t, ARR_REFERENCE, t->frame_depth, ht);
    JavaObject* class_array = getObject(class_array_handle, h);

    Frame* current_frame = t->current_frame;
    uint32_t arr_index = 0;
    while (current_frame != NULL) {
        uint32_t class_object_handle = allocateObject(class_classfile, h, t, ht);
        JavaObject* class_object = getObject(class_object_handle, h);

        ClassFile* current_frame_classfile = current_frame->clazz;

        // TODO: copy the current_frame's classfile stuff to the object properly
        // FOR NOW, for booting, we can literally return a placeholder empty object with its name in vmdata.
        // It's just a parameter for another native loadLibrary() method. As we 
        // have no real JNI, we just don't load it and intercept native calls here

        int32_t vmdata_index = findObjectField(class_classfile, "vmdata");
        if (vmdata_index == -1) {
            printLog(FATAL, "Could not find 'vmdata' field in 'Class' class");
            return 1;
        }

        class_object->as.instance.fields[vmdata_index] = createStringObject("", strlen(""), h, t, ht);


        ((uint32_t*)class_array->as.array.data)[arr_index] = class_object_handle;
        arr_index++;
        current_frame = current_frame->prev;
    }

    push(t->current_frame, class_array_handle);

    return 0;
}

int getClassLoader(Thread* t, Heap* h, ClassFileHashTable* ht) {
    pop(t->current_frame); // remove the Class object arg
    push(t->current_frame, 0); // null works for bootstrap
    return 0;
}

int mapLibraryName(Thread* t, Heap* h, ClassFileHashTable* ht) {
    pop(t->current_frame);
    const char* placeholder = "placeholder_lib_name_JNI_NOT_IMPLEMENTED";
    uint32_t str_handle = createStringObject(placeholder, strlen(placeholder), h, t, ht);
    push(t->current_frame, str_handle);
    return 0;
}

int nativeLoad(Thread* t, Heap* h, ClassFileHashTable* ht) {
    // nonzero: loaded successfully (totally not spoofed)
    pop(t->current_frame);
    push(t->current_frame, 1);
    return 0;
}

int initIDs(Thread* t, Heap* h, ClassFileHashTable* ht) {
    // Takes no arg, returns nothing. Should initialize some VM stuff but for now no clue. 
    // No docs in gnu_classpath/vm/reference/gnu/java/nio/VMChannel.java other than it being native
    return 0;
}

int stdin_fd(Thread* t, Heap* h, ClassFileHashTable* ht) {
    // returns an int: POSIX stdin file descriptor = 0
    push(t->current_frame, 0);
    return 0;
}

int stdout_fd(Thread* t, Heap* h, ClassFileHashTable* ht) {
    // in POSIX systems, 1
    push(t->current_frame, 1);
    return 0;
}

int stderr_fd(Thread* t, Heap* h, ClassFileHashTable* ht) {
    // in POSIX systems, 2
    push(t->current_frame, 2);
    return 0;
}

int isDirectory(Thread* t, Heap* h, ClassFileHashTable* ht) {
    JavaObject* str_obj = getObject(pop(t->current_frame), h);

    if (str_obj == NULL) {
        printLog(FATAL, "isDirectory: tried to check null string");
        return 1;
    }
    
    if (str_obj->kind != OBJ_INSTANCE) {
        printLog(FATAL, "isDirectory: tried to check array object");
        return 1;
    }

    StringLayout sl = resolveStringLayout(str_obj->as.instance.clazz);
    JavaObject* str_arr = getObject(str_obj->as.instance.fields[sl.value_slot], h);

    // no VLAs thank you
    char* ascii_tmp_buf = calloc(str_arr->as.array.length + 1, sizeof(char));
    uint16_t* utf16_chars = (uint16_t*) str_arr->as.array.data;

    
    // from utf-16 to ascii
    for (int i = 0; i < str_obj->as.instance.fields[sl.count_slot]; i++) {
        memcpy(&ascii_tmp_buf[i], &utf16_chars[i], sizeof(char));
    }

    struct stat st;

    if (stat(ascii_tmp_buf, &st) != 0) {
        printLog(FATAL, "Couldn't stat() at path %s", ascii_tmp_buf);
        return 1;
    }

    free(ascii_tmp_buf);

    push(t->current_frame, S_ISDIR(st.st_mode));

    return 0;
}

int exists(Thread* t, Heap* h, ClassFileHashTable* ht) {
     JavaObject* str_obj = getObject(pop(t->current_frame), h);

    if (str_obj == NULL) {
        printLog(FATAL, "isDirectory: tried to check null string");
        return 1;
    }
    
    if (str_obj->kind != OBJ_INSTANCE) {
        printLog(FATAL, "isDirectory: tried to check array object");
        return 1;
    }

    StringLayout sl = resolveStringLayout(str_obj->as.instance.clazz);
    JavaObject* str_arr = getObject(str_obj->as.instance.fields[sl.value_slot], h);

    char* ascii_tmp_buf = calloc(str_arr->as.array.length + 1, sizeof(char));
    uint16_t* utf16_chars = (uint16_t*) str_arr->as.array.data;

    // from utf-16 to ascii
    for (int i = 0; i < str_obj->as.instance.fields[sl.count_slot]; i++) {
        memcpy(&ascii_tmp_buf[i], &utf16_chars[i], sizeof(char));
    }    
    ascii_tmp_buf[str_obj->as.instance.fields[sl.count_slot]] = '\0';
    struct stat st;
    int file_exists = stat(ascii_tmp_buf, &st);
    push(t->current_frame, file_exists ? 0 : 1);
    
    printLog(INFO, "CHECKED IF FILE %s EXISTS. RESULT: %d", ascii_tmp_buf, !file_exists);

    free(ascii_tmp_buf);

    return 0;
}

int getClass(Thread* t, Heap* h, ClassFileHashTable* ht) {
    uint32_t obj_handle = pop(t->current_frame);
    JavaObject* obj = getObject(obj_handle, h);

    ClassFile* class_classfile = getClassFileSymbolic("java/lang/Class", ht);
    if (class_classfile == NULL) {
        printLog(FATAL, "getClass: couldn't get java/lang/Class classfile");
        return 1;
    }
    
    // TODO: properly populate this with the class it is
    uint32_t class_object_handle = allocateObject(class_classfile, h, t, ht);
    JavaObject* class_object = getObject(class_object_handle, h);

    int32_t vmdata_index = findObjectField(class_classfile, "vmdata");

    if (vmdata_index == -1) {
        printLog(FATAL, "Could not find 'vmdata' field in 'Class' class");
        return 1;
    }

    cp_info* class_name_cp_info = &obj->as.instance.clazz->constant_pool[obj->as.instance.clazz->this_class];

    const char* class_name = cpGetUtf8(obj->as.instance.clazz, class_name_cp_info->info.class_info.name_index);

    class_object->as.instance.fields[vmdata_index] = createStringObject(class_name, strlen(class_name), h, t, ht);

    push(t->current_frame, class_object_handle);
    return 0;
}

int identityHashCode(Thread* t, Heap* h, ClassFileHashTable* ht) {
    uint32_t obj_handle = pop(t->current_frame);
    JavaObject* obj = getObject(obj_handle, h);

    // per JVM spec, hashcode for an object should be unique and constant during its lifetime.
    // A way to do it is to just get the pointer to the object's data: unique and constant!
    // It CAN break, as once an object is swept, the same pointer may be assigned to
    // another's data. Fine enough for now
    // TODO: improve this. Maybe a random number for each object that is stored in 
    // a cache on generation, then always retreived from there.

    uint32_t hash_code;
    if (obj->kind == OBJ_INSTANCE) {
        hash_code = (uint64_t)obj->as.instance.fields & 0xFFFFFFFF;
    } else {
        hash_code = (uint64_t)obj->as.array.data & 0xFFFFFFFF;
    }

    push(t->current_frame, hash_code);
    return 0;
}

int currentThread(Thread* t, Heap* h, ClassFileHashTable* ht) {
    static uint32_t thread_obj_handle = 0;
    if (thread_obj_handle != 0) {
        push(t->current_frame, thread_obj_handle);
        return 0;
    }

    ClassFile* thread_classfile = getClassFileSymbolic("java/lang/Thread", ht);
    if (thread_classfile == NULL) {
        printLog(FATAL, "currentThread: couldn't get java/lang/Thread classfile");
        return 1;
    }
    thread_obj_handle = allocateObject(thread_classfile, h, t, ht);

    // TODO: populate the thread object properly. for now, we can do the BARE minimum: 
    int32_t locals_index = -1;

    for (int i = 0; i < thread_classfile->fields_count; i++) {
        if (thread_classfile->fields[i].access_flags & ACC_STATIC) continue;
        const char* name = cpGetUtf8(thread_classfile, thread_classfile->fields[i].name_index);
        if (strcmp(name, "locals") == 0) locals_index = i;
    }

    if (locals_index == -1) {
        printLog(FATAL, "Could not find 'locals' field in Thread class");
        return 1;
    }

    // create and populate ThreadLocalMap 'locals' object {
    ClassFile* thread_local_map_classfile = getClassFileSymbolic("java/lang/ThreadLocalMap", ht);
    if (thread_local_map_classfile == NULL) {
        printLog(FATAL, "getClass: couldn't get java/lang/ThreadLocalMap classfile");
        return 1;
    }

    int32_t entries_index = -1;
    for (int i = 0; i < thread_local_map_classfile->fields_count; i++) {
        if (thread_local_map_classfile->fields[i].access_flags & ACC_STATIC) continue;
        const char* name = cpGetUtf8(thread_local_map_classfile, thread_local_map_classfile->fields[i].name_index);
        if (strcmp(name, "entries") == 0) entries_index = i;
    }

    if (entries_index == -1) {
        printLog(FATAL, "Could not find 'entries' field in Thread class");
        return 1;
    }
    

    uint32_t entries_arr_handle = allocateArray(h, t, ARR_REFERENCE, 16, ht);
    JavaObject* entries_arr = getObject(entries_arr_handle, h);
    
    uint32_t locals_object_handle = allocateObject(thread_local_map_classfile, h, t, ht);
    JavaObject* locals_object = getObject(locals_object_handle, h);
    locals_object->as.instance.fields[entries_index] = entries_arr_handle;

    JavaObject* thread_obj = getObject(thread_obj_handle, h);
    thread_obj->as.instance.fields[locals_index] = locals_object_handle;

    push(t->current_frame, thread_obj_handle);
    return 0;
}

int getName(Thread* t, Heap* h, ClassFileHashTable* ht) {
    uint32_t class_object_handle = pop(t->current_frame);
    JavaObject* class_object = getObject(class_object_handle, h);

    ClassFile* class_classfile = class_object->as.instance.clazz;

    int32_t vmdata_index = findObjectField(class_classfile, "vmdata");

    if (vmdata_index == -1) {
        printLog(FATAL, "Could not find 'vmdata' field in 'Class' class");
        return 1;
    }

    uint32_t str_handle = class_object->as.instance.fields[vmdata_index];

    push(t->current_frame, str_handle);
    return 0;
}

int forName(Thread* t, Heap* h, ClassFileHashTable* ht) {
    uint32_t class_loader_handle = pop(t->current_frame); // useless
    uint32_t string_handle = pop(t->current_frame);

    ClassFile* class_classfile = getClassFileSymbolic("java/lang/Class", ht);
    if (class_classfile == NULL) {
        printLog(FATAL, "forName: couldn't get java/lang/Class classfile");
        return 1;
    }
    
    // TODO: properly populate this with the class it is
    uint32_t class_object_handle = allocateObject(class_classfile, h, t, ht);
    JavaObject* class_object = getObject(class_object_handle, h);

    int32_t vmdata_index = findObjectField(class_classfile, "vmdata");

    if (vmdata_index == -1) {
        printLog(FATAL, "Could not find 'vmdata' field in 'Class' class");
        return 1;
    }

    //cp_info* class_name_cp_info = &obj->as.instance.clazz->constant_pool[obj->as.instance.clazz->this_class];
    //const char* class_name = cpGetUtf8(obj->as.instance.clazz, class_name_cp_info->info.class_info.name_index);
    //class_object->as.instance.fields[vmdata_index] = createStringObject(class_name, strlen(class_name), h, t, ht);

    class_object->as.instance.fields[vmdata_index] = createStringObject("TEST", strlen("TEST"), h, t, ht);
    push(t->current_frame, class_object_handle);

    return 0;   
    
}

int getDeclaredConstructors(Thread* t, Heap* h, ClassFileHashTable* ht) {
    uint32_t class_obj_handle = pop(t->current_frame);

    ClassFile* constructor_classfile = getClassFileSymbolic("java/lang/reflect/Constructor", ht);
    if (constructor_classfile == NULL) {
        printLog(FATAL, "getDeclaredConstructors: couldn't get java/lang/reflect/Constructor classfile");
        return -1;
    }
    
    uint32_t constructor_object_handle = allocateObject(constructor_classfile, h, t, ht);
    JavaObject* constructor_object = getObject(constructor_object_handle, h);

    /*
    int32_t vmdata_index = -1;
    
    for (int i = 0; i < constructor_classfile->fields_count; i++) {
        if (constructor_classfile->fields[i].access_flags & ACC_STATIC) continue;
        const char* name = cpGetUtf8(constructor_classfile, constructor_classfile->fields[i].name_index);
        if (strcmp(name, "vmdata") == 0) vmdata_index = i;
    }

    if (vmdata_index == -1) {
        printLog(FATAL, "Could not find 'vmdata' field in 'Class' class");
        return 1;
    }
    */

    uint32_t constructor_arr_handle = allocateArray(h, t, ARR_REFERENCE, 1, ht);
    JavaObject* arr_obj = getObject(constructor_arr_handle, h);
    *(uint32_t*)arr_obj->as.array.data = constructor_object_handle;

    push(t->current_frame, constructor_arr_handle);
    return 0;
}

int _write(Thread* t, Heap* h, ClassFileHashTable* ht) {
    uint32_t byte_buffer_handle = pop(t->current_frame);
    JavaObject* byte_buffer = getObject(byte_buffer_handle, h);

    uint32_t file_desc = pop(t->current_frame);

    int32_t byte_arr_handle_index, array_offset_index;

    // find relevant fields
    ResolvedInstanceField rf;
    int status = resolveInstanceField(byte_buffer->as.instance.clazz, "backing_buffer", "[B", ht, &rf);
    if (status == 0) {
        byte_arr_handle_index = rf.absolute_offset;
    } else {
        printLog(FATAL, "_write(): couldn't find backing_buffer for ByteBuffer"); 
        return 1;
    }
    status = resolveInstanceField(byte_buffer->as.instance.clazz, "array_offset", "I", ht, &rf);
    if (status == 0) {
        array_offset_index = rf.absolute_offset;
    } else { 
        printLog(FATAL, "_write(): couldn't find array_offset for ByteBuffer"); 
        return 1;
    }

    uint32_t byte_arr_handle = byte_buffer->as.instance.fields[byte_arr_handle_index];
    int32_t array_offset = byte_buffer->as.instance.fields[array_offset_index];
    JavaObject* byte_arr = getObject(byte_arr_handle, h);
    if (byte_arr == NULL) {
        printLog(FATAL, "Could not find object 'byte_arr' in ByteBuffer or it's NULL");
        return 1;
    }

    // write the bytes to the specified FD
    int32_t written_bytes = (int32_t)
        write(file_desc, &((char*)byte_arr->as.array.data)[array_offset], (size_t)byte_arr->as.array.length - array_offset);

    push(t->current_frame, written_bytes);
    return 0;
}
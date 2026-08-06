#include "vm.h"
#include "../log.h"
#include "native_hooks.h"


#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <math.h>

// MACRO FOR <CLINIT>:
#define CHECK_AND_INITIALIZE_CLASS(target_class_file)                           \
    do {                                                                        \
        if ((target_class_file)->init_state == CLASS_UNINITIALIZED) {           \
            (target_class_file)->init_state = CLASS_INITIALIZING;               \
            Frame* clinit_frame = try_prepare_clinit(target_class_file);        \
            if (clinit_frame != NULL) {                                         \
                pushFrame(t, clinit_frame);                                     \
                return 0;                                                       \
            } else {                                                            \
                (target_class_file)->init_state = CLASS_INITIALIZED;            \
            }                                                                   \
        }                                                                       \
    } while (0)



// for calling and allat
// parses strings like "(Ljava/lang/String;II)V" and returns 3
int count_arguments(const char* descriptor) {
    if (descriptor == NULL || descriptor[0] != '(') return 0;

    int count = 0;
    const char* p = descriptor + 1; // skip '('

    while (*p != ')') {
        // skip array dimensions, e.g. [[I or [Ljava/lang/String;
        while (*p == '[') p++;

        if (*p == 'L') {
            // reference type: skip until ';'
            while (*p != ';') p++;
            p++; // skip the ';' itself
        } else {
            // primitive: single char (I, J, F, D, Z, B, C, S)
            p++;
        }
        count++;
    }

    return count;
}


// finds <clinit> in target_class_file and prepares an execution frame if present.
// returns a new Frame* if <clinit> is found and has bytecode, otherwise NULL.
Frame* try_prepare_clinit(ClassFile* target_class_file) {
    method_info* clinit_method = NULL;

    // look for the <clinit> method signature
    for (int i = 0; i < target_class_file->methods_count; i++) {
        const char* m_name = cpGetUtf8(target_class_file, target_class_file->methods[i].name_index);
        const char* m_desc = cpGetUtf8(target_class_file, target_class_file->methods[i].descriptor_index);
        
        if (strcmp(m_name, "<clinit>") == 0 && strcmp(m_desc, "()V") == 0) {
            clinit_method = &target_class_file->methods[i];
            break;
        }
    }

    // it may not have one
    if (clinit_method == NULL) {
        return NULL;
    }

    // parse code attribute block
    code_attribute* clinit_code = NULL;
    for (int i = 0; i < clinit_method->attributes_count; i++) {
        clinit_code = parseCodeAttribute(target_class_file, &clinit_method->attributes[i]);
        if (clinit_code != NULL) {
            break;
        }
    }

    if (clinit_code == NULL) {
        return NULL; // abstract/native
    }

    return createFrame(target_class_file, clinit_code, clinit_method->name_index);
}


// oh boy this is gonna be ugly
int stepThread(Thread* t, Exception* e, Heap* h, ClassFileHashTable* ht) {
    // we run the current frame (duh)
    Frame* f = t->current_frame;

    if (f == NULL) {
        printLog(INFO, "Thread has finished! nothing pending in the stack");
        return 2;
    }
    
    // if it didn't return at the end of the method
    // we BURN.IT.DOWN. (should not happen)
    if (f->pc >= f->code_length) {
        printLog(FATAL, "PC overran bytecode length");
        return -1;
    }

    uint8_t op = f->code[f->pc];

    // NOTE: I use the same labels for a few opcodes because I don't
    // enforce strict typing for variables (everyting is an int32)
    // so pushing a float or an int is equal. Same with doubles and longs.
    static void* dispatch_table[] = {
        [0 ... 255] = &&unimplemented, 

        [0x00] = &&nop,         [0x01] = &&aconst_null,
        [0x02] = &&iconst_m1,   [0x03] = &&iconst_0,
        [0x04] = &&iconst_1,    [0x05] = &&iconst_2,
        [0x06] = &&iconst_3,    [0x07] = &&iconst_4,
        [0x08] = &&iconst_5,    [0x09] = &&lconst_0,
        [0x0A] = &&lconst_1,    [0x0B] = &&fconst_0,  
        [0x0C] = &&fconst_1,    [0x0D] = &&fconst_2,
        [0x0E] = &&dconst_0,    [0x0F] = &&dconst_1,
        
        [0x10] = &&bipush,      [0x11] = &&sipush,
        [0x12] = &&ldc,         [0x13] = &&ldc_w,
        [0x14] = &&ldc2_w,      [0x15] = &&iload,
        [0x16] = &&lload,       [0x17] = &&iload, // fload works like iload
        [0x18] = &&lload,       [0x19] = &&aload, // dload works like lload
        [0x1A] = &&iload_0,     [0x1B] = &&iload_1,
        [0x1C] = &&iload_2,     [0x1D] = &&iload_3,
        [0x1E] = &&lload_0,     [0x1F] = &&iload_1,

        [0x20] = &&lload_2,     [0x21] = &&lload_3,
        [0x22] = &&iload_0,     [0x23] = &&iload_1, // floats work like ints
        [0x24] = &&iload_2,     [0x25] = &&iload_3,
        [0x26] = &&lload_0,     [0x27] = &&lload_1,
        [0x28] = &&lload_2,     [0x29] = &&lload_3, // doubles work like longs
        [0x2A] = &&aload_0,     [0x2B] = &&aload_1,
        [0x2C] = &&aload_2,     [0x2D] = &&aload_3,
        [0x2E] = &&iaload,      [0x2F] = &&laload,

        [0x30] = &&faload,      [0x31] = &&daload,
        [0x32] = &&aaload,      [0x33] = &&baload,  
        [0x34] = &&caload,      [0x35] = &&saload,
        [0x36] = &&istore,      [0x37] = &&lstore,
        [0x38] = &&istore,      [0x39] = &&lstore, // float=int, double=long
        [0x3A] = &&astore,      [0x3B] = &&istore_0,
        [0x3C] = &&istore_1,    [0x3D] = &&istore_2,
        [0x3E] = &&istore_3,    [0x3F] = &&lstore_0,

        [0x40] = &&lstore_1,    [0x41] = &&lstore_2,
        [0x42] = &&lstore_3,    [0x43] = &&istore_0,   
        [0x44] = &&istore_1,    [0x45] = &&istore_2, // floats work like ints
        [0x46] = &&istore_3,    [0x47] = &&lstore_0,
        [0x48] = &&lstore_1,    [0x49] = &&lstore_2,
        [0x4A] = &&lstore_3,    [0x4B] = &&astore_0,   
        [0x4C] = &&astore_1,    [0x4D] = &&astore_2,   
        [0x4E] = &&astore_3,    [0x4F] = &&iastore,

        [0x50] = &&lastore,     [0x51] = &&fastore,
        [0x52] = &&dastore,     [0x53] = &&aastore,
        [0x57] = &&pop,
        [0x59] = &&dup,
        [0x5A] = &&dup_x1,
        [0x5F] = &&swap,

        [0x60] = &&iadd,

        [0x64] = &&isub, 

        [0x68] = &&imul,

        [0x6A] = &&fmul,

        [0x6C] = &&idiv,

        [0x70] = &&irem,

        [0x78] = &&ishl,      [0x7A] = &&ishr,
                              [0x7C] = &&iushr, 
                              [0x7E] = &&iand,
        [0x80] = &&ior,
        [0x82] = &&ixor,
        [0x84] = &&iinc,
        [0x86] = &&i2f,
        [0x8B] = &&f2i,

        [0x91] = &&i2b,       [0x92] = &&i2c,
        [0x93] = &&i2s,
        [0x95] = &&fcmpl,     [0x96] = &&fcmpg,

        [0x99] = &&ifeq,      [0x9A] = &&ifne,
        [0x9B] = &&iflt,      [0x9C] = &&ifge,
        [0x9D] = &&ifgt,      [0x9E] = &&ifle,
        [0x9F] = &&if_icmpeq, 
        
        [0xA0] = &&if_icmpne, [0xA1] = &&if_icmplt, 
        [0xA2] = &&if_icmpge, [0xA3] = &&if_icmpgt, 
        [0xA4] = &&if_icmple, [0xA5] = &&if_acmpeq, 
        [0xA6] = &&if_acmpne, [0xA7] = &&_goto,

        [0xAC] = &&ireturn,

        [0xB0] = &&areturn,       [0xB1] = &&_return,
        [0xB2] = &&getstatic,     [0xB3] = &&putstatic,
        [0xB4] = &&getfield,      [0xB5] = &&putfield,
        [0xB6] = &&invokevirtual, [0xB7] = &&invokespecial,
        [0xB8] = &&invokestatic,

        [0xBB] = &&new,           [0xBC] = &&newarray,
        [0xBD] = &&anewarray,     [0xBE] = &&arraylength,

        [0xC0] = &&checkcast,     [0xC1] = &&instanceof, 
        [0xC7] = &&ifnonnull
    };

    goto *dispatch_table[op];

    // 00
    nop:
        f->pc++;
        return 0;

    // 01
    aconst_null:
        push(f, 0);
        f->pc += 1;
        return 0;


    // 02
    iconst_m1:
        push(f, -1);
        f->pc++;
        return 0;

    // 03
    iconst_0:
        push(f, 0);
        f->pc++;
        return 0;

    // 04
    iconst_1:
        push(f, 1);
        f->pc++;
        return 0;

    // 05
    iconst_2:
        push(f, 2);
        f->pc++;
        return 0;

    // 06
    iconst_3:
        push(f, 3);
        f->pc++;
        return 0;

    // 07
    iconst_4:
        push(f, 4);
        f->pc++;
        return 0;

    // 08
    iconst_5:
        push(f, 5);
        f->pc++;
        return 0;

    // 09
    lconst_1: {
        int64_t val = 1L;
        // NOTE: I ALWAYS PUSH LOW, THEN HIGH, SO POP IS IN REVERSE!!!
        push(f, val & 0xFFFFFFFF);
        push(f, val >> 32 & 0xFFFFFFFF);
        f->pc++;
        return 0;
    }

    // 0a
    lconst_0: {
        int64_t val = 0L;
        push(f, val & 0xFFFFFFFF);
        push(f, val >> 32 & 0xFFFFFFFF);
        f->pc++;
        return 0;
    }

    // 0b
    fconst_0: {
        float val = 0.0f;
        uint32_t bits;
        memcpy(&bits, &val, sizeof(float)); // because.
        push(f, bits);
        f->pc++;
        return 0;
    }

    // 0c
    fconst_1: {
        float val = 1.0f;
        uint32_t bits;
        memcpy(&bits, &val, sizeof(float));
        push(f, bits);
        f->pc++;
        return 0;
    }

    // 0d
    fconst_2: {
        float val = 2.0f;
        uint32_t bits;
        memcpy(&bits, &val, sizeof(float));
        push(f, bits);
        f->pc++;
        return 0;
    }

    // 0e
    dconst_0: {
        double val = 0;
        uint64_t bits;
        memcpy(&bits, &val, sizeof(bits));

        push(f, (uint32_t)(bits & 0xFFFFFFFFULL));
        push(f, (uint32_t)(bits >> 32));
        f->pc++;
        return 0;
    }    

    // 0f
    dconst_1: {
        double val = 1.0;
        // NOTE: this is done due to C's strict aliasing rules
        // at -O2 or -O3 using pointer cast may break (it's UB)
        uint64_t bits;
        memcpy(&bits, &val, sizeof(bits));

        push(f, (uint32_t)(bits & 0xFFFFFFFFULL));
        push(f, (uint32_t)(bits >> 32));
        f->pc++;
        return 0;
    }

    // 10
    bipush: {
        int8_t val = (int8_t) f->code[f->pc + 1];
        push(f, val);
        f->pc += 2; // opcode + operand
        return 0;
    }

    // 11 
    sipush: {
        int16_t val = (int16_t) ((f->code[f->pc + 1] << 8) | f->code[f->pc + 2]);
        push(f, (int32_t) val);
        f->pc += 3;
        return 0;
    }

    // 12
    ldc: {
        uint8_t index = f->code[f->pc + 1]; 
        
        cp_info* entry = &f->clazz->constant_pool[index];

        if (entry->tag == CONSTANT_Integer) {
            push(f, entry->info.integer_info.bytes);
        } 
        else if (entry->tag == CONSTANT_Float) {
            push(f, entry->info.float_info.bytes);
        } 
        else if (entry->tag == CONSTANT_String) {
            const char* str_val = cpGetUtf8(f->clazz, entry->info.string_info.string_index);

            uint32_t str_handle = createStringObject(str_val, strlen(str_val), h, t, ht);

            push(f, str_handle);
        } 

        else {
            printLog(FATAL, "ldc: Unsupported constant pool tag %d", entry->tag);
            return -1;
        }

        f->pc += 2;
        return 0;
    }

    // 13
    ldc_w: {
        uint16_t index = (f->code[f->pc + 1] << 8) | f->code[f->pc + 2];
        
        cp_info* entry = &f->clazz->constant_pool[index];

        if (entry->tag == CONSTANT_Integer) {
            push(f, entry->info.integer_info.bytes);
        } 
        else if (entry->tag == CONSTANT_Float) {
            push(f, entry->info.float_info.bytes);
        } 
        else if (entry->tag == CONSTANT_String) {
            const char* str_val = cpGetUtf8(f->clazz, entry->info.string_info.string_index);

            uint32_t str_handle = createStringObject(str_val, strlen(str_val), h, t, ht);

            push(f, str_handle);
        } 

        else {
            printLog(FATAL, "ldc_w: Unsupported constant pool tag %d", entry->tag);
            return -1;
        }

        f->pc += 3;
        return 0;
    }

    // 14
    ldc2_w: {
        uint16_t index = (f->code[f->pc + 1] << 8) | f->code[f->pc + 2];
        
        cp_info* entry = &f->clazz->constant_pool[index];

        if (entry->tag == CONSTANT_Double) {
            push(f, entry->info.double_info.low_bytes);
            push(f, entry->info.double_info.high_bytes);
        } 
        else if (entry->tag == CONSTANT_Long) {
            push(f, entry->info.long_info.low_bytes);
            push(f, entry->info.long_info.high_bytes);
        }
        else {
            printLog(FATAL, "ldc2_w: Unsupported constant pool tag %d", entry->tag);
            return -1;
        }

        f->pc += 3;
        return 0;
    }

    // 15
    iload: {
        uint8_t index = f->code[f->pc + 1];
        push(f, f->local_variables[index]);
        f->pc += 2;
        return 0;
    }

    // 16
    lload: {
        // THANKFULLY the java compiler stores longs/doubles as 2 ints in locals
        uint8_t index = f->code[f->pc + 1];
        if (index + 1 == f->max_locals) {
            printLog(FATAL, "LLOAD: Tried to access u4 local as u8");
            return -1;
        }
        uint32_t high_bytes = f->local_variables[index];
        uint32_t low_bytes = f->local_variables[index + 1];
        push(f, low_bytes);
        push(f, high_bytes);
        f->pc += 2;
        return 0;
    }

    // 19
    aload: {
        uint8_t index = f->code[f->pc + 1];
        push(f, f->local_variables[index]);
        f->pc += 2;
        return 0;
    }

    // 1a
    iload_0:
        push(f, f->local_variables[0]);
        f->pc++;
        return 0;

    // 1b
    iload_1:
        push(f, f->local_variables[1]);
        f->pc++;
        return 0;

    // 1c
    iload_2:
        push(f, f->local_variables[2]);
        f->pc++;
        return 0;

    // 1d
    iload_3:
        push(f, f->local_variables[3]);
        f->pc++;
        return 0;

    // 1e
    lload_0: {
        uint8_t index = 0;
        if (index + 1 == f->max_locals) {
            printLog(FATAL, "LLOAD_0: Tried to access LAST u4 local as u8");
            return -1;
        }
        uint32_t high_bytes = f->local_variables[index];
        uint32_t low_bytes = f->local_variables[index + 1];
        push(f, low_bytes);
        push(f, high_bytes);
        f->pc ++;
        return 0;
    }

    // 1f
    lload_1: {
        uint8_t index = 1;
        if (index + 1 == f->max_locals) {
            printLog(FATAL, "LLOAD_1: Tried to access LAST u4 local as u8");
            return -1;
        }
        uint32_t high_bytes = f->local_variables[index];
        uint32_t low_bytes = f->local_variables[index + 1];
        push(f, low_bytes);
        push(f, high_bytes);
        f->pc ++;
        return 0;
    }

    // 20
    lload_2: {
        uint8_t index = 2;
        if (index + 1 == f->max_locals) {
            printLog(FATAL, "LLOAD_2: Tried to access LAST u4 local as u8");
            return -1;
        }
        uint32_t high_bytes = f->local_variables[index];
        uint32_t low_bytes = f->local_variables[index + 1];
        push(f, low_bytes);
        push(f, high_bytes);
        f->pc ++;
        return 0;
    }

    // 21
    lload_3: {
        uint8_t index = 3;
        if (index + 1 == f->max_locals) {
            printLog(FATAL, "LLOAD_3: Tried to access LAST u4 local as u8");
            return -1;
        }
        uint32_t high_bytes = f->local_variables[index];
        uint32_t low_bytes = f->local_variables[index + 1];
        push(f, low_bytes);
        push(f, high_bytes);
        f->pc ++;
        return 0;
    }

    // 2a
    aload_0: 
        push(f, f->local_variables[0]);
        f->pc++;
        return 0;

    // 2b
    aload_1: 
        push(f, f->local_variables[1]);
        f->pc++;
        return 0;

    // 2c
    aload_2: 
        push(f, f->local_variables[2]);
        f->pc++;
        return 0;

    // 2d
    aload_3: 
        push(f, f->local_variables[3]);
        f->pc++;
        return 0;

    // 2e
    iaload: {
        int32_t index = pop(f);
        uint32_t arr_handle = pop(f);

        if (arr_handle == 0) {
            raiseException(t, e, "NullPointerException", "Dereferenced null array");
            return 1;
        }

        JavaObject* array_object = getObject(arr_handle, h);

        if (array_object->kind != OBJ_ARRAY) {
            printLog(FATAL, "Tried to load from non-array object");
            exit(1);
        }
        if (array_object->as.array.elem_type != ARR_INT) {
            printLog(FATAL, "Tried to iaload from non-int-array");
            exit(1);
        }
        if (array_object->as.array.length <= index || index < 0) {
            raiseException(t, e, "ArrayIndexOutOfBoundsException", "on iaload");
            return 1;
        }
        
        uint32_t* arr_vals = (uint32_t*) array_object->as.array.data;

        push(f, arr_vals[index]);

        f->pc ++;
        return 0;    
    }

    // 2f
    laload: {
        int32_t index = pop(f);
        uint32_t arr_handle = pop(f);

        if (arr_handle == 0) {
            raiseException(t, e, "NullPointerException", "Dereferenced null array");
            return 1;
        }

        JavaObject* array_object = getObject(arr_handle, h);

        if (array_object->kind != OBJ_ARRAY) {
            printLog(FATAL, "Tried to load from non-array object");
            exit(1);
        }
        if (array_object->as.array.elem_type != ARR_LONG) {
            printLog(FATAL, "Tried to laload from non-long-array");
            exit(1);
        }
        if (array_object->as.array.length <= index || index < 0) {
            raiseException(t, e, "ArrayIndexOutOfBoundsException", "on laload");
            return 1;
        }
        
        uint32_t* arr_vals = (uint32_t*) array_object->as.array.data;

        push(f, arr_vals[index * 2]);
        push(f, arr_vals[(index * 2) + 1]);

        f->pc ++;
        return 0;    
    }

    // 30
    faload: {
        int32_t index = pop(f);
        uint32_t arr_handle = pop(f);

        if (arr_handle == 0) {
            raiseException(t, e, "NullPointerException", "Dereferenced null array");
            return 1;
        }

        JavaObject* array_object = getObject(arr_handle, h);

        if (array_object->kind != OBJ_ARRAY) {
            printLog(FATAL, "Tried to load from non-array object");
            exit(1);
        }
        if (array_object->as.array.elem_type != ARR_FLOAT) {
            printLog(FATAL, "Tried to faload from non-float-array");
            exit(1);
        }
        if (array_object->as.array.length <= index || index < 0) {
            raiseException(t, e, "ArrayIndexOutOfBoundsException", "on faload");
            return 1;
        }
        
        uint32_t* arr_vals = (uint32_t*) array_object->as.array.data;

        push(f, arr_vals[index]);
        f->pc ++;
        return 0;    
    }

    // 31
    daload: {
        int32_t index = pop(f);
        uint32_t arr_handle = pop(f);

        if (arr_handle == 0) {
            raiseException(t, e, "NullPointerException", "Dereferenced null array");
            return 1;
        }

        JavaObject* array_object = getObject(arr_handle, h);

        if (array_object->kind != OBJ_ARRAY) {
            printLog(FATAL, "Tried to load from non-array object");
            exit(1);
        }
        if (array_object->as.array.elem_type != ARR_DOUBLE) {
            printLog(FATAL, "Tried to daload from non-double-array");
            exit(1);
        }
        if (array_object->as.array.length <= index || index < 0) {
            raiseException(t, e, "ArrayIndexOutOfBoundsException", "on daload");
            return 1;
        }
        
        uint32_t* arr_vals = (uint32_t*) array_object->as.array.data;

        push(f, arr_vals[index * 2]);
        push(f, arr_vals[(index * 2) + 1]);

        f->pc ++;
        return 0;    
    }

    // 32
    aaload: {
        int32_t index = pop(f);
        uint32_t arr_handle = pop(f);

        if (arr_handle == 0) {
            raiseException(t, e, "NullPointerException", "AALOAD ON NULL");
            return 1;
        }

        JavaObject* arr_object = getObject(arr_handle, h);

        if (arr_object->kind != OBJ_ARRAY || arr_object->as.array.elem_type != ARR_REFERENCE) {
            printLog(FATAL, "Tried to AALOAD from a non-refarray object - kind: %d - elemtype: %d", 
                    arr_object->kind, arr_object->as.array.elem_type);
            exit(1);
        }

        if (arr_object->as.array.length < index) {
            raiseException(t, e, "ArrayIndexOutOfBoundsException", "Index out of bounds for char array access");
            printLog(WARNING, "OOB index for exception = %d", index);
            f->pc++;
            return 1;
        }

        uint32_t* arr_objs = (uint32_t*) arr_object->as.array.data;

        uint32_t elem = arr_objs[index];

        push(f, elem);
        f->pc++;
        return 0;
    }

    // 33
    baload:{
        int32_t index = pop(f);
        uint32_t arr_handle = pop(f);

        if (arr_handle == 0) {
            raiseException(t, e, "NullPointerException", "Dereferenced null array");
            return 1;
        }

        JavaObject* array_object = getObject(arr_handle, h);

        if (array_object->kind != OBJ_ARRAY) {
            printLog(FATAL, "Tried to load from non-array object");
            exit(1);
        }
        if (array_object->as.array.elem_type != ARR_CHAR && 
            array_object->as.array.elem_type != ARR_BOOLEAN) {
            printLog(FATAL, "Tried to baload from non-boolean/char-array");
            exit(1);
        }
        if (array_object->as.array.length <= index || index < 0) {
            raiseException(t, e, "ArrayIndexOutOfBoundsException", "on baload");
            return 1;
        }
        
        uint32_t* arr_vals = (uint32_t*) array_object->as.array.data;

        push(f, arr_vals[index]);
        f->pc ++;
        return 0;    
    }

    // 34
    caload: {
        int32_t index = pop(f);
        uint32_t arr_handle = pop(f);

        if (arr_handle == 0) {
            raiseException(t, e, "NullPointerException", "AALOAD ON NULL");
            return 1;
        }

        JavaObject* arr_object = getObject(arr_handle, h);

        if (arr_object->kind != OBJ_ARRAY || arr_object->as.array.elem_type != ARR_CHAR) {
            printLog(FATAL, "Tried to CALOAD from a non-chararray object");
            exit(1);
        }

        if (arr_object->as.array.length < index) {
            raiseException(t, e, "ArrayIndexOutOfBoundsException", "Index out of bounds for char array access");
            printLog(WARNING, "Index was %d", index);
            f->pc++;
            return 1;
        }

        uint16_t* arr_chars = (uint16_t*) arr_object->as.array.data;

        uint16_t elem = arr_chars[index];

        push(f, elem);
        f->pc++;
        return 0;
    }

    // 35
    saload: {
        int32_t index = pop(f);
        uint32_t arr_handle = pop(f);

        if (arr_handle == 0) {
            raiseException(t, e, "NullPointerException", "Dereferenced null array");
            return 1;
        }

        JavaObject* array_object = getObject(arr_handle, h);

        if (array_object->kind != OBJ_ARRAY) {
            printLog(FATAL, "Tried to load from non-array object");
            exit(1);
        }
        if (array_object->as.array.elem_type != ARR_SHORT) {
            printLog(FATAL, "Tried to iaload from non-short-array");
            exit(1);
        }
        if (array_object->as.array.length <= index || index < 0) {
            raiseException(t, e, "ArrayIndexOutOfBoundsException", "on saload");
            return 1;
        }
        
        uint32_t* arr_vals = (uint32_t*) array_object->as.array.data;

        push(f, arr_vals[index]);

        f->pc ++;
        return 0;    
    }

    // 36
    istore: {
        uint8_t index = f->code[f->pc + 1];
        f->local_variables[index] = pop(f);
        f->pc += 2;
        return 0;
    }

    // 37
    lstore: {
        uint8_t index = f->code[f->pc + 1];
        if (index + 1 == f->max_locals) {
            printLog(FATAL, "LSTORE: Tried to store u8 local as u4");
            return -1;
        }
        uint32_t high_bytes = pop(f);
        uint32_t low_bytes  = pop(f);
        f->local_variables[index] = high_bytes;
        f->local_variables[index + 1] = low_bytes;

        f->pc += 2;
        return 0;
    }

    // 38
    fstore: {
        uint8_t index = f->code[f->pc + 1];
        f->local_variables[index] = pop(f);
        f->pc += 2;
        return 0;
    }

    // 3a
    astore:{
        uint8_t index = f->code[f->pc + 1];
        f->local_variables[index] = pop(f);
        f->pc += 2;
        return 0;
    }

    // 3b
    istore_0:
        f->local_variables[0] = pop(f);
        f->pc ++;
        return 0;

    // 3c
    istore_1:
        f->local_variables[1] = pop(f);
        f->pc ++;
        return 0;

    // 3d
    istore_2:
        f->local_variables[2] = pop(f);
        f->pc ++;
        return 0;

    // 3e
    istore_3:
        f->local_variables[3] = pop(f);
        f->pc ++;
        return 0;

    // 3f
    lstore_0: {
        uint8_t index = 0;
        if (index + 1 == f->max_locals) {
            printLog(FATAL, "LSTORE_0: Tried to store u8 local as u4");
            return -1;
        }
        uint32_t high_bytes =  pop(f);
        uint32_t low_bytes = pop(f);
        f->local_variables[index] = high_bytes;
        f->local_variables[index + 1] = low_bytes;

        f->pc ++;
        return 0;
    }

    // 40
    lstore_1: {
        uint8_t index = 1;
        if (index + 1 == f->max_locals) {
            printLog(FATAL, "LSTORE_1: Tried to store u8 local as u4");
            return -1;
        }
        uint32_t high_bytes =  pop(f);
        uint32_t low_bytes = pop(f);
        f->local_variables[index] = high_bytes;
        f->local_variables[index + 1] = low_bytes;

        f->pc ++;
        return 0;
    }

    // 41
    lstore_2: {
        uint8_t index = 2;
        if (index + 1 == f->max_locals) {
            printLog(FATAL, "LSTORE_2: Tried to store u8 local as u4");
            return -1;
        }
        uint32_t high_bytes =  pop(f);
        uint32_t low_bytes = pop(f);
        f->local_variables[index] = high_bytes;
        f->local_variables[index + 1] = low_bytes;

        f->pc ++;
        return 0;
    }

    // 42
    lstore_3: {
        uint8_t index = 3;
        if (index + 1 == f->max_locals) {
            printLog(FATAL, "LSTORE_3: Tried to store u8 local as u4");
            return -1;
        }
        uint32_t high_bytes =  pop(f);
        uint32_t low_bytes = pop(f);
        f->local_variables[index] = high_bytes;
        f->local_variables[index + 1] = low_bytes;

        f->pc ++;
        return 0;
    }

    // 4b
    astore_0:
        f->local_variables[0] = pop(f);
        f->pc ++;
        return 0;
    
    // 4c
    astore_1:
        f->local_variables[1] = pop(f);
        f->pc ++;
        return 0;

    // 4d
    astore_2:
        f->local_variables[2] = pop(f);
        f->pc ++;
        return 0;

    // 4e
    astore_3:
        f->local_variables[3] = pop(f);
        f->pc ++;
        return 0;

    // 4f
    iastore: {
        int32_t value = pop(f);
        int32_t index = pop(f);
        uint32_t arr_handle = pop(f);

        if (arr_handle == 0) {
            raiseException(t, e, "NullPointerException", "Dereferenced null array");
            return 1;
        }

        JavaObject* array_object = getObject(arr_handle, h);

        if (array_object->kind != OBJ_ARRAY) {
            printLog(FATAL, "Tried to store into non-array object");
            exit(1);
        }
        if (array_object->as.array.elem_type != ARR_INT) {
            printLog(FATAL, "Tried to aastore into non-int-array");
            exit(1);
        }
        if (array_object->as.array.length <= index) {
            raiseException(t, e, "ArrayIndexOutOfBoundsException", "on iastore");
            return 1;
        }
        
        uint32_t* arr_handles = (uint32_t*) array_object->as.array.data;

        arr_handles[index] = value;

        f->pc ++;
        return 0;    
    }

    // 50
    lastore: {
        uint32_t value_hi = pop(f);
        uint32_t value_low = pop(f);

        int32_t index = pop(f);
        uint32_t arr_handle = pop(f);

        if (arr_handle == 0) {
            raiseException(t, e, "NullPointerException", "Dereferenced null array");
            return 1;
        }

        JavaObject* array_object = getObject(arr_handle, h);

        if (array_object->kind != OBJ_ARRAY) {
            printLog(FATAL, "Tried to store into non-array object");
            exit(1);
        }
        if (array_object->as.array.elem_type != ARR_LONG) {
            printLog(FATAL, "Tried to lastore into non-long-array");
            exit(1);
        }
        if (array_object->as.array.length <= index) {
            raiseException(t, e, "ArrayIndexOutOfBoundsException", "on lastore");
            return 1;
        }
        
        uint32_t* arr_vals = (uint32_t*) array_object->as.array.data;

        arr_vals[index * 2] = value_low;
        arr_vals[(index * 2) + 1] = value_hi;

        f->pc ++;
        return 0;    
    }

    // 51
    fastore: {
        int32_t value = pop(f);
        int32_t index = pop(f);
        uint32_t arr_handle = pop(f);

        if (arr_handle == 0) {
            raiseException(t, e, "NullPointerException", "Dereferenced null array");
            return 1;
        }

        JavaObject* array_object = getObject(arr_handle, h);

        if (array_object->kind != OBJ_ARRAY) {
            printLog(FATAL, "Tried to store into non-array object");
            exit(1);
        }
        if (array_object->as.array.elem_type != ARR_FLOAT) {
            printLog(FATAL, "Tried to aastore into non-float-array");
            exit(1);
        }
        if (array_object->as.array.length <= index) {
            raiseException(t, e, "ArrayIndexOutOfBoundsException", "on fastore");
            return 1;
        }
        
        uint32_t* arr_vals = (uint32_t*) array_object->as.array.data;

        arr_vals[index] = value;

        f->pc ++;
        return 0;    
    }

    // 52
    dastore: {
        uint32_t value_hi = pop(f);
        uint32_t value_low = pop(f);

        int32_t index = pop(f);
        uint32_t arr_handle = pop(f);

        if (arr_handle == 0) {
            raiseException(t, e, "NullPointerException", "Dereferenced null array");
            return 1;
        }

        JavaObject* array_object = getObject(arr_handle, h);

        if (array_object->kind != OBJ_ARRAY) {
            printLog(FATAL, "Tried to store into non-array object");
            exit(1);
        }
        if (array_object->as.array.elem_type != ARR_DOUBLE) {
            printLog(FATAL, "Tried to dastore into non-long-array");
            exit(1);
        }
        if (array_object->as.array.length <= index) {
            raiseException(t, e, "ArrayIndexOutOfBoundsException", "on dastore");
            return 1;
        }
        
        uint32_t* arr_vals = (uint32_t*) array_object->as.array.data;

        arr_vals[index * 2] = value_low;
        arr_vals[(index * 2) + 1] = value_hi;

        f->pc ++;
        return 0;    
    }


    // 53
    aastore: {
        uint32_t obj_handle = pop(f);
        int32_t index = pop(f);
        uint32_t arr_handle = pop(f);

        if (arr_handle == 0) {
            raiseException(t, e, "NullPointerException", "Dereferenced null array");
            return 1;
        }

        JavaObject* obj = getObject(obj_handle, h);
        JavaObject* arr = getObject(arr_handle, h);

        if (arr->as.array.elem_type != ARR_REFERENCE) {
            printLog(FATAL, "Tried to aastore into non-reference-array object");
            exit(1);
        }
        if (arr->as.array.length <= index) {
            raiseException(t, e, "ArrayIndexOutOfBoundsException", "on aastore");
            return 1;
        }
        
        uint32_t* arr_handles = (uint32_t*) arr->as.array.data;

        arr_handles[index] = obj_handle;

        f->pc ++;
        return 0;        
    }

    // 57
    pop: {
        pop(f);
        f->pc++;
        return 0;
    }

    // 59
    dup: {
        int32_t top = pop(f);
        push(f, top);
        push(f, top);
        f->pc++;
        return 0;
    }

    // 5a
    dup_x1: {
        int32_t top = pop(f);
        int32_t under = pop(f);
        push(f, top);
        push(f, under);
        push(f, top);
        f->pc++;
        return 0;
    }

    // 5f
    swap: {
        uint32_t top = pop(f);
        uint32_t bot = pop(f);
        push(f, top);
        push(f, bot);
        f->pc++;
        return 0;
    }

    // 60
    iadd: {
        uint32_t a = pop(f);
        uint32_t b = pop(f);
        push(f, a+b);
        f->pc++;
        return 0;
    }

    // 64
    isub: {
        int32_t value2 = pop(f); // y
        int32_t value1 = pop(f); // x
        push(f, value1 - value2);
        f->pc++;
        return 0;
    }

    // 68
    imul: {
        int32_t value2 = pop(f);
        int32_t value1 = pop(f);
        push(f, value1 * value2);
        f->pc++;
        return 0;
    }

    // 6a
    fmul: {
        int32_t value2 = pop(f);
        int32_t value1 = pop(f);

        float val2_f = *((float*)&value2);
        float val1_f = *((float*)&value1);


        float res = val2_f * val1_f;

        if (isnan(val2_f) || isnan(val1_f)) 
            res = NAN;

        push(f, *((int32_t*)&res));
        f->pc++;
        return 0;
    }

    // 6c
    idiv: {
        int32_t value2 = pop(f);
        int32_t value1 = pop(f);
        if (value2 == 0) {
            raiseException(t, e, "ArithmeticException", "/ by zero");
            return 1; // exceptions return 1
        }
        push(f, value1 / value2);
        f->pc++;
        return 0;
    }

    // 70
    irem: {
        int32_t value2 = pop(f);
        int32_t value1 = pop(f);
        if (value2 == 0) {
            raiseException(t, e, "ArithmeticException", "Modulo by zero");
            return 1; // exceptions return 1
        }
        push(f, value1 % value2);
        f->pc++;
        return 0;
    }

    // 78
    ishl: {
        // on left shift, we don't care about sign
        uint32_t shamt = pop(f) & 0b11111; // at most 31
        uint32_t val = pop(f);
        push(f, val << shamt);
        f->pc++;
        return 0;
    }

    // 7a
    ishr: {
        uint32_t shamt = pop(f) & 0b11111;
        int32_t val = (int32_t) pop(f);
        push(f, val >> shamt);
        f->pc++;
        return 0;
    }

    // 7c
    iushr: {
        uint32_t shamt = pop(f) & 0x1F;
        uint32_t val = (uint32_t) pop(f);
        push(f, (int32_t)(val >> shamt));
        f->pc++;
        return 0;
    }

    // 7e
    iand: {
        int32_t value2 = pop(f);
        int32_t value1 = pop(f);
        push(f, value1 & value2);
        f->pc++;
        return 0;
    }

    // 80
    ior: {
        int32_t value2 = pop(f);
        int32_t value1 = pop(f);
        push(f, value1 | value2);
        f->pc++;
        return 0;
    }

    //82
    ixor: {
        int32_t value2 = pop(f);
        int32_t value1 = pop(f);
        push(f, value1 ^ value2);
        f->pc++;
        return 0;
    }

    // 84
    iinc: {
        uint8_t index = f->code[f->pc+1];
        int8_t constant = (int8_t)f->code[f->pc+2]; // properly extends 0xFF to -1

        f->local_variables[index] = 
            (int32_t) f->local_variables[index] + 
            (int32_t) constant;

        f->pc += 3;

        return 0;
    }

    // 86 
    i2f: {
        int32_t integer = pop(f);
        float flt = (float) integer;
        push(f, *((int32_t*) &flt));
        f->pc++;
        return 0;
    }

    // 8b
    f2i: {
        int32_t float_bytes = pop(f);
        float flt = (float) float_bytes;
        int32_t integer = (int32_t) flt;
        push(f, integer);
        f->pc++;
        return 0;
    }


    // 91
    i2b: {
        uint32_t to_convert = pop(f);
        // uint -> byte -> zeroextend
        int32_t converted = (int32_t) ((int8_t) to_convert);
        push(f, converted);
        f->pc ++;
        return 0;
    }


    // 92
    i2c: {
        uint32_t to_convert = pop(f);
        // uint -> uchar 16-b -> zeroextend
        int32_t converted = (int32_t) ((uint16_t) to_convert);
        push(f, converted);
        f->pc ++;
        return 0;
    }

    // 93
    i2s: {
        uint32_t to_convert = pop(f);
        int32_t converted = (int32_t) ((int16_t) to_convert);
        push(f, converted);
        f->pc ++;
        return 0;
    }

    // 95
    fcmpl: {
        uint32_t value2 = pop(f);
        uint32_t value1 = pop(f);

        if (isnan(*((float*)&value1)) || isnan(*((float*)&value2))) {
            push(f, -1);
        }

        if (*((float*)&value1) > *((float*)&value2)) {
            push(f, 1);
        } else if (*((float*)&value1) < *((float*)&value2)) {
            push(f, -1);
        } else {
            push(f, 0);
        }

        f->pc++;
        return 0;
    }

    // 96
    fcmpg: {
        uint32_t value2 = pop(f);
        uint32_t value1 = pop(f);

        if (isnan(*((float*)&value1)) || isnan(*((float*)&value2))) {
            push(f, 1);
        }

        if (*((float*)&value1) > *((float*)&value2)) {
            push(f, 1);
        } else if (*((float*)&value1) < *((float*)&value2)) {
            push(f, -1);
        } else {
            push(f, 0);
        }

        f->pc++;
        return 0;
    }

    // 99
    ifeq: {
        // 16-bit integer to support backward loops
        int16_t offset = (int16_t) ((f->code[f->pc + 1] << 8) | f->code[f->pc + 2]);

        int32_t val = pop(f);

        if (val == 0) {
            f->pc += offset;
        } else {
            f->pc += 3;
        }
        
        return 0;
    }

    // 9a
    ifne: {
        int16_t offset = (int16_t) ((f->code[f->pc + 1] << 8) | f->code[f->pc + 2]);
        int32_t val = pop(f);
        if (val != 0) {
            f->pc += offset;
        } else {
            f->pc += 3;
        }
        return 0;
    }

    // 9b
    iflt: {
        int16_t offset = (int16_t) ((f->code[f->pc + 1] << 8) | f->code[f->pc + 2]);
        int32_t val = pop(f);
        if (val < 0) {
            f->pc += offset;
        } else {
            f->pc += 3;
        }
        return 0;
    }


    // 9c
    ifge: {
        int16_t offset = (int16_t) ((f->code[f->pc + 1] << 8) | f->code[f->pc + 2]);
        int32_t val = pop(f);
        if (val >= 0) {
            f->pc += offset;
        } else {
            f->pc += 3;
        }
        return 0;
    }


    // 9d
    ifgt: {
        int16_t offset = (int16_t) ((f->code[f->pc + 1] << 8) | f->code[f->pc + 2]);
        int32_t val = pop(f);
        if (val > 0) {
            f->pc += offset;
        } else {
            f->pc += 3;
        }
        return 0;
    }


    // 9e:
    ifle: {
        int16_t offset = (int16_t) ((f->code[f->pc + 1] << 8) | f->code[f->pc + 2]);
        int32_t val = pop(f);
        if (val <= 0) {
            f->pc += offset;
        } else {
            f->pc += 3;
        }
        return 0;
    }


    // 9f
    if_icmpeq: {
        // 16-bit integer to support backward loops
        int16_t offset = (int16_t) ((f->code[f->pc + 1] << 8) | f->code[f->pc + 2]);

        int32_t value2 = pop(f); // Top of stack
        int32_t value1 = pop(f); // Deeper element

        if (value1 == value2) {
            f->pc += offset;
        } else {
            f->pc += 3;
        }
        
        return 0;
    }

    // a0
    if_icmpne: {
        int16_t offset = (int16_t) ((f->code[f->pc + 1] << 8) | f->code[f->pc + 2]);
        int32_t value2 = pop(f);
        int32_t value1 = pop(f);
        if (value1 != value2) {
            f->pc += offset;
        } else {
            f->pc += 3;
        }
        return 0;
    }

    // a1
    if_icmplt: {
        int16_t offset = (int16_t) ((f->code[f->pc + 1] << 8) | f->code[f->pc + 2]);
        int32_t value2 = pop(f);
        int32_t value1 = pop(f);
        if (value1 < value2) {
            f->pc += offset;
        } else {
            f->pc += 3;
        }
        return 0;
    }

    // a2
    if_icmpge: {
        int16_t offset = (int16_t) ((f->code[f->pc + 1] << 8) | f->code[f->pc + 2]);
        int32_t value2 = pop(f);
        int32_t value1 = pop(f);
        if (value1 >= value2) {
            f->pc += offset;
        } else {
            f->pc += 3;
        }
        return 0;
    }

    // a3
    if_icmpgt: {
        int16_t offset = (int16_t) ((f->code[f->pc + 1] << 8) | f->code[f->pc + 2]);
        int32_t value2 = pop(f);
        int32_t value1 = pop(f);
        if (value1 > value2) {
            f->pc += offset;
        } else {
            f->pc += 3;
        }
        return 0;
    }

    // a4
    if_icmple: {
        int16_t offset = (int16_t) ((f->code[f->pc + 1] << 8) | f->code[f->pc + 2]);
        int32_t value2 = pop(f);
        int32_t value1 = pop(f);
        if (value1 <= value2) {
            f->pc += offset;
        } else {
            f->pc += 3;
        }
        return 0;
    }

    // a5
    if_acmpeq: {
        int16_t offset = (int16_t) ((f->code[f->pc + 1] << 8) | f->code[f->pc + 2]);

        int32_t value2 = pop(f); // Top of stack
        int32_t value1 = pop(f); // Deeper element

        if (value1 == value2) {
            f->pc += offset;
        } else {
            f->pc += 3;
        }
        
        return 0;
    }

    // a6
    if_acmpne: {
        int16_t offset = (int16_t) ((f->code[f->pc + 1] << 8) | f->code[f->pc + 2]);

        int32_t value2 = pop(f); // Top of stack
        int32_t value1 = pop(f); // Deeper element

        if (value1 != value2) {
            f->pc += offset;
        } else {
            f->pc += 3;
        }
        
        return 0;
    }

    // a7
    _goto: {
        int16_t offset = (int16_t) (
            (f->code[f->pc + 1] << 8) |
             f->code[f->pc + 2]
        );
            f->pc += offset;
        return 0;
    }

    // ac
    ireturn: {
        uint32_t retval = pop(f);

        Frame* popped = popFrame(t);
        freeFrame(popped);

        // execution done!
        if (t->current_frame == NULL) {
            return 2;
        }

        push(t->current_frame, retval);
        return 0;
    }

    // b0
    areturn: {
        uint32_t retval = pop(f);

        Frame* popped = popFrame(t);
        freeFrame(popped);

        if (t->current_frame == NULL) {
            return 2;
        }

        push(t->current_frame, retval);
        return 0;
    }

    // b1
    _return: {
        // needed to check for <clinit>
        const char* method_name = cpGetUtf8(f->clazz, f->method_index);
        ClassFile* current_clazz = f->clazz;

        Frame* popped = popFrame(t);
        freeFrame(popped);

        if (strcmp(method_name, "<clinit>") == 0) {
            current_clazz->init_state = CLASS_INITIALIZED;
        }

        if (t->current_frame == NULL) {
            return 2;
        }
        return 0;
    }

    // b2
    getstatic: {
        uint16_t cp_index = (f->code[f->pc + 1] << 8) | f->code[f->pc + 2];

        cp_info* field_ref = &f->clazz->constant_pool[cp_index];

        // TODO: proper field resolution exceptions
        if (field_ref->tag != CONSTANT_Fieldref) {
            printLog(FATAL, "Tried to GETSTATIC from a non-fieldref cp_info");
            exit(1);
        }

        cp_info* class_name_cp = &f->clazz->constant_pool[field_ref->info.ref_info.class_index];
        cp_info* name_type_cp = &f->clazz->constant_pool[field_ref->info.ref_info.name_and_type_index];

        const char* class_name = cpGetUtf8(f->clazz, class_name_cp->info.class_info.name_index);
        const char* name = cpGetUtf8(f->clazz, name_type_cp->info.name_and_type_info.name_index);
        const char* descriptor = cpGetUtf8(f->clazz, name_type_cp->info.name_and_type_info.descriptor_index);

        ClassFile* target_class_file = get_class_file_symbolic(class_name, ht);

        CHECK_AND_INITIALIZE_CLASS(target_class_file);

        ResolvedStaticField rf;
        if (resolve_static_field(target_class_file, name, descriptor, ht, &rf) != 0) {
            printLog(FATAL, "GETSTATIC: field %s%s not found in %s or superclasses", name, descriptor, class_name);
            return -1;
        }

        #define ACC_STATIC 0x0008
        if (!(rf.field->access_flags & ACC_STATIC)) {
            printLog(FATAL, "GETSTATIC: field %s.%s is not static", class_name, name);
            return -1;
        }

        

        int32_t value = rf.owner->static_values[rf.field_slot];
        push(f, value);

        f->pc += 3;
        return 0;       
    }

    // b3
    putstatic: {
        uint16_t cp_index = (f->code[f->pc + 1] << 8) | f->code[f->pc + 2];

        cp_info* field_ref = &f->clazz->constant_pool[cp_index];

        // TODO: proper field resolution exceptions
        if (field_ref->tag != CONSTANT_Fieldref) {
            printLog(FATAL, "Tried to GETSTATIC from a non-fieldref cp_info");
            exit(1);
        }

        cp_info* class_name_cp = &f->clazz->constant_pool[field_ref->info.ref_info.class_index];
        cp_info* name_type_cp = &f->clazz->constant_pool[field_ref->info.ref_info.name_and_type_index];

        const char* class_name = cpGetUtf8(f->clazz, class_name_cp->info.class_info.name_index);
        const char* name = cpGetUtf8(f->clazz, name_type_cp->info.name_and_type_info.name_index);
        const char* descriptor = cpGetUtf8(f->clazz, name_type_cp->info.name_and_type_info.descriptor_index);

        ClassFile* target_class_file = get_class_file_symbolic(class_name, ht);

        CHECK_AND_INITIALIZE_CLASS(target_class_file);

        ResolvedStaticField rf;
        if (resolve_static_field(target_class_file, name, descriptor, ht, &rf) != 0) {
            printLog(FATAL, "PUTSTATIC: field %s%s not found in %s or superclasses", name, descriptor, class_name);
            return -1;
        }

        #define ACC_STATIC 0x0008
        if (!(rf.field->access_flags & ACC_STATIC)) {
            printLog(FATAL, "PUTSTATIC: field %s.%s is not static", class_name, name);
            return -1;
        }

        rf.owner->static_values[rf.field_slot] = pop(f);

        f->pc += 3;
        return 0;  
    }

    // b4
    getfield: {
        uint16_t cp_index = (f->code[f->pc + 1] << 8) | f->code[f->pc + 2];

        cp_info* field_ref = &f->clazz->constant_pool[cp_index];
        cp_info* name_and_type = &f->clazz->constant_pool[field_ref->info.ref_info.name_and_type_index];
        
        const char* f_name = cpGetUtf8(f->clazz, name_and_type->info.name_and_type_info.name_index);
        const char* f_desc = cpGetUtf8(f->clazz, name_and_type->info.name_and_type_info.descriptor_index);

        uint32_t obj_handle = (uint32_t)pop(f);

        if (obj_handle == 0) {
            raiseException(t, e, "NullPointerException", "tried to access NULL object");
            return 1;
        }

        // resolve the object pointer from handle table
        JavaObject* obj = getObject(obj_handle, h);
        if (obj == NULL) {
            printLog(FATAL, "VM Error: Invalid object handle ref %d", obj_handle);
            return -1;
        }

        // find the field index offset inside the object's class metadata
        ResolvedInstanceField rf;
        if (resolve_instance_field(obj->as.instance.clazz, f_name, f_desc, ht, &rf) != 0) {
            raiseException(t, e, "NoSuchFieldError: Field not found in class", "");
            return 1;
        }

        push(f, obj->as.instance.fields[rf.absolute_offset]);

        f->pc += 3;
        return 0;
    }

    // b5
    putfield: {
        uint16_t cp_index = (f->code[f->pc + 1] << 8) | f->code[f->pc + 2];

        // resolve field details from caller Constant Pool
        cp_info* field_ref = &f->clazz->constant_pool[cp_index];
        cp_info* name_and_type = &f->clazz->constant_pool[field_ref->info.ref_info.name_and_type_index];
        
        const char* f_name = cpGetUtf8(f->clazz, name_and_type->info.name_and_type_info.name_index);
        const char* f_desc = cpGetUtf8(f->clazz, name_and_type->info.name_and_type_info.descriptor_index);

        int32_t value = pop(f);
        uint32_t obj_handle = (uint32_t)pop(f);

        // NullPointerException Guard
        // in Java, handle '0' or any invalid index means you are touching a null ref
        if (obj_handle == 0) {
            raiseException(t, e, "NullPointerException", "tried to access NULL object");
            return 1;
        }

        // resolve the object pointer from handle table
        JavaObject* obj = getObject(obj_handle, h);
        if (obj == NULL) {
            printLog(FATAL, "VM Error: Invalid object handle ref %d", obj_handle);
            return -1;
        }

        // find the field index offset inside the object's class metadata
        ResolvedInstanceField rf;
        if (resolve_instance_field(obj->as.instance.clazz, f_name, f_desc, ht, &rf) != 0) {
            raiseException(t, e, "NoSuchFieldError: Field not found in class", "");
            return 1;
        }

        // write the value into the allocated heap memory slot
        obj->as.instance.fields[rf.absolute_offset] = value;

        f->pc += 3;
        return 0;
    }

    // b6
    invokevirtual: {
        uint16_t index = (f->code[f->pc + 1] << 8) | f->code[f->pc + 2];

        cp_info* method_ref = &f->clazz->constant_pool[index];
        cp_info* name_and_type = &f->clazz->constant_pool[method_ref->info.ref_info.name_and_type_index];
    
        const char* m_name = cpGetUtf8(f->clazz, name_and_type->info.name_and_type_info.name_index);
        const char* m_desc = cpGetUtf8(f->clazz, name_and_type->info.name_and_type_info.descriptor_index);

        int num_args = count_arguments(m_desc);
        uint32_t obj_handle = (uint32_t)f->operand_stack[f->stack_pointer - 1 - num_args]; // peek, not pop

        if (obj_handle == 0) {
            raiseException(t, e, "NullPointerException", "invokevirtual on null reference");
            return 1;
        }

        JavaObject* obj = getObject(obj_handle, h);
        ClassFile* runtime_class = obj->as.instance.clazz;

        ResolvedMethod rm;
        if (resolve_virtual_method(runtime_class, m_name, m_desc, ht, &rm) != 0) {
            printLog(FATAL, "invokevirtual: %s%s not found on class or superclasses", m_name, m_desc);
            return -1;
        }

        method_info* m_inf = rm.method;


        if (m_inf->access_flags & ACC_NATIVE) {
            cp_info* class_entry = &f->clazz->constant_pool[method_ref->info.ref_info.class_index];
            const char* target_class_name = cpGetUtf8(f->clazz, class_entry->info.class_info.name_index);

            int native_status = runNative(target_class_name, m_name, m_desc, t, h, ht);

            if (native_status == 0) {
                f->pc += 3;
                return 0;
            } else if (native_status == -1) {
                printLog(FATAL, "invokevirtual: native method %s %s.%s could not be hooked: not in table", runtime_class, m_name, m_desc);
            } else {
                printLog(FATAL, "invokevirtual: native method %s %s.%s returned error code %d", runtime_class, m_name, m_desc, native_status);
            }

            return -1; 
        }

        if (rm.code == NULL) {
            printLog(FATAL, "invokevirtual: %s%s has no Code attribute", m_name, m_desc);
            return -1;
        }

        Frame* new_frame = createFrame(rm.class_file, rm.code, rm.method->name_index);
        for (int i = num_args; i >= 0; i--) {           // >= 0 to include 'this'
            new_frame->local_variables[i] = pop(f);      // NOW pop, all args + this
        }

        f->pc += 3;

        int callStackStatus = pushFrame(t, new_frame);
        if (callStackStatus == -1) {
            raiseException(t, e, "StackOverflowException", "Stack overflowed on call");
            e->throw_pc = f->pc - 3;
            freeFrame(new_frame);
            return 1;
        }

        return 0;
    }

    // b7. PAIN.
    invokespecial: {
        uint16_t index = (f->code[f->pc + 1] << 8) | f->code[f->pc + 2];
        
        // resolve method details from the CALLER'S Constant Pool
        cp_info* method_ref = &f->clazz->constant_pool[index];
        cp_info* name_and_type = &f->clazz->constant_pool[method_ref->info.ref_info.name_and_type_index];
        
        const char* m_name = cpGetUtf8(f->clazz, name_and_type->info.name_and_type_info.name_index);
        const char* m_desc = cpGetUtf8(f->clazz, name_and_type->info.name_and_type_info.descriptor_index);

        // resolve the target class name
        cp_info* class_entry = &f->clazz->constant_pool[method_ref->info.ref_info.class_index];
        const char* target_class_name = cpGetUtf8(f->clazz, class_entry->info.class_info.name_index);

        // object Guard
        if (strcmp(target_class_name, "java/lang/Object") == 0 && strcmp(m_name, "<init>") == 0) {
            pop(f); 
            f->pc += 3;
            return 0; 
        }

        ClassFile* target_class_file = get_class_file_symbolic(target_class_name, ht);

        if (target_class_file == NULL) {
            return -1; // Halt if class loading failed
        }

        // search for the method in the TARGET class
        method_info* target_method = NULL;
        for (int i = 0; i < target_class_file->methods_count; i++) {
            const char* check_name = cpGetUtf8(target_class_file, target_class_file->methods[i].name_index);
            const char* check_desc = cpGetUtf8(target_class_file, target_class_file->methods[i].descriptor_index);
            
            if (strcmp(m_name, check_name) == 0 && strcmp(m_desc, check_desc) == 0) {
                target_method = &target_class_file->methods[i];
                break;
            }
        }

        if (target_method == NULL) {
            printLog(FATAL, "Could not find special method %s%s in class %s", m_name, m_desc, target_class_name);
            return -1;
        }

        // find the Code Attribute
        code_attribute* target_code = NULL;
        for (int i = 0; i < target_method->attributes_count; i++) {
            target_code = parseCodeAttribute(target_class_file, &target_method->attributes[i]);
            if (target_code != NULL) break;
        }

        if (target_code == NULL) {
            printLog(FATAL, "Method %s%s has no Code attribute", m_name, m_desc);
            return -1;
        }

        // create new frame  in the context of target_class_file
        Frame* new_frame = createFrame(target_class_file, target_code, target_method->name_index);
        int num_args = count_arguments(m_desc);
        
        // Transfer arguments PLUS the 'this' object handle
        for (int i = num_args; i >= 0; i--) {
            new_frame->local_variables[i] = pop(f);
        }

        // update thread state and push frame
        f->pc += 3; 
        int callStackStatus = pushFrame(t, new_frame);
        if (callStackStatus == -1) {
            raiseException(t, e, "StackOverflowException", "Stack overflowed on call");
            e->throw_pc = f->pc - 3;
            freeFrame(new_frame); 
            return 1;
        }

        
        return 0;
    }

    // b8
    invokestatic: {
        uint16_t index = (f->code[f->pc + 1] << 8) | f->code[f->pc + 2];
        
        // resolve the method details from the CALLER'S Constant Pool
        cp_info* method_ref = &f->clazz->constant_pool[index];
        cp_info* name_and_type = &f->clazz->constant_pool[method_ref->info.ref_info.name_and_type_index];
        
        const char* m_name = cpGetUtf8(f->clazz, name_and_type->info.name_and_type_info.name_index);
        const char* m_desc = cpGetUtf8(f->clazz, name_and_type->info.name_and_type_info.descriptor_index);

        // resolve the target class name
        cp_info* class_entry = &f->clazz->constant_pool[method_ref->info.ref_info.class_index];
        const char* target_class_name = cpGetUtf8(f->clazz, class_entry->info.class_info.name_index);

        ClassFile* target_class_file = get_class_file_symbolic(target_class_name, ht);
        if (target_class_file == NULL) {
            printLog(FATAL, "INVOKESTATIC Target class could not be loaded");
            return -1; // loader failed, halt
        }

        CHECK_AND_INITIALIZE_CLASS(target_class_file);

        // Search the TARGET class for this method
        method_info* target_method = NULL;
        for (int i = 0; i < target_class_file->methods_count; i++) {
            const char* check_name = cpGetUtf8(target_class_file, target_class_file->methods[i].name_index);
            const char* check_desc = cpGetUtf8(target_class_file, target_class_file->methods[i].descriptor_index);
            
            if (strcmp(m_name, check_name) == 0 && strcmp(m_desc, check_desc) == 0) {
                target_method = &target_class_file->methods[i];
                break;
            }
        }

        if (target_method == NULL) {
            printLog(FATAL, "Could not find static method %s%s in class %s", m_name, m_desc, target_class_name);
            return -1;
        }

        if (target_method->access_flags & ACC_NATIVE) {
            int native_status = runNative(target_class_name, m_name, m_desc, t, h, ht);

            if (native_status == 0) {
                f->pc += 3;
                return 0;
            } else if (native_status == -1) {
                printLog(FATAL, "invokestatic: native method %s %s.%s could not be hooked: not in table", target_class_name, m_name, m_desc);
                raiseException(t, e, "java.lang.UnsatisfiedLinkError", "native method not found");
                return 1;
            } else {
                printLog(FATAL, "invokestatic: native method %s %s.%s returned error code %d", target_class_name, m_name, m_desc, native_status);
                return -1; 
            }
        }

        // find the Code Attribute within the target class attributes
        code_attribute* target_code = NULL;
        for (int i = 0; i < target_method->attributes_count; i++) {
            target_code = parseCodeAttribute(target_class_file, &target_method->attributes[i]);
            if (target_code != NULL) {
                break; // found
            }
        }

        if (target_code == NULL) {
            printLog(FATAL, "code_attribute in INVOKESTATIC was null for %s%s", m_name, m_desc);
            exit(1);
        }

        // create new frame executing inside the target class context
        Frame* new_frame = createFrame(target_class_file, target_code, target_method->name_index);
        int num_args = count_arguments(m_desc);
        
        // pop them in reverse order (top of stack is the LAST argument)
        for (int i = num_args - 1; i >= 0; i--) {
            new_frame->local_variables[i] = pop(f);
        }

        // update thread state
        f->pc += 3; // advance caller BEFORE pushing the new frame

        // on push, check stack for overflows
        int callStackStatus = pushFrame(t, new_frame);
        if (callStackStatus == -1) {
            raiseException(t, e, "StackOverflowException", "Stack overflowed on call");
            e->throw_pc = f->pc - 3; // pc was already advanced past invokestatic above
            freeFrame(new_frame); // never got pushed, so it was leaking otherwise
            return 1;
        }

        // TODO:
        // I do NOT free target_code here because new_frame->code points to it.
        // I'll need to figure out memory management for code_attributes later
        // For now, leaks are acceptable

        return 0;
    }

    // bb
    new: {
        uint16_t index = (f->code[f->pc + 1] << 8) | f->code[f->pc + 2];

        cp_info* target_class_entry = &f->clazz->constant_pool[index];
        if (target_class_entry->tag != CONSTANT_Class) {
            printLog(FATAL, "OPCODE NEW operand does not point to a CONSTANT_Class entry!");
            return -1;
        }

        const char* target_class_name = cpGetUtf8(f->clazz, target_class_entry->info.class_info.name_index);
        if (target_class_name == NULL) {
            printLog(FATAL, "OPCODE NEW tried to reference object that is not in class pool: %s", target_class_name);
            return -1;
        }

        cp_info* this_class_entry = &f->clazz->constant_pool[f->clazz->this_class];
        ClassFile* class_to_instantiate = get_class_file_symbolic(target_class_name, ht);
        if (class_to_instantiate == NULL) {
            printLog(FATAL, "Could not find class to instantiate in new");
            return -1;
        }

        CHECK_AND_INITIALIZE_CLASS(class_to_instantiate);

        uint32_t handle = allocateObject(class_to_instantiate, h, t, ht);

        push(f, handle);        

        f->pc += 3;

        return 0;
    }
    
    // bc
    newarray: {
        uint8_t atype = f->code[f->pc + 1];

        uint32_t arr_handle = allocateArray(h, t, atype, pop(f), ht);

        push(f, arr_handle);        

        f->pc += 2;

        return 0;
    }

    // bd
    anewarray: {
        int16_t index = (int16_t) ((f->code[f->pc + 1] << 8) | f->code[f->pc + 2]);

        uint32_t arr_handle = allocateArray(h, t, ARR_REFERENCE, pop(f), ht);

        push(f, arr_handle);        

        f->pc += 3;

        return 0;
    }

    // be
    arraylength: {
        uint32_t handle = pop(f);
        JavaObject* arr = getObject(handle, h);

        int32_t len = arr->as.array.length;
        push(f, len);

        f->pc++;
        return 0;
    }

    // c0
    checkcast: {
        int16_t index = (int16_t) ((f->code[f->pc + 1] << 8) | f->code[f->pc + 2]);

        uint32_t object_handle = pop(f);

        if (object_handle == 0) { // per spec, null just exits
            push(f, object_handle);
            f->pc += 3;
            return 0;
        }

        JavaObject* object = getObject(object_handle, h);

        cp_info* class_cp = &f->clazz->constant_pool[index];
        if (class_cp->tag != CONSTANT_Class) {
            printLog(FATAL, "checkcast: operand does not point to a CONSTANT_Class entry");
            return -1;
        }

        const char* target_class = cpGetUtf8(f->clazz, class_cp->info.class_info.name_index);
        
        if (object->kind == OBJ_ARRAY) {
            // TODO: proper array type checking
            // for now this is fine
            push(f, 1);
        } else {
            if (is_instance_of(object->as.instance.clazz, target_class, ht)) {
                f->pc += 3;
                push(f, object_handle);
                return 0;
            } else {
                raiseException(t, e, "ClassCastException", "checkcast failed");
                f->pc += 3;
                return 1;
            }
        }

        

    }

    // c1
    instanceof: {
        int16_t index = (int16_t) ((f->code[f->pc + 1] << 8) | f->code[f->pc + 2]);

        uint32_t object_handle = pop(f);

        if (object_handle == 0) { // per spec, null returns false
            push(f, 0);
            f->pc += 3;
            return 0;
        }

        JavaObject* object = getObject(object_handle, h);

        cp_info* class_cp = &f->clazz->constant_pool[index];
        if (class_cp->tag != CONSTANT_Class) {
            printLog(FATAL, "instanceof: operand does not point to a CONSTANT_Class entry");
            return -1;
        }

        const char* target_class = cpGetUtf8(f->clazz, class_cp->info.class_info.name_index);
        
        if (object->kind == OBJ_ARRAY) {
            // TODO: proper array type checking
            // for now this is fine
            push(f, 1);
        } else {
            push(f, is_instance_of(object->as.instance.clazz, target_class, ht));
        }

        f->pc += 3;
        return 0;
    }

    // c7
    ifnonnull: {
        int16_t offset = (int16_t) ((f->code[f->pc + 1] << 8) | f->code[f->pc + 2]);
        int32_t val = pop(f);
        if (val != 0) {
            f->pc += offset;
        } else {
            f->pc += 3;
        }
        return 0;
    }

    unimplemented:
        printLog(FATAL, "Unimplemented opcode 0x%02X at PC %d", op, f->pc);
        return -1; // Halt execution
}


void raiseException(Thread* t, Exception* e, const char* name, const char* message) {
    strncpy(e->name, name, sizeof(e->name) - 1);
    e->name[sizeof(e->name) - 1] = '\0';
 
    strncpy(e->message, message, sizeof(e->message) - 1);
    e->message[sizeof(e->message) - 1] = '\0';
 
    e->throw_pc = t->current_frame->pc;
 
    int depth = 0;
    Frame* f = t->current_frame;
    while (f != NULL && depth < MAX_STACK_FRAMES) {
        cp_info* class_entry = &f->clazz->constant_pool[f->clazz->this_class];
        const char* class_name = cpGetUtf8(f->clazz, class_entry->info.class_info.name_index);
 
        e->backtrace[depth++] = (StackTraceElement) {
            .class_name  = class_name,
            .method_name = cpGetUtf8(f->clazz, f->method_index),
            .pc          = f->pc
        };
        f = f->prev;
    }
    e->backtrace_depth = depth;
}



void printException(Exception* e) {
    printf("%s: \"%s\"\n"   // WhateverWhateverException: "You fucked up"
        ,e->name, e->message); 
    printf("\t---STACK TRACE:---\n");
    for (int i = e->backtrace_depth - 1; i >= 0; i--) {
        StackTraceElement trace = e->backtrace[i];
        printf("\t\t%d:  %s.class - %s() - PC=%d\n", 
            i, trace.class_name, trace.method_name, trace.pc);
    }
}
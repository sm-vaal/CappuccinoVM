#include "vm.h"
#include "../log.h"
#include "native_hooks.h"


#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <math.h>

// for <clinit>s
#define CHECK_AND_INITIALIZE_CLASS(target_class_file)                           \
    do {                                                                        \
        if ((target_class_file)->init_state == CLASS_UNINITIALIZED) {           \
            (target_class_file)->init_state = CLASS_INITIALIZING;               \
            Frame* clinit_frame = tryPrepareClinit(target_class_file);        \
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
int countArguments(const char* descriptor) {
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
Frame* tryPrepareClinit(ClassFile* target_class_file) {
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

    cp_info* class_cp = &target_class_file->constant_pool[target_class_file->this_class];
    const char* class_name = cpGetUtf8(target_class_file, class_cp->info.class_info.name_index);
    printLog(INFO, "<clinit> on class %s", class_name);

    return createFrame(target_class_file, clinit_code, clinit_method->name_index);
}

// initializes ALL superclasses.
// returns 0 if all went well, -1 if not.
int recursiveTryPrepareClinit(ClassFile* class_file, Thread* t, Exception* e, Heap* h, ClassFileHashTable* ht) {
    if (class_file->super_class == 0) { // we reached the last class: Object
        return 0;
    }

    // get super
    cp_info* super_entry = &class_file->constant_pool[class_file->super_class];
    const char* super_name = cpGetUtf8(class_file, super_entry->info.class_info.name_index);
    ClassFile* super_class_file = getClassFileSymbolic(super_name, ht);
    if (super_class_file == NULL) {
        printLog(FATAL, "Could not find class %s", super_name);
        return -1;
    }

    // initialize it
    int super_clinit_status = recursiveTryPrepareClinit(super_class_file, t, e, h, ht);

    // super went well: initialize this class
    if (super_clinit_status == 0) {
        // if already <clinit>ed or subclass, we just skip.
        if (class_file->init_state == CLASS_INITIALIZED ||
            class_file->init_state == CLASS_INITIALIZING ) return 0;

        class_file->init_state = CLASS_INITIALIZING;
        Frame* this_clinit = tryPrepareClinit(class_file);
        // TODO: proper native detection. For now, native <clinit>s don't run
        if (this_clinit == NULL) {
            return 0; // not found (no static) or native: done
        }

        // Now, we bootstrap this_clinit to the current VM stack, and we run it until we return
        int target_depth = t->frame_depth;
        pushFrame(t, this_clinit);

        int status = 0;
        while (status == 0 && target_depth < t->frame_depth) {
            status = stepThread(t, e, h, ht);
        } if (status == 1) {
            printLog(WARNING, "--- EXCEPTION CAUGHT ---");
            printException(e);
            return -1;
        } if (status == -1) {
            printLog(FATAL, "Something went wrong during recursive <clinit>. Status: %d", status);
            return -1;
        } 

        // ran fine
        class_file->init_state = CLASS_INITIALIZED;
        return 0;
    } else return -1;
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

    // NOTE: I jump to the same labels for a few opcodes because I don't
    // enforce strict typing for stack/local variables (everyting is an int32),
    // so pushing a float or an int is equal. Same with doubles and longs.
    static void* dispatch_table[] = {
        [0 ... 255] = &&unimplemented, 

        [0x00] = &&nop,           [0x01] = &&aconst_null,
        [0x02] = &&iconst_m1,     [0x03] = &&iconst_0,
        [0x04] = &&iconst_1,      [0x05] = &&iconst_2,
        [0x06] = &&iconst_3,      [0x07] = &&iconst_4,
        [0x08] = &&iconst_5,      [0x09] = &&lconst_0,
        [0x0A] = &&lconst_1,      [0x0B] = &&fconst_0,  
        [0x0C] = &&fconst_1,      [0x0D] = &&fconst_2,
        [0x0E] = &&dconst_0,      [0x0F] = &&dconst_1,
        
        [0x10] = &&bipush,        [0x11] = &&sipush,
        [0x12] = &&ldc,           [0x13] = &&ldc_w,
        [0x14] = &&ldc2_w,        [0x15] = &&iload,
        [0x16] = &&lload,         [0x17] = &&iload,
        [0x18] = &&lload,         [0x19] = &&aload,
        [0x1A] = &&iload_0,       [0x1B] = &&iload_1,
        [0x1C] = &&iload_2,       [0x1D] = &&iload_3,
        [0x1E] = &&lload_0,       [0x1F] = &&lload_1,

        [0x20] = &&lload_2,       [0x21] = &&lload_3,
        [0x22] = &&iload_0,       [0x23] = &&iload_1,
        [0x24] = &&iload_2,       [0x25] = &&iload_3,
        [0x26] = &&lload_0,       [0x27] = &&lload_1,
        [0x28] = &&lload_2,       [0x29] = &&lload_3,
        [0x2A] = &&aload_0,       [0x2B] = &&aload_1,
        [0x2C] = &&aload_2,       [0x2D] = &&aload_3,
        [0x2E] = &&iaload,        [0x2F] = &&laload,

        [0x30] = &&faload,        [0x31] = &&daload,
        [0x32] = &&aaload,        [0x33] = &&baload,  
        [0x34] = &&caload,        [0x35] = &&saload,
        [0x36] = &&istore,        [0x37] = &&lstore,
        [0x38] = &&istore,        [0x39] = &&lstore,
        [0x3A] = &&astore,        [0x3B] = &&istore_0,
        [0x3C] = &&istore_1,      [0x3D] = &&istore_2,
        [0x3E] = &&istore_3,      [0x3F] = &&lstore_0,

        [0x40] = &&lstore_1,      [0x41] = &&lstore_2,
        [0x42] = &&lstore_3,      [0x43] = &&istore_0,   
        [0x44] = &&istore_1,      [0x45] = &&istore_2,
        [0x46] = &&istore_3,      [0x47] = &&lstore_0,
        [0x48] = &&lstore_1,      [0x49] = &&lstore_2,
        [0x4A] = &&lstore_3,      [0x4B] = &&astore_0,   
        [0x4C] = &&astore_1,      [0x4D] = &&astore_2,   
        [0x4E] = &&astore_3,      [0x4F] = &&iastore,

        [0x50] = &&lastore,       [0x51] = &&fastore,
        [0x52] = &&dastore,       [0x53] = &&aastore,
        [0x54] = &&bastore,       [0x55] = &&castore,
        [0x56] = &&sastore,       [0x57] = &&pop,
        [0x58] = &&pop2,          [0x59] = &&dup,
        [0x5A] = &&dup_x1,        [0x5B] = &&dup_x2,
        [0x5C] = &&dup2,          [0x5D] = &&dup2_x1,
        [0x5E] = &&dup2_x2,       [0x5F] = &&swap,

        [0x60] = &&iadd,          [0x61] = &&ladd,
        [0x62] = &&fadd,          [0x63] = &&dadd,
        [0x64] = &&isub,          [0x65] = &&lsub,
        [0x66] = &&fsub,          [0x67] = &&dsub,
        [0x68] = &&imul,          [0x69] = &&lmul,
        [0x6A] = &&fmul,          [0x6B] = &&dmul,
        [0x6C] = &&idiv,          [0x6D] = &&ldiv,
        [0x6E] = &&fdiv,          [0x6F] = &&ddiv,

        [0x70] = &&irem,          [0x71] = &&lrem,
        [0x72] = &&frem,          [0x73] = &&drem,
        [0x74] = &&ineg,          [0x75] = &&lneg,
        [0x76] = &&fneg,          [0x77] = &&dneg,
        [0x78] = &&ishl,          [0x79] = &&lshl,
        [0x7A] = &&ishr,          [0x7B] = &&lshr,
        [0x7C] = &&iushr,         [0x7D] = &&lushr,
        [0x7E] = &&iand,          [0x7F] = &&land,

        [0x80] = &&ior,           [0x81] = &&lor,
        [0x82] = &&ixor,          [0x83] = &&lxor,
        [0x84] = &&iinc,          [0x85] = &&i2l,
        [0x86] = &&i2f,           [0x87] = &&i2d,
        [0x88] = &&l2i,           [0x89] = &&l2f,
        [0x8A] = &&l2d,           [0x8B] = &&f2i,    
        [0x8C] = &&f2l,           [0x8D] = &&f2d,
        [0x8E] = &&d2i,           [0x8F] = &&d2l,     

        [0x90] = &&d2f,           [0x91] = &&i2b,
        [0x92] = &&i2c,           [0x93] = &&i2s,
        [0x94] = &&lcmp,          [0x95] = &&fcmpl,
        [0x96] = &&fcmpg,         [0x97] = &&dcmpl,
        [0x98] = &&dcmpg,         [0x99] = &&ifeq,
        [0x9A] = &&ifne,          [0x9B] = &&iflt,
        [0x9C] = &&ifge,          [0x9D] = &&ifgt,
        [0x9E] = &&ifle,          [0x9F] = &&if_icmpeq, 
        
        [0xA0] = &&if_icmpne,     [0xA1] = &&if_icmplt, 
        [0xA2] = &&if_icmpge,     [0xA3] = &&if_icmpgt, 
        [0xA4] = &&if_icmple,     [0xA5] = &&if_acmpeq, 
        [0xA6] = &&if_acmpne,     [0xA7] = &&_goto,
        [0xA8] = &&jsr,           [0xA9] = &&ret,
        [0xAA] = &&tableswitch,   [0xAB] = &&lookupswitch,
        [0xAC] = &&ireturn,       [0xAD] = &&lreturn,
        [0xAE] = &&ireturn,       [0xAF] = &&lreturn,

        [0xB0] = &&areturn,       [0xB1] = &&_return,
        [0xB2] = &&getstatic,     [0xB3] = &&putstatic,
        [0xB4] = &&getfield,      [0xB5] = &&putfield,
        [0xB6] = &&invokevirtual, [0xB7] = &&invokespecial,
        [0xB8] = &&invokestatic,  [0xB9] = &&invokeinterface,
        /*TODO: INVOKEDYNAMIC */  [0xBB] = &&new,      // INVOKEDYNAMIC not used in Java 6 so, compliant    
        [0xBC] = &&newarray,      [0xBD] = &&anewarray,     
        [0xBE] = &&arraylength,   [0xBF] = &&athrow,

        [0xC0] = &&checkcast,     [0xC1] = &&instanceof, 
        [0xC2] = &&pop,           [0xC3] = &&pop, // MONITORENTER / MONITOREXIT (NOT CONCURRENT SO POPS)
        [0xC4] = &&wide,          [0xC5] = &&multianewarray,       
        [0xC6] = &&ifnull,        [0xC7] = &&ifnonnull,
        [0xC8] = &&goto_w,        [0xC9] = &&jsr_w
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

        switch (entry->tag) {
            case CONSTANT_Integer:
                push(f, entry->info.integer_info.bytes);
                break;
            case CONSTANT_Float:
                push(f, entry->info.float_info.bytes);
                break;
            case CONSTANT_String:
                const char* str_val = cpGetUtf8(f->clazz, entry->info.string_info.string_index);
                uint32_t str_handle = createStringObject(str_val, strlen(str_val), h, t, ht);
                push(f, str_handle);
                break;
            case CONSTANT_InterfaceMethodref:
            case CONSTANT_Class:
                const char* symb_class_name = NULL;
                if (entry->tag = CONSTANT_Class) symb_class_name = cpGetUtf8(f->clazz, entry->info.class_info.name_index);
                else symb_class_name = cpGetUtf8(f->clazz, entry->info.ref_info.class_index);
                ClassFile* class_cf = getClassFileSymbolic("java/lang/Class", ht);
                uint32_t class_obj_handle = allocateObject(class_cf, h, t, ht);
                JavaObject* class_obj = getObject(class_obj_handle, h);
                int32_t vmdata_index = findObjectField(class_cf, "vmdata");
                if (vmdata_index == -1) {
                    printLog(FATAL, "VMDATA not found in Class class");
                    return -1;
                }
                class_obj->as.instance.fields[vmdata_index] = createStringObject(symb_class_name, strlen(symb_class_name), h, t, ht);
                push(t->current_frame, class_obj_handle);
                break;
            default:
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

        switch (entry->tag) {
            case CONSTANT_Integer:
                push(f, entry->info.integer_info.bytes);
                break;
            case CONSTANT_Float:
                push(f, entry->info.float_info.bytes);
                break;
            case CONSTANT_String:
                const char* str_val = cpGetUtf8(f->clazz, entry->info.string_info.string_index);
                uint32_t str_handle = createStringObject(str_val, strlen(str_val), h, t, ht);
                push(f, str_handle);
                break;
            case CONSTANT_InterfaceMethodref:
            case CONSTANT_Class:
                const char* symb_class_name = NULL;
                if (entry->tag = CONSTANT_Class) symb_class_name = cpGetUtf8(f->clazz, entry->info.class_info.name_index);
                else symb_class_name = cpGetUtf8(f->clazz, entry->info.ref_info.class_index);
                ClassFile* class_cf = getClassFileSymbolic("java/lang/Class", ht);
                uint32_t class_obj_handle = allocateObject(class_cf, h, t, ht);
                JavaObject* class_obj = getObject(class_obj_handle, h);
                int32_t vmdata_index = findObjectField(class_cf, "vmdata");
                if (vmdata_index == -1) {
                    printLog(FATAL, "VMDATA not found in Class class");
                    return -1;
                }
                class_obj->as.instance.fields[vmdata_index] = createStringObject(symb_class_name, strlen(symb_class_name), h, t, ht);
                push(t->current_frame, class_obj_handle);
                break;
            default:
                printLog(FATAL, "ldc: Unsupported constant pool tag %d", entry->tag);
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
            return raiseException(t, e, h, ht, "java/lang/NullPointerException", "Dereferenced null array");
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
            return raiseException(t, e, h, ht, "java/lang/ArrayIndexOutOfBoundsException", "on iaload");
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
            return raiseException(t, e, h, ht, "java/lang/NullPointerException", "Dereferenced null array");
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
            return raiseException(t, e, h, ht, "java/lang/ArrayIndexOutOfBoundsException", "on laload");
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
            return raiseException(t, e, h, ht, "java/lang/NullPointerException", "Dereferenced null array");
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
            return raiseException(t, e, h, ht, "java/lang/ArrayIndexOutOfBoundsException", "on faload");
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
            return raiseException(t, e, h, ht, "java/lang/NullPointerException", "Dereferenced null array");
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
            return raiseException(t, e, h, ht, "java/lang/ArrayIndexOutOfBoundsException", "on daload");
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
            return raiseException(t, e, h, ht, "java/lang/NullPointerException", "AALOAD ON NULL");
        }

        JavaObject* arr_object = getObject(arr_handle, h);

        if (arr_object->kind != OBJ_ARRAY || arr_object->as.array.elem_type != ARR_REFERENCE) {
            printLog(FATAL, "Tried to AALOAD from a non-refarray object - kind: %d - elemtype: %d", 
                    arr_object->kind, arr_object->as.array.elem_type);
            exit(1);
        }

        if (arr_object->as.array.length < index) {
            printLog(WARNING, "OOB index for exception = %d", index);
            return raiseException(t, e, h, ht, "java/lang/ArrayIndexOutOfBoundsException", "Index out of bounds for char array access");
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
            return raiseException(t, e, h, ht, "java/lang/NullPointerException", "Dereferenced null array");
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
            return raiseException(t, e, h, ht, "java/lang/ArrayIndexOutOfBoundsException", "on baload");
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
            return raiseException(t, e, h, ht, "java/lang/NullPointerException", "AALOAD ON NULL");
        }

        JavaObject* arr_object = getObject(arr_handle, h);

        if (arr_object == NULL) {
            return raiseException(t, e, h, ht, "java/lang/NullPointerException", "AALOAD ON NULL OBJECT ARR (maybe GC swept?)");
        }

        if (arr_object->kind != OBJ_ARRAY || arr_object->as.array.elem_type != ARR_CHAR) {
            printLog(FATAL, "Tried to CALOAD from a non-chararray object");
            exit(1);
        }

        if (arr_object->as.array.length < index) {
            printLog(WARNING, "Index was %d", index);
            return raiseException(t, e, h, ht, "java/lang/ArrayIndexOutOfBoundsException", "Index out of bounds for char array access");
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
            return raiseException(t, e, h, ht, "java/lang/NullPointerException", "Dereferenced null array");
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
            return raiseException(t, e, h, ht, "java/lang/ArrayIndexOutOfBoundsException", "on saload");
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
            return raiseException(t, e, h, ht, "java/lang/NullPointerException", "Dereferenced null array");
        }

        JavaObject* array_object = getObject(arr_handle, h);

        if (array_object->kind != OBJ_ARRAY) {
            printLog(FATAL, "Tried to store into non-array object");
            exit(1);
        }
        if (array_object->as.array.elem_type != ARR_INT) {
            printLog(FATAL, "Tried to iastore into non-int-array");
            exit(1);
        }
        if (array_object->as.array.length <= index) {
            return raiseException(t, e, h, ht, "java/lang/ArrayIndexOutOfBoundsException", "on iastore");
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
            return raiseException(t, e, h, ht, "java/lang/NullPointerException", "Dereferenced null array");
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
            return raiseException(t, e, h, ht, "java/lang/ArrayIndexOutOfBoundsException", "on lastore");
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
            return raiseException(t, e, h, ht, "java/lang/NullPointerException", "Dereferenced null array");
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
            return raiseException(t, e, h, ht, "java/lang/ArrayIndexOutOfBoundsException", "on fastore");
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
            return raiseException(t, e, h, ht, "java/lang/NullPointerException", "Dereferenced null array");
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
            return raiseException(t, e, h, ht, "java/lang/ArrayIndexOutOfBoundsException", "on dastore");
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
            return raiseException(t, e, h, ht, "java/lang/NullPointerException", "Dereferenced null array");
        }

        JavaObject* obj = getObject(obj_handle, h);
        JavaObject* arr = getObject(arr_handle, h);

        if (arr->as.array.elem_type != ARR_REFERENCE) {
            printLog(FATAL, "Tried to aastore into non-reference-array object");
            exit(1);
        }
        if (arr->as.array.length <= index) {
            return raiseException(t, e, h, ht, "java/lang/ArrayIndexOutOfBoundsException", "on aastore");
        }
        
        uint32_t* arr_handles = (uint32_t*) arr->as.array.data;

        arr_handles[index] = obj_handle;

        f->pc ++;
        return 0;        
    }

    // 54
    bastore: {
        uint32_t val = pop(f);
        int32_t index = pop(f);
        uint32_t arr_handle = pop(f);

        if (arr_handle == 0) {
            return raiseException(t, e, h, ht, "java/lang/NullPointerException", "Dereferenced null array");
        }

        JavaObject* arr = getObject(arr_handle, h);

        if (arr->as.array.elem_type != ARR_BYTE && arr->as.array.elem_type != ARR_BOOLEAN) {
            printLog(FATAL, "Tried to bastore into non-byte/boolean-array object");
            exit(1);
        }
        if (arr->as.array.length <= index) {
            return raiseException(t, e, h, ht, "java/lang/ArrayIndexOutOfBoundsException", "on bastore");
        }
        
        uint8_t* arr_vals = (uint8_t*) arr->as.array.data;

        arr_vals[index] = val;

        f->pc ++;
        return 0;        
    }

    // 55
    castore: {
        uint32_t val = pop(f);
        int32_t index = pop(f);
        uint32_t arr_handle = pop(f);

        if (arr_handle == 0) {
            return raiseException(t, e, h, ht, "java/lang/NullPointerException", "Dereferenced null array");
        }

        JavaObject* arr = getObject(arr_handle, h);

        if (arr->as.array.elem_type != ARR_CHAR) {
            printLog(FATAL, "Tried to bastore into non-char-array object");
            exit(1);
        }
        if (arr->as.array.length <= index) {
            return raiseException(t, e, h, ht, "java/lang/ArrayIndexOutOfBoundsException", "on castore");
        }
        
        uint16_t* arr_vals = (uint16_t*) arr->as.array.data;

        arr_vals[index] = val;

        f->pc ++;
        return 0;        
    }

    // 56
    sastore: {
        uint32_t val = pop(f);
        int32_t index = pop(f);
        uint32_t arr_handle = pop(f);

        if (arr_handle == 0) {
            return raiseException(t, e, h, ht, "java/lang/NullPointerException", "Dereferenced null array");
        }

        JavaObject* arr = getObject(arr_handle, h);

        if (arr->as.array.elem_type != ARR_SHORT) {
            printLog(FATAL, "Tried to bastore into non-short-array object");
            exit(1);
        }
        if (arr->as.array.length <= index) {
            return raiseException(t, e, h, ht, "java/lang/ArrayIndexOutOfBoundsException", "on sastore");
        }
        
        uint16_t* arr_vals = (uint16_t*) arr->as.array.data;

        arr_vals[index] = val;

        f->pc ++;
        return 0;        
    }

    // 57
    pop: {
        pop(f);
        f->pc++;
        return 0;
    }

    // 58
    pop2: {
        pop(f);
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

    // 5b
    dup_x2: {
        int32_t value1 = pop(f);
        int32_t value2 = pop(f);
        int32_t value3 = pop(f);
        push(f, value1);
        push(f, value3);
        push(f, value2);
        push(f, value1);
        f->pc++;
        return 0;
    }

    // 5c
    dup2: {
        int32_t value1 = pop(f);
        int32_t value2 = pop(f);
        push(f, value2);
        push(f, value1);
        push(f, value2);
        push(f, value1);
        f->pc++;
        return 0;
    }

    // 5d
    dup2_x1: {
        int32_t value1 = pop(f);
        int32_t value2 = pop(f);
        int32_t value3 = pop(f);
        push(f, value2);
        push(f, value1);
        push(f, value3);
        push(f, value2);
        push(f, value1);
        f->pc++;
        return 0;
    }

    // 5e
    dup2_x2: {
        int32_t value1 = pop(f);
        int32_t value2 = pop(f);
        int32_t value3 = pop(f);
        int32_t value4 = pop(f);
        push(f, value2);
        push(f, value1);
        push(f, value4);
        push(f, value3);
        push(f, value2);
        push(f, value1);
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

    // 61
    ladd: {
        uint32_t hi_2 = pop(f);
        uint32_t lo_2 = pop(f);
        uint64_t num2 = ((uint64_t)hi_2 << 32 )| lo_2;

        uint32_t hi_1 = pop(f);
        uint32_t lo_1 = pop(f);
        uint64_t num1 = ((uint64_t)hi_1 << 32) | lo_1;

        uint64_t res = num1 + num2;

        push(f, res & 0xFFFFFFFF);
        push(f, (res >> 32) & 0xFFFFFFFF);
        f->pc++;
        return 0;
    }

    // 62
    fadd: {
        uint32_t val_2_bytes = pop(f);
        uint32_t val_1_bytes = pop(f);

        float val_1, val_2, res;
        memcpy(&val_1, &val_1_bytes, sizeof(float));
        memcpy(&val_2, &val_2_bytes, sizeof(float));

        res = val_1 + val_2;
        uint32_t res_bytes; 
        memcpy(&res_bytes, &res, sizeof(float));

        push(f, res_bytes);
        f->pc++;
        return 0;
    }

    // 63
    dadd: {
        uint32_t val_2_hi = pop(f);
        uint32_t val_2_lo = pop(f);

        uint32_t val_1_hi = pop(f);
        uint32_t val_1_lo = pop(f);

        uint64_t bits_2 = ((uint64_t)val_2_hi << 32) | val_2_lo;
        uint64_t bits_1 = ((uint64_t)val_1_hi << 32) | val_1_lo;

        double val_1, val_2, res;

        memcpy(&val_2, &bits_2, sizeof(double));
        memcpy(&val_1, &bits_1, sizeof(double));

        res = val_1 + val_2;

        uint64_t res_bits;
        memcpy(&res_bits, &res, sizeof(double));

        uint32_t res_hi = (uint32_t)(res_bits >> 32);
        uint32_t res_lo = (uint32_t)(res_bits & 0xFFFFFFFF);

        push(f, res_lo);
        push(f, res_hi);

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

    // 65
    lsub: {
        uint32_t hi_2 = pop(f);
        uint32_t lo_2 = pop(f);
        uint64_t num2 = ((uint64_t)hi_2 << 32) | lo_2;

        uint32_t hi_1 = pop(f);
        uint32_t lo_1 = pop(f);
        uint64_t num1 = ((uint64_t)hi_1 << 32) | lo_1;

        uint64_t res = num1 - num2;

        push(f, res & 0xFFFFFFFF);
        push(f, (res >> 32) & 0xFFFFFFFF);
        f->pc++;
        return 0;
    }

    // 66
    fsub: {
        uint32_t val_2_bytes = pop(f);
        uint32_t val_1_bytes = pop(f);

        float val_1, val_2, res;
        memcpy(&val_1, &val_1_bytes, sizeof(float));
        memcpy(&val_2, &val_2_bytes, sizeof(float));

        res = val_1 - val_2;
        uint32_t res_bytes; 
        memcpy(&res_bytes, &res, sizeof(float));

        push(f, res_bytes);
        f->pc++;
        return 0;
    }

    // 67
    dsub: {
        uint32_t val_2_hi = pop(f);
        uint32_t val_2_lo = pop(f);

        uint32_t val_1_hi = pop(f);
        uint32_t val_1_lo = pop(f);

        uint64_t bits_2 = ((uint64_t)val_2_hi << 32) | val_2_lo;
        uint64_t bits_1 = ((uint64_t)val_1_hi << 32) | val_1_lo;

        double val_1, val_2, res;

        memcpy(&val_2, &bits_2, sizeof(double));
        memcpy(&val_1, &bits_1, sizeof(double));

        res = val_1 - val_2;

        uint64_t res_bits;
        memcpy(&res_bits, &res, sizeof(double));

        uint32_t res_hi = (uint32_t)(res_bits >> 32);
        uint32_t res_lo = (uint32_t)(res_bits & 0xFFFFFFFF);

        push(f, res_lo);
        push(f, res_hi);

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

    // 69
    lmul: {
        uint32_t hi_2 = pop(f);
        uint32_t lo_2 = pop(f);
        uint64_t num2 = ((uint64_t)hi_2 << 32) | lo_2;

        uint32_t hi_1 = pop(f);
        uint32_t lo_1 = pop(f);
        uint64_t num1 = ((uint64_t)hi_1 << 32) | lo_1;

        uint64_t res = num1 * num2;

        push(f, res & 0xFFFFFFFF);
        push(f, (res >> 32) & 0xFFFFFFFF);
        f->pc++;
        return 0;
    }


    // 6a
    fmul: {
        uint32_t val_2_bytes = pop(f);
        uint32_t val_1_bytes = pop(f);

        float val1_f, val2_f;
        memcpy(&val1_f, &val_1_bytes, sizeof(float));
        memcpy(&val2_f, &val_2_bytes, sizeof(float));

        float res = val1_f * val2_f;
        uint32_t res_bytes;
        memcpy(&res_bytes, &res, sizeof(float));

        push(f, res_bytes);
        f->pc++;
        return 0;
    }

    // 6b
    dmul: {
        uint32_t val_2_hi = pop(f);
        uint32_t val_2_lo = pop(f);

        uint32_t val_1_hi = pop(f);
        uint32_t val_1_lo = pop(f);

        uint64_t bits_2 = ((uint64_t)val_2_hi << 32) | val_2_lo;
        uint64_t bits_1 = ((uint64_t)val_1_hi << 32) | val_1_lo;

        double val_1, val_2, res;

        memcpy(&val_2, &bits_2, sizeof(double));
        memcpy(&val_1, &bits_1, sizeof(double));

        res = val_1 * val_2;

        uint64_t res_bits;
        memcpy(&res_bits, &res, sizeof(double));

        uint32_t res_hi = (uint32_t)(res_bits >> 32);
        uint32_t res_lo = (uint32_t)(res_bits & 0xFFFFFFFF);

        push(f, res_lo);
        push(f, res_hi);

        f->pc++;
        return 0;
    }

    // 6c
    idiv: {
        int32_t value2 = pop(f);
        int32_t value1 = pop(f);
        if (value2 == 0) {
            return raiseException(t, e, h, ht, "java/lang/ArithmeticException", "/ by zero"); // exceptions return 1
        }
        push(f, value1 / value2);
        f->pc++;
        return 0;
    }

    // 6d
    ldiv: {
        uint32_t hi_2 = pop(f);
        uint32_t lo_2 = pop(f);
        int64_t num2 = ((uint64_t)hi_2 << 32) | lo_2;

        if (num2 == 0) {
            return raiseException(t, e, h, ht, "java/lang/ArithmeticException", "/ by zero");
        }

        uint32_t hi_1 = pop(f);
        uint32_t lo_1 = pop(f);
        int64_t num1 = ((uint64_t)hi_1 << 32) | lo_1;

        int64_t res = num1 / num2;

        push(f, res & 0xFFFFFFFF);
        push(f, (res >> 32) & 0xFFFFFFFF);
        f->pc++;
        return 0;
    }


    // 6e
    fdiv: {
        uint32_t val_2_bytes = pop(f);
        uint32_t val_1_bytes = pop(f);

        float val1_f, val2_f;
        memcpy(&val1_f, &val_1_bytes, sizeof(float));
        memcpy(&val2_f, &val_2_bytes, sizeof(float));

        float res = val1_f / val2_f;
        uint32_t res_bytes;
        memcpy(&res_bytes, &res, sizeof(float));

        push(f, res_bytes);
        f->pc++;
        return 0;
    }

    // 6f
    ddiv: {
        uint32_t val_2_hi = pop(f);
        uint32_t val_2_lo = pop(f);

        uint32_t val_1_hi = pop(f);
        uint32_t val_1_lo = pop(f);

        uint64_t bits_2 = ((uint64_t)val_2_hi << 32) | val_2_lo;
        uint64_t bits_1 = ((uint64_t)val_1_hi << 32) | val_1_lo;

        double val_1, val_2, res;

        memcpy(&val_2, &bits_2, sizeof(double));
        memcpy(&val_1, &bits_1, sizeof(double));

        res = val_1 / val_2;

        uint64_t res_bits;
        memcpy(&res_bits, &res, sizeof(double));

        uint32_t res_hi = (uint32_t)(res_bits >> 32);
        uint32_t res_lo = (uint32_t)(res_bits & 0xFFFFFFFF);

        push(f, res_lo);
        push(f, res_hi);

        f->pc++;
        return 0;
    }

    // 70
    irem: {
        int32_t value2 = pop(f);
        int32_t value1 = pop(f);
        if (value2 == 0) {
            return raiseException(t, e, h, ht, "java/lang/ArithmeticException", "Modulo by zero"); // exceptions return 1
        }
        push(f, value1 % value2);
        f->pc++;
        return 0;
    }

    // 71
    lrem: {
        uint32_t hi_2 = pop(f);
        uint32_t lo_2 = pop(f);
        uint64_t num2 = ((uint64_t)hi_2 << 32) | lo_2;

        if (num2 == 0) {
            return raiseException(t, e, h, ht, "java/lang/ArithmeticException", "Modulo by zero");
        }

        uint32_t hi_1 = pop(f);
        uint32_t lo_1 = pop(f);
        uint64_t num1 = ((uint64_t)hi_1 << 32) | lo_1;

        int64_t res = num1 % num2;

        push(f, res & 0xFFFFFFFF);
        push(f, (res >> 32) & 0xFFFFFFFF);
        f->pc++;
        return 0;
    } 

    // 72
    frem: {
        uint32_t val_2_bytes = pop(f);
        uint32_t val_1_bytes = pop(f);

        float val1_f, val2_f;
        memcpy(&val1_f, &val_1_bytes, sizeof(float));
        memcpy(&val2_f, &val_2_bytes, sizeof(float));

        float res = fmodf(val1_f, val2_f);
        uint32_t res_bytes;
        memcpy(&res_bytes, &res, sizeof(float));

        push(f, res_bytes);
        f->pc++;
        return 0;
    }

    // 73
    drem: {
        uint32_t val_2_hi = pop(f);
        uint32_t val_2_lo = pop(f);

        uint32_t val_1_hi = pop(f);
        uint32_t val_1_lo = pop(f);

        uint64_t bits_2 = ((uint64_t)val_2_hi << 32) | val_2_lo;
        uint64_t bits_1 = ((uint64_t)val_1_hi << 32) | val_1_lo;

        double val_1, val_2;

        memcpy(&val_2, &bits_2, sizeof(double));
        memcpy(&val_1, &bits_1, sizeof(double));

        double res = fmod(val_1, val_2);

        uint64_t res_bits;
        memcpy(&res_bits, &res, sizeof(double));

        uint32_t res_hi = (uint32_t)(res_bits >> 32);
        uint32_t res_lo = (uint32_t)(res_bits & 0xFFFFFFFF);

        push(f, res_lo);
        push(f, res_hi);

        f->pc++;
        return 0;
    }

    // 74
    ineg: {
        int32_t value = pop(f);
        push(f, -value);
        f->pc++;
        return 0;
    }

    // 75
    lneg: {
        uint32_t hi = pop(f);
        uint32_t lo = pop(f);
        int64_t num = ((uint64_t)hi << 32) | lo;
        num = -num;

        push(f, num & 0xFFFFFFFF);
        push(f, (num >> 32) & 0xFFFFFFFF);
        f->pc++;
        return 0;
    } 

    // 76
    fneg: {
        int32_t val_bytes = pop(f);

        float val;
        memcpy(&val, &val_bytes, sizeof(uint32_t));
        val = -val;
        int32_t neg_bytes;
        memcpy(&neg_bytes, &val, sizeof(uint32_t));

        push(f, neg_bytes);
        f->pc++;
        return 0;
    }


    // 77
    dneg: {
        uint32_t val_hi = pop(f);
        uint32_t val_1_lo = pop(f);

        uint64_t bits = ((uint64_t)val_hi << 32) | val_1_lo;

        double val;

        memcpy(&val, &bits, sizeof(double));

        val = -val;

        uint64_t res_bits;
        memcpy(&res_bits, &val, sizeof(double));

        uint32_t res_hi = (uint32_t)(res_bits >> 32);
        uint32_t res_lo = (uint32_t)(res_bits & 0xFFFFFFFF);

        push(f, res_lo);
        push(f, res_hi);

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

    // 79
    lshl: {
        uint32_t shamt = pop(f) & 0b111111; // at most 63

        uint32_t hi = pop(f);
        uint32_t lo = pop(f);
        int64_t num = ((uint64_t)hi << 32) | lo;

        num = num << shamt;

        push(f, num & 0xFFFFFFFF);
        push(f, (num >> 32) & 0xFFFFFFFF);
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

    // 7b
    lshr: {
        uint32_t shamt = pop(f) & 0b111111; // at most 63

        uint32_t hi = pop(f);
        uint32_t lo = pop(f);
        int64_t num = ((uint64_t)hi << 32) | lo;

        num = num >> shamt;

        push(f, num & 0xFFFFFFFF);
        push(f, (num >> 32) & 0xFFFFFFFF);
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

    // 7d
    lushr: {
        uint32_t shamt = pop(f) & 0b111111; // at most 63

        uint32_t hi = pop(f);
        uint32_t lo = pop(f);
        uint64_t num = ((uint64_t)hi << 32) | lo;

        num = num >> shamt;

        push(f, num & 0xFFFFFFFF);
        push(f, (num >> 32) & 0xFFFFFFFF);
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

    // 7f
    land: {
        uint32_t hi_2 = pop(f);
        uint32_t lo_2 = pop(f);
        uint64_t num2 = ((uint64_t)hi_2 << 32 )| lo_2;

        uint32_t hi_1 = pop(f);
        uint32_t lo_1 = pop(f);
        uint64_t num1 = ((uint64_t)hi_1 << 32) | lo_1;

        uint64_t res = num1 & num2;

        push(f, res & 0xFFFFFFFF);
        push(f, (res >> 32) & 0xFFFFFFFF);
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

    // 81
    lor: {
        uint32_t hi_2 = pop(f);
        uint32_t lo_2 = pop(f);
        uint64_t num2 = ((uint64_t)hi_2 << 32 )| lo_2;

        uint32_t hi_1 = pop(f);
        uint32_t lo_1 = pop(f);
        uint64_t num1 = ((uint64_t)hi_1 << 32) | lo_1;

        uint64_t res = num1 | num2;

        push(f, res & 0xFFFFFFFF);
        push(f, (res >> 32) & 0xFFFFFFFF);
        f->pc++;
        return 0;
    }

    // 82
    ixor: {
        int32_t value2 = pop(f);
        int32_t value1 = pop(f);
        push(f, value1 ^ value2);
        f->pc++;
        return 0;
    }

    // 83
    lxor: {
        uint32_t hi_2 = pop(f);
        uint32_t lo_2 = pop(f);
        uint64_t num2 = ((uint64_t)hi_2 << 32 )| lo_2;

        uint32_t hi_1 = pop(f);
        uint32_t lo_1 = pop(f);
        uint64_t num1 = ((uint64_t)hi_1 << 32) | lo_1;

        uint64_t res = num1 ^ num2;

        push(f, res & 0xFFFFFFFF);
        push(f, (res >> 32) & 0xFFFFFFFF);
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

    // 85
    i2l: {
        int32_t integer = pop(f);
        int64_t longint = (int64_t) integer;
        push(f, longint & 0xFFFFFFFF);
        push(f, (longint >> 32) & 0xFFFFFFFF);
        f->pc++;
        return 0;
    }

    // 86 
    i2f: {
        int32_t integer = pop(f);
        float flt = (float) integer;
        int32_t bits;
        memcpy(&bits, &flt, sizeof(float));
        push(f, bits);
        f->pc++;
        return 0;
    }

    // 87
    i2d: {
        int32_t integer = pop(f);
        double doub = (double) integer;
        uint64_t bits;
        memcpy(&bits, &doub, sizeof(double));
        push(f, bits & 0xFFFFFFFF);
        push(f, (bits >> 32) & 0xFFFFFFFF);
        f->pc++;
        return 0;
    }

    // 88
    l2i: {
        uint32_t hi = pop(f); // discarded
        uint32_t lo = pop(f);
        push(f, lo);
        f->pc++;
        return 0;
    } 

    // 89
    l2f: {
        uint32_t hi = pop(f); // discarded
        uint32_t lo = pop(f);
        uint64_t num = ((uint64_t)hi << 32 )| lo;

        float flt = (float) num;
        uint32_t flt_bits;
        memcpy(&flt_bits, &flt, sizeof(uint32_t));
        push(f, flt_bits);
        f->pc++;
        return 0;
    } 

    // 8a
    l2d: {
        uint32_t hi = pop(f); // discarded
        uint32_t lo = pop(f);
        uint64_t num = ((uint64_t)hi << 32 )| lo;

        double doub = (double) num;
        uint64_t doub_bits;
        memcpy(&doub_bits, &doub, sizeof(uint64_t));
       
        push(f, doub_bits & 0xFFFFFFFF);
        push(f, (doub_bits >> 32) & 0xFFFFFFFF);
        
        f->pc++;
        return 0;
    } 

    // 8b
    f2i: {
        int32_t float_bytes = pop(f);
        float flt;
        memcpy(&flt, &float_bytes, sizeof(float));
        int32_t integer = (int32_t) flt;
        push(f, integer);
        f->pc++;
        return 0;
    }

    // 8c
    f2l: {
        int32_t float_bytes = pop(f);
        float flt;
        memcpy(&flt, &float_bytes, sizeof(float));
        int64_t long_int = (int64_t) flt;
        push(f, long_int & 0xFFFFFFFF);
        push(f, (long_int >> 32) & 0xFFFFFFFF);
        f->pc++;
        return 0;
    }

    // 8d
    f2d: {
        int32_t float_bytes = pop(f);
        float flt;
        memcpy(&flt, &float_bytes, sizeof(float));

        double doub = (double) flt;
        uint64_t doub_bytes;
        memcpy(&doub_bytes, &doub, sizeof(uint64_t));

        push(f, doub_bytes & 0xFFFFFFFF);
        push(f, (doub_bytes >> 32) & 0xFFFFFFFF);
        f->pc++;
        return 0;
    }

    // 8e
    d2i: {
        uint32_t doub_hi = pop(f);
        uint32_t doub_lo = pop(f);

        uint64_t doub_bits = ((uint64_t)doub_hi << 32) | doub_lo;

        double doub;
        memcpy(&doub, &doub_bits, sizeof(double));

        int32_t integer = (int32_t) doub;

        push(f, integer);

        f->pc++;
        return 0;
    }

    // 8f
    d2l: {
        uint32_t doub_hi = pop(f);
        uint32_t doub_lo = pop(f);

        uint64_t doub_bits = ((uint64_t)doub_hi << 32) | doub_lo;

        double doub;
        memcpy(&doub, &doub_bits, sizeof(double));

        int64_t long_int = (int64_t) doub;

        push(f, long_int & 0xFFFFFFFF);
        push(f, (long_int >> 32) & 0xFFFFFFFF);

        f->pc++;
        return 0;
    }

    // 90
    d2f: {
        uint32_t doub_hi = pop(f);
        uint32_t doub_lo = pop(f);

        uint64_t doub_bits = ((uint64_t)doub_hi << 32) | doub_lo;

        double doub;
        memcpy(&doub, &doub_bits, sizeof(double));

        float flt = (float) doub;
        uint32_t flt_bits;
        memcpy(&flt_bits, &flt, sizeof(uint32_t));

        push(f, flt_bits);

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

    // 94
    lcmp: {
        uint32_t hi_2 = pop(f);
        uint32_t lo_2 = pop(f);
        uint64_t num2 = ((uint64_t)hi_2 << 32 )| lo_2;

        uint32_t hi_1 = pop(f);
        uint32_t lo_1 = pop(f);
        uint64_t num1 = ((uint64_t)hi_1 << 32) | lo_1;

        int32_t val = 0;
        if (num1 > num2) val = 1;
        if (num1 < num2) val = -1;

        push(f, val);
        f->pc++;
        return 0;
    }

    // 95
    fcmpl: {
        uint32_t value2_bits = pop(f);
        uint32_t value1_bits = pop(f);
        float value1, value2;
        memcpy(&value1, &value1_bits, sizeof(float));
        memcpy(&value2, &value2_bits, sizeof(float));

        if (isnan(value1) || isnan(value2)) {
            push(f, -1);
        } else if (value1 > value2) {
            push(f, 1);
        } else if (value1 < value2) {
            push(f, -1);
        } else {
            push(f, 0);
        }
        f->pc++;
        return 0;
    }

    // 96
    fcmpg: {
        uint32_t value2_bits = pop(f);
        uint32_t value1_bits = pop(f);
        float value1, value2;
        memcpy(&value1, &value1_bits, sizeof(float));
        memcpy(&value2, &value2_bits, sizeof(float));

        if (isnan(value1) || isnan(value2)) {
            push(f, 1);
        } else if (value1 > value2) {
            push(f, 1);
        } else if (value1 < value2) {
            push(f, -1);
        } else {
            push(f, 0);
        }
        f->pc++;
        return 0;
    }

    // 97
    dcmpl: {
        uint32_t val_2_hi = pop(f);
        uint32_t val_2_lo = pop(f);

        uint32_t val_1_hi = pop(f);
        uint32_t val_1_lo = pop(f);

        uint64_t bits_2 = ((uint64_t)val_2_hi << 32) | val_2_lo;
        uint64_t bits_1 = ((uint64_t)val_1_hi << 32) | val_1_lo;

        double val_1, val_2, res;

        memcpy(&val_2, &bits_2, sizeof(double));
        memcpy(&val_1, &bits_1, sizeof(double));

        if (isnan(val_1) || isnan(val_2)) {
            push(f, -1);
        } else if (val_1 > val_2) {
            push(f, 1);
        } else if (val_1 < val_2) {
            push(f, -1);
        } else {
            push(f, 0);
        }
        f->pc++;
        return 0;
    }

    // 98
    dcmpg: {
        uint32_t val_2_hi = pop(f);
        uint32_t val_2_lo = pop(f);

        uint32_t val_1_hi = pop(f);
        uint32_t val_1_lo = pop(f);

        uint64_t bits_2 = ((uint64_t)val_2_hi << 32) | val_2_lo;
        uint64_t bits_1 = ((uint64_t)val_1_hi << 32) | val_1_lo;

        double val_1, val_2, res;

        memcpy(&val_2, &bits_2, sizeof(double));
        memcpy(&val_1, &bits_1, sizeof(double));

        if (isnan(val_1) || isnan(val_2)) {
            push(f, 1);
        } else if (val_1 > val_2) {
            push(f, 1);
        } else if (val_1 < val_2) {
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
            ((int16_t)f->code[f->pc + 1] << 8) |
             f->code[f->pc + 2]
        );
            f->pc += offset;
        return 0;
    }

    // a8
    jsr: {
        int16_t offset = (int16_t) (
            (int16_t)(f->code[f->pc + 1] << 8) |
             f->code[f->pc + 2]
        );

        push(f, f->pc + 3);

        f->pc = f->pc + (int32_t)offset;

        return 0;
    }

    // a9
    ret: {
        uint8_t index = f->code[f->pc + 1];
        f->pc = f->local_variables[index];
        return 0;
    }

    // aa
    tableswitch: {
        // as many as needed to 4-align the default
        uint8_t pad_bytes = (3 - (f->pc % 4));
        uint32_t base = f->pc + pad_bytes;

        int32_t _default = (int32_t) (
            ((uint32_t)f->code[base + 1] << 24) |
            ((uint32_t)f->code[base + 2] << 16) |
            ((uint32_t)f->code[base + 3] << 8)  |
            ((uint32_t)f->code[base + 4]) 
        );

        int32_t low = (int32_t) (
            ((uint32_t)f->code[base + 5] << 24) |
            ((uint32_t)f->code[base + 6] << 16) |
            ((uint32_t)f->code[base + 7] << 8)  |
            ((uint32_t)f->code[base + 8]) 
        );

        int32_t high = (int32_t) (
            ((uint32_t)f->code[base + 9] << 24)  |
            ((uint32_t)f->code[base + 10] << 16) |
            ((uint32_t)f->code[base + 11] << 8)  |
            ((uint32_t)f->code[base + 12]) 
        );
    
        int32_t index = pop(f);

        if (index < low || index > high) {
            f->pc += _default;
            return 0;
        }

        // JVM spec guarantees low <= high, no underflow
        uint32_t offset_base = base + 13 + ((index - low) * 4);

        int32_t offset = (int32_t) (
            ((uint32_t)f->code[offset_base] << 24)     |
            ((uint32_t)f->code[offset_base + 1] << 16) |
            ((uint32_t)f->code[offset_base + 2] << 8)  |
            ((uint32_t)f->code[offset_base + 3]) 
        );

        f->pc += offset;
        return 0;
    }

    // ab
    lookupswitch: {
        uint8_t pad_bytes = (3 - (f->pc % 4));
        uint32_t base = f->pc + pad_bytes;

        int32_t _default = (int32_t) (
            ((uint32_t)f->code[base + 1] << 24) |
            ((uint32_t)f->code[base + 2] << 16) |
            ((uint32_t)f->code[base + 3] << 8)  |
            ((uint32_t)f->code[base + 4]) 
        );

        int32_t num_pairs = (int32_t) (
            ((uint32_t)f->code[base + 5] << 24) |
            ((uint32_t)f->code[base + 6] << 16) |
            ((uint32_t)f->code[base + 7] << 8)  |
            ((uint32_t)f->code[base + 8]) 
        );

        if (num_pairs < 0) {
            printLog(FATAL, "LOOKUPSWITCH num_pairs was lower than 0");
            return -1;
        }

        int32_t key = pop(f);
        uint32_t match_base = base + 8;

        // binary search, JVM specs ensures sorted keys
        int32_t left = 0;
        int32_t right = num_pairs - 1;

        while (left <= right) {
            int32_t mid = left + (right - left) / 2;
            
            int32_t curr_match = (int32_t) (
                ((uint32_t)f->code[match_base + 1 + (mid * 8)] << 24) |
                ((uint32_t)f->code[match_base + 2 + (mid * 8)] << 16) |
                ((uint32_t)f->code[match_base + 3 + (mid * 8)] << 8)  |
                ((uint32_t)f->code[match_base + 4 + (mid * 8)]) 
            );

            if (curr_match == key) {
                int32_t offset = (int32_t) (
                    ((uint32_t)f->code[match_base + 5 + (mid * 8)] << 24) |
                    ((uint32_t)f->code[match_base + 6 + (mid * 8)] << 16) |
                    ((uint32_t)f->code[match_base + 7 + (mid * 8)] << 8)  |
                    ((uint32_t)f->code[match_base + 8 + (mid * 8)]) 
                );
                
                f->pc += offset;
                return 0;
            }

            if (curr_match < key) {
                left = mid + 1;  // upper
            } else {
                right = mid - 1; // lower
            }
        }

        // key not found, jump to default
        f->pc += _default;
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

    // ad
    lreturn: {
        uint32_t hi = pop(f);
        uint32_t lo = pop(f);

        Frame* popped = popFrame(t);
        freeFrame(popped);

        if (t->current_frame == NULL) {
            return 2;
        }

        // Push back onto the CALLER'S stack
        push(t->current_frame, lo);
        push(t->current_frame, hi);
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

        ClassFile* target_class_file = getClassFileSymbolic(class_name, ht);

        if (target_class_file->init_state == CLASS_UNINITIALIZED)
            if (recursiveTryPrepareClinit(target_class_file, t, e, h, ht)) {
                printLog(FATAL, "Failed to <clinit> on %s", class_name);
                return -1;
        }

        ResolvedStaticField rf;
        if (resolveStaticField(target_class_file, name, descriptor, ht, &rf) != 0) {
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

        ClassFile* target_class_file = getClassFileSymbolic(class_name, ht);

        if (target_class_file->init_state == CLASS_UNINITIALIZED)
            if (recursiveTryPrepareClinit(target_class_file, t, e, h, ht)) {
                printLog(FATAL, "Failed to <clinit> on %s", class_name);
                return -1;
        }

        ResolvedStaticField rf;
        if (resolveStaticField(target_class_file, name, descriptor, ht, &rf) != 0) {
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

    //TODO: make getfield/putfield work properly with long/doubles

    // b4
    getfield: {
        uint16_t cp_index = (f->code[f->pc + 1] << 8) | f->code[f->pc + 2];

        cp_info* field_ref = &f->clazz->constant_pool[cp_index];
        cp_info* name_and_type = &f->clazz->constant_pool[field_ref->info.ref_info.name_and_type_index];
        
        const char* f_name = cpGetUtf8(f->clazz, name_and_type->info.name_and_type_info.name_index);
        const char* f_desc = cpGetUtf8(f->clazz, name_and_type->info.name_and_type_info.descriptor_index);

        uint32_t obj_handle = (uint32_t)pop(f);

        if (obj_handle == 0) {
            return raiseException(t, e, h, ht, "java/lang/NullPointerException", "GETFIELD tried to access NULL object");
        }

        // resolve the object pointer from handle table
        JavaObject* obj = getObject(obj_handle, h);
        if (obj == NULL) {
            printLog(FATAL, "VM Error: Invalid object handle ref %d", obj_handle);
            return -1;
        }

        // find the field index offset inside the object's class metadata
        ResolvedInstanceField rf;
        if (resolveInstanceField(obj->as.instance.clazz, f_name, f_desc, ht, &rf) != 0) {
            return raiseException(t, e, h, ht, "java/lang/NoSuchFieldError", "Field not found in class");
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
            return raiseException(t, e, h, ht, "java/lang/NullPointerException", "PUTFIELD tried to access NULL object");
        }

        // resolve the object pointer from handle table
        JavaObject* obj = getObject(obj_handle, h);
        if (obj == NULL) {
            printLog(FATAL, "VM Error: Invalid object handle ref %d", obj_handle);
            return -1;
        }

        // find the field index offset inside the object's class metadata
        ResolvedInstanceField rf;
        if (resolveInstanceField(obj->as.instance.clazz, f_name, f_desc, ht, &rf) != 0) {
            return raiseException(t, e, h, ht, "java/lang/NoSuchFieldError", "Field not found in class");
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

        int num_args = countArguments(m_desc);
        uint32_t obj_handle = (uint32_t)f->operand_stack[f->stack_pointer - 1 - num_args]; // peek, not pop

        if (obj_handle == 0) {
            return raiseException(t, e, h, ht, "java/lang/NullPointerException", "invokevirtual on null reference");
        }

        JavaObject* obj = getObject(obj_handle, h);
        ClassFile* runtime_class = NULL;
        if (obj->kind == OBJ_ARRAY) {
            runtime_class = getClassFileSymbolic("java/lang/Object", ht);
        } else {
            runtime_class = obj->as.instance.clazz;
        }
        
        cp_info* runtime_class_name_info = &runtime_class->constant_pool[runtime_class->this_class];
        const char* runtime_class_name = cpGetUtf8(runtime_class, runtime_class_name_info->info.class_info.name_index);

        ResolvedMethod rm;
        if (resolveVirtualMethod(runtime_class, m_name, m_desc, ht, &rm) != 0) {
            printLog(FATAL, "invokevirtual: For object %s %s.%s not found on class or superclasses",runtime_class_name, m_name, m_desc);
            raiseException(t, e, h, ht, "VM:MethodNotFound", "Method not found");
            return 1;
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
            f->pc -= 3; // rewind to the call instruction for correct exception-table matching / backtrace
            freeFrame(new_frame);
            return raiseException(t, e, h, ht, "java/lang/StackOverflowError", "Stack overflowed on call");
        }

        return 0;
    }

    // b7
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

        ClassFile* target_class_file = getClassFileSymbolic(target_class_name, ht);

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

        if (target_method->access_flags & ACC_NATIVE) {
            cp_info* class_entry = &f->clazz->constant_pool[method_ref->info.ref_info.class_index];
            const char* target_class_name = cpGetUtf8(f->clazz, class_entry->info.class_info.name_index);

            int native_status = runNative(target_class_name, m_name, m_desc, t, h, ht);

            if (native_status == 0) {
                f->pc += 3;
                return 0;
            } else if (native_status == -1) {
                printLog(FATAL, "invokespecial: native method %s %s.%s could not be hooked: not in table", target_class_name, m_name, m_desc);
                raiseException(t, e, h, ht, "java/lang/UnsatisfiedLinkError", "native method not found");
                return 1;
            } else {
                printLog(FATAL, "invokespecial: native method %s %s.%s returned error code %d", target_class_name, m_name, m_desc, native_status);
            }
            return -1; 
        }

        if (target_code == NULL) {
            printLog(FATAL, "Method %s%s has no Code attribute", m_name, m_desc);
            return -1;
        }

        // create new frame  in the context of target_class_file
        Frame* new_frame = createFrame(target_class_file, target_code, target_method->name_index);
        int num_args = countArguments(m_desc);
        
        // Transfer arguments PLUS the 'this' object handle
        for (int i = num_args; i >= 0; i--) {
            new_frame->local_variables[i] = pop(f);
        }

        // update thread state and push frame
        f->pc += 3; 
        int callStackStatus = pushFrame(t, new_frame);
        if (callStackStatus == -1) {
            f->pc -= 3; // rewind to the call instruction for correct exception-table matching / backtrace
            freeFrame(new_frame); 
            return raiseException(t, e, h, ht, "java/lang/StackOverflowError", "Stack overflowed on call");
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

        ClassFile* target_class_file = getClassFileSymbolic(target_class_name, ht);
        if (target_class_file == NULL) {
            printLog(FATAL, "INVOKESTATIC Target class could not be loaded");
            return -1; // loader failed, halt
        }

        if (target_class_file->init_state == CLASS_UNINITIALIZED)
            if (recursiveTryPrepareClinit(target_class_file, t, e, h, ht)) {
                printLog(FATAL, "Failed to <clinit> on %s", target_class_name);
                return -1;
        }

        // Search the TARGET class for this method
        ResolvedMethod rm;
        if (resolveVirtualMethod(target_class_file, m_name, m_desc, ht, &rm) != 0) {
            printLog(FATAL, "invokeinterface: %s%s not found on class or superclasses", m_name, m_desc);
            return -1;
        }


        const char* resolved_name = cpGetUtf8(rm.class_file, rm.method->name_index);
        const char* resolved_desc = cpGetUtf8(rm.class_file, rm.method->descriptor_index);

        ClassFile* runtime_class = rm.class_file;
        cp_info* runtime_class_name_info = &runtime_class->constant_pool[runtime_class->this_class];
        const char* runtime_class_name = cpGetUtf8(runtime_class, runtime_class_name_info->info.class_info.name_index);

        printLog(VERBOSE, "INVOKESTATIC: call site wants %s::%s%s -> resolved to %s::%s%s", target_class_name, m_name, m_desc,  runtime_class_name, resolved_name, resolved_desc);

        method_info* target_method = rm.method;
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
                raiseException(t, e, h, ht, "java/lang/UnsatisfiedLinkError", "native method not found");
                return 1;
            } else {
                printLog(FATAL, "invokestatic: native method %s %s.%s returned error code %d", target_class_name, m_name, m_desc, native_status);
                return -1; 
            }
        }

        // find the Code Attribute within the target class attributes
        code_attribute* target_code = rm.code;

        if (target_code == NULL) {
            printLog(FATAL, "code_attribute in INVOKESTATIC was null for %s%s", m_name, m_desc);
            exit(1);
        }

        // create new frame executing inside the target class context
        Frame* new_frame = createFrame(rm.class_file, target_code, target_method->name_index);

        int num_args = countArguments(m_desc);
        
        // pop them in reverse order (top of stack is the LAST argument)
        for (int i = num_args - 1; i >= 0; i--) {
            new_frame->local_variables[i] = pop(f);
        }

        // update thread state
        f->pc += 3; // advance caller BEFORE pushing the new frame

        // on push, check stack for overflows
        int callStackStatus = pushFrame(t, new_frame);
        if (callStackStatus == -1) {
            f->pc -= 3; // rewind to the call instruction for correct exception-table matching / backtrace
            freeFrame(new_frame); // never got pushed, so it was leaking otherwise
            return raiseException(t, e, h, ht, "java/lang/StackOverflowError", "Stack overflowed on call");
        }

        return 0;
    }

    // ba
    invokeinterface: { // basically invokevirtual with a pc+=5
        uint16_t index = (f->code[f->pc + 1] << 8) | f->code[f->pc + 2];

        cp_info* method_ref = &f->clazz->constant_pool[index];
        cp_info* name_and_type = &f->clazz->constant_pool[method_ref->info.ref_info.name_and_type_index];
    
        const char* m_name = cpGetUtf8(f->clazz, name_and_type->info.name_and_type_info.name_index);
        const char* m_desc = cpGetUtf8(f->clazz, name_and_type->info.name_and_type_info.descriptor_index);

        int num_args = countArguments(m_desc);
        uint32_t obj_handle = (uint32_t)f->operand_stack[f->stack_pointer - 1 - num_args]; // peek, not pop

        if (obj_handle == 0) {
            return raiseException(t, e, h, ht, "java/lang/NullPointerException", "invokeinterface on null reference");
        }

        JavaObject* obj = getObject(obj_handle, h);
        ClassFile* runtime_class = obj->as.instance.clazz;

        ResolvedMethod rm;
        if (resolveVirtualMethod(runtime_class, m_name, m_desc, ht, &rm) != 0) {
            printLog(FATAL, "invokeinterface: %s%s not found on class or superclasses", m_name, m_desc);
            return -1;
        }

        method_info* m_inf = rm.method;

        if (m_inf->access_flags & ACC_NATIVE) {
            cp_info* class_entry = &f->clazz->constant_pool[method_ref->info.ref_info.class_index];
            const char* target_class_name = cpGetUtf8(f->clazz, class_entry->info.class_info.name_index);

            int native_status = runNative(target_class_name, m_name, m_desc, t, h, ht);

            if (native_status == 0) {
                f->pc += 5;
                return 0;
            } else if (native_status == -1) {
                printLog(FATAL, "invokeinterface: native method %s %s.%s could not be hooked: not in table", runtime_class, m_name, m_desc);
            } else {
                printLog(FATAL, "invokeinterface: native method %s %s.%s returned error code %d", runtime_class, m_name, m_desc, native_status);
            }

            return -1; 
        }

        if (rm.code == NULL) {
            printLog(FATAL, "invokeinterface: %s%s has no Code attribute", m_name, m_desc);
            return -1;
        }

        Frame* new_frame = createFrame(rm.class_file, rm.code, rm.method->name_index);
        for (int i = num_args; i >= 0; i--) {           // >= 0 to include 'this'
            new_frame->local_variables[i] = pop(f);      // NOW pop, all args + this
        }

        f->pc += 5;

        int callStackStatus = pushFrame(t, new_frame);
        if (callStackStatus == -1) {
            f->pc -= 5; // rewind to the call instruction for correct exception-table matching / backtrace
            freeFrame(new_frame);
            return raiseException(t, e, h, ht, "java/lang/StackOverflowError", "Stack overflowed on call");
        }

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
        ClassFile* class_to_instantiate = getClassFileSymbolic(target_class_name, ht);
        if (class_to_instantiate == NULL) {
            printLog(FATAL, "Could not find class to instantiate in new");
            return -1;
        }

        if (class_to_instantiate->init_state == CLASS_UNINITIALIZED)
            if (recursiveTryPrepareClinit(class_to_instantiate, t, e, h, ht)) {
                printLog(FATAL, "Failed to <clinit> on %s", target_class_name);
                return -1;
        }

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

        if (arr == NULL) {
            raiseException(t, e, h, ht, "java/lang/NullPointerException", "Tried to ARRAYLENGTH null");
            return 1;
        }

        if (arr->kind != OBJ_ARRAY) {
            printLog(FATAL, "ARRAYLENGTH: Tried to use regular object as array");
            raiseException(t, e, h, ht, "CappuccinoVMException", "Showing backtrace...");
            return 1;
        }

        int32_t len = arr->as.array.length;
        push(f, len);

        f->pc++;
        return 0;
    }

    // bf
    athrow: {
        uint32_t throwable_handle = pop(f);

        // per spec: throwing a null reference raises a NullPointerException instead
        if (throwable_handle == 0) {
            return raiseException(t, e, h, ht, "java/lang/NullPointerException", "Cannot throw null");
        }

        return throwObjectHandle(t, e, h, ht, throwable_handle);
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
            push(f, object_handle);
            f->pc += 3;
            return 0;
        } else {
            if (isInstanceOf(object->as.instance.clazz, target_class, ht)) {
                f->pc += 3;
                push(f, object_handle);
                return 0;
            } else {
                return raiseException(t, e, h, ht, "java/lang/ClassCastException", "checkcast failed");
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
            push(f, isInstanceOf(object->as.instance.clazz, target_class, ht));
        }

        f->pc += 3;
        return 0;
    }

    // c4
    // NOTE: wide is a special opcode: it modifies the behavior of the
    // next opcode. So, instead of setting a flag and checking every time
    // (which isn't great for branch predictors and wastes time) we can just
    // have a mini-dispatch-table WITHIN wide. We run 2 instructions at once 
    wide: {
        static void* wide_dispatch_table[] = {
            [0 ... 255] = &&wide_unimplemented,
            // 32b iload, fload, aload
            [0x15] = &&wide_iload,    [0x17] = &&wide_iload,   [0x19] = &&wide_iload,
            // 64b lload, dload
            [0x16] = &&wide_lload,    [0x18] = &&wide_lload,
            // 32b istore, fstore, astore
            [0x36] = &&wide_istore,   [0x38] = &&wide_istore,  [0x3A] = &&wide_istore, 
            // 64b lstore, dstore
            [0x37] = &&wide_lstore,   [0x39] = &&wide_lstore, 
            // iinc and ret are different
            [0x36] = &&wide_iinc,     [0xA9] = &&wide_ret 

        };

        uint8_t next_op = f->code[f->pc + 1];
        uint16_t index = (f->code[f->pc + 2] << 8) | f->code[f->pc + 3];

        goto *wide_dispatch_table[next_op];

        wide_iload:
            push(f, f->local_variables[index]);
            f->pc += 4;
            return 0;

        wide_lload:
            push(f, f->local_variables[index]);
            push(f, f->local_variables[index + 1]);
            f->pc += 4;
            return 0;

        wide_istore:
            int32_t val = pop(f);
            f->local_variables[index] = val;
            f->pc += 4;
            return 0;

        wide_lstore:
            int32_t hi = pop(f);
            int32_t lo = pop(f);
            f->local_variables[index] = hi;
            f->local_variables[index + 1] = lo;
            f->pc += 4;
            return 0;

        wide_iinc:
            int16_t const_val = (int16_t)((f->code[f->pc + 4] << 8) | f->code[f->pc + 5]);
            f->local_variables[index] += const_val;
            f->pc += 6;
            return 0;
            
        wide_ret:
            f->pc = f->local_variables[index];
            return 0;

        wide_unimplemented:
            printLog(FATAL, "WIDE instruction was followed by invalid opcode %02x");
            return -1;
    }

    // c5
    multianewarray: {
        uint16_t cp_index = (f->code[f->pc + 1] << 8) | f->code[f->pc + 2];
        uint8_t dimensions = f->code[f->pc + 3];

        cp_info* class_entry = &f->clazz->constant_pool[cp_index];
        const char* descriptor = cpGetUtf8(f->clazz, class_entry->info.class_info.name_index);

        uint8_t innermost_type = parseArrayType(descriptor);

        // pop the dimension lengths off the stack IN REVERSE ORDER
        int32_t counts[255]; // max is 255
        for (int i = dimensions - 1; i >= 0; i--) {
            counts[i] = pop(f);
            
            if (counts[i] < 0) {
                return raiseException(t, e, h, ht, "java/lang/NegativeArraySizeException", "Dimension < 0 in multianewarray");
            }
        }

        uint32_t root_array_handle = allocateMultiArray(h, t, ht, counts, 0, dimensions, innermost_type);
        push(f, root_array_handle);
        f->pc += 4;
        
        return 0;
    }

    // c6
    ifnull: {
        int16_t offset = (int16_t) ((f->code[f->pc + 1] << 8) | f->code[f->pc + 2]);
        int32_t val = pop(f);
        if (val == 0) {
            f->pc += offset;
        } else {
            f->pc += 3;
        }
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

    // c8 
    goto_w: {
        int32_t offset = (int32_t) (
            ((int32_t)f->code[f->pc + 1] << 24) |
            ((int32_t)f->code[f->pc + 2] << 16) |
            ((int32_t)f->code[f->pc + 3] << 8)  |
            ((int32_t)f->code[f->pc + 4]) 
        );
        f->pc += offset;
        return 0;
    }

    // c9
    jsr_w: {
        int32_t offset = (int32_t) (
            ((int32_t)f->code[f->pc + 1] << 24) |
            ((int32_t)f->code[f->pc + 2] << 16) |
            ((int32_t)f->code[f->pc + 3] << 8)  |
            ((int32_t)f->code[f->pc + 4]) 
        );

        push(f, f->pc + 3);

        f->pc = f->pc + offset;

        return 0;
    }

    unimplemented:
        printLog(FATAL, "Unimplemented opcode 0x%02X at PC %d", op, f->pc);
        raiseException(t, e, h, ht, "CappuccinoVMException", "Opcode not implemented");
        return -1; // Halt execution
}


// Snapshot the call stack into e->backtrace/e->throw_pc. Must happen BEFORE
// any unwinding starts, since throwObjectHandle pops/frees frames as it searches
static void captureBacktrace(Thread* t, Exception* e) {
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


// Best-effort extraction of a printable name/message from a live exception object

// NOTE: this GUESSES that a String field literally named "detailMessage" holds
// the detail message, since this VM doesn't have visibility into the
// actual Throwable class layout. If your class uses a different field name
// (e.g. "message"), update the resolve_instance_field() call
static void describeExceptionObject(JavaObject* obj, ClassFileHashTable* ht, Heap* h, Exception* e) {
    cp_info* class_entry = &obj->as.instance.clazz->constant_pool[obj->as.instance.clazz->this_class];
    const char* class_name = cpGetUtf8(obj->as.instance.clazz, class_entry->info.class_info.name_index);

    strncpy(e->name, class_name, sizeof(e->name) - 1);
    e->name[sizeof(e->name) - 1] = '\0';

    e->message[0] = '\0'; // default: no message available

    ResolvedInstanceField rf;                  // NOTE: CHANGE THIS BELOW!!
    if (resolveInstanceField(obj->as.instance.clazz, "detailMessage", "Ljava/lang/String;", ht, &rf) != 0) {
        return; // no such field - fine, just no message text
    }

    uint32_t msg_handle = (uint32_t) obj->as.instance.fields[rf.absolute_offset];
    if (msg_handle == 0) return; // message was never set

    JavaObject* msg_obj = getObject(msg_handle, h);
    if (msg_obj == NULL || msg_obj->kind != OBJ_INSTANCE) return;

    StringLayout layout = resolveStringLayout(msg_obj->as.instance.clazz);
    uint32_t chars_handle = (uint32_t) msg_obj->as.instance.fields[layout.value_slot];
    int32_t count  = msg_obj->as.instance.fields[layout.count_slot];
    int32_t offset = msg_obj->as.instance.fields[layout.offset_slot];

    JavaObject* chars_obj = getObject(chars_handle, h);
    if (chars_obj == NULL || chars_obj->kind != OBJ_ARRAY) return;

    uint16_t* chars = (uint16_t*) chars_obj->as.array.data;
    int n = count;
    if (n > (int)sizeof(e->message) - 1) n = (int)sizeof(e->message) - 1;
    for (int i = 0; i < n; i++) {
        e->message[i] = (char) chars[offset + i]; // lossy ASCII-only, fine for diagnostics
    }
    e->message[n] = '\0';
}


// call opcodes modify the PC, so this is necessary
static uint32_t call_site_pc(Frame* f) {
    if (f->pc >= 3) {
        uint8_t op = f->code[f->pc - 3];
        if (op == 0xB6 || op == 0xB7 || op == 0xB8) { // invokevirtual/special/static
            return f->pc - 3;
        }
    }
    if (f->pc >= 5) {
        uint8_t op = f->code[f->pc - 5];
        if (op == 0xB9) { // invokeinterface
            return f->pc - 5;
        }
    }
    return f->pc; // shouldn't normally happen
}


int throwObjectHandle(Thread* t, Exception* e, Heap* h, ClassFileHashTable* ht, uint32_t obj_handle) {
    captureBacktrace(t, e);
    e->obj_handle = obj_handle;

    JavaObject* obj = getObject(obj_handle, h);
    if (obj == NULL || obj->kind != OBJ_INSTANCE) {
        printLog(FATAL, "throwObjectHandle: handle %u is not a valid Throwable instance", obj_handle);
        return -1;
    }
    ClassFile* obj_class = obj->as.instance.clazz;

    int is_originating_frame = 1;
    while (t->current_frame != NULL) {
        Frame* f = t->current_frame;
        code_attribute* code = f->frame_code;
        uint32_t match_pc = is_originating_frame ? f->pc : call_site_pc(f);

        for (int i = 0; i < code->exception_table_length; i++) {
            exception_table_entry* entry = &code->exception_table[i];

            if (match_pc < entry->start_pc || match_pc >= entry->end_pc) continue;

            int matches;
            if (entry->catch_type == 0) {
                matches = 1; // catch-all, used for "finally" blocks
            } else {
                cp_info* class_cp = &f->clazz->constant_pool[entry->catch_type];
                const char* catch_class_name = cpGetUtf8(f->clazz, class_cp->info.class_info.name_index);
                matches = isInstanceOf(obj_class, catch_class_name, ht);
            }

            if (matches) {
                // JVM spec: on entering a handler, the operand stack is
                // cleared down to just the exception reference.
                f->stack_pointer = 0;
                push(f, obj_handle);
                f->pc = entry->handler_pc;
                return 0;
            }
        }

        // no handler here: unwind and try the caller
        Frame* popped = popFrame(t);
        freeFrame(popped);
        is_originating_frame = 0;
    }

    // every frame unwound with no match: uncaught
    describeExceptionObject(obj, ht, h, e);
    return 1;
}


int raiseException(Thread* t, Exception* e, Heap* h, ClassFileHashTable* ht, const char* name, const char* message) {
    ClassFile* exc_class = getClassFileSymbolic(name, ht);

    if (exc_class == NULL) {
        // if the class is not in the classpath, we only print and exit
        printLog(WARNING, "raiseException: class %s not found on classpath - this exception cannot be caught by user code", name);

        e->obj_handle = 0;
        strncpy(e->name, name, sizeof(e->name) - 1);
        e->name[sizeof(e->name) - 1] = '\0';
        strncpy(e->message, message, sizeof(e->message) - 1);
        e->message[sizeof(e->message) - 1] = '\0';
        captureBacktrace(t, e);

        while (t->current_frame != NULL) {
            Frame* popped = popFrame(t);
            freeFrame(popped);
        }
        return 1;
    }

    // NOTE: does not run <clinit> for the exception class if it's
    // uninitialized - exception classes with real static-initializer logic
    // won't have it run before their first throw.

    // The object isn't reachable from any GC root yet
    uint32_t obj_handle = allocateObject(exc_class, h, t, ht);

    // Best-effort: see the note on describeExceptionObject()
    ResolvedInstanceField rf;
    if (resolveInstanceField(exc_class, "detailMessage", "Ljava/lang/String;", ht, &rf) == 0) {
        uint32_t msg_handle = createStringObject(message, (uint16_t) strlen(message), h, t, ht);
        JavaObject* obj = getObject(obj_handle, h);
        obj->as.instance.fields[rf.absolute_offset] = msg_handle;
    }


    return throwObjectHandle(t, e, h, ht, obj_handle);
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
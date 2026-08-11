#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "parsing.h"
#include "../log.h"

// =============================
// HELPERS TO HANDLE ENDIANNESS
// =============================

uint8_t readU1(FILE* fp) {
    uint8_t u1;
    fread(&u1, 1, 1, fp);
    return u1;
}

uint16_t readU2(FILE* fp) {
    uint8_t buf[2];
    uint16_t u2;
    fread(buf, 1, 2, fp);
    u2 = buf[0] << 8 | buf[1];
    return u2;
}

uint32_t readU4(FILE* fp) {
    uint8_t buf[4];
    uint32_t u4;
    fread(buf, 1, 4, fp);
    u4 = buf[0] << 24 | 
         buf[1] << 16 |
         buf[2] << 8  |
         buf[3];
    return u4;
}

// ==========================================
// MEMORY PARSING HELPERS (For Attributes)
// ==========================================

static uint16_t readU2Mem(uint8_t** ptr) {
    uint16_t val = ((*ptr)[0] << 8) | (*ptr)[1];
    *ptr += 2;
    return val;
}

static uint32_t readU4Mem(uint8_t** ptr) {
    uint32_t val = ((*ptr)[0] << 24) | 
                   ((*ptr)[1] << 16) | 
                   ((*ptr)[2] << 8)  | 
                   (*ptr)[3];
    *ptr += 4;
    return val;
}

static void readAttributeInfoMem(uint8_t** ptr, attribute_info* attr) {
    attr->attribute_name_index = readU2Mem(ptr);
    attr->attribute_length = readU4Mem(ptr);
    attr->info = NULL;
    if (attr->attribute_length > 0) {
        attr->info = (uint8_t*) malloc(attr->attribute_length);
        memcpy(attr->info, *ptr, attr->attribute_length);
        *ptr += attr->attribute_length;
    }
}

// Helper for descriptors
static int descriptorSlotWidth(const char* descriptor) {
    if (descriptor == NULL || descriptor[0] == '\0') return 1;
    if (descriptor[0] == 'J' || descriptor[0] == 'D') return 2;
    return 1;
}

// Reads a single constant_pool entry into "entry"
// Returns how many constant_pool "slots" this entry occupies
// (1 normally, 2 for Long/Double, per the spec)
static int readCpInfo(FILE* fp, cp_info* entry) {
    entry->tag = readU1(fp);

    switch (entry->tag) {
        case CONSTANT_Class:
            entry->info.class_info.name_index = readU2(fp);
            return 1;

        case CONSTANT_Fieldref:
        case CONSTANT_Methodref:
        case CONSTANT_InterfaceMethodref:
            entry->info.ref_info.class_index = readU2(fp);
            entry->info.ref_info.name_and_type_index = readU2(fp);
            return 1;

        case CONSTANT_String:
            entry->info.string_info.string_index = readU2(fp);
            return 1;

        case CONSTANT_Integer:
            entry->info.integer_info.bytes = readU4(fp);
            return 1;

        case CONSTANT_Float:
            entry->info.float_info.bytes = readU4(fp);
            return 1;

        case CONSTANT_Long:
            entry->info.long_info.high_bytes = readU4(fp);
            entry->info.long_info.low_bytes = readU4(fp);
            return 2;

        case CONSTANT_Double:
            entry->info.double_info.high_bytes = readU4(fp);
            entry->info.double_info.low_bytes = readU4(fp);
            return 2;

        case CONSTANT_NameAndType:
            entry->info.name_and_type_info.name_index = readU2(fp);
            entry->info.name_and_type_info.descriptor_index = readU2(fp);
            return 1;

        case CONSTANT_Utf8: {
            uint16_t length = readU2(fp);
            entry->info.utf8_info.length = length;
            entry->info.utf8_info.bytes = (uint8_t*) malloc(length + 1);
            if (length > 0) {
                fread(entry->info.utf8_info.bytes, 1, length, fp);
            }
            entry->info.utf8_info.bytes[length] = '\0'; // convenience, not part of the spec
            return 1;
        }

        default:
            printLog(FATAL, "Unknown constant pool tag %d", entry->tag);
            return 1;
    }
}

static void readAttributeInfo(FILE* fp, attribute_info* attr) {
    attr->attribute_name_index = readU2(fp);
    attr->attribute_length = readU4(fp);
    attr->info = NULL;
    if (attr->attribute_length > 0) {
        attr->info = (uint8_t*) malloc(attr->attribute_length);
        fread(attr->info, 1, attr->attribute_length, fp);
    }
}

static attribute_info* readAttributes(FILE* fp, uint16_t count) {
    if (count == 0) return NULL;
    attribute_info* attrs = (attribute_info*) malloc(count * sizeof(attribute_info));
    for (int i = 0; i < count; i++) {
        readAttributeInfo(fp, &attrs[i]);
    }
    return attrs;
}

static void freeAttributes(attribute_info* attrs, uint16_t count) {
    if (attrs == NULL) return;
    for (int i = 0; i < count; i++) {
        free(attrs[i].info);
    }
    free(attrs);
}

// field_info and method_info are read identically (same layout, JVMS 4.5/4.6)
static void readFieldInfo(FILE* fp, field_info* field) {
    field->access_flags = readU2(fp);
    field->name_index = readU2(fp);
    field->descriptor_index = readU2(fp);
    field->attributes_count = readU2(fp);
    field->attributes = readAttributes(fp, field->attributes_count);
}

static void readMethodInfo(FILE* fp, method_info* method) {
    method->access_flags = readU2(fp);
    method->name_index = readU2(fp);
    method->descriptor_index = readU2(fp);
    method->attributes_count = readU2(fp);
    method->attributes = readAttributes(fp, method->attributes_count);
}

static const char* tagName(uint8_t tag) {
    switch (tag) {
        case CONSTANT_Utf8:               return "Utf8";
        case CONSTANT_Integer:            return "Integer";
        case CONSTANT_Float:              return "Float";
        case CONSTANT_Long:               return "Long";
        case CONSTANT_Double:             return "Double";
        case CONSTANT_Class:              return "Class";
        case CONSTANT_String:             return "String";
        case CONSTANT_Fieldref:           return "Fieldref";
        case CONSTANT_Methodref:          return "Methodref";
        case CONSTANT_InterfaceMethodref: return "InterfaceMethodref";
        case CONSTANT_NameAndType:        return "NameAndType";
        default:                          return "(unusable slot)";
    }
}


ClassFile* parseClassFile(const char* path) {
    FILE* f = fopen(path, "rb");
    if (f == NULL) {
        return NULL;
    }

    ClassFile* cf = (ClassFile*) malloc(sizeof(ClassFile));
    if (cf == NULL) {
        printLog(FATAL, "Unable to allocate memory for file \"%s\"", path);
        fclose(f);
        return NULL;
    }

    // u4 magic
    cf->magic = readU4(f);
    if (cf->magic != JVM_MAGIC) {
        printLog(WARNING, "\"%s\" is not a valid class file (bad magic 0x%08X)", path, cf->magic);
        return NULL;
    }
    // u2 minor_version
    cf->minor_version = readU2(f);
    // u2 major_version;
    cf->major_version = readU2(f);
    // u2 constant_pool_count;
    cf->constant_pool_count = readU2(f);

    // cp_info constant_pool[constant_pool_count-1];
    //   As the size is variable, malloc it is.
    //   It overallocates by 1 (index 0 is unused per spec), but I ain't dealing with off-by-1
    cf->constant_pool = (cp_info*) malloc(cf->constant_pool_count * sizeof(cp_info));
    //   Now, read the pool. Valid indices run from 1 to constant_pool_count-1.
    int cp_idx = 1;
    while (cp_idx < cf->constant_pool_count) {
        int slots = readCpInfo(f, &cf->constant_pool[cp_idx]);
        if (slots == 2) {
            // Long/Double burn the following index; mark it unusable.
            cp_idx++;
            if (cp_idx < cf->constant_pool_count) {
                cf->constant_pool[cp_idx].tag = 0;
            }
        }
        cp_idx++;
    }

    // u2 access_flags;
    cf->access_flags = readU2(f);
    // u2 this_class;
    cf->this_class = readU2(f);
    // u2 super_class;
    cf->super_class = readU2(f);

    // u2 interfaces_count;
    cf->interfaces_count = readU2(f);
    // u2 interfaces[interfaces_count];
    cf->interfaces = NULL;
    if (cf->interfaces_count > 0) {
        cf->interfaces = (uint16_t*) malloc(cf->interfaces_count * sizeof(uint16_t));
        for (int i = 0; i < cf->interfaces_count; i++) {
            cf->interfaces[i] = readU2(f);
        }
    }

    // u2 fields_count;
    cf->fields_count = readU2(f);
    // field_info fields[fields_count];
    cf->fields = NULL;
    if (cf->fields_count > 0) {
        cf->fields = (field_info*) malloc(cf->fields_count * sizeof(field_info));
        for (int i = 0; i < cf->fields_count; i++) {
            readFieldInfo(f, &cf->fields[i]);
        }
    }

    // u2 methods_count;
    cf->methods_count = readU2(f);
    // method_info methods[methods_count];
    cf->methods = NULL;
    if (cf->methods_count > 0) {
        cf->methods = (method_info*) malloc(cf->methods_count * sizeof(method_info));
        for (int i = 0; i < cf->methods_count; i++) {
            readMethodInfo(f, &cf->methods[i]);
        }
    }

    // u2 attributes_count;
    cf->attributes_count = readU2(f);
    // attribute_info attributes[attributes_count];
    cf->attributes = readAttributes(f, cf->attributes_count);

    // Build the static field storage: walk fields, tally only ACC_STATIC ones,
    // account for long/double taking 2 slots.
    cf->static_value_offsets = (int*) malloc(cf->fields_count * sizeof(int));
    int slot_cursor = 0;

    for (int i = 0; i < cf->fields_count; i++) {
        if (!(cf->fields[i].access_flags & ACC_STATIC)) {
            cf->static_value_offsets[i] = -1;
            continue;
        }

        const char* desc = cpGetUtf8(cf, cf->fields[i].descriptor_index);
        cf->static_value_offsets[i] = slot_cursor;
        slot_cursor += descriptorSlotWidth(desc);
    }

    cf->static_slot_count = slot_cursor;
    cf->static_values = (slot_cursor > 0)
        ? (int32_t*) calloc(slot_cursor, sizeof(int32_t))  // calloc: default 0 per spec
        : NULL;
    cf->init_state = CLASS_UNINITIALIZED;

    fclose(f);
    return cf;
}

int freeClassFile(ClassFile* file) {
    if (file == NULL) return -1;

    if (file->constant_pool != NULL) {
        for (int i = 1; i < file->constant_pool_count; i++) {
            if (file->constant_pool[i].tag == CONSTANT_Utf8) {
                free(file->constant_pool[i].info.utf8_info.bytes);
            }
        }
        free(file->constant_pool);
    }

    free(file->interfaces);

    if (file->fields != NULL) {
        for (int i = 0; i < file->fields_count; i++) {
            freeAttributes(file->fields[i].attributes, file->fields[i].attributes_count);
        }
        free(file->fields);
    }

    if (file->methods != NULL) {
        for (int i = 0; i < file->methods_count; i++) {
            freeAttributes(file->methods[i].attributes, file->methods[i].attributes_count);
        }
        free(file->methods);
    }

    freeAttributes(file->attributes, file->attributes_count);

    free(file->static_values);
    free(file->static_value_offsets);

    free(file);
    return 0;
}

void printClassFile(const ClassFile* file) {
    if (file == NULL) {
        printf("(null ClassFile)\n");
        return;
    }

    printf("magic:               0x%08X\n", file->magic);
    printf("version:             %u.%u\n", file->major_version, file->minor_version);
    printf("constant_pool_count: %u\n", file->constant_pool_count);

    for (int i = 1; i < file->constant_pool_count; i++) {
        const cp_info* c = &file->constant_pool[i];
        printf("  #%-4d %-20s", i, tagName(c->tag));

        switch (c->tag) {
            case CONSTANT_Utf8:
                printf("%s\n", c->info.utf8_info.bytes);
                break;
            case CONSTANT_Class:
                printf("name_index=#%u\n", c->info.class_info.name_index);
                break;
            case CONSTANT_Fieldref:
            case CONSTANT_Methodref:
            case CONSTANT_InterfaceMethodref:
                printf("class_index=#%u, name_and_type_index=#%u\n",
                       c->info.ref_info.class_index, c->info.ref_info.name_and_type_index);
                break;
            case CONSTANT_String:
                printf("string_index=#%u\n", c->info.string_info.string_index);
                break;
            case CONSTANT_Integer: {
                int32_t v;
                memcpy(&v, &c->info.integer_info.bytes, sizeof(v));
                printf("%d\n", v);
                break;
            }
            case CONSTANT_Float: {
                float v;
                memcpy(&v, &c->info.float_info.bytes, sizeof(v));
                printf("%f\n", v);
                break;
            }
            case CONSTANT_Long: {
                uint64_t bits = ((uint64_t) c->info.long_info.high_bytes << 32) | c->info.long_info.low_bytes;
                printf("%lld\n", (long long) bits);
                break;
            }
            case CONSTANT_Double: {
                uint64_t bits = ((uint64_t) c->info.double_info.high_bytes << 32) | c->info.double_info.low_bytes;
                double v;
                memcpy(&v, &bits, sizeof(v));
                printf("%f\n", v);
                break;
            }
            case CONSTANT_NameAndType:
                printf("name_index=#%u, descriptor_index=#%u\n",
                       c->info.name_and_type_info.name_index, c->info.name_and_type_info.descriptor_index);
                break;
            default:
                // second half of a Long/Double, per spec
                printf("\n");
                break;
        }
    }

    printf("access_flags:        0x%04X\n", file->access_flags);
    printf("this_class:          #%u\n", file->this_class);
    printf("super_class:         #%u\n", file->super_class);
    printf("interfaces_count:    %u\n", file->interfaces_count);
    printf("fields_count:        %u\n", file->fields_count);
    printf("methods_count:       %u\n", file->methods_count);
    printf("attributes_count:    %u\n", file->attributes_count);

    printf("\nMethods:\n");
    for (int i = 0; i < file->methods_count; i++){
        method_info m = file->methods[i];
        printf(" %d: %s: \n", i, cpGetUtf8(file, m.name_index));
        printf("\tFlags: 0x%04x\n\tAttr.count: %d\n", m.access_flags, m.attributes_count);
        for (int i = 0; i < m.attributes_count; i++) {
            code_attribute* ca = parseCodeAttribute(file, &m.attributes[i]);
            if (ca == NULL) continue;
            printCodeAttribute(ca);
        }
    }
}


char* resolveSymbolicClassPath(const char* base_path, const char* class_name) {
    if (base_path == NULL || class_name == NULL) return NULL;

    // calculate exact memory needed
    // length of base + 1 for '/' + length of name + 6 for ".class" + 1 for '\0'
    size_t needed_length = strlen(base_path) + 1 + strlen(class_name) + 6 + 1;

    char* full_path = malloc(needed_length);
    if (full_path == NULL) {
        printLog(FATAL, "Failed to allocate memory for class path resolution");
        exit(1);
    }

    // format the string
    snprintf(full_path, needed_length, "%s/%s.class", base_path, class_name);

    return full_path;
}

// TO RESOLVE GNU CLASSPATH STUFF
typedef struct {
    size_t count;
    const char** roots;   // e.g. { "./java", "." }
} Classpath;


ClassFile* getClassFileSymbolic(const char* symbolic_name, ClassFileHashTable* ht) {

    // TODO: add custom classpath selection, changing classpath_roots[0]

    static const char* classpath_roots[] = { "./gnu_classpath", "." };
    static Classpath cpth = {
        2,
        classpath_roots, // gnu_classpath/java/... , etc, then the locals
    };

    ClassFile* cf = hashTableGet(ht, symbolic_name);
    if (cf != NULL) return cf;

    for (size_t i = 0; i < cpth.count; i++) {
        char* path = resolveSymbolicClassPath(cpth.roots[i], symbolic_name);
        cf = parseClassFile(path);
        if (cf != NULL) {
            hashTableSet(ht, symbolic_name, cf);
            free(path);
            printLog(INFO, "Class %s was loaded into dictionary", symbolic_name);
            return cf;
        }
        free(path);
    }

    printLog(FATAL, "Unable to find class %s in any classpath root", symbolic_name);
    return NULL;
}


const char* cpGetUtf8(const ClassFile *file, uint16_t index) {
    if (file == NULL || file->constant_pool == NULL) return NULL;
    if (index == 0 || index >= file->constant_pool_count) return NULL;
    if (file->constant_pool[index].tag != CONSTANT_Utf8) return NULL;
    return (const char*) file->constant_pool[index].info.utf8_info.bytes;
}

code_attribute* parseCodeAttribute(const ClassFile* cf, const attribute_info* attr) {
    // verify this is actually the code attribute
    const char* name = cpGetUtf8(cf, attr->attribute_name_index);
    if (name == NULL || strcmp(name, "Code") != 0) {
        return NULL;
    }

    code_attribute* code_attr = (code_attribute*) malloc(sizeof(code_attribute));
    if (!code_attr) return NULL;

    // the code attribute includes its index
    code_attr->index = attr->attribute_name_index;

    // reading pointer at the start of the raw info bytes
    uint8_t* ptr = attr->info;

    //  execution requirements
    code_attr->max_stack = readU2Mem(&ptr);
    code_attr->max_locals = readU2Mem(&ptr);
    
    // bytecode
    code_attr->code_length = readU4Mem(&ptr);
    code_attr->code = (uint8_t*) malloc(code_attr->code_length);
    memcpy(code_attr->code, ptr, code_attr->code_length);
    ptr += code_attr->code_length;

    // exception table
    code_attr->exception_table_length = readU2Mem(&ptr);
    if (code_attr->exception_table_length > 0) {
        size_t ext_size = code_attr->exception_table_length * sizeof(exception_table_entry);
        code_attr->exception_table = (exception_table_entry*) malloc(ext_size);
        for (int i = 0; i < code_attr->exception_table_length; i++) {
            code_attr->exception_table[i].start_pc = readU2Mem(&ptr);
            code_attr->exception_table[i].end_pc = readU2Mem(&ptr);
            code_attr->exception_table[i].handler_pc = readU2Mem(&ptr);
            code_attr->exception_table[i].catch_type = readU2Mem(&ptr);
        }
    } else {
        code_attr->exception_table = NULL;
    }

    // extract nested attributes (like LineNumberTable)
    code_attr->attributes_count = readU2Mem(&ptr);
    if (code_attr->attributes_count > 0) {
        size_t attr_size = code_attr->attributes_count * sizeof(attribute_info);
        code_attr->attributes = (attribute_info*) malloc(attr_size);
        for(int i = 0; i < code_attr->attributes_count; i++) {
            readAttributeInfoMem(&ptr, &code_attr->attributes[i]);
        }
    } else {
        code_attr->attributes = NULL;
    }

    return code_attr;
}


int resolveStaticField(ClassFile* start, const char* name, const char* desc,
                          ClassFileHashTable* ht, ResolvedStaticField* out) {
    ClassFile* current = start;

    while (current != NULL) {
        for (int i = 0; i < current->fields_count; i++) {
            const char* check_name = cpGetUtf8(current, current->fields[i].name_index);
            const char* check_desc = cpGetUtf8(current, current->fields[i].descriptor_index);
            if (strcmp(name, check_name) == 0 && strcmp(desc, check_desc) == 0) {
                out->owner = current;
                out->field = &current->fields[i];
                out->field_slot = current->static_value_offsets[i];
                return 0;
            }
        }

        // java/lang/Object has super_class == 0: stop condition
        if (current->super_class == 0) break;

        cp_info* super_entry = &current->constant_pool[current->super_class];
        const char* super_name = cpGetUtf8(current, super_entry->info.class_info.name_index);
        current = getClassFileSymbolic(super_name, ht);
        printLog(INFO, "SUPER: %s init? %d", super_name, current->init_state);
        if (current == NULL) return -1; // super class failed to load
    }

    return -1; // not found anywhere in the chain
}

void freeCodeAttribute(code_attribute* code_attr) {
    if (code_attr == NULL) return;

    free(code_attr->code);
    free(code_attr->exception_table);

    if (code_attr->attributes != NULL) {
        for (int i = 0; i < code_attr->attributes_count; i++) {
            free(code_attr->attributes[i].info);
        }
        free(code_attr->attributes);
    }

    free(code_attr);
}

void printCodeAttribute(const code_attribute* code_attr) {
    if (code_attr == NULL) {
        printf("  (null code_attribute)\n");
        return;
    }

    printf("\tCode Attribute:\n");
    printf("\t   max_stack:   %u\n", code_attr->max_stack);
    printf("\t   max_locals:  %u\n", code_attr->max_locals);
    printf("\t   code_length: %u\n", code_attr->code_length);

    if (code_attr->code_length > 0) {
        printf("\t   bytecode:\n\t\t");
        for (uint32_t i = 0; i < code_attr->code_length; i++) {
            printf("%02X ", code_attr->code[i]);
            // Wrap text every 16 bytes for readability
            if ((i + 1) % 16 == 0 && (i + 1) < code_attr->code_length) {
                printf("\n\t\t");
            }
        }
        printf("\n");
    }

    printf("\t   exception_table_length: %u\n", code_attr->exception_table_length);
    if (code_attr->exception_table_length > 0) {
        printf("\t     start_pc  end_pc  handler_pc  catch_type\n");
        for (uint16_t i = 0; i < code_attr->exception_table_length; i++) {
            printf("      %-8u  %-6u  %-10u  #%u\n",
                   code_attr->exception_table[i].start_pc,
                   code_attr->exception_table[i].end_pc,
                   code_attr->exception_table[i].handler_pc,
                   code_attr->exception_table[i].catch_type);
        }
    }

    printf("\t   nested_attributes_count: %u\n", code_attr->attributes_count);
    for (uint16_t i = 0; i < code_attr->attributes_count; i++) {
        printf("\t     - name_index: #%-4u length: %u bytes\n", 
               code_attr->attributes[i].attribute_name_index,
               code_attr->attributes[i].attribute_length);
    }
}


method_info* findMainMethod(const ClassFile* cf) {
    for (int i = 0; i < cf->methods_count; i++) {
        method_info* method = &cf->methods[i];
        
        const char* name = cpGetUtf8(cf, method->name_index);
        const char* desc = cpGetUtf8(cf, method->descriptor_index);

        if (name != NULL && desc != NULL) {
            // check for "main" and "([Ljava/lang/String;)V"
            if (strcmp(name, "main") == 0 && strcmp(desc, "([Ljava/lang/String;)V") == 0) {
                // check that it is public AND static (0x0008)
                if ((method->access_flags & ACC_PUBLIC) == ACC_PUBLIC &&
                    (method->access_flags & ACC_STATIC) == ACC_STATIC) {
                    return method;
                }
            }
        }
    }
    return NULL;
}

code_attribute* getCodeAttribute(const ClassFile* cf, const method_info* method) {
    for (int i = 0; i < method->attributes_count; i++) {
        code_attribute* code = parseCodeAttribute(cf, &method->attributes[i]);
        if (code != NULL) {
            return code;
        }
    }
    return NULL;
}

int32_t findObjectField(ClassFile* cf, const char* field_name) {
    for (int i = 0; i < cf->fields_count; i++) {
        if (cf->fields[i].access_flags & ACC_STATIC) continue;
        const char* name = cpGetUtf8(cf, cf->fields[i].name_index);
        if (strcmp(name, field_name) == 0) return i;
    }

    // TODO: add the class name. useful
    printLog(FATAL, "Could not find %s field in class", field_name);
    return -1;
}
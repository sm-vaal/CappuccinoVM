#ifndef CAPPUCCINOVM_PARSING_H
#define CAPPUCCINOVM_PARSING_H

#include <stdint.h>
#include "hash.h"

/*  AS PER THE SPECIFICATION 

    the structure of a file is:

    ClassFile {
    	u4 magic;
    	u2 minor_version;
    	u2 major_version;
    	u2 constant_pool_count;
    	cp_info constant_pool[constant_pool_count-1];
    	u2 access_flags;
    	u2 this_class;
    	u2 super_class;
    	u2 interfaces_count;
    	u2 interfaces[interfaces_count];
    	u2 fields_count;
    	field_info fields[fields_count];
    	u2 methods_count;
    	method_info methods[methods_count];
    	u2 attributes_count;
    	attribute_info attributes[attributes_count];
    }

    u2, u4 mean unsigned 2 and 4 BYTE integers.
*/


// ####################
// ###  CONSTANTS   ###
// ####################

#define JVM_MAGIC 0xCAFEBABE

// Constant pool tags (JVMS se6 4.4)
typedef enum {
    CONSTANT_Utf8               = 1,
    CONSTANT_Integer            = 3,
    CONSTANT_Float              = 4,
    CONSTANT_Long               = 5,
    CONSTANT_Double             = 6,
    CONSTANT_Class              = 7,
    CONSTANT_String             = 8,
    CONSTANT_Fieldref           = 9,
    CONSTANT_Methodref          = 10,
    CONSTANT_InterfaceMethodref = 11,
    CONSTANT_NameAndType        = 12
} cp_tag;

// some attribute flags
#define ACC_PUBLIC     0x0001
#define ACC_FINAL      0x0010
#define ACC_SUPER      0x0020
#define ACC_INTERFACE  0x0200
#define ACC_STATIC     0x0008
#define ACC_NATIVE     0x0100
#define ACC_ABSTRACT   0x0400
#define ACC_ANNOTATION 0x2000
#define ACC_ENUM       0x4000
 

// ####################
// ###  STRUCTURES  ###
// #################### 

typedef struct {
    uint16_t name_index;
} CONSTANT_Class_info;

// Fieldref, Methodref and InterfaceMethodref all share this exact layout
typedef struct {
    uint16_t class_index;
    uint16_t name_and_type_index;
} CONSTANT_Ref_info;

typedef struct {
    uint16_t string_index;
} CONSTANT_String_info;

typedef struct {
    uint32_t bytes; // reinterpret the raw bits as int32_t when needed
} CONSTANT_Integer_info;

typedef struct {
    uint32_t bytes; // reinterpret the raw bits as float when needed
} CONSTANT_Float_info;

typedef struct {
    uint32_t high_bytes;
    uint32_t low_bytes;
} CONSTANT_Long_info;

typedef struct {
    uint32_t high_bytes;
    uint32_t low_bytes;
} CONSTANT_Double_info;

typedef struct {
    uint16_t name_index;
    uint16_t descriptor_index;
} CONSTANT_NameAndType_info;

typedef struct {
    uint16_t length;
    uint8_t* bytes; // modified UTF-8, `length` bytes; we allocate length+1 and
                     // NUL-terminate it ourselves for convenience, even though
                     // the spec doesn't require/guarantee that.
} CONSTANT_Utf8_info;

typedef struct {
    uint8_t tag; // one of the cp_tag values above. For the unusable slot that follows 
                 // a Long/Double entry, tag is set to 0, which is not a valid JVM tag.
    union {
        CONSTANT_Class_info        class_info;
        CONSTANT_Ref_info          ref_info; // Fieldref / Methodref / InterfaceMethodref
        CONSTANT_String_info       string_info;
        CONSTANT_Integer_info      integer_info;
        CONSTANT_Float_info        float_info;
        CONSTANT_Long_info         long_info;
        CONSTANT_Double_info       double_info;
        CONSTANT_NameAndType_info  name_and_type_info;
        CONSTANT_Utf8_info         utf8_info;
    } info;
} cp_info;

typedef struct {
    	uint16_t attribute_name_index;
    	uint32_t attribute_length;
    	uint8_t* info; // attribute_length size
} attribute_info;

typedef struct {
    uint16_t access_flags;
    uint16_t name_index;
    uint16_t descriptor_index;
    uint16_t attributes_count;
    attribute_info* attributes; // attributes_count size
} field_info;

typedef struct {
    uint16_t access_flags;
    uint16_t name_index;
    uint16_t descriptor_index;
    uint16_t attributes_count;
    attribute_info* attributes; // attributes_count size
} method_info;

typedef enum {
    CLASS_UNINITIALIZED, // <clinit> not done
    CLASS_INITIALIZING,  // Lock state to avoid recursive <clinit>
    CLASS_INITIALIZED    // <clinit> done
} ClassInitState;

// PARSED CLASSFILE AND STORAGE FOR STATICS
typedef struct ClassFile {
    uint32_t magic;
    uint16_t minor_version;
    uint16_t major_version;
    uint16_t constant_pool_count;
    cp_info* constant_pool; // constant_pool_count-1 size
    uint16_t access_flags;
    uint16_t this_class;
    uint16_t super_class;
    uint16_t interfaces_count;
    uint16_t* interfaces; // interfaces_count size
    uint16_t fields_count;
    field_info* fields; // fields_count size
    uint16_t methods_count;
    method_info* methods; // methods_count size
    uint16_t attributes_count;
    attribute_info* attributes; // attributes_count size

    // EACH CLASS HAS STATIC VALUES
    int32_t* static_values;       // storage
    int* static_value_offsets;    // fields_count entries; index into static_values
                                   // for field i, or -1 if field i is not static
    int static_slot_count;        // total slots allocated in static_values

    // AND CAN BE OR NOT INITIALIZED
    ClassInitState init_state;
} ClassFile;


// ##########################
// ###   CODE ATTRIBUTE   ###
// ##########################

typedef struct {
    uint16_t start_pc;
    uint16_t end_pc;
    uint16_t handler_pc;
    uint16_t catch_type;
} exception_table_entry;

typedef struct {
    uint16_t index;
    uint16_t max_stack;
    uint16_t max_locals;
    uint32_t code_length;
    uint8_t* code; // Array of actual JVM bytecodes
    uint16_t exception_table_length;
    exception_table_entry* exception_table;
    
    // The Code attribute can have its own nested attributes 
    // (like LineNumberTable or StackMapTable)
    uint16_t attributes_count;
    attribute_info* attributes; 
} code_attribute;


// NOT ACTUALLY PART OF THE CLASSFILES!!!
// used to walk inheritance through static fields
typedef struct {
    ClassFile* owner;       // the class that actually declares this field
    field_info* field;
    int field_slot;         // index into owner->fields[]
} ResolvedStaticField;


// #################
// ### FUNCTIONS ###
// #################

// Takes: 
//      - path: path to the file
// Returns:
//      pointer to the loaded class file struct  
//      or NULL if it couldn't load it.
ClassFile* parseClassFile(const char* path);


// Takes:
//      -symbolic_name: symbolic name to the class
//      -ht: hash table
// Returns:
//      the pointer to the allocated classfile
ClassFile* getClassFileSymbolic(const char* symbolic_name, ClassFileHashTable* ht);


// Takes:
//      - base_path: The root directory to search in (e.g., ".", "./classes")
//      - class_name: The symbolic name (e.g., "java/lang/Math")
// Returns:
//      A newly allocated string containing the full OS path.
//      (e.g., "./classes/java/lang/Math.class")
//      YOU MUST FREE THIS STRING AFTER FOPEN!
char* resolveSymbolicClassPath(const char* base_path, const char* class_name);


// Takes: 
//      -file: class file struct pointer
// Returns:
//      0 if successful, -1 if not
int freeClassFile(ClassFile* file);


// Takes: 
//      -file: class file struct pointer
// Does:
//      prints, in a structured way, the parsed class file
void printClassFile(const ClassFile* file);


// Takes:
//      -file: class file struct pointer
//      -index: the index of the constant
// Returns:
//      the string identifying constant[index]
const char* cpGetUtf8(const ClassFile *file, uint16_t index);


// Returns:
//       NULL if the attribute is not a "Code" attribute,
//       pointer to the parsed attribute otherwise

/* USAGE EXAMPLE FOR EXECUTION!!!

    for (int i = 0; i < method->attributes_count; i++) {
        Code_attribute* code = parseCodeAttribute(myClass, &method->attributes[i]);
        if (code != NULL) { // that is, bytecode found
            printf("Max stack: %d, Bytecodes to run: %d\n", code->max_stack, code->code_length);

            // Execution loop of the method here
    
            freeCodeAttribute(code);
            break;
        }
    }
*/
code_attribute* parseCodeAttribute(const ClassFile* cf, const attribute_info* attr);


// Does:
//       Frees the dynamically allocated memory inside a Code_attribute
void freeCodeAttribute(code_attribute* code_attr);


// Does:
//       Prints the code_attribute in a readable form
void printCodeAttribute(const code_attribute* code_attr);

// Takes:
//      -start: root (current) node of the class inheritance tree
//      -name: field name pointer
//      -desc: description pointer
//      -ht: class file hash table pointer
//      -out: where the resolved reference is placed
// Returns:
//      0 if successful
//      -1 if not (any error)
// Does:
//      walks the superclasses until the field is found
int resolveStaticField(ClassFile* start, const char* name, const char* desc,
                          ClassFileHashTable* ht, ResolvedStaticField* out);


// Takes:
//      - cf: class file to search in
// Returns: 
//      pointer to the main method, NULL if not found.
//      Used in main() to find the entry point of the class
method_info* findMainMethod(const ClassFile* cf);


// Takes:
//      - cf: class file to search in
//      - method: method to find
// Returns:
//      the code_attribute for that method, NULL if not there
code_attribute* getCodeAttribute(const ClassFile* cf, const method_info* method);

// Takes:
//      -cf: pointer to the class file of the class to search in
//      -field_name: the field itself
// Returns:
//      index in JavaObject.as.instance.fields[INDEX] for the field
// Does:
//      TODO: make it go up recursively for inheritance
int32_t findObjectField(ClassFile* cf, const char* field_name);

#endif  
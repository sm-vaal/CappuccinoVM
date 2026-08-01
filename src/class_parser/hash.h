#ifndef CAPPUCCINOVM_HASH_H
#define CAPPUCCINOVM_HASH_H

#include <stdint.h>

// C header bullshit. hate it
typedef struct ClassFile ClassFile;

typedef struct {
    ClassFile* cf;
    const char* str;
} ClassFileHashTableEntry;

typedef struct {
    uint32_t modulo;
    ClassFileHashTableEntry* table;
} ClassFileHashTable;

// Takes:
//      -modulo: the modulo of the hash table
// Returns:
//      allocated hash table
ClassFileHashTable* create_hash_table(uint32_t modulo);

// Takes:
//      -cfht: classfile hash table pointer
void free_hash_table(ClassFileHashTable* cfht);

// Takes:
//      -ht: pointer to table to look into
//      -str: string to hash and search
// Returns:
//      pointer to classfile if found, 
ClassFile* hash_table_get(ClassFileHashTable* ht, const char* str);

// Takes
//      -ht: pointer to table to store into
//      -str: string to hash and search
//      -set_to: what to set the value to
void hash_table_set(ClassFileHashTable* ht, const char* str, ClassFile* set_to);

#endif
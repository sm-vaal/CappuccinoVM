#ifndef CAPPUCCINOVM_HASH_H
#define CAPPUCCINOVM_HASH_H

#include <stdint.h>

// C header stuff. Interesting.
typedef struct ClassFile ClassFile;

typedef struct {
    ClassFile* cf;
    const char* str; // we need the symb name as well for linear probing
} ClassFileHashTableEntry;

typedef struct {
    uint32_t modulo; // modulo == size of the table
    ClassFileHashTableEntry* table;
} ClassFileHashTable;

// Takes:
//      -modulo: the modulo of the hash table
// Returns:
//      allocated hash table
ClassFileHashTable* createHashTable(uint32_t modulo);

// Takes:
//      -cfht: classfile hash table pointer
// Does:
//      frees the ClassFiles inside, and the table itself
void freeHashTable(ClassFileHashTable* cfht);

// Takes:
//      -ht: pointer to table to look into
//      -str: string to hash and search
// Returns:
//      pointer to classfile if found,
//      NULL otherwise
ClassFile* hashTableGet(ClassFileHashTable* ht, const char* str);

// Takes
//      -ht: pointer to table to store into
//      -str: string to hash and search
//      -set_to: what to set the value to
void hashTableSet(ClassFileHashTable* ht, const char* str, ClassFile* set_to);

#endif
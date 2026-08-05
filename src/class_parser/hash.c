#include "hash.h"
#include "../log.h"

#include <stdlib.h>
#include <string.h>

// from parsing.c
int freeClassFile(ClassFile* file);

// FNV
uint32_t hash_string(const char* str) {
    // magic starting number
    uint32_t hash = 2166136261u; 
    
    while (*str) {
        // xor bottom with current byte
        hash ^= (uint8_t)(*str);
        // multiply by the FNV prime to scatter the bits
        hash *= 16777619; 
        str++;
    }
    
    return hash;
}

ClassFileHashTable* create_hash_table(uint32_t modulo) {
    ClassFileHashTable* cfht = malloc(sizeof(ClassFileHashTable));
    if (cfht == NULL) goto alloc_fail;

    cfht->modulo = modulo;

    cfht->table = calloc(modulo, sizeof(ClassFileHashTableEntry));
    if (cfht->table == NULL) goto alloc_fail;

    return cfht;

    alloc_fail:
        printLog(FATAL, "Failed to allocate memory for classfile hash table");
        exit(1);
}

void free_hash_table(ClassFileHashTable* cfht) {
    if (cfht == NULL) return;
    if (cfht->table == NULL) goto what;
    for (int i = 0; i < cfht->modulo; i++) {
        if (cfht->table[i].cf != NULL) {
            freeClassFile(cfht->table[i].cf);
        }
    }
    free(cfht->table);
    what:
    free(cfht);
}

ClassFile* hash_table_get(ClassFileHashTable* ht, const char* str) {
    uint32_t hash = hash_string(str);
    uint32_t index = hash % ht->modulo;
    uint32_t cnt = 0;

    // We force the O(n) lookup of the array on not-found because
    // well, no linked lists means linear probing.
    // No biggie as classes are only loaded once, we focus on average-case
    while (cnt < ht->modulo) {
        if (ht->table[index].str == NULL) {
            return NULL;
        }

        if (strcmp(ht->table[index].str, str) == 0) {
            return ht->table[index].cf;
        }

        index = (index + 1) % ht->modulo;
        cnt++;
    }

    return ht->table[index].cf;
}


void hash_table_set(ClassFileHashTable* ht, const char* str, ClassFile* set_to) {
    uint32_t hash = hash_string(str);
    uint32_t index = hash % ht->modulo;
    uint32_t cnt = 0;

    while (ht->table[index].cf != NULL && strcmp(ht->table[index].str, str) != 0) {
        index = (index + 1) % ht->modulo;
        cnt++;
        if (cnt == ht->modulo) {
            printLog(FATAL, "Could not find empty space in hash table to write classfile");
            exit(1);
        }
    }

    ht->table[index].cf = set_to;
    ht->table[index].str = str;
}
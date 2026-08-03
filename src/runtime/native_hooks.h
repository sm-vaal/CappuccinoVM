#include "structures.h"
#include "objects.h"

// Takes:
//      -class_name: symbolic name of the class
//      -m_name: symbolic name of the method
//      -m_desc: symbolic descriptor of the method
//      -t: thread it's running on, for context
//      -h: heap for object creation
//      -ht: class dictionary to load classes
// Returns:
//      0 if the native method was hooked and ran successfully
//      -1 if the method was not in the table
//      any other int is the native method's error code
int runNative(const char* class_name, const char* m_name, const char* m_desc, 
             Thread* t, Heap* h, ClassFileHashTable* ht);
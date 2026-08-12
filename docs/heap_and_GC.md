# Heap and garbage collector
Most runtimes nowadays *(JVMs, .NET, some WebAssembly engines)* manage memory automatically via the **heap**.

## What is the heap?
Basically, a **memory region allocated by the runtime to store objects**. This way, programmers don't need
to manage memory manually. A LOT safer than non-memory-safe languages like C/C++: you won't see segfaults!
But, if you don't manage your memory, there HAS to be a way to free memory, right?

## In comes: the Garbage collector
When our runtime decides that an object is no longer referenced anywhere in our program, it can free its 
memory using the **garbage collector**. Nowadays, they are concurrent, complex behemoths. I intentionally
kept it simple for CappuccinoVM, as the core concept is the same: retrieve memory from dead objects.

Now, the next question that naturally comes to mind:

## How does CappuccinoVM's heap work?
First, you need to know that this JVM accesses objects through **handles**, numbers that act as the
**reference to an object** (similar to a pointer). But, why don't we just allocate the object using 
`malloc()` and use the returned pointer as the handle?

First obvious problem: modern systems are 64-bit, and so, pointers are 64-bit too. We can't just fit any
arbitrary 64-bit pointer in the int32s that our stack uses.

While we _could_ alter CappuccinoVM to treat object references as 64 bits, the same way we handle Longs/Doubles,
this is not a great idea. Using raw pointers would make heap compaction (that is, moving the "free space" left
by freed objects to the "end") one hell of a challenge.

```
                              HEAP
    ---------------------------------------------------------
    | stuff 1 | Dead objects | stuff  2| ### FREE SPACE ### |
    ---------------------------------------------------------
                                |
                                |   Dead objects freed
                                V
    ---------------------------------------------------------
    | stuff 1 | ### FREE ### | stuff 2 | ### FREE SPACE ### |
    ---------------------------------------------------------
                                |
                                |   Compaction
                                V
    ---------------------------------------------------------
    | stuff 1 | stuff 2 | ########### FREE SPACE ########## |
    ---------------------------------------------------------
```

Notice something? A raw pointer to an object is basically the address at where it starts in the heap.
On compaction, we **move objects** (notice _"stuff 2"_), so our pointer in the JVM stack/locals/static fields 
is now referencing garbage! That's a segfault waiting to happen.

So, easiest solution? Using a **handle table**.

### Handle table in CappuccinoVM
A handle table is basically an extra layer for dereferencing. On object allocation, we don't give the 
JVM a raw pointer, but an **entry (index) in the handle table**, which we call, well, a **handle**.

This way, we can freely shift around objects in the heap, and **by updating the pointer in the handle table, 
the same handle references can be used**. Let's see:

```
                          HANDLE TABLE                                                                          
    --------------------------------------------------------                                                    HEAP
    |    1     |    2     |    3     |    4     |    5     |    <-- Indices for each pointer    ------------------------------------
    --------------------------------------------------------                                    | obj1 | obj4 | obj5 | obj2 | obj3 |
    | obj1 ptr | obj2 ptr | obj3 ptr | obj4 ptr | obj5 ptr |    <-- Actual pointers             ------------------------------------
    --------------------------------------------------------
                                                                           |
                                                                           | Dead objects freed
                                                                           V                              
    --------------------------------------------------------                                                    
    |    1     |    2     |    3     |    4     |    5     |                                    -------------------------------------
    --------------------------------------------------------                                    | obj1 | obj2 | obj3 | ### FREE ### | <-- compaction
    | obj1 ptr | obj2 ptr*| obj3 ptr*| ##FREE## | ##FREE## |    <-- (*) pointers get updated    -------------------------------------
    --------------------------------------------------------         to match new heap state
```

To know **what handle to use when allocating an object**, we keep a **free handle list**. 
Every time an object is allocated, we use a handle from that list, and on freeing,
we return the now free handle to the list. This ensures **O(1) "free handle"** lookup
on object creation, rather than looking through the whole table for free spaces. 

Now, for a last note on CappuccinoVM's heap, a quick confession: I _lied_. It allocates individual
objects using standard C `malloc()`, so **CappuccinoVM does NOT manage the heap itself for now**,
only the handle table: we let the OS manage fragmentation. 

So, why a handle table? We simplify the issue of using 64-bit pointers, plus 
**if a manually-managed heap is ever added, it's just a matter of writing a bump allocator**, 
most of the heap allocation backend won't need to change!

> NOTE: Also, for now, **we don't actually control the memory usage by the objects, just the number of them
that are in our VM**.

With the heap sorted out, how do we **decide which objects to free**? Here is where our
**garbage collector** comes in

## Garbage collector in CappuccinoVM
First thing you need to know: **checking whether an object is "garbage" or not** is, conceptually,
trivial! 

We start from our **roots**: 
- The **call stack frame's object handles** (both in the operand stack and the local variables) 
are NOT referencing garbage objects: they are, potentially, still in use.
- Same for **static objects in classes**: they are NOT garbage: could be used in the future.
- Finally, all **objects transitively referenced by non-garbage objects** are NOT garbage.

Notice a pattern? We can easily tell which objects are still "alive", and those we can't free.
The rest? We can assure they are not in use or will ever be! Any reference is GONE.

This is how a **mark-and-sweep GC** is born

### Mark-and-sweep: the simplest way, but...
We can just **traverse the directed graph** formed by the objects, starting at the roots, and
**"mark" all the objects we go through doing the traversal**.

After this, **we free all the objects that were not marked**, getting our memory back! It's simple,
elegant and...

**Slow.**

As we are single-threaded, we have to **stop the JVM to perform garbage collection**, so, when 
our threshold is reached (e.g. 80% of our maximum object capacity is used), we need to do this expensive 
graph traversal, and **all that time is spent NOT running useful bytecode**. But it's so simple, readable, 
and easy to maintain, that it's ideal for this project.

> NOTE: in this implementation, the GC runs when allocating an object makes our number in objects
in the heap go over a threshold.



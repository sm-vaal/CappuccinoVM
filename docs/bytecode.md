# Bytecode interpretation
Bytecode interpretation is probably the easiest part of the project _conceptually_, given that
you know how a CPU works.

In short, we are **simulating a "virtual computer" with its own instruction set** (Java _bytecode_).

But, to understand a bit more about how bytecode is interpreted, we need to **learn about how 
the JVM performs operations**: using an **operand stack**


## The operand stack
Unlike most modern systems (say, x86 / ARM / RISC-V based ones), 
the JVM is a **stack machine**. What does this mean? 

### What most computers do: registers
On, for example, RISC-V, you have general purpose registers that you operate with:
```
--------------------
| x0  | 0x00000000 |
| x1  | 0x0000000E |
| x2  | 0x00000037 |   <-- RISC-V register file
|        ...       |
| x31 | 0x01000000 |
--------------------
```

And, to add 2 numbers, you load them into registers, then run an 'add' instruction,
and store the result in another register:

```
addi x1,  x0, 14    # load integer '14' into register 'x1'

addi x2,  x0, 55    # load integer '55' into register 'x2'

add  x31, x1, x2    # add values in 'x1' and 'x2', and store in 'x31'
``` 
> "x0" in RISC-V is a register HARDWIRED to always be set to 0. That's why `addi x1, x0, 14` is basically `load 14 into x1` 

### Stack machines and the JVM
Now, the JVM is different (Like WebAssembly or CPython interpreters) in that it uses a 
**stack** for operations. Let's see how it works:

```
--------------
| 0x00000002 |   <-- Top of the stack
| 0x00000001 |
| 0x00000052 |   
|    ...     |      
| 0x00FF0000 |
--------------
```
Operands (numbers) are not referenced in the instructions, but implicit. Let's take, adding
2 numbers in Java _bytecode_, and how the stack looks:

```
iconst_1   # push number '1' into the stack

iconst_2   # push number '2' into the stack

iadd      # pop top 2 stack entries and add them as ints, then push the result to stack
```
> NOTE: iload_1, iadd... are MNEMONICS, the actual opcodes in .class files are just bytes (0x04, 0x60...)

```
                                                            -------------- 
                              --------------                | 0x00000002 | <-'2' pushed  --------------
--------------                | 0x00000001 |  <-'1' pushed  | 0x00000001 |               | 0x00000003 | <- 1+2 = 3
| 0x00000052 | -- iconst_1 -> | 0x00000052 | -- iconst_2 -> | 0x00000052 | -- iadd --->  | 0x00000052 |
|    ...     |                |    ...     |                |    ...     |               |    ...     |
| 0x00000000 |                | 0x00000000 |                | 0x00000000 |               | 0x00000000 |
--------------                --------------                --------------               --------------
```
As you can see, the top of the stack is now the result of the operation. The JVM is based on this,
and **every method call frame has its own operand stack**.


## Local variables in methods
Apart from this, **call frames have their own local variables**, that act as a more traditional
"memory". There are instructions to load/store from/to these local variables to/from the stack.

I won't go deeper into this, just worth knowing about. **If you want more info, _Oracle_ has GREAT 
docs** on how every nook and cranny of each opcode works. Look it up!


## VM implementation: how to build a fast interpreter
Conceptually, running bytecode (or emulating a CPU) follows **the same `fetch->decode->execute` as
physical systems do**. So, we can model it as:
```
while (!done) {
    uint8_t instruction = bytecode[pc];
    switch (instruction) {
        case 0x00: add(); break;
        case 0x01: sub(); break;
            ...
    }
    pc++;
}
```
> This is just a conceptual model, the implementation is obviously different

Thing is, using a **switch statement is not ideal**. It introduces a _tiny_ bit of overhead,
to compute the dispatch, so we can do better.

A **dispatch table is an option** too (one I've used previously). Basically, we store an array of 
function pointers, and run them indexing by the current instruction, like this:

```
static void (*dispatch_table[256])(void) = {add, sub, ...};
while (!done) {
    uint8_t instruction = bytecode[pc];
    dispatch_table[instruction]();
    pc++;
}
```

This is faster, as it's basically just an array access. But **calling the function introduces
overhead too**. Is there a way to speed this up further? Like, a direct jump? 

Yes! GCC has something called **"computed gotos"**. It lets us use the best of both worlds: 
**no function call overhead from the switch statement, and direct indexing from the dispatch
table**. This is BLAZING FAST, plus it's better for modern branch predictors for reasons
that are out of the scope of this document. Either way, it's _fast_:

```
static void *dispatch[256] = {&&add, &&sub, ...};

uint8_t instruction = bytecode[pc];
goto *dispatch[instruction];

add:
    ...
    pc++;
    goto *dispatch[bytecode[pc]]; // direct jump to next opcode
sub:
    ...
    pc++;
    goto *dispatch[bytecode[pc]];
...

```

> NOTE: CappuccinoVM doesn't **FULLY** take advantage of computed gotos. Ideally, 
you'd want to dispatch immediately after an opcode runs, and not return directly. 
Interpretation is WAY slower than JIT anyway, so not a huge deal, but worth mentioning.


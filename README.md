# CappuccinoVM
CappuccinoVM is a Java Virtual Machine written in C, aimed to run Java 6 (class file version 50) programs.

## But... why?
If you want performance, compatibility, reliability, or all at once, look elsewhere (cough cough, HotSpot). 

This is meant to be used as a learning tool for how a basic JVM works, without the huge demons that modern GCs and 
JIT engines are, while still being able to run actual `javac`-produced programs. 

Turns out, getting `System.out.println()` to run is **NOT** trivial at all. 

For more info, take a look at the **`docs/`**

## Usage
`./CappuccinoVM path/to/file.class [options]`

Options:

| Option            | Abbreviated | Usage                                          |
|-------------------|-------------|------------------------------------------------|
|--dump             | -d          | Dumps parsed .class file and exit              |
|--show-stack       | -s          | Shows the stack's status on every instruction  |
|--log <level>      | -l <level>  | Prints what CappuccinoVM is doing              |
|--help             | -h          | Shows how each command works                   |
|--max-objects <n>  | -m <n>      | Sets the max num of objects in the heap to <n> |
|--gc-threshold <n> | -g <n>      | Sets the GC trigger to <n> objects in heap     |


## ROADMAP
- [x] `.class` file parsing
- [x] Thread and stack frame structures
- [x] Constant pool and method resolution
- [x] Execute basic integer-only programs
- [x] Heap objects and arrays
- [x] String support
- [x] Table-based native method interface
- [x] Exception handling
- [x] Basic mark-and-sweep garbage collector
- [x] Enough bytecodes to run simple programs
- [x] Remaining JVM bytecodes
- [x] Minimal `java.lang` support
- [x] System.class \<clinit\> working
- [x] Console I/O (`System.out`)
- [ ] Broader standard library support
- [ ] Multithreading (in a single machine thread, using a queue)
- [ ] <s>JNI compatibility</s>


## BUILD TUTORIAL
### CappuccinoVM
From the cloned repository's directory, run:

```
mkdir build

cd build

cmake ..

make
```
All done! You should now have your CappuccinoVM binary ready!


### GNU CLASSPATH (default standard library)
Run `./classpath_build.sh`. It should check for dependencies and ask you to install anything missing.

It will generate the .class files in `/build/gnu_classpath/`

## Running programs
To **run a .class file**, simply specify it as an argument: `./CappuccinoVM path/to/file.class`
> NOTE: Running .jar files is not yet supported

## Basic testing
It took a **while**, but a basic "Hello, world!" runs:

```
public class BootSystem {
    public static void main(String[] args) {
        System.out.println("Hello, world!");
    }
}
```

Turns out, **`System` takes a TON of VM functionality to work.** Correctness, edge cases, natives... Basically, a great test.

```
~/cappuccinoVM/build$ ./CappuccinoVM BootSystem.class
Hello, world!
```

You can't imagine how getting **that** output on the terminal after HOURS of debugging feels.

And, testing against REAL Java, we CAN win in terms of execution time:
```
~/cappuccinoVM/build$ time java BootSystem
Hello, world!

real    0m0.086s
user    0m0.053s
sys     0m0.062s
~/cappuccinoVM/build$ time ./CappuccinoVM BootSystem.class
Hello, world!

real    0m0.062s
user    0m0.051s
sys     0m0.012s
```

Of course, this does NOT mean we are better than HotSpot at anything other than cold starts, 
but still, interesting to point out.


## Short-term TODOs
- Better native hook performance by using a hash table (and a native cache?)
- GC suppressing on `System` bootstrap
- More native hooks


## Licensing
CappuccinoVM is licensed under the MIT License. 

This project uses GNU Classpath as its standard library provider, located in `gnu_classpath/`, which is licensed under the GPLv2 with Classpath Exception.

Linking this standard library with CappuccinoVM does not subject the host VM to the terms of the GPL.
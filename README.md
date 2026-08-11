# CappuccinoVM
CappuccinoVM is a Java Virtual Machine written in C, aimed to run Java 6 (class file version 50) programs.

## But... why?
If you want performance, compatibility, reliability, or all at once, look elsewhere (cough cough, HotSpot). 

This is meant to be used as a learning tool for how a basic JVM works, without the huge demons that modern GCs and 
JIT engines are, while still being able to run actual `javac`-produced programs. 

Turns out, getting `System.out.println()` to run is **NOT** trivial at all.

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
- [x] Console I/O (`System.out`)
- [x] System.class \<clinit\> working
- [ ] Broader standard library support
- [ ] Multithreading
- [ ] JNI compatibility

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

## Licensing
CappuccinoVM is licensed under the MIT License. 

This project uses GNU Classpath as its standard library provider, located in `gnu_classpath/`, which is licensed under the GPLv2 with Classpath Exception.

Linking this standard library with CappuccinoVM does not subject the host VM to the terms of the GPL.
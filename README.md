# CappuccinoVM
CappuccinnoVM is a Java Virtual Machine written in C, aimed to run Java 6 (class file version 50) programs.

## But... why?
If you want performance, compatibility, reliability, or all at once, look elsewhere. 

This is meant to be used as a learning tool for how a basic JVM works, without the huge demons that modern GCs and 
JIT engines are. 

## Usage
`.\CappuccinoVM path/to/file.class [options]`

Options:

| Option  | abbreviated | usage                            |
|---------|-------------|----------------------------------|
|--verbose| -v          | Enables extra logging            |
|--dump   | -d          | Dumps parsed .class file and exit|

## ROADMAP
- [x] .class file parsing
- [x] Thread and stack frame structures
- [x] Constant pool and method resolution
- [x] Execute basic integer-only programs
- [ ] Heap objects and arrays
- [ ] String support
- [ ] Table-based native method interface
- [ ] Exception handling
- [ ] Basic mark-and-sweep garbage collector
- [ ] Enough bytecodes to run simple programs
- [ ] Minimal `java.lang` support
- [ ] Console I/O (`System.out`)
- [ ] Remaining JVM bytecodes
- [ ] Broader standard library support
- [ ] Multithreading
- [ ] JNI compatibility

## Licensing
CappuccinoVM is licensed under the MIT License. 
This project uses GNU Classpath as its standard library provider, located in `gnu_classpath/`, which is licensed under the GPLv2 with Classpath Exception. 
Linking this standard library with CappuccinoVM does not subject the host VM to the terms of the GPL.
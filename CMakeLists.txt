project(CappuccinoVM C)

cmake_minimum_required(VERSION 3.20)

add_executable( CappuccinoVM
	src/main.c

    src/log.c
    src/log.h

    src/options.c
    src/options.h

    src/runtime/vm.c
    src/runtime/structures.c
    src/runtime/objects.c
    src/runtime/native_hooks.c

    src/class_parser/parsing.c
    src/class_parser/hash.c
)

target_link_libraries(CappuccinoVM PRIVATE m) 



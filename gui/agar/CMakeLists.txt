option(KDX_AGAR_STATIC "Link the static Agar libraries" OFF)

find_program(AGAR_CONFIG agar-config HINTS /opt/local/bin)
if(NOT AGAR_CONFIG)
	message(STATUS "agar-config not found, not building kdx-agar")
	return()
endif()

execute_process(COMMAND ${AGAR_CONFIG} --cflags
	OUTPUT_VARIABLE AGAR_CFLAGS OUTPUT_STRIP_TRAILING_WHITESPACE)
execute_process(COMMAND ${AGAR_CONFIG} --libs
	OUTPUT_VARIABLE AGAR_LIBS OUTPUT_STRIP_TRAILING_WHITESPACE)
execute_process(COMMAND ${AGAR_CONFIG} --prefix
	OUTPUT_VARIABLE AGAR_PREFIX OUTPUT_STRIP_TRAILING_WHITESPACE)
if(KDX_AGAR_STATIC)
	foreach(lib ag_gui ag_core)
		string(REPLACE "-l${lib}" "${AGAR_PREFIX}/lib/lib${lib}.a" AGAR_LIBS "${AGAR_LIBS}")
	endforeach()
endif()
# CMake would take the bare name after "-framework" for a library.
string(REGEX REPLACE "-framework +([A-Za-z]+)" "-Wl,-framework,\\1" AGAR_LIBS "${AGAR_LIBS}")
separate_arguments(AGAR_CFLAGS UNIX_COMMAND "${AGAR_CFLAGS}")
separate_arguments(AGAR_LIBS UNIX_COMMAND "${AGAR_LIBS}")

add_library(agar INTERFACE)
target_compile_options(agar INTERFACE ${AGAR_CFLAGS})
target_compile_definitions(agar INTERFACE _USE_AGAR_TYPES)
target_link_libraries(agar INTERFACE ${AGAR_LIBS})

add_executable(kdx-agar
	src/app.cpp
	src/headless.cpp
	src/main.cpp)
target_include_directories(kdx-agar PRIVATE src)
target_link_libraries(kdx-agar PRIVATE kdxcore agar)

if(APPLE)
	# Test tool for tools/run-headless.sh, never linked into the program.
	add_library(cursorshim SHARED tools/cursorshim.c)
	set_target_properties(cursorshim PROPERTIES PREFIX "" LINKER_LANGUAGE C)
	target_compile_options(cursorshim PRIVATE -Wno-unused-parameter)
	target_link_libraries(cursorshim PRIVATE agar)
endif()

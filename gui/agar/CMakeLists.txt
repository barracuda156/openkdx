option(KDX_AGAR_STATIC "Link the static Agar libraries" OFF)

find_program(AGAR_CONFIG agar-config HINTS /opt/local/bin)
if(NOT AGAR_CONFIG)
	message(STATUS "agar-config not found, not building openkdx")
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

add_executable(openkdx
	src/address_book_window.cpp
	src/app.cpp
	src/chat_window.cpp
	src/commands_menu.cpp
	src/file_browser.cpp
	src/greeting_window.cpp
	src/headless.cpp
	src/icons.cpp
	src/info_window.cpp
	src/local_chooser.cpp
	src/main.cpp
	src/message_window.cpp
	src/messages_window.cpp
	src/news_window.cpp
	src/prompt_window.cpp
	src/script.cpp
	src/server_window.cpp
	src/skin.cpp
	src/toolbar.cpp
	src/top_menu.cpp
	src/tracker_window.cpp
	src/transfers_window.cpp
	src/ui.cpp
	src/user_list.cpp
	src/window_geometry.cpp
	src/widgets/kdx_draw.cpp
	src/widgets/kdx_icons.cpp
	src/widgets/kdx_list.cpp
	src/widgets/kdx_menu.cpp
	src/widgets/kdx_popup_button.cpp
	src/widgets/kdx_resize_corner.cpp
	src/widgets/kdx_status_line.cpp
	src/widgets/kdx_text.cpp
	src/widgets/kdx_text_input.cpp
	src/widgets/kdx_text_pane.cpp
	src/widgets/kdx_titlebar.cpp
	src/widgets/kdx_transfer_list.cpp)
target_include_directories(openkdx PRIVATE src)
target_compile_definitions(openkdx PRIVATE
	KDX_ASSETS_DIR="${CMAKE_INSTALL_FULL_DATADIR}/openkdx")
target_link_libraries(openkdx PRIVATE kdxcore agar)
add_custom_command(TARGET openkdx POST_BUILD
	COMMAND ${CMAKE_COMMAND} -E create_symlink
		${CMAKE_CURRENT_SOURCE_DIR}/assets $<TARGET_FILE_DIR:openkdx>/assets)

if(APPLE)
	# Built as C with a flag, so that the project needs no OBJC language.
	set(MAC_SOURCES src/platform/cocoa_app.m src/platform/cocoa_menu.m src/platform/mac_clipboard.m)
	target_sources(openkdx PRIVATE ${MAC_SOURCES})
	set_source_files_properties(${MAC_SOURCES} PROPERTIES
		LANGUAGE C COMPILE_OPTIONS "-x;objective-c;-Wno-unused-parameter")
	target_link_libraries(openkdx PRIVATE "-Wl,-framework,Cocoa")

	# Test tool for tools/run-headless.sh, never linked into the program.
	if(BUILD_TESTING)
		add_library(cursorshim SHARED tools/cursorshim.c)
		set_target_properties(cursorshim PROPERTIES PREFIX "" LINKER_LANGUAGE C)
		target_compile_options(cursorshim PRIVATE ${AGAR_CFLAGS} -Wno-unused-parameter)
		# SDL only: Agar here would load a second copy into the static build.
		target_link_libraries(cursorshim PRIVATE "-L${AGAR_PREFIX}/lib" SDL2)
	endif()
endif()

install(TARGETS openkdx RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY assets/ DESTINATION ${CMAKE_INSTALL_DATADIR}/openkdx)

# The text both ends of a handshake quote from. It is compiled in.
set(KDX_STORY_FILE "${CMAKE_CURRENT_SOURCE_DIR}/data/story.bin" CACHE FILEPATH
	"File holding the handshake story text")
file(READ "${KDX_STORY_FILE}" KDX_STORY_HEX HEX)
string(REGEX REPLACE "(..)" "0x\\1," KDX_STORY_BYTES "${KDX_STORY_HEX}")
configure_file(src/story.cpp.in story.cpp @ONLY)

add_library(kdxwire STATIC
	src/bytes.cpp
	src/cipher.cpp
	src/frame.cpp
	src/handshake.cpp
	src/sha1.cpp
	src/twofish.c
	${CMAKE_CURRENT_BINARY_DIR}/story.cpp)
target_include_directories(kdxwire PUBLIC src)

add_library(kdxcore STATIC
	src/address_book.cpp
	src/channel.cpp
	src/client.cpp
	src/event_queue.cpp
	src/files.cpp
	src/link.cpp
	src/messages.cpp
	src/news.cpp
	src/tracker.cpp
	src/path.cpp
	src/transfer.cpp)
target_include_directories(kdxcore PUBLIC include)
target_link_libraries(kdxcore PRIVATE kdxwire PUBLIC Threads::Threads)

foreach(test crypto handshake)
	add_executable(test_${test} tests/test_${test}.cpp)
	target_link_libraries(test_${test} PRIVATE kdxwire)
endforeach()
foreach(test event_queue address_book messages files news tracker client)
	add_executable(test_${test} tests/test_${test}.cpp)
	target_link_libraries(test_${test} PRIVATE kdxcore kdxwire)
endforeach()
add_executable(kdx-cli tools/kdx-cli.cpp)
target_link_libraries(kdx-cli PRIVATE kdxcore)

foreach(test crypto handshake event_queue address_book messages files news tracker client)
	target_compile_definitions(test_${test} PRIVATE
		KDX_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
	add_test(NAME ${test} COMMAND test_${test})
endforeach()

# The server. Its sources and tests are found by pattern while the parts are
# being written; see docs/server.md.
file(GLOB KDX_SERVER_SOURCES CONFIGURE_DEPENDS src/server/*.cpp)
add_library(kdxserver STATIC ${KDX_SERVER_SOURCES})
target_include_directories(kdxserver PUBLIC src include)
target_link_libraries(kdxserver PUBLIC kdxcore kdxwire Threads::Threads)

add_executable(openkdxd tools/openkdxd.cpp)
target_link_libraries(openkdxd PRIVATE kdxserver)

file(GLOB KDX_SERVER_TESTS CONFIGURE_DEPENDS tests/test_srv_*.cpp)
foreach(source ${KDX_SERVER_TESTS})
	get_filename_component(test ${source} NAME_WE)
	string(REPLACE "test_" "" name ${test})
	add_executable(${test} ${source})
	target_link_libraries(${test} PRIVATE kdxserver)
	target_compile_definitions(${test} PRIVATE
		KDX_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
	add_test(NAME ${name} COMMAND ${test})
endforeach()

# The simulated client the GUI was first written against, kept in reserve.
option(KDX_BUILD_FAKE_CLIENT "Build the simulated client and its test" OFF)
if(KDX_BUILD_FAKE_CLIENT)
	add_library(kdxfake STATIC src/fake_client.cpp)
	target_link_libraries(kdxfake PUBLIC kdxcore)
	add_executable(test_fake_client tests/test_fake_client.cpp)
	target_link_libraries(test_fake_client PRIVATE kdxfake)
	add_test(NAME fake_client COMMAND test_fake_client)
endif()

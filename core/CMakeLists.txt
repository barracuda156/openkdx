add_compile_definitions(_FILE_OFFSET_BITS=64)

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

add_executable(kdx-cli tools/kdx-cli.cpp)
target_link_libraries(kdx-cli PRIVATE kdxcore)

if(BUILD_TESTING)
	foreach(test crypto handshake)
		add_executable(test_${test} tests/test_${test}.cpp)
		target_link_libraries(test_${test} PRIVATE kdxwire)
	endforeach()
	foreach(test event_queue address_book messages files news tracker client)
		add_executable(test_${test} tests/test_${test}.cpp)
		target_link_libraries(test_${test} PRIVATE kdxcore kdxwire)
	endforeach()
	foreach(test crypto handshake event_queue address_book messages files news tracker client)
		target_compile_definitions(test_${test} PRIVATE
			KDX_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
		add_test(NAME ${test} COMMAND test_${test})
	endforeach()
endif()

# The server; see docs/server.md.
add_library(kdxserver STATIC
	src/server/accounts.cpp
	src/server/accounts_wire.cpp
	src/server/chat_wire.cpp
	src/server/chats.cpp
	src/server/config.cpp
	src/server/engine.cpp
	src/server/files_wire.cpp
	src/server/handlers_accounts.cpp
	src/server/handlers_chat.cpp
	src/server/handlers_files.cpp
	src/server/handlers_news.cpp
	src/server/news_store.cpp
	src/server/news_wire.cpp
	src/server/peer_link.cpp
	src/server/session.cpp
	src/server/share.cpp)
target_include_directories(kdxserver PUBLIC src include)
target_link_libraries(kdxserver PUBLIC kdxcore kdxwire Threads::Threads)

add_executable(openkdxd tools/openkdxd.cpp)
target_link_libraries(openkdxd PRIVATE kdxserver)

if(BUILD_TESTING)
	foreach(test accounts chat config engine files link news)
		add_executable(test_srv_${test} tests/test_srv_${test}.cpp)
		target_link_libraries(test_srv_${test} PRIVATE kdxserver)
		target_compile_definitions(test_srv_${test} PRIVATE
			KDX_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
		add_test(NAME srv_${test} COMMAND test_srv_${test})
	endforeach()
endif()

install(TARGETS kdx-cli openkdxd RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES data/openkdxd.conf.sample DESTINATION ${CMAKE_INSTALL_DATADIR}/openkdx)

# The simulated client the GUI was first written against, kept in reserve.
option(KDX_BUILD_FAKE_CLIENT "Build the simulated client and its test" OFF)
if(KDX_BUILD_FAKE_CLIENT)
	add_library(kdxfake STATIC src/fake_client.cpp)
	target_link_libraries(kdxfake PUBLIC kdxcore)
	add_executable(test_fake_client tests/test_fake_client.cpp)
	target_link_libraries(test_fake_client PRIVATE kdxfake)
	add_test(NAME fake_client COMMAND test_fake_client)
endif()

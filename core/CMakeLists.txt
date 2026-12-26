add_library(kdxcore STATIC
	src/event_queue.cpp
	src/fake_client.cpp)
target_include_directories(kdxcore PUBLIC include)
target_link_libraries(kdxcore PUBLIC Threads::Threads)

foreach(test event_queue fake_client)
	add_executable(test_${test} tests/test_${test}.cpp)
	target_link_libraries(test_${test} PRIVATE kdxcore)
	add_test(NAME ${test} COMMAND test_${test})
endforeach()

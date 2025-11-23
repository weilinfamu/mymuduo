cmake_minimum_required(VERSION 3.10)
project(MyReactor)

# 设置C++标准
set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# 编译选项
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wall -Wextra -g")

# 包含头文件目录
include_directories(${PROJECT_SOURCE_DIR}/include)

# 源文件（我们使用header-only方式，所以这里暂时为空）
# 以后如果需要.cpp文件，在这里添加

# 示例程序
add_executable(echo_server examples/echo_server.cpp)
target_link_libraries(echo_server pthread)

add_executable(echo_client examples/echo_client.cpp)
target_link_libraries(echo_client pthread)

# 测试程序
add_executable(test_log examples/test_log.cpp)
target_link_libraries(test_log pthread)

add_executable(test_eventloop examples/test_eventloop.cpp)
target_link_libraries(test_eventloop pthread)

add_executable(test_socket examples/test_socket.cpp)
target_link_libraries(test_socket pthread)

add_executable(test_buffer examples/test_buffer.cpp)
target_link_libraries(test_buffer pthread)

# 安装规则（可选）
install(DIRECTORY include/ DESTINATION include/myreactor)

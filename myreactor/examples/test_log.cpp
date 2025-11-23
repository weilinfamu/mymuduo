#include "Log.hpp"
#include <unistd.h>

void TestFunction() {
    DBG_LOG("This is a debug message from TestFunction");
    INF_LOG("Process ID: %d", getpid());
    ERR_LOG("Simulated error: %s", "File not found");
}

int main() {
    // 测试所有日志级别
    DBG_LOG("=== 测试日志模块 ===");

    DBG_LOG("This is a DEBUG message");
    INF_LOG("This is an INFO message");
    ERR_LOG("This is an ERROR message");

    // 测试格式化输出
    int port = 8080;
    const char* ip = "127.0.0.1";
    INF_LOG("Server listening on %s:%d", ip, port);

    // 测试从函数调用
    TestFunction();

    // 测试设置日志级别
    DBG_LOG("\n=== 设置日志级别为 INFO ===");
    SetLogLevel(INFO);

    DBG_LOG("This DEBUG message should NOT appear");
    INF_LOG("This INFO message SHOULD appear");
    ERR_LOG("This ERROR message SHOULD appear");

    return 0;
}

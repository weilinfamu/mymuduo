#pragma once

#include <cstdio>
#include <ctime>
#include <cstring>
#include <cstdarg>  // va_list, va_start, va_end
#include <sys/time.h>

/*
 * 日志模块 - Log.hpp
 *
 * 功能：
 * 1. 提供不同级别的日志输出（DEBUG、INFO、ERROR）
 * 2. 自动添加时间戳、文件名、行号、函数名
 * 3. 颜色区分不同日志级别
 * 4. 使用宏简化调用
 *
 * 使用示例：
 *   DBG_LOG("Server started on port %d", port);
 *   INF_LOG("New connection from %s", ip.c_str());
 *   ERR_LOG("Socket error: %s", strerror(errno));
 */

// ANSI颜色代码
#define NONE         "\033[0m"     // 重置
#define BLACK        "\033[1;30m"
#define RED          "\033[1;31m"  // 错误
#define GREEN        "\033[1;32m"  // 调试
#define YELLOW       "\033[1;33m"  // 信息
#define BLUE         "\033[1;34m"
#define PURPLE       "\033[1;35m"
#define CYAN         "\033[1;36m"
#define WHITE        "\033[1;37m"

// 日志级别枚举
enum LogLevel {
    DEBUG = 0,  // 调试信息
    INFO  = 1,  // 一般信息
    ERROR = 2   // 错误信息
};

// 全局日志级别，默认为DEBUG（输出所有日志）
static LogLevel g_log_level = DEBUG;

// 设置日志级别
inline void SetLogLevel(LogLevel level) {
    g_log_level = level;
}

// 获取当前时间字符串
inline void GetCurrentTime(char* buf, size_t len) {
    struct timeval tv;
    gettimeofday(&tv, nullptr);

    time_t nowtime = tv.tv_sec;
    struct tm* nowtm = localtime(&nowtime);

    snprintf(buf, len, "%04d-%02d-%02d %02d:%02d:%02d.%03ld",
             nowtm->tm_year + 1900,
             nowtm->tm_mon + 1,
             nowtm->tm_mday,
             nowtm->tm_hour,
             nowtm->tm_min,
             nowtm->tm_sec,
             tv.tv_usec / 1000);
}

// 提取文件名（去掉路径）
inline const char* GetFileName(const char* filepath) {
    const char* filename = strrchr(filepath, '/');
    return filename ? filename + 1 : filepath;
}

// 核心日志函数
inline void Log(LogLevel level,
                const char* file,
                int line,
                const char* func,
                const char* fmt, ...) {
    // 日志级别过滤
    if (level < g_log_level) {
        return;
    }

    // 获取当前时间
    char timebuf[64];
    GetCurrentTime(timebuf, sizeof(timebuf));

    // 日志级别和颜色
    const char* level_str = nullptr;
    const char* color = NONE;

    switch (level) {
        case DEBUG:
            level_str = "DEBUG";
            color = GREEN;
            break;
        case INFO:
            level_str = "INFO ";
            color = YELLOW;
            break;
        case ERROR:
            level_str = "ERROR";
            color = RED;
            break;
    }

    // 打印日志头：时间 + 级别 + 位置
    fprintf(stderr, "%s[%s][%s] [%s:%d:%s] ",
            color, timebuf, level_str,
            GetFileName(file), line, func);

    // 打印用户消息
    va_list args;
    va_start(args, fmt);
    vfprintf(stderr, fmt, args);
    va_end(args);

    // 重置颜色并换行
    fprintf(stderr, "%s\n", NONE);
}

// 宏定义：简化日志调用
// __FILE__: 当前文件名
// __LINE__: 当前行号
// __func__: 当前函数名

#define DBG_LOG(fmt, ...) \
    Log(DEBUG, __FILE__, __LINE__, __func__, fmt, ##__VA_ARGS__)

#define INF_LOG(fmt, ...) \
    Log(INFO, __FILE__, __LINE__, __func__, fmt, ##__VA_ARGS__)

#define ERR_LOG(fmt, ...) \
    Log(ERROR, __FILE__, __LINE__, __func__, fmt, ##__VA_ARGS__)

/*
 * 使用说明：
 *
 * 1. 基本使用：
 *    DBG_LOG("This is a debug message");
 *    INF_LOG("Connection count: %d", count);
 *    ERR_LOG("Failed to open file: %s", strerror(errno));
 *
 * 2. 设置日志级别：
 *    SetLogLevel(INFO);  // 只输出INFO和ERROR，不输出DEBUG
 *
 * 3. 日志输出格式：
 *    [2025-11-23 14:30:45.123][INFO ] [main.cpp:42:main] Server started on port 8080
 *    ├─────时间戳─────┤ ├级别┤ ├──位置信息──┤ └──────用户消息────┘
 */

#include "EventLoop.hpp"
#include <sys/timerfd.h>
#include <thread>
#include <chrono>
#include <cstdlib>  // exit
#include <unistd.h> // read

/*
 * 测试 EventLoop 的核心功能：
 * 1. 事件循环
 * 2. Channel 事件回调
 * 3. 跨线程任务队列
 */

// 创建一个定时器 fd
int CreateTimerFd(int seconds) {
    int timerfd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
    if (timerfd < 0) {
        ERR_LOG("timerfd_create failed");
        return -1;
    }

    // 设置定时器
    struct itimerspec spec;
    spec.it_value.tv_sec = seconds;      // 首次触发时间
    spec.it_value.tv_nsec = 0;
    spec.it_interval.tv_sec = seconds;   // 周期性触发间隔
    spec.it_interval.tv_nsec = 0;

    timerfd_settime(timerfd, 0, &spec, nullptr);
    return timerfd;
}

// 读取定时器
void ReadTimerFd(int timerfd) {
    uint64_t exp;
    ssize_t n = read(timerfd, &exp, sizeof(exp));
    if (n != sizeof(exp)) {
        ERR_LOG("read timerfd failed");
    }
}

int main() {
    // 关闭 DEBUG 日志，只看 INFO 和 ERROR
    SetLogLevel(INFO);

    INF_LOG("========== 测试 EventLoop ==========\n");

    // 创建 EventLoop
    EventLoop loop;

    // 测试 1：定时器事件
    INF_LOG("【测试 1】添加 2 秒定时器事件");
    int timerfd = CreateTimerFd(2);
    Channel timer_channel(&loop, timerfd);

    int timer_count = 0;
    timer_channel.SetReadCallback([&]() {
        ReadTimerFd(timerfd);
        timer_count++;
        INF_LOG("⏰ Timer triggered! count = %d", timer_count);

        if (timer_count >= 3) {
            INF_LOG("定时器触发 3 次，测试完成\n");
            exit(0);  // 简单退出
        }
    });

    timer_channel.EnableRead();

    // 测试 2：跨线程任务队列
    INF_LOG("【测试 2】从其他线程投递任务到 EventLoop");

    std::thread worker([&loop]() {
        std::this_thread::sleep_for(std::chrono::seconds(1));

        // 从worker线程投递任务到loop线程
        loop.RunInLoop([]() {
            INF_LOG("📨 Task 1 executed in EventLoop thread");
        });

        std::this_thread::sleep_for(std::chrono::milliseconds(500));

        loop.RunInLoop([]() {
            INF_LOG("📨 Task 2 executed in EventLoop thread");
        });

        std::this_thread::sleep_for(std::chrono::milliseconds(500));

        loop.RunInLoop([]() {
            INF_LOG("📨 Task 3 executed in EventLoop thread\n");
        });
    });

    worker.detach();

    // 启动事件循环
    INF_LOG("【启动】EventLoop 开始运行\n");
    loop.Start();

    return 0;
}

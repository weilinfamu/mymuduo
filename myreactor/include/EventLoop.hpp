#pragma once

#include "Poller.hpp"
#include "Log.hpp"
#include <sys/eventfd.h>
#include <functional>
#include <mutex>
#include <thread>
#include <memory>
#include <vector>
#include <cstdlib>  // abort
#include <unistd.h> // read, write

/*
 * EventLoop 类 - 事件循环（Reactor 核心）
 *
 * 核心概念：
 * - EventLoop 是整个 Reactor 的核心，负责事件的监听和分发
 * - **One Loop Per Thread**：一个线程只能有一个 EventLoop
 * - 整合了 Poller、Channel、任务队列等所有组件
 *
 * EventLoop 的三大功能：
 * 1. 事件循环：Poll -> HandleEvent -> RunTasks（无限循环）
 * 2. 任务队列：支持跨线程调用（RunInLoop / QueueInLoop）
 * 3. EventFd 唤醒：当有任务添加时，唤醒可能阻塞的 epoll_wait
 *
 * 为什么需要 EventFd？
 * - epoll_wait 可能会阻塞
 * - 其他线程可能需要在这个 EventLoop 中执行任务
 * - 通过写入 eventfd，可以唤醒 epoll_wait
 *
 * 使用场景：
 * - 主线程：mainLoop 负责 accept 新连接
 * - 从线程：subLoop 负责处理已建立连接的读写
 */

class EventLoop {
public:
    using Functor = std::function<void()>;

    EventLoop();
    ~EventLoop();

    /*
     * 启动事件循环（核心函数）
     *
     * 三步走：
     * 1. Poller::Poll() - 等待事件发生
     * 2. Channel::HandleEvent() - 处理就绪事件
     * 3. RunAllTask() - 执行任务队列中的任务
     *
     * 这是一个死循环，除非调用 Quit()
     */
    void Start();

    /*
     * 停止事件循环（暂未实现，可扩展）
     */
    void Quit();

    /*
     * 判断当前线程是否是 EventLoop 所在的线程
     *
     * 用于保证线程安全：
     * - Channel 的操作必须在其所属的 EventLoop 线程中进行
     * - 如果不在同一线程，则需要通过 QueueInLoop 转发
     */
    bool IsInLoop() const {
        return _thread_id == std::this_thread::get_id();
    }

    /*
     * 断言当前线程是 EventLoop 所在线程
     */
    void AssertInLoop() {
        if (!IsInLoop()) {
            ERR_LOG("EventLoop %p is not in loop thread", this);
            abort();
        }
    }

    // 兼容接口（muduo 风格）
    bool IsInLoopThread() const { return IsInLoop(); }
    void AssertInLoopThread() { AssertInLoop(); }

    /*
     * 在 EventLoop 线程中执行任务（智能判断）
     *
     * - 如果当前线程就是 EventLoop 线程，直接执行
     * - 否则，将任务加入队列，等待 EventLoop 线程执行
     *
     * @param cb: 要执行的任务
     */
    void RunInLoop(const Functor& cb) {
        if (IsInLoop()) {
            // 当前线程就是 EventLoop 线程，直接执行
            cb();
        } else {
            // 不同线程，加入任务队列
            QueueInLoop(cb);
        }
    }

    /*
     * 将任务加入队列（跨线程调用）
     *
     * - 将任务添加到任务队列
     * - 通过 eventfd 唤醒 EventLoop 线程
     *
     * @param cb: 要执行的任务
     */
    void QueueInLoop(const Functor& cb);

    /*
     * 更新 Channel 的事件监控
     * （由 Channel::Update() 调用）
     */
    void UpdateEvent(Channel* channel) {
        return _poller.UpdateEvent(channel);
    }

    /*
     * 移除 Channel 的事件监控
     * （由 Channel::Remove() 调用）
     */
    void RemoveEvent(Channel* channel) {
        return _poller.RemoveEvent(channel);
    }

private:
    /*
     * 执行任务队列中的所有任务
     */
    void RunAllTask();

    /*
     * 创建 EventFd
     *
     * eventfd 是 Linux 提供的事件通知机制
     * - 用于线程间或进程间的事件通知
     * - 可以被 epoll 监听
     * - 写入一个 64 位整数，就会变成可读状态
     */
    static int CreateEventFd();

    /*
     * 读取 EventFd 的数据
     * （当 eventfd 可读时，清空缓冲区）
     */
    void ReadEventfd();

    /*
     * 唤醒 EventLoop
     * （向 eventfd 写入数据，触发可读事件）
     */
    void WakeUpEventFd();

private:
    std::thread::id _thread_id;                // EventLoop 所属的线程 ID
    int _event_fd;                             // eventfd（用于唤醒）
    std::unique_ptr<Channel> _event_channel;   // eventfd 对应的 Channel
    Poller _poller;                            // epoll 封装
    std::vector<Functor> _tasks;               // 任务队列
    std::mutex _mutex;                         // 保护任务队列的互斥锁
};

/*
 * 构造函数：初始化 EventLoop
 */
inline EventLoop::EventLoop()
    : _thread_id(std::this_thread::get_id()),  // 记录创建线程的ID
      _event_fd(CreateEventFd()),              // 创建 eventfd
      _event_channel(std::make_unique<Channel>(this, _event_fd)) {

    INF_LOG("EventLoop created in thread %lu", std::hash<std::thread::id>{}(_thread_id));

    // 设置 eventfd 的可读回调
    _event_channel->SetReadCallback([this] { ReadEventfd(); });

    // 启动 eventfd 的读事件监控
    _event_channel->EnableRead();
}

/*
 * 析构函数
 */
inline EventLoop::~EventLoop() {
    // eventfd 会被 Channel 的析构函数自动关闭
    DBG_LOG("EventLoop destroyed");
}

/*
 * 创建 EventFd
 */
inline int EventLoop::CreateEventFd() {
    /*
     * eventfd 系统调用：
     * int eventfd(unsigned int initval, int flags);
     *
     * 参数：
     * - initval: 初始值（通常为 0）
     * - flags:
     *   - EFD_CLOEXEC: exec 时关闭
     *   - EFD_NONBLOCK: 非阻塞模式
     *
     * 返回值：
     * - 成功：返回一个文件描述符
     * - 失败：返回 -1
     */
    int efd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    if (efd < 0) {
        ERR_LOG("CREATE EVENTFD FAILED: %s", strerror(errno));
        abort();
    }
    DBG_LOG("EventFd created: fd=%d", efd);
    return efd;
}

/*
 * 读取 EventFd 的数据
 */
inline void EventLoop::ReadEventfd() {
    uint64_t val = 0;
    ssize_t n = read(_event_fd, &val, sizeof(val));

    if (n != sizeof(val)) {
        // EINTR: 被信号中断
        // EAGAIN: 非阻塞读，暂时无数据
        if (errno == EINTR || errno == EAGAIN) {
            return;
        }
        ERR_LOG("READ EVENTFD FAILED: %s", strerror(errno));
    }

    DBG_LOG("EventFd triggered, read value: %lu", val);
}

/*
 * 唤醒 EventLoop
 */
inline void EventLoop::WakeUpEventFd() {
    uint64_t val = 1;
    ssize_t n = write(_event_fd, &val, sizeof(val));

    if (n != sizeof(val)) {
        if (errno == EINTR) {
            return;
        }
        ERR_LOG("WRITE EVENTFD FAILED: %s", strerror(errno));
    }

    DBG_LOG("EventFd wake up");
}

/*
 * 将任务加入队列
 */
inline void EventLoop::QueueInLoop(const Functor& cb) {
    {
        std::unique_lock<std::mutex> lock(_mutex);
        _tasks.push_back(cb);
    }

    // 唤醒 EventLoop（可能阻塞在 epoll_wait）
    WakeUpEventFd();
}

/*
 * 执行任务队列中的所有任务
 */
inline void EventLoop::RunAllTask() {
    std::vector<Functor> functors;

    // 快速交换，减少锁的持有时间
    {
        std::unique_lock<std::mutex> lock(_mutex);
        functors.swap(_tasks);
    }

    // 执行所有任务
    for (const auto& func : functors) {
        func();
    }

    if (!functors.empty()) {
        DBG_LOG("Executed %lu tasks", functors.size());
    }
}

/*
 * 启动事件循环（核心函数）
 */
inline void EventLoop::Start() {
    AssertInLoop();  // 确保在正确的线程中
    INF_LOG("EventLoop started");

    while (true) {
        /*
         * 第一步：等待事件
         * - 阻塞在 epoll_wait
         * - 可能被 eventfd 唤醒
         * - 可能被其他 fd 的事件唤醒
         */
        std::vector<Channel*> actives;
        _poller.Poll(&actives);

        /*
         * 第二步：处理就绪事件
         * - 遍历所有就绪的 Channel
         * - 调用它们的 HandleEvent()
         */
        for (auto* channel : actives) {
            channel->HandleEvent();
        }

        /*
         * 第三步：执行任务队列
         * - 执行其他线程投递的任务
         */
        RunAllTask();
    }
}

/*
 * 停止事件循环（暂未实现）
 */
inline void EventLoop::Quit() {
    // TODO: 实现优雅退出
    DBG_LOG("EventLoop quit requested");
}

/*
 * Channel 的 Update 和 Remove 实现
 * （在这里实现，避免循环依赖）
 */
inline void Channel::Update() {
    _loop->UpdateEvent(this);
}

inline void Channel::Remove() {
    _loop->RemoveEvent(this);
}

/*
 * 使用说明：
 *
 * 1. 主线程创建 EventLoop：
 *    EventLoop loop;
 *    loop.Start();  // 进入事件循环
 *
 * 2. 从线程向主线程投递任务：
 *    loop.RunInLoop([]{ std::cout << "Task executed\n"; });
 *
 * 3. 添加 Channel：
 *    Channel channel(&loop, fd);
 *    channel.SetReadCallback([]{ handle_read(); });
 *    channel.EnableRead();  // 内部调用 loop.UpdateEvent()
 */

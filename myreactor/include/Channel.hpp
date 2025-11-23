#pragma once

#include <functional>
#include <sys/epoll.h>
#include <cstdint>

/*
 * Channel 类 - 事件通道
 *
 * 核心概念：
 * - Channel 是 fd（文件描述符）和事件回调的封装
 * - 一个 Channel 对象对应一个 fd
 * - Channel 知道这个 fd 关心哪些事件（events）
 * - 当事件发生时，Channel 调用对应的回调函数
 *
 * Channel 的生命周期：
 * 1. 创建：Channel(loop, fd)
 * 2. 设置回调：SetReadCallback, SetWriteCallback等
 * 3. 启用事件：EnableRead(), EnableWrite()
 * 4. 事件触发：HandleEvent() 被EventLoop调用
 * 5. 销毁：析构函数
 *
 * 使用示例：
 *   Channel channel(loop, sockfd);
 *   channel.SetReadCallback([]{ handle_read(); });
 *   channel.EnableRead();  // 开始监听可读事件
 */

class EventLoop;  // 前向声明

class Channel {
public:
    using EventCallback = std::function<void()>;

    // 构造函数：绑定EventLoop和fd
    Channel(EventLoop* loop, int fd);

    // 析构函数
    ~Channel() = default;

    // 获取fd
    int Fd() const { return _fd; }

    // 获取关心的事件
    uint32_t Events() const { return _events; }

    // 设置实际发生的事件（由Poller调用）
    void SetREvents(uint32_t events) { _revents = events; }

    /*
     * 设置各种事件的回调函数
     */
    void SetReadCallback(const EventCallback& cb) { _read_callback = cb; }
    void SetWriteCallback(const EventCallback& cb) { _write_callback = cb; }
    void SetErrorCallback(const EventCallback& cb) { _error_callback = cb; }
    void SetCloseCallback(const EventCallback& cb) { _close_callback = cb; }
    void SetEventCallback(const EventCallback& cb) { _event_callback = cb; }

    /*
     * 查询当前监听的事件
     */
    bool ReadAble() const { return (_events & EPOLLIN); }
    bool WriteAble() const { return (_events & EPOLLOUT); }

    // 兼容接口（muduo 风格）
    bool IsReading() const { return ReadAble(); }
    bool IsWriting() const { return WriteAble(); }

    /*
     * 启用/禁用事件监听
     * 这些函数会修改 _events，并调用 Update() 通知 Poller
     */
    void EnableRead() {
        _events |= EPOLLIN;  // 添加可读事件
        Update();
    }

    void EnableWrite() {
        _events |= EPOLLOUT;  // 添加可写事件
        Update();
    }

    void DisableRead() {
        _events &= ~EPOLLIN;  // 移除可读事件
        Update();
    }

    void DisableWrite() {
        _events &= ~EPOLLOUT;  // 移除可写事件
        Update();
    }

    void DisableAll() {
        _events = 0;  // 移除所有事件
        Update();
    }

    /*
     * 从Poller中移除这个Channel
     */
    void Remove();

    /*
     * 通知Poller更新这个Channel的事件
     * 实现在 EventLoop.hpp 中（避免循环依赖）
     */
    void Update();

    /*
     * 核心函数：处理事件
     * 当epoll_wait返回时，EventLoop会调用这个函数
     * 根据 _revents 的值，调用对应的回调函数
     */
    void HandleEvent() {
        /*
         * 事件处理优先级：
         * 1. 可读事件（EPOLLIN, EPOLLRDHUP, EPOLLPRI）
         * 2. 可写事件（EPOLLOUT）
         * 3. 错误事件（EPOLLERR）
         * 4. 挂断事件（EPOLLHUP）
         *
         * 注意：
         * - EPOLLRDHUP：对端关闭连接或关闭写半部
         * - EPOLLPRI：带外数据（OOB）
         * - EPOLLHUP：挂断（本端挂断）
         * - EPOLLERR：错误
         */

        // 处理可读事件（包括对端关闭）
        if ((_revents & EPOLLIN) || (_revents & EPOLLRDHUP) || (_revents & EPOLLPRI)) {
            if (_read_callback) {
                _read_callback();
            }
        }

        // 处理其他事件（互斥处理，避免重复触发）
        if (_revents & EPOLLOUT) {
            // 可写事件
            if (_write_callback) {
                _write_callback();
            }
        } else if (_revents & EPOLLERR) {
            // 错误事件
            if (_error_callback) {
                _error_callback();
            }
        } else if (_revents & EPOLLHUP) {
            // 挂断事件
            if (_close_callback) {
                _close_callback();
            }
        }

        // 通用事件回调（任何事件都会触发）
        if (_event_callback) {
            _event_callback();
        }
    }

private:
    EventLoop* _loop;      // 所属的EventLoop
    int _fd;               // 文件描述符
    uint32_t _events;      // 关心的事件（EPOLLIN | EPOLLOUT等）
    uint32_t _revents;     // 实际发生的事件（由Poller设置）

    // 事件回调函数
    EventCallback _read_callback;   // 可读事件回调
    EventCallback _write_callback;  // 可写事件回调
    EventCallback _error_callback;  // 错误事件回调
    EventCallback _close_callback;  // 关闭事件回调
    EventCallback _event_callback;  // 任何事件都会触发的回调
};

/*
 * 内联构造函数实现
 */
inline Channel::Channel(EventLoop* loop, int fd)
    : _loop(loop),
      _fd(fd),
      _events(0),
      _revents(0) {
}

/*
 * 使用说明：
 *
 * 1. 监听socket的可读事件：
 *    Channel acceptChannel(loop, listenfd);
 *    acceptChannel.SetReadCallback([this]{ HandleNewConnection(); });
 *    acceptChannel.EnableRead();
 *
 * 2. 监听连接socket的读写事件：
 *    Channel connChannel(loop, connfd);
 *    connChannel.SetReadCallback([this]{ HandleRead(); });
 *    connChannel.SetWriteCallback([this]{ HandleWrite(); });
 *    connChannel.EnableRead();  // 先只监听读事件
 *
 * 3. 禁用写事件（数据发送完毕后）：
 *    channel.DisableWrite();
 *
 * 4. 从EventLoop中移除：
 *    channel.Remove();
 */

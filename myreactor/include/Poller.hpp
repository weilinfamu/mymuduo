#pragma once

#include "Log.hpp"
#include "Channel.hpp"
#include <unordered_map>
#include <vector>
#include <cstring>
#include <cassert>
#include <cerrno>   // errno
#include <cstdlib>  // abort
#include <sys/epoll.h>
#include <unistd.h>

/*
 * Poller 类 - epoll封装
 *
 * 核心概念：
 * - Poller 是对 epoll 的面向对象封装
 * - 管理所有的 Channel（fd -> Channel* 映射）
 * - 提供事件的添加、修改、删除、等待功能
 *
 * epoll 的三个核心系统调用：
 * 1. epoll_create：创建epoll实例
 * 2. epoll_ctl：添加/修改/删除监听的fd
 * 3. epoll_wait：等待事件发生
 *
 * Poller 的工作流程：
 * 1. 构造时创建 epoll 实例
 * 2. Channel 调用 EnableRead/EnableWrite 时，通过 UpdateEvent 注册到 epoll
 * 3. Poll() 调用 epoll_wait，获取就绪的 fd
 * 4. 将就绪的 fd 对应的 Channel 添加到 active 列表
 * 5. EventLoop 遍历 active 列表，调用 Channel::HandleEvent()
 */

#define MAX_EPOLLEVENTS 4096

class Poller {
public:
    Poller();
    ~Poller();

    /*
     * 添加或修改Channel的事件监控
     *
     * 如果 Channel 的 fd 已经在监控中，则修改其事件（EPOLL_CTL_MOD）
     * 否则添加新的监控（EPOLL_CTL_ADD）
     */
    void UpdateEvent(Channel* channel);

    /*
     * 移除Channel的事件监控
     *
     * 从 epoll 和 _channels 映射表中移除
     */
    void RemoveEvent(Channel* channel);

    /*
     * 等待事件发生（核心函数）
     *
     * 调用 epoll_wait，阻塞等待事件
     * 将就绪的 Channel 添加到 active 列表中
     *
     * @param active: 输出参数，存储就绪的 Channel
     */
    void Poll(std::vector<Channel*>* active);

private:
    /*
     * 内部辅助函数：执行 epoll_ctl 操作
     *
     * @param channel: 要操作的 Channel
     * @param op: epoll_ctl 的操作类型（EPOLL_CTL_ADD/MOD/DEL）
     */
    void Update(Channel* channel, int op);

    /*
     * 检查 Channel 是否已经在监控中
     */
    bool HasChannel(Channel* channel) const;

private:
    int _epfd;                                      // epoll 文件描述符
    struct epoll_event _evs[MAX_EPOLLEVENTS];       // epoll_wait 返回的事件数组
    std::unordered_map<int, Channel*> _channels;    // fd -> Channel* 的映射表
};

/*
 * 构造函数：创建 epoll 实例
 */
inline Poller::Poller() {
    // 创建 epoll 实例
    // 参数 size 在 Linux 2.6.8 之后被忽略，但必须大于 0
    _epfd = epoll_create(MAX_EPOLLEVENTS);
    if (_epfd < 0) {
        ERR_LOG("EPOLL CREATE FAILED: %s", strerror(errno));
        abort();  // 创建失败，终止程序
    }
    DBG_LOG("Poller created, epfd=%d", _epfd);
}

/*
 * 析构函数：关闭 epoll 实例
 */
inline Poller::~Poller() {
    if (_epfd >= 0) {
        close(_epfd);
        DBG_LOG("Poller destroyed, epfd=%d closed", _epfd);
    }
}

/*
 * 检查 Channel 是否已经在监控中
 */
inline bool Poller::HasChannel(Channel* channel) const {
    auto it = _channels.find(channel->Fd());
    return it != _channels.end();
}

/*
 * 内部函数：执行 epoll_ctl 操作
 */
inline void Poller::Update(Channel* channel, int op) {
    int fd = channel->Fd();
    struct epoll_event ev{};

    ev.data.fd = fd;
    ev.events = channel->Events();

    // 执行 epoll_ctl
    int ret = epoll_ctl(_epfd, op, fd, &ev);
    if (ret < 0) {
        ERR_LOG("EPOLL_CTL failed: op=%d, fd=%d, error=%s", op, fd, strerror(errno));
        return;
    }

    // 日志输出（仅在DEBUG模式）
    const char* op_str = (op == EPOLL_CTL_ADD) ? "ADD" :
                         (op == EPOLL_CTL_MOD) ? "MOD" : "DEL";
    DBG_LOG("epoll_ctl: %s fd=%d, events=0x%x", op_str, fd, ev.events);
}

/*
 * 添加或修改Channel的事件监控
 */
inline void Poller::UpdateEvent(Channel* channel) {
    bool exists = HasChannel(channel);

    if (!exists) {
        // 新Channel，添加到映射表和epoll
        _channels.insert(std::make_pair(channel->Fd(), channel));
        Update(channel, EPOLL_CTL_ADD);
    } else {
        // 已存在的Channel，修改其事件
        Update(channel, EPOLL_CTL_MOD);
    }
}

/*
 * 移除Channel的事件监控
 */
inline void Poller::RemoveEvent(Channel* channel) {
    int fd = channel->Fd();

    // 从映射表中移除
    auto it = _channels.find(fd);
    if (it != _channels.end()) {
        _channels.erase(it);
    }

    // 从epoll中移除
    Update(channel, EPOLL_CTL_DEL);
}

/*
 * 等待事件发生（核心函数）
 */
inline void Poller::Poll(std::vector<Channel*>* active) {
    /*
     * epoll_wait 原型：
     * int epoll_wait(int epfd, struct epoll_event *events,
     *                int maxevents, int timeout);
     *
     * 参数说明：
     * - epfd: epoll实例的文件描述符
     * - events: 输出参数，存储就绪事件
     * - maxevents: events数组的大小
     * - timeout: 超时时间（毫秒）
     *   -1: 永久阻塞
     *    0: 立即返回（非阻塞）
     *   >0: 超时时间
     *
     * 返回值：
     * - >0: 就绪事件的数量
     * - =0: 超时，没有事件
     * - <0: 出错
     */
    int nfds = epoll_wait(_epfd, _evs, MAX_EPOLLEVENTS, -1);

    if (nfds < 0) {
        // 被信号中断不是错误，继续即可
        if (errno == EINTR) {
            DBG_LOG("epoll_wait interrupted by signal");
            return;
        }
        ERR_LOG("EPOLL_WAIT ERROR: %s", strerror(errno));
        abort();  // 真正的错误，终止程序
    }

    DBG_LOG("epoll_wait returned %d events", nfds);

    // 遍历就绪事件
    for (int i = 0; i < nfds; i++) {
        int fd = _evs[i].data.fd;
        uint32_t revents = _evs[i].events;

        // 根据 fd 找到对应的 Channel
        auto it = _channels.find(fd);
        assert(it != _channels.end());  // 一定能找到

        Channel* channel = it->second;

        // 设置实际发生的事件
        channel->SetREvents(revents);

        // 添加到活跃列表
        active->push_back(channel);

        DBG_LOG("fd=%d has events: 0x%x", fd, revents);
    }
}

/*
 * 使用说明：
 *
 * 1. 创建Poller：
 *    Poller poller;
 *
 * 2. 添加Channel到Poller：
 *    Channel channel(loop, fd);
 *    channel.EnableRead();  // 这会调用 poller.UpdateEvent()
 *
 * 3. 等待事件：
 *    std::vector<Channel*> active;
 *    poller.Poll(&active);
 *
 * 4. 处理就绪事件：
 *    for (auto* channel : active) {
 *        channel->HandleEvent();
 *    }
 *
 * 5. 移除Channel：
 *    channel.Remove();  // 这会调用 poller.RemoveEvent()
 */

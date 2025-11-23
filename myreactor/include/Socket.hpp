#pragma once

#include "InetAddr.hpp"
#include "Log.hpp"
#include <sys/socket.h>
#include <unistd.h>
#include <fcntl.h>
#include <netinet/tcp.h>
#include <cstring>

/**
 * Socket - Socket 文件描述符封装类
 *
 * 设计要点：
 * 1. RAII 风格管理 socket fd（析构时自动关闭）
 * 2. 封装所有常用 socket 操作（bind/listen/accept/connect）
 * 3. 提供便捷的选项设置（SO_REUSEADDR/TCP_NODELAY/非阻塞等）
 * 4. 只负责 socket 生命周期，不负责 IO 操作（IO 由 Channel 负责）
 *
 * 使用场景：
 * - 服务器监听 socket（bind + listen）
 * - 客户端连接 socket（connect）
 * - accept 返回的已连接 socket
 */
class Socket {
public:
    /**
     * 构造函数：创建一个新的 TCP socket
     * 默认设置为非阻塞模式
     */
    Socket() : sockfd_(CreateNonblockingSocket()) {
        if (sockfd_ < 0) {
            ERR_LOG("Failed to create socket");
        }
    }

    /**
     * 构造函数：从已有的 fd 构造（用于 accept 返回的 socket）
     */
    explicit Socket(int sockfd) : sockfd_(sockfd) {}

    /**
     * 析构函数：自动关闭 socket
     */
    ~Socket() {
        Close();
    }

    // 禁止拷贝
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;

    // ==================== 基本操作 ====================

    /**
     * 获取 socket fd
     */
    int Fd() const { return sockfd_; }

    /**
     * 绑定地址（服务器端使用）
     */
    bool Bind(const InetAddr& addr) {
        int ret = ::bind(sockfd_, addr.GetSockAddrCast(), InetAddr::GetSockAddrLen());
        if (ret < 0) {
            ERR_LOG("bind failed: %s", strerror(errno));
            return false;
        }
        return true;
    }

    /**
     * 开始监听（服务器端使用）
     * @param backlog 监听队列长度（默认 1024）
     */
    bool Listen(int backlog = 1024) {
        int ret = ::listen(sockfd_, backlog);
        if (ret < 0) {
            ERR_LOG("listen failed: %s", strerror(errno));
            return false;
        }
        return true;
    }

    /**
     * 接受新连接（服务器端使用）
     * @param peerAddr 输出参数，返回客户端地址
     * @return 新连接的 fd，失败返回 -1
     */
    int Accept(InetAddr* peerAddr) {
        struct sockaddr_in addr;
        socklen_t len = sizeof(addr);
        std::memset(&addr, 0, sizeof(addr));

        // accept4：直接创建非阻塞 socket
        int connfd = ::accept4(sockfd_, (struct sockaddr*)&addr, &len,
                               SOCK_NONBLOCK | SOCK_CLOEXEC);

        if (connfd >= 0) {
            *peerAddr = InetAddr(addr);
        } else if (errno != EAGAIN && errno != EWOULDBLOCK) {
            // EAGAIN 表示没有新连接，属于正常情况（非阻塞模式）
            ERR_LOG("accept4 failed: %s", strerror(errno));
        }

        return connfd;
    }

    /**
     * 连接到服务器（客户端使用）
     */
    bool Connect(const InetAddr& serverAddr) {
        int ret = ::connect(sockfd_, serverAddr.GetSockAddrCast(),
                          InetAddr::GetSockAddrLen());
        if (ret < 0 && errno != EINPROGRESS) {
            // EINPROGRESS 表示连接正在进行（非阻塞模式）
            ERR_LOG("connect failed: %s", strerror(errno));
            return false;
        }
        return true;
    }

    /**
     * 关闭 socket
     */
    void Close() {
        if (sockfd_ >= 0) {
            ::close(sockfd_);
            sockfd_ = -1;
        }
    }

    /**
     * 半关闭写端（发送 FIN）
     */
    void ShutdownWrite() {
        if (::shutdown(sockfd_, SHUT_WR) < 0) {
            ERR_LOG("shutdown write failed: %s", strerror(errno));
        }
    }

    // ==================== Socket 选项设置 ====================

    /**
     * 设置 SO_REUSEADDR 选项
     * 作用：允许重启服务器时立即绑定端口（不用等待 TIME_WAIT）
     */
    void SetReuseAddr(bool on) {
        int opt = on ? 1 : 0;
        ::setsockopt(sockfd_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    }

    /**
     * 设置 SO_REUSEPORT 选项（Linux 3.9+）
     * 作用：允许多个 socket 绑定同一个端口（用于多进程服务器）
     */
    void SetReusePort(bool on) {
        int opt = on ? 1 : 0;
        ::setsockopt(sockfd_, SOL_SOCKET, SO_REUSEPORT, &opt, sizeof(opt));
    }

    /**
     * 设置 TCP_NODELAY 选项
     * 作用：禁用 Nagle 算法，减少延迟（适合小数据包场景）
     */
    void SetTcpNoDelay(bool on) {
        int opt = on ? 1 : 0;
        ::setsockopt(sockfd_, IPPROTO_TCP, TCP_NODELAY, &opt, sizeof(opt));
    }

    /**
     * 设置 SO_KEEPALIVE 选项
     * 作用：启用 TCP keepalive 心跳检测
     */
    void SetKeepAlive(bool on) {
        int opt = on ? 1 : 0;
        ::setsockopt(sockfd_, SOL_SOCKET, SO_KEEPALIVE, &opt, sizeof(opt));
    }

    /**
     * 设置非阻塞模式
     */
    void SetNonBlocking(bool on) {
        int flags = ::fcntl(sockfd_, F_GETFL, 0);
        if (on) {
            flags |= O_NONBLOCK;
        } else {
            flags &= ~O_NONBLOCK;
        }
        ::fcntl(sockfd_, F_SETFL, flags);
    }

    // ==================== 地址信息 ====================

    /**
     * 获取本地地址
     */
    InetAddr GetLocalAddr() const {
        struct sockaddr_in addr;
        socklen_t len = sizeof(addr);
        std::memset(&addr, 0, sizeof(addr));

        if (::getsockname(sockfd_, (struct sockaddr*)&addr, &len) < 0) {
            ERR_LOG("getsockname failed");
        }
        return InetAddr(addr);
    }

    /**
     * 获取对端地址
     */
    InetAddr GetPeerAddr() const {
        struct sockaddr_in addr;
        socklen_t len = sizeof(addr);
        std::memset(&addr, 0, sizeof(addr));

        if (::getpeername(sockfd_, (struct sockaddr*)&addr, &len) < 0) {
            ERR_LOG("getpeername failed");
        }
        return InetAddr(addr);
    }

    /**
     * 检查 socket 是否发生错误
     * 用于非阻塞 connect 后检查连接结果
     */
    int GetSocketError() const {
        int optval;
        socklen_t optlen = sizeof(optval);

        if (::getsockopt(sockfd_, SOL_SOCKET, SO_ERROR, &optval, &optlen) < 0) {
            return errno;
        }
        return optval;
    }

private:
    /**
     * 创建非阻塞 socket
     */
    static int CreateNonblockingSocket() {
        // SOCK_NONBLOCK: 非阻塞模式
        // SOCK_CLOEXEC:  exec 后自动关闭（防止 fd 泄漏）
        int sockfd = ::socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
        if (sockfd < 0) {
            ERR_LOG("socket creation failed: %s", strerror(errno));
        }
        return sockfd;
    }

    int sockfd_;  // socket 文件描述符
};

#pragma once

#include "Socket.hpp"
#include "InetAddr.hpp"
#include "Channel.hpp"
#include "EventLoop.hpp"
#include "Log.hpp"
#include <functional>

/**
 * Acceptor - 连接接收器
 *
 * 设计要点：
 * 1. 负责服务器端的 socket bind/listen/accept
 * 2. 使用 Channel 监听 listenSocket 的可读事件
 * 3. 当有新连接到来时，调用用户提供的回调函数
 * 4. 典型的 Reactor 模式应用
 *
 * 工作流程：
 * 1. 构造时创建 listenSocket，bind + listen
 * 2. 创建 Channel 监听 listenSocket 的可读事件
 * 3. 有新连接 → listenSocket 可读 → Channel 回调 HandleRead
 * 4. HandleRead 调用 accept() → 获得新连接 fd → 调用用户回调
 *
 * 使用示例：
 * ```cpp
 * EventLoop loop;
 * InetAddr listenAddr(8080);
 * Acceptor acceptor(&loop, listenAddr);
 *
 * acceptor.SetNewConnectionCallback([](int sockfd, const InetAddr& peerAddr) {
 *     std::cout << "新连接: " << peerAddr.GetIPPort() << std::endl;
 *     // 处理新连接...
 * });
 *
 * acceptor.Listen();
 * loop.Start();
 * ```
 */
class Acceptor {
public:
    /**
     * 新连接回调函数类型
     * @param sockfd   新连接的 fd
     * @param peerAddr 客户端地址
     */
    using NewConnectionCallback = std::function<void(int sockfd, const InetAddr& peerAddr)>;

    /**
     * 构造函数
     * @param loop       所属的 EventLoop
     * @param listenAddr 监听地址
     * @param reusePort  是否启用 SO_REUSEPORT（多进程服务器）
     */
    Acceptor(EventLoop* loop, const InetAddr& listenAddr, bool reusePort = false)
        : loop_(loop),
          listenSocket_(),
          acceptChannel_(loop, listenSocket_.Fd()),
          listenAddr_(listenAddr),
          listening_(false) {

        // 设置 socket 选项
        listenSocket_.SetReuseAddr(true);
        if (reusePort) {
            listenSocket_.SetReusePort(true);
        }

        // 绑定地址
        if (!listenSocket_.Bind(listenAddr_)) {
            ERR_LOG("Acceptor bind failed: %s", listenAddr_.GetIPPort().c_str());
            return;
        }

        // 设置 Channel 回调：当 listenSocket 可读时，说明有新连接到来
        acceptChannel_.SetReadCallback([this]() {
            HandleRead();
        });

        INF_LOG("Acceptor created on %s", listenAddr_.GetIPPort().c_str());
    }

    /**
     * 析构函数
     */
    ~Acceptor() {
        acceptChannel_.DisableAll();
        acceptChannel_.Remove();
    }

    // 禁止拷贝
    Acceptor(const Acceptor&) = delete;
    Acceptor& operator=(const Acceptor&) = delete;

    // ==================== 控制接口 ====================

    /**
     * 开始监听
     */
    void Listen() {
        loop_->AssertInLoopThread();

        if (!listenSocket_.Listen()) {
            ERR_LOG("Acceptor listen failed");
            return;
        }

        listening_ = true;
        acceptChannel_.EnableRead();  // 开始监听可读事件
        INF_LOG("Acceptor listening on %s", listenAddr_.GetIPPort().c_str());
    }

    /**
     * 设置新连接回调
     */
    void SetNewConnectionCallback(const NewConnectionCallback& cb) {
        newConnectionCallback_ = cb;
    }

    /**
     * 是否正在监听
     */
    bool IsListening() const {
        return listening_;
    }

    /**
     * 获取监听地址
     */
    const InetAddr& GetListenAddr() const {
        return listenAddr_;
    }

private:
    /**
     * 处理新连接到来（listenSocket 可读时的回调）
     */
    void HandleRead() {
        loop_->AssertInLoopThread();

        InetAddr peerAddr;
        int connfd = listenSocket_.Accept(&peerAddr);

        if (connfd >= 0) {
            // 成功接受新连接
            INF_LOG("New connection: %s -> %s",
                    peerAddr.GetIPPort().c_str(),
                    listenAddr_.GetIPPort().c_str());

            if (newConnectionCallback_) {
                // 调用用户提供的回调函数，把新连接交给上层处理
                newConnectionCallback_(connfd, peerAddr);
            } else {
                // 如果没有设置回调，直接关闭连接
                INF_LOG("No newConnectionCallback set, closing connection");
                ::close(connfd);
            }
        } else {
            // Accept 失败（可能是 EMFILE - 文件描述符耗尽）
            ERR_LOG("Accept failed: %s", strerror(errno));

            // 如果是文件描述符耗尽，可以考虑暂停 accept
            if (errno == EMFILE) {
                ERR_LOG("File descriptor limit reached!");
                // TODO: 可以关闭一个预留的 fd，然后 accept 这个连接并立即关闭
                // 这样可以避免水平触发的 epoll 不断通知
            }
        }
    }

private:
    EventLoop* loop_;                          // 所属的 EventLoop
    Socket listenSocket_;                      // 监听 socket
    Channel acceptChannel_;                    // 监听 Channel
    InetAddr listenAddr_;                      // 监听地址
    bool listening_;                           // 是否正在监听
    NewConnectionCallback newConnectionCallback_;  // 新连接回调
};

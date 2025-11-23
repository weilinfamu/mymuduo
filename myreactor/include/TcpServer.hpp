#pragma once

#include "EventLoop.hpp"
#include "Acceptor.hpp"
#include "TcpConnection.hpp"
#include "InetAddr.hpp"
#include "Log.hpp"
#include <map>
#include <memory>
#include <functional>
#include <string>

/**
 * TcpServer - TCP 服务器
 *
 * 设计要点：
 * 1. 使用 Acceptor 接受新连接
 * 2. 为每个连接创建 TcpConnection 对象
 * 3. 管理所有连接的生命周期
 * 4. 提供用户友好的接口设置回调
 * 5. 支持单线程和多线程模式（可扩展）
 *
 * 工作流程：
 * 1. 创建 TcpServer，绑定端口
 * 2. 设置用户回调（消息到达、连接建立、连接断开）
 * 3. 调用 Start() 开始监听
 * 4. 新连接到来 → Acceptor accept → 创建 TcpConnection → 加入连接管理
 * 5. 连接关闭 → 从连接管理中移除
 *
 * 使用示例：
 * ```cpp
 * EventLoop loop;
 * InetAddr listenAddr(8080);
 * TcpServer server(&loop, listenAddr, "EchoServer");
 *
 * server.SetMessageCallback([](const TcpConnectionPtr& conn, Buffer* buf) {
 *     conn->Send(buf->ReadAllAsString());  // Echo
 * });
 *
 * server.Start();
 * loop.Start();
 * ```
 */
class TcpServer {
public:
    /**
     * 回调函数类型
     */
    using ConnectionCallback = std::function<void(const TcpConnectionPtr&)>;
    using MessageCallback = std::function<void(const TcpConnectionPtr&, Buffer*)>;
    using WriteCompleteCallback = std::function<void(const TcpConnectionPtr&)>;

    /**
     * 构造函数
     * @param loop       主 EventLoop（用于 Acceptor）
     * @param listenAddr 监听地址
     * @param name       服务器名称
     * @param reusePort  是否启用 SO_REUSEPORT
     */
    TcpServer(EventLoop* loop,
             const InetAddr& listenAddr,
             const std::string& name,
             bool reusePort = false)
        : loop_(loop),
          name_(name),
          acceptor_(new Acceptor(loop, listenAddr, reusePort)),
          connectionCallback_(DefaultConnectionCallback),
          messageCallback_(DefaultMessageCallback),
          nextConnId_(1),
          started_(false) {

        // 设置 Acceptor 的新连接回调
        acceptor_->SetNewConnectionCallback([this](int sockfd, const InetAddr& peerAddr) {
            NewConnection(sockfd, peerAddr);
        });

        INF_LOG("TcpServer [%s] listening on %s",
                name_.c_str(), listenAddr.GetIPPort().c_str());
    }

    /**
     * 析构函数
     */
    ~TcpServer() {
        loop_->AssertInLoopThread();

        INF_LOG("TcpServer [%s] destructing", name_.c_str());

        // 关闭所有连接
        for (auto& item : connections_) {
            TcpConnectionPtr conn = item.second;
            item.second.reset();  // 释放 shared_ptr

            conn->GetLoop()->RunInLoop([conn]() {
                conn->ConnectDestroyed();
            });
        }
    }

    // 禁止拷贝
    TcpServer(const TcpServer&) = delete;
    TcpServer& operator=(const TcpServer&) = delete;

    // ==================== 用户接口 ====================

    /**
     * 启动服务器
     * 线程安全，可以从任何线程调用
     */
    void Start() {
        if (!started_) {
            started_ = true;

            loop_->RunInLoop([this]() {
                acceptor_->Listen();
            });

            INF_LOG("TcpServer [%s] started", name_.c_str());
        }
    }

    /**
     * 设置连接建立/断开回调
     */
    void SetConnectionCallback(const ConnectionCallback& cb) {
        connectionCallback_ = cb;
    }

    /**
     * 设置消息到达回调
     */
    void SetMessageCallback(const MessageCallback& cb) {
        messageCallback_ = cb;
    }

    /**
     * 设置写完成回调
     */
    void SetWriteCompleteCallback(const WriteCompleteCallback& cb) {
        writeCompleteCallback_ = cb;
    }

    /**
     * 获取服务器名称
     */
    const std::string& GetName() const {
        return name_;
    }

    /**
     * 获取主 EventLoop
     */
    EventLoop* GetLoop() const {
        return loop_;
    }

private:
    /**
     * 新连接到来时的处理（Acceptor 的回调）
     */
    void NewConnection(int sockfd, const InetAddr& peerAddr) {
        loop_->AssertInLoopThread();

        // 生成连接名称
        char buf[64];
        snprintf(buf, sizeof(buf), "%s#%d", name_.c_str(), nextConnId_);
        ++nextConnId_;
        std::string connName = buf;

        INF_LOG("TcpServer::NewConnection [%s] - new connection [%s] from %s",
                name_.c_str(), connName.c_str(), peerAddr.GetIPPort().c_str());

        // 获取本地地址
        struct sockaddr_in localAddrStruct;
        socklen_t addrlen = sizeof(localAddrStruct);
        if (::getsockname(sockfd, (struct sockaddr*)&localAddrStruct, &addrlen) < 0) {
            ERR_LOG("getsockname failed");
        }
        InetAddr localAddr(localAddrStruct);

        // 创建 TcpConnection
        // 注意：这里使用 loop_（主 EventLoop），单线程模式
        // 多线程模式下应该从线程池选择一个 EventLoop
        TcpConnectionPtr conn = std::make_shared<TcpConnection>(
            loop_,
            connName,
            sockfd,
            localAddr,
            peerAddr
        );

        // 保存连接
        connections_[connName] = conn;

        // 设置连接的回调函数
        conn->SetConnectionCallback(connectionCallback_);
        conn->SetMessageCallback(messageCallback_);
        conn->SetWriteCompleteCallback(writeCompleteCallback_);

        // 设置连接关闭回调（由 TcpServer 处理）
        conn->SetCloseCallback([this](const TcpConnectionPtr& conn) {
            RemoveConnection(conn);
        });

        // 连接建立
        loop_->RunInLoop([conn]() {
            conn->ConnectEstablished();
        });
    }

    /**
     * 移除连接
     */
    void RemoveConnection(const TcpConnectionPtr& conn) {
        loop_->RunInLoop([this, conn]() {
            RemoveConnectionInLoop(conn);
        });
    }

    void RemoveConnectionInLoop(const TcpConnectionPtr& conn) {
        loop_->AssertInLoopThread();

        INF_LOG("TcpServer::RemoveConnection [%s] - connection [%s]",
                name_.c_str(), conn->GetName().c_str());

        // 从连接表中移除
        size_t n = connections_.erase(conn->GetName());
        (void)n;  // 避免未使用变量警告

        // 销毁连接
        EventLoop* ioLoop = conn->GetLoop();
        ioLoop->RunInLoop([conn]() {
            conn->ConnectDestroyed();
        });
    }

    // ==================== 默认回调 ====================

    static void DefaultConnectionCallback(const TcpConnectionPtr& conn) {
        INF_LOG("Connection %s -> %s is %s",
                conn->GetLocalAddr().GetIPPort().c_str(),
                conn->GetPeerAddr().GetIPPort().c_str(),
                conn->IsConnected() ? "UP" : "DOWN");
    }

    static void DefaultMessageCallback(const TcpConnectionPtr& conn, Buffer* buffer) {
        // 默认丢弃所有数据
        buffer->RetrieveAll();
    }

private:
    EventLoop* loop_;                                      // 主 EventLoop
    const std::string name_;                               // 服务器名称
    std::unique_ptr<Acceptor> acceptor_;                   // 连接接收器
    ConnectionCallback connectionCallback_;                // 连接回调
    MessageCallback messageCallback_;                      // 消息回调
    WriteCompleteCallback writeCompleteCallback_;          // 写完成回调
    std::map<std::string, TcpConnectionPtr> connections_;  // 连接表
    int nextConnId_;                                       // 下一个连接 ID
    bool started_;                                         // 是否已启动
};

#pragma once

#include "Socket.hpp"
#include "InetAddr.hpp"
#include "Channel.hpp"
#include "EventLoop.hpp"
#include "Buffer.hpp"
#include "Log.hpp"
#include <memory>
#include <functional>
#include <atomic>

// 前向声明
class TcpConnection;
using TcpConnectionPtr = std::shared_ptr<TcpConnection>;

/**
 * TcpConnection - TCP 连接管理类
 *
 * 设计要点：
 * 1. 使用 shared_ptr 管理生命周期（多个地方可能持有连接）
 * 2. 维护两个 Buffer：inputBuffer（读缓冲）和 outputBuffer（写缓冲）
 * 3. 使用 Channel 监听 socket 的读写事件
 * 4. 提供用户回调：消息到达、连接建立、连接断开
 * 5. 支持优雅关闭（半关闭）
 *
 * 状态转换：
 * Connecting → Connected → Disconnecting → Disconnected
 *
 * 使用示例：
 * ```cpp
 * TcpConnectionPtr conn = std::make_shared<TcpConnection>(...);
 * conn->SetMessageCallback([](const TcpConnectionPtr& conn, Buffer* buf) {
 *     std::string msg = buf->ReadAllAsString();
 *     std::cout << "收到消息: " << msg << std::endl;
 * });
 * conn->ConnectEstablished();
 * ```
 */
class TcpConnection : public std::enable_shared_from_this<TcpConnection> {
public:
    /**
     * 连接状态
     */
    enum State {
        kConnecting,    // 正在连接
        kConnected,     // 已连接
        kDisconnecting, // 正在断开
        kDisconnected   // 已断开
    };

    /**
     * 回调函数类型
     */
    using ConnectionCallback = std::function<void(const TcpConnectionPtr&)>;
    using MessageCallback = std::function<void(const TcpConnectionPtr&, Buffer*)>;
    using WriteCompleteCallback = std::function<void(const TcpConnectionPtr&)>;
    using CloseCallback = std::function<void(const TcpConnectionPtr&)>;

    /**
     * 构造函数
     * @param loop       所属的 EventLoop
     * @param connName   连接名称（用于日志）
     * @param sockfd     已连接的 socket fd
     * @param localAddr  本地地址
     * @param peerAddr   对端地址
     */
    TcpConnection(EventLoop* loop,
                 const std::string& connName,
                 int sockfd,
                 const InetAddr& localAddr,
                 const InetAddr& peerAddr)
        : loop_(loop),
          name_(connName),
          state_(kConnecting),
          socket_(new Socket(sockfd)),
          channel_(new Channel(loop, sockfd)),
          localAddr_(localAddr),
          peerAddr_(peerAddr) {

        // 设置 Channel 回调
        channel_->SetReadCallback([this]() {
            HandleRead();
        });

        channel_->SetWriteCallback([this]() {
            HandleWrite();
        });

        channel_->SetCloseCallback([this]() {
            HandleClose();
        });

        channel_->SetErrorCallback([this]() {
            HandleError();
        });

        // 设置 TCP 选项
        socket_->SetTcpNoDelay(true);
        socket_->SetKeepAlive(true);

        DBG_LOG("TcpConnection created: %s [fd=%d]", name_.c_str(), sockfd);
    }

    /**
     * 析构函数
     */
    ~TcpConnection() {
        DBG_LOG("TcpConnection destroyed: %s [fd=%d, state=%d]",
                name_.c_str(), socket_->Fd(), static_cast<int>(state_));
    }

    // 禁止拷贝
    TcpConnection(const TcpConnection&) = delete;
    TcpConnection& operator=(const TcpConnection&) = delete;

    // ==================== 用户接口 ====================

    /**
     * 发送数据
     * 线程安全，可以从任何线程调用
     */
    void Send(const std::string& message) {
        Send(message.data(), message.size());
    }

    void Send(const void* data, size_t len) {
        if (state_ != kConnected) {
            INF_LOG("Connection not connected, cannot send");
            return;
        }

        // 如果在 IO 线程，直接发送；否则投递到 IO 线程
        if (loop_->IsInLoopThread()) {
            SendInLoop(data, len);
        } else {
            loop_->RunInLoop([this, str = std::string((const char*)data, len)]() {
                SendInLoop(str.data(), str.size());
            });
        }
    }

    /**
     * 关闭连接
     * 线程安全，可以从任何线程调用
     */
    void Shutdown() {
        if (state_ != kConnected) {
            return;
        }

        state_ = kDisconnecting;

        if (loop_->IsInLoopThread()) {
            ShutdownInLoop();
        } else {
            loop_->RunInLoop([this]() {
                ShutdownInLoop();
            });
        }
    }

    /**
     * 强制关闭连接
     */
    void ForceClose() {
        if (state_ == kConnected || state_ == kDisconnecting) {
            state_ = kDisconnecting;
            loop_->RunInLoop([conn = shared_from_this()]() {
                conn->HandleClose();
            });
        }
    }

    /**
     * 连接建立时调用（在 Acceptor accept 后）
     */
    void ConnectEstablished() {
        loop_->AssertInLoopThread();

        state_ = kConnected;
        channel_->EnableRead();  // 开始监听可读事件

        // 调用连接建立回调
        if (connectionCallback_) {
            connectionCallback_(shared_from_this());
        }
    }

    /**
     * 连接销毁时调用
     */
    void ConnectDestroyed() {
        loop_->AssertInLoopThread();

        if (state_ == kConnected) {
            state_ = kDisconnected;
            channel_->DisableAll();

            if (connectionCallback_) {
                connectionCallback_(shared_from_this());
            }
        }

        channel_->Remove();
    }

    // ==================== 设置回调 ====================

    void SetConnectionCallback(const ConnectionCallback& cb) {
        connectionCallback_ = cb;
    }

    void SetMessageCallback(const MessageCallback& cb) {
        messageCallback_ = cb;
    }

    void SetWriteCompleteCallback(const WriteCompleteCallback& cb) {
        writeCompleteCallback_ = cb;
    }

    void SetCloseCallback(const CloseCallback& cb) {
        closeCallback_ = cb;
    }

    // ==================== 属性访问 ====================

    const std::string& GetName() const { return name_; }
    EventLoop* GetLoop() const { return loop_; }
    const InetAddr& GetLocalAddr() const { return localAddr_; }
    const InetAddr& GetPeerAddr() const { return peerAddr_; }
    bool IsConnected() const { return state_ == kConnected; }
    bool IsDisconnected() const { return state_ == kDisconnected; }

private:
    // ==================== IO 事件处理 ====================

    /**
     * 处理可读事件
     */
    void HandleRead() {
        loop_->AssertInLoopThread();

        int savedErrno = 0;
        ssize_t n = inputBuffer_.ReadFd(socket_->Fd(), &savedErrno);

        if (n > 0) {
            // 读到数据，调用消息回调
            if (messageCallback_) {
                messageCallback_(shared_from_this(), &inputBuffer_);
            }
        } else if (n == 0) {
            // 对端关闭连接
            HandleClose();
        } else {
            // 读取错误
            errno = savedErrno;
            ERR_LOG("TcpConnection::HandleRead error: %s", strerror(errno));
            HandleError();
        }
    }

    /**
     * 处理可写事件
     */
    void HandleWrite() {
        loop_->AssertInLoopThread();

        if (!channel_->IsWriting()) {
            INF_LOG("Connection is not writing, ignore HandleWrite");
            return;
        }

        int savedErrno = 0;
        ssize_t n = outputBuffer_.WriteFd(socket_->Fd(), &savedErrno);

        if (n > 0) {
            outputBuffer_.Retrieve(n);

            if (outputBuffer_.ReadableBytes() == 0) {
                // 数据发送完毕
                channel_->DisableWrite();

                if (writeCompleteCallback_) {
                    loop_->RunInLoop([conn = shared_from_this()]() {
                        conn->writeCompleteCallback_(conn);
                    });
                }

                // 如果正在关闭，发送完毕后关闭写端
                if (state_ == kDisconnecting) {
                    ShutdownInLoop();
                }
            }
        } else {
            ERR_LOG("TcpConnection::HandleWrite error");
        }
    }

    /**
     * 处理关闭事件
     */
    void HandleClose() {
        loop_->AssertInLoopThread();

        INF_LOG("TcpConnection::HandleClose: %s [fd=%d]",
                name_.c_str(), socket_->Fd());

        state_ = kDisconnected;
        channel_->DisableAll();

        // 保持连接存活，直到回调完成
        TcpConnectionPtr guardThis(shared_from_this());

        // 调用连接回调
        if (connectionCallback_) {
            connectionCallback_(guardThis);
        }

        // 调用关闭回调（由 TcpServer 移除连接）
        if (closeCallback_) {
            closeCallback_(guardThis);
        }
    }

    /**
     * 处理错误事件
     */
    void HandleError() {
        int err = socket_->GetSocketError();
        ERR_LOG("TcpConnection::HandleError: %s [fd=%d] SO_ERROR=%d %s",
                name_.c_str(), socket_->Fd(), err, strerror(err));
    }

    /**
     * 在 IO 线程发送数据
     */
    void SendInLoop(const void* data, size_t len) {
        loop_->AssertInLoopThread();

        if (state_ == kDisconnected) {
            INF_LOG("Connection disconnected, give up writing");
            return;
        }

        ssize_t nwrote = 0;
        size_t remaining = len;

        // 如果输出缓冲区为空且没有监听写事件，尝试直接写
        if (!channel_->IsWriting() && outputBuffer_.ReadableBytes() == 0) {
            nwrote = ::write(socket_->Fd(), data, len);

            if (nwrote >= 0) {
                remaining = len - nwrote;

                if (remaining == 0 && writeCompleteCallback_) {
                    loop_->RunInLoop([conn = shared_from_this()]() {
                        conn->writeCompleteCallback_(conn);
                    });
                }
            } else {
                nwrote = 0;
                if (errno != EWOULDBLOCK) {
                    ERR_LOG("TcpConnection::SendInLoop write error");
                }
            }
        }

        // 如果还有数据没写完，放到输出缓冲区
        if (remaining > 0) {
            outputBuffer_.Append(static_cast<const char*>(data) + nwrote, remaining);

            if (!channel_->IsWriting()) {
                channel_->EnableWrite();  // 监听可写事件
            }
        }
    }

    /**
     * 在 IO 线程关闭连接
     */
    void ShutdownInLoop() {
        loop_->AssertInLoopThread();

        // 只有在没有数据要发送时才关闭写端
        if (!channel_->IsWriting()) {
            socket_->ShutdownWrite();
        }
    }

private:
    EventLoop* loop_;                      // 所属的 EventLoop
    std::string name_;                     // 连接名称
    std::atomic<State> state_;             // 连接状态
    std::unique_ptr<Socket> socket_;       // Socket 对象
    std::unique_ptr<Channel> channel_;     // Channel 对象
    InetAddr localAddr_;                   // 本地地址
    InetAddr peerAddr_;                    // 对端地址

    Buffer inputBuffer_;                   // 输入缓冲区
    Buffer outputBuffer_;                  // 输出缓冲区

    // 回调函数
    ConnectionCallback connectionCallback_;
    MessageCallback messageCallback_;
    WriteCompleteCallback writeCompleteCallback_;
    CloseCallback closeCallback_;
};

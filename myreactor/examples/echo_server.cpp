#include "TcpServer.hpp"
#include "EventLoop.hpp"
#include "InetAddr.hpp"
#include "Log.hpp"
#include <signal.h>

/**
 * Echo Server - 回显服务器
 *
 * 功能：将客户端发送的数据原样返回
 *
 * 测试方法：
 * 1. 运行服务器: ./echo_server
 * 2. 使用 telnet 测试: telnet localhost 8080
 * 3. 或使用 nc 测试: nc localhost 8080
 */

class EchoServer {
public:
    EchoServer(EventLoop* loop, const InetAddr& listenAddr)
        : server_(loop, listenAddr, "EchoServer"),
          loop_(loop) {

        // 设置连接建立/断开回调
        server_.SetConnectionCallback([this](const TcpConnectionPtr& conn) {
            OnConnection(conn);
        });

        // 设置消息到达回调
        server_.SetMessageCallback([this](const TcpConnectionPtr& conn, Buffer* buf) {
            OnMessage(conn, buf);
        });

        // 设置写完成回调（可选）
        server_.SetWriteCompleteCallback([this](const TcpConnectionPtr& conn) {
            OnWriteComplete(conn);
        });
    }

    void Start() {
        server_.Start();
    }

private:
    /**
     * 连接建立/断开回调
     */
    void OnConnection(const TcpConnectionPtr& conn) {
        if (conn->IsConnected()) {
            INF_LOG("✅ 新连接: %s -> %s",
                    conn->GetPeerAddr().GetIPPort().c_str(),
                    conn->GetLocalAddr().GetIPPort().c_str());

            // 发送欢迎消息
            conn->Send("Welcome to Echo Server!\r\n");
            conn->Send("Type anything and press Enter. Type 'quit' to exit.\r\n\r\n");
        } else {
            INF_LOG("❌ 断开连接: %s",
                    conn->GetPeerAddr().GetIPPort().c_str());
        }
    }

    /**
     * 消息到达回调
     */
    void OnMessage(const TcpConnectionPtr& conn, Buffer* buf) {
        std::string msg = buf->ReadAllAsString();

        INF_LOG("📨 收到消息 [%s]: %zu bytes",
                conn->GetPeerAddr().GetIPPort().c_str(),
                msg.size());

        // 检查是否是退出命令
        if (msg == "quit\n" || msg == "quit\r\n") {
            conn->Send("Goodbye!\r\n");
            conn->Shutdown();
            return;
        }

        // Echo：原样返回
        conn->Send(msg);
    }

    /**
     * 写完成回调（可选）
     */
    void OnWriteComplete(const TcpConnectionPtr& conn) {
        DBG_LOG("✓ 数据发送完成: %s", conn->GetName().c_str());
    }

private:
    TcpServer server_;
    EventLoop* loop_;
};

// 全局 EventLoop 指针，用于信号处理
EventLoop* g_loop = nullptr;

// 信号处理函数：Ctrl+C 优雅退出
void SignalHandler(int sig) {
    (void)sig;
    INF_LOG("\n收到退出信号，正在关闭服务器...");
    if (g_loop) {
        g_loop->Quit();
    }
}

int main(int argc, char* argv[]) {
    // 设置日志级别
    SetLogLevel(INFO);

    // 设置信号处理
    signal(SIGINT, SignalHandler);   // Ctrl+C
    signal(SIGTERM, SignalHandler);  // kill
    signal(SIGPIPE, SIG_IGN);        // 忽略 SIGPIPE

    // 解析端口号
    uint16_t port = 8080;
    if (argc > 1) {
        port = static_cast<uint16_t>(atoi(argv[1]));
    }

    INF_LOG("╔════════════════════════════════════════╗");
    INF_LOG("║      Echo Server - MyReactor v1.0      ║");
    INF_LOG("╚════════════════════════════════════════╝\n");

    // 创建 EventLoop
    EventLoop loop;
    g_loop = &loop;

    // 创建服务器
    InetAddr listenAddr(port);
    EchoServer server(&loop, listenAddr);

    INF_LOG("🚀 服务器启动中...");
    INF_LOG("📡 监听地址: %s", listenAddr.GetIPPort().c_str());
    INF_LOG("💡 测试命令: telnet localhost %u", port);
    INF_LOG("💡 或者: nc localhost %u\n", port);

    // 启动服务器
    server.Start();

    INF_LOG("✅ 服务器运行中，按 Ctrl+C 停止\n");

    // 运行事件循环
    loop.Start();

    INF_LOG("服务器已停止");
    return 0;
}

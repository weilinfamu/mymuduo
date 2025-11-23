#include "Socket.hpp"
#include "InetAddr.hpp"
#include "Log.hpp"
#include <thread>
#include <chrono>

/**
 * 测试 Socket 和 InetAddr 类的基本功能：
 * 1. InetAddr 地址解析
 * 2. Socket 创建和选项设置
 * 3. Socket bind/listen/accept
 * 4. Socket connect
 */

void TestInetAddr() {
    INF_LOG("\n========== 测试 InetAddr ==========");

    // 测试 1：从 IP + Port 构造
    InetAddr addr1("127.0.0.1", 8080);
    INF_LOG("addr1: %s", addr1.GetIPPort().c_str());

    // 测试 2：从 Port 构造（默认 0.0.0.0）
    InetAddr addr2(9090);
    INF_LOG("addr2: %s", addr2.GetIPPort().c_str());

    // 测试 3：解析地址
    INF_LOG("addr1 IP: %s", addr1.GetIP().c_str());
    INF_LOG("addr1 Port: %u", addr1.GetPort());
}

void TestSocketBasic() {
    INF_LOG("\n========== 测试 Socket 基本功能 ==========");

    // 创建 socket
    Socket sock;
    INF_LOG("Socket fd: %d", sock.Fd());

    // 设置选项
    sock.SetReuseAddr(true);
    sock.SetReusePort(true);
    sock.SetTcpNoDelay(true);
    INF_LOG("Socket 选项设置完成");

    // 绑定地址
    InetAddr addr("0.0.0.0", 8888);
    if (sock.Bind(addr)) {
        INF_LOG("✓ 绑定成功: %s", addr.GetIPPort().c_str());
    }

    // 开始监听
    if (sock.Listen()) {
        INF_LOG("✓ 监听成功");
    }

    // 获取本地地址
    InetAddr localAddr = sock.GetLocalAddr();
    INF_LOG("本地地址: %s", localAddr.GetIPPort().c_str());
}

void ServerTask() {
    INF_LOG("\n========== 服务器线程启动 ==========");

    // 创建监听 socket
    Socket listenSock;
    listenSock.SetReuseAddr(true);
    listenSock.SetReusePort(true);

    InetAddr serverAddr("0.0.0.0", 7777);
    if (!listenSock.Bind(serverAddr)) {
        ERR_LOG("Server bind failed");
        return;
    }

    if (!listenSock.Listen()) {
        ERR_LOG("Server listen failed");
        return;
    }

    INF_LOG("✓ Server 监听中: %s", serverAddr.GetIPPort().c_str());

    // 等待客户端连接（最多等待 5 秒）
    fd_set readfds;
    FD_ZERO(&readfds);
    FD_SET(listenSock.Fd(), &readfds);

    struct timeval timeout;
    timeout.tv_sec = 5;
    timeout.tv_usec = 0;

    int ret = select(listenSock.Fd() + 1, &readfds, nullptr, nullptr, &timeout);
    if (ret > 0) {
        InetAddr clientAddr;
        int connfd = listenSock.Accept(&clientAddr);
        if (connfd >= 0) {
            INF_LOG("✓ 接受连接: %s", clientAddr.GetIPPort().c_str());

            // 创建已连接 socket
            Socket connSock(connfd);
            connSock.SetTcpNoDelay(true);

            INF_LOG("连接本地地址: %s", connSock.GetLocalAddr().GetIPPort().c_str());
            INF_LOG("连接对端地址: %s", connSock.GetPeerAddr().GetIPPort().c_str());
        }
    } else if (ret == 0) {
        INF_LOG("等待连接超时");
    }
}

void ClientTask() {
    INF_LOG("\n========== 客户端线程启动 ==========");

    // 等待服务器启动
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    // 连接服务器
    Socket sock;
    InetAddr serverAddr("127.0.0.1", 7777);

    INF_LOG("连接服务器: %s", serverAddr.GetIPPort().c_str());
    if (sock.Connect(serverAddr)) {
        // 非阻塞 connect，需要等待一下
        std::this_thread::sleep_for(std::chrono::milliseconds(100));

        int err = sock.GetSocketError();
        if (err == 0) {
            INF_LOG("✓ 连接成功");
            INF_LOG("本地地址: %s", sock.GetLocalAddr().GetIPPort().c_str());
            INF_LOG("对端地址: %s", sock.GetPeerAddr().GetIPPort().c_str());
        } else {
            ERR_LOG("连接失败: %s", strerror(err));
        }
    }
}

void TestClientServer() {
    INF_LOG("\n========== 测试客户端-服务器连接 ==========");

    // 启动服务器线程
    std::thread serverThread(ServerTask);

    // 启动客户端线程
    std::thread clientThread(ClientTask);

    serverThread.join();
    clientThread.join();

    INF_LOG("\n客户端-服务器测试完成");
}

int main() {
    SetLogLevel(INFO);

    // 测试 1：InetAddr
    TestInetAddr();

    // 测试 2：Socket 基本功能
    TestSocketBasic();

    // 测试 3：客户端-服务器连接
    TestClientServer();

    INF_LOG("\n========== 所有测试完成 ==========\n");
    return 0;
}

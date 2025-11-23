#include "Socket.hpp"
#include "InetAddr.hpp"
#include "Log.hpp"
#include <thread>
#include <chrono>
#include <cstring>
#include <unistd.h>

/**
 * Echo Client - 简单的测试客户端
 *
 * 功能：连接到 Echo Server 并发送测试数据
 */

void TestEchoServer(const char* serverIp, uint16_t serverPort) {
    INF_LOG("连接到服务器 %s:%u...", serverIp, serverPort);

    // 创建 socket
    Socket sock;
    InetAddr serverAddr(serverIp, serverPort);

    // 连接服务器
    if (!sock.Connect(serverAddr)) {
        ERR_LOG("连接失败");
        return;
    }

    // 等待连接建立（非阻塞 connect）
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    int err = sock.GetSocketError();
    if (err != 0) {
        ERR_LOG("连接错误: %s", strerror(err));
        return;
    }

    INF_LOG("✅ 连接成功!");

    // 读取欢迎消息
    char buf[1024];
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    ssize_t n = read(sock.Fd(), buf, sizeof(buf) - 1);
    if (n > 0) {
        buf[n] = '\0';
        INF_LOG("收到欢迎消息:\n%s", buf);
    }

    // 发送测试消息
    const char* messages[] = {
        "Hello, Echo Server!\n",
        "This is a test message.\n",
        "1234567890\n",
        "quit\n"
    };

    for (size_t i = 0; i < sizeof(messages) / sizeof(messages[0]); ++i) {
        const char* msg = messages[i];

        // 发送消息
        INF_LOG("发送: %s", msg);
        write(sock.Fd(), msg, strlen(msg));

        // 接收响应
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        n = read(sock.Fd(), buf, sizeof(buf) - 1);
        if (n > 0) {
            buf[n] = '\0';
            INF_LOG("收到: %s", buf);
        } else if (n == 0) {
            INF_LOG("服务器关闭连接");
            break;
        } else {
            ERR_LOG("读取错误");
            break;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }

    INF_LOG("测试完成");
}

int main(int argc, char* argv[]) {
    SetLogLevel(INFO);

    const char* serverIp = "127.0.0.1";
    uint16_t serverPort = 8080;

    if (argc > 1) {
        serverIp = argv[1];
    }
    if (argc > 2) {
        serverPort = static_cast<uint16_t>(atoi(argv[2]));
    }

    INF_LOG("═══════════════════════════════════");
    INF_LOG("    Echo Client - MyReactor v1.0   ");
    INF_LOG("═══════════════════════════════════\n");

    TestEchoServer(serverIp, serverPort);

    return 0;
}

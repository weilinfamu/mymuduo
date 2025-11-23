# MyReactor - 高性能 C++ 网络库

基于 **Reactor 模式**的 C++ 网络库，参考 Muduo 设计理念从零实现。

## ✨ 特性

- 🚀 **高性能**：基于 epoll 的事件驱动模型
- 🔄 **Reactor 模式**：清晰的事件分发机制
- 📦 **Header-Only**：核心代码全部使用头文件实现
- 🧵 **单线程模式**：One Loop Per Thread（可扩展多线程）
- 🛡️ **RAII**：智能指针管理资源，避免内存泄漏
- 📝 **易用**：简洁的 API 设计，类似 Muduo

## 📂 项目结构

```
myreactor/
├── include/              # 头文件目录
│   ├── Log.hpp          # ✅ 日志系统
│   ├── Channel.hpp      # ✅ 事件通道
│   ├── Poller.hpp       # ✅ epoll 封装
│   ├── EventLoop.hpp    # ✅ 事件循环
│   ├── InetAddr.hpp     # ✅ 网络地址
│   ├── Socket.hpp       # ✅ Socket 封装
│   ├── Buffer.hpp       # ✅ 应用层缓冲区
│   ├── Acceptor.hpp     # ✅ 连接接收器
│   ├── TcpConnection.hpp # ✅ TCP 连接管理
│   └── TcpServer.hpp    # ✅ TCP 服务器
├── examples/            # 示例程序
│   ├── echo_server.cpp  # Echo 服务器
│   ├── echo_client.cpp  # Echo 客户端
│   ├── test_log.cpp     # 日志测试
│   ├── test_eventloop.cpp # EventLoop 测试
│   ├── test_socket.cpp  # Socket 测试
│   └── test_buffer.cpp  # Buffer 测试
├── build/               # 编译输出目录
└── CMakeLists.txt       # CMake 配置文件
```

## 🛠️ 快速开始

### 编译

```bash
cd myreactor/build
cmake ..
make
```

### 运行 Echo 服务器

```bash
./echo_server          # 默认监听 8080 端口
./echo_server 9090     # 指定端口
```

### 测试

使用自带客户端测试：
```bash
./echo_client
```

或使用 telnet/nc 测试：
```bash
telnet localhost 8080
# 或
nc localhost 8080
```

## 📖 API 使用示例

### 简单的 Echo 服务器

```cpp
#include "TcpServer.hpp"
#include "EventLoop.hpp"

int main() {
    EventLoop loop;
    InetAddr listenAddr(8080);
    TcpServer server(&loop, listenAddr, "EchoServer");

    // 设置消息回调
    server.SetMessageCallback([](const TcpConnectionPtr& conn, Buffer* buf) {
        std::string msg = buf->ReadAllAsString();
        conn->Send(msg);  // Echo 回显
    });

    // 设置连接回调
    server.SetConnectionCallback([](const TcpConnectionPtr& conn) {
        if (conn->IsConnected()) {
            std::cout << "新连接: " << conn->GetPeerAddr().GetIPPort() << std::endl;
        }
    });

    server.Start();
    loop.Start();
    return 0;
}
```

## 🏗️ 核心组件

### 1. Log - 日志系统
- 支持多级别日志（DEBUG/INFO/ERROR）
- 彩色输出
- 文件名、行号、函数名定位

### 2. Channel - 事件通道
- 封装 fd 和事件回调
- 支持可读、可写、错误、关闭事件

### 3. Poller - epoll 封装
- 封装 epoll_create/epoll_ctl/epoll_wait
- 管理所有 Channel

### 4. EventLoop - 事件循环
- Reactor 核心
- 事件分发
- 跨线程任务队列
- eventfd 唤醒机制

### 5. Socket & InetAddr
- RAII 风格 Socket 封装
- 网络地址封装
- 非阻塞 IO

### 6. Buffer - 应用层缓冲区
- 自动扩容
- readIndex 和 writeIndex
- scatter-gather IO（readv）
- 前置空间（prepend）

### 7. Acceptor - 连接接收器
- 监听端口
- 接受新连接
- 回调通知

### 8. TcpConnection - 连接管理
- 管理单个 TCP 连接
- 输入/输出缓冲区
- 生命周期管理

### 9. TcpServer - TCP 服务器
- 组合 Acceptor 和 TcpConnection
- 连接管理
- 用户友好的 API

## 📊 设计原理

### Reactor 模式

```
┌──────────────────────────────────────┐
│           Application                │
│  (MessageCallback, ConnectionCallback)│
└─────────────────┬────────────────────┘
                  │
┌─────────────────▼────────────────────┐
│           TcpServer                  │
│  - Acceptor                          │
│  - TcpConnection 集合                │
└─────────────────┬────────────────────┘
                  │
┌─────────────────▼────────────────────┐
│           EventLoop                  │
│  - Poller (epoll)                    │
│  - Channel 集合                      │
│  - 任务队列                          │
└─────────────────┬────────────────────┘
                  │
        ┌─────────┴─────────┐
        │                   │
┌───────▼────────┐  ┌──────▼────────┐
│   Acceptor     │  │ TcpConnection │
│   Channel      │  │   Channel     │
└────────────────┘  └───────────────┘
```

### 事件循环流程

```
Start()
  ↓
┌─────────────────────┐
│  Poller::Poll()     │  ← 等待事件（epoll_wait）
└─────────┬───────────┘
          │
          ↓ 事件就绪
┌─────────────────────┐
│ Channel::HandleEvent│  ← 处理事件
└─────────┬───────────┘
          │
          ↓
┌─────────────────────┐
│  RunAllTasks()      │  ← 执行任务队列
└─────────┬───────────┘
          │
          ↓
     循环 ──┘
```

## 🔬 测试结果

所有核心组件测试通过：
- ✅ Log 日志系统
- ✅ EventLoop 事件循环
- ✅ Socket 网络操作
- ✅ Buffer 缓冲区
- ✅ Echo 服务器端到端测试

## 📚 学习资源

- [Muduo 网络库](https://github.com/chenshuo/muduo)
- [《Linux 多线程服务端编程》](https://book.douban.com/subject/20471211/)
- [Reactor 模式论文](https://www.dre.vanderbilt.edu/~schmidt/PDF/reactor-siemens.pdf)

## 🤝 贡献

欢迎提交 Issue 和 Pull Request！

## 📄 License

MIT License

## 🙏 致谢

本项目参考了 [Muduo](https://github.com/chenshuo/muduo) 的设计理念，感谢陈硕老师的精彩著作！

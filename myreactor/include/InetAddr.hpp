#pragma once

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <cstring>
#include <string>

/**
 * InetAddr - 网络地址封装类
 *
 * 设计要点：
 * 1. 封装 sockaddr_in，屏蔽底层细节
 * 2. 提供便捷的地址解析和格式化接口
 * 3. 支持 IPv4（暂不支持 IPv6）
 *
 * 使用场景：
 * - 服务器绑定地址：InetAddr("0.0.0.0", 8080)
 * - 客户端连接地址：InetAddr("127.0.0.1", 8080)
 * - 获取对端地址：getpeername() 返回的地址
 */
class InetAddr {
public:
    /**
     * 构造函数 1：从 IP 字符串 + 端口号构造
     * @param ip   IP地址字符串（如 "127.0.0.1" 或 "0.0.0.0"）
     * @param port 端口号（主机字节序）
     */
    InetAddr(const std::string& ip, uint16_t port) {
        std::memset(&addr_, 0, sizeof(addr_));
        addr_.sin_family = AF_INET;
        addr_.sin_port = htons(port);  // 转换为网络字节序

        // inet_pton: 将IP字符串转换为二进制格式
        if (inet_pton(AF_INET, ip.c_str(), &addr_.sin_addr) <= 0) {
            // 转换失败，使用 INADDR_ANY
            addr_.sin_addr.s_addr = INADDR_ANY;
        }
    }

    /**
     * 构造函数 2：从端口号构造（IP 默认为 INADDR_ANY）
     * 用于服务器监听所有网卡
     */
    explicit InetAddr(uint16_t port) {
        std::memset(&addr_, 0, sizeof(addr_));
        addr_.sin_family = AF_INET;
        addr_.sin_port = htons(port);
        addr_.sin_addr.s_addr = INADDR_ANY;  // 0.0.0.0
    }

    /**
     * 构造函数 3：从 sockaddr_in 构造
     * 用于 accept() 返回的客户端地址
     */
    explicit InetAddr(const struct sockaddr_in& addr) : addr_(addr) {}

    /**
     * 默认构造函数
     */
    InetAddr() {
        std::memset(&addr_, 0, sizeof(addr_));
    }

    // ==================== Getters ====================

    /**
     * 获取 IP 地址字符串（如 "127.0.0.1"）
     */
    std::string GetIP() const {
        char buf[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &addr_.sin_addr, buf, sizeof(buf));
        return std::string(buf);
    }

    /**
     * 获取端口号（主机字节序）
     */
    uint16_t GetPort() const {
        return ntohs(addr_.sin_port);
    }

    /**
     * 获取 IP:Port 格式的字符串（如 "127.0.0.1:8080"）
     */
    std::string GetIPPort() const {
        return GetIP() + ":" + std::to_string(GetPort());
    }

    /**
     * 获取底层 sockaddr_in 结构体（只读）
     */
    const struct sockaddr_in& GetSockAddr() const {
        return addr_;
    }

    /**
     * 获取底层 sockaddr_in 指针（可写）
     * 用于 accept() 等系统调用
     */
    struct sockaddr_in* GetSockAddrPtr() {
        return &addr_;
    }

    /**
     * 获取 sockaddr 指针（用于系统调用）
     */
    const struct sockaddr* GetSockAddrCast() const {
        return reinterpret_cast<const struct sockaddr*>(&addr_);
    }

    /**
     * 获取地址结构体大小
     */
    static socklen_t GetSockAddrLen() {
        return sizeof(struct sockaddr_in);
    }

private:
    struct sockaddr_in addr_;  // 底层地址结构
};

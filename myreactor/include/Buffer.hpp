#pragma once

#include "Log.hpp"
#include <vector>
#include <string>
#include <algorithm>
#include <cstring>
#include <sys/uio.h>   // readv
#include <unistd.h>    // read/write
#include <errno.h>

/**
 * Buffer - 应用层缓冲区
 *
 * 设计要点：
 * 1. 动态扩容：vector 自动管理内存
 * 2. 双索引：readerIndex 和 writerIndex
 * 3. 前置空间：允许在头部添加数据（如协议头）
 * 4. scatter-gather IO：readv 一次性读取多个缓冲区
 *
 * 内存布局：
 * +-------------------+------------------+------------------+
 * | prependable bytes |  readable bytes  |  writable bytes  |
 * |                   |     (CONTENT)    |                  |
 * +-------------------+------------------+------------------+
 * |                   |                  |                  |
 * 0      <=      readerIndex   <=   writerIndex    <=     size
 */
class Buffer {
public:
    static const size_t kCheapPrepend = 8;       // 预留的头部空间（用于添加协议头）
    static const size_t kInitialSize = 1024;     // 初始大小 1KB

    /**
     * 构造函数
     */
    explicit Buffer(size_t initialSize = kInitialSize)
        : buffer_(kCheapPrepend + initialSize),
          readerIndex_(kCheapPrepend),
          writerIndex_(kCheapPrepend) {
        // buffer_ 初始化为 kCheapPrepend + initialSize 大小
        // readerIndex_ 和 writerIndex_ 都从 kCheapPrepend 开始
    }

    // ==================== 大小查询 ====================

    /**
     * 可读字节数
     */
    size_t ReadableBytes() const {
        return writerIndex_ - readerIndex_;
    }

    /**
     * 可写字节数
     */
    size_t WritableBytes() const {
        return buffer_.size() - writerIndex_;
    }

    /**
     * 前置空间大小（已读数据占用的空间）
     */
    size_t PrependableBytes() const {
        return readerIndex_;
    }

    // ==================== 读操作 ====================

    /**
     * 返回可读数据的起始指针（只读）
     */
    const char* Peek() const {
        return Begin() + readerIndex_;
    }

    /**
     * 返回可读数据的起始指针（可写，慎用）
     */
    char* Peek() {
        return Begin() + readerIndex_;
    }

    /**
     * 查找 CRLF（\r\n）
     * HTTP 协议使用 CRLF 作为行分隔符
     */
    const char* FindCRLF() const {
        const char* crlf = std::search(Peek(), BeginWrite(), kCRLF, kCRLF + 2);
        return crlf == BeginWrite() ? nullptr : crlf;
    }

    /**
     * 查找 EOL（\n）
     */
    const char* FindEOL() const {
        const void* eol = memchr(Peek(), '\n', ReadableBytes());
        return static_cast<const char*>(eol);
    }

    /**
     * 读取指定长度的数据（不移动 readerIndex）
     */
    std::string PeekAsString(size_t len) const {
        size_t readable = std::min(len, ReadableBytes());
        return std::string(Peek(), readable);
    }

    /**
     * 读取所有可读数据（不移动 readerIndex）
     */
    std::string PeekAllAsString() const {
        return std::string(Peek(), ReadableBytes());
    }

    /**
     * 读取指定长度的数据并移除（移动 readerIndex）
     */
    std::string ReadAsString(size_t len) {
        size_t readable = std::min(len, ReadableBytes());
        std::string result(Peek(), readable);
        Retrieve(readable);
        return result;
    }

    /**
     * 读取所有数据并清空 buffer
     */
    std::string ReadAllAsString() {
        return ReadAsString(ReadableBytes());
    }

    /**
     * 移除前 len 个字节（移动 readerIndex）
     */
    void Retrieve(size_t len) {
        if (len < ReadableBytes()) {
            readerIndex_ += len;
        } else {
            RetrieveAll();
        }
    }

    /**
     * 移除到指定位置
     */
    void RetrieveUntil(const char* end) {
        Retrieve(end - Peek());
    }

    /**
     * 清空所有数据
     */
    void RetrieveAll() {
        readerIndex_ = kCheapPrepend;
        writerIndex_ = kCheapPrepend;
    }

    // ==================== 写操作 ====================

    /**
     * 确保有足够的可写空间
     * 如果空间不足，会自动扩容
     */
    void EnsureWritableBytes(size_t len) {
        if (WritableBytes() < len) {
            MakeSpace(len);
        }
    }

    /**
     * 返回可写区域的起始指针
     */
    char* BeginWrite() {
        return Begin() + writerIndex_;
    }

    const char* BeginWrite() const {
        return Begin() + writerIndex_;
    }

    /**
     * 标记已写入 len 个字节（移动 writerIndex）
     */
    void HasWritten(size_t len) {
        writerIndex_ += len;
    }

    /**
     * 写入数据
     */
    void Append(const char* data, size_t len) {
        EnsureWritableBytes(len);
        std::copy(data, data + len, BeginWrite());
        HasWritten(len);
    }

    void Append(const std::string& str) {
        Append(str.data(), str.size());
    }

    void Append(const void* data, size_t len) {
        Append(static_cast<const char*>(data), len);
    }

    /**
     * 在头部添加数据（利用 prependable 空间）
     */
    void Prepend(const void* data, size_t len) {
        readerIndex_ -= len;
        const char* d = static_cast<const char*>(data);
        std::copy(d, d + len, Begin() + readerIndex_);
    }

    // ==================== 网络 IO ====================

    /**
     * 从 fd 读取数据
     *
     * 使用 readv + 栈上临时缓冲区技巧：
     * 1. 如果数据量小，直接读到 buffer 内部空间
     * 2. 如果数据量大，溢出部分读到栈上的 extrabuf
     * 3. 然后把 extrabuf 的数据 append 到 buffer
     *
     * 优点：
     * - 避免频繁扩容
     * - 只需要一次系统调用（readv）
     *
     * @return 读取的字节数，0 表示对端关闭，-1 表示错误
     */
    ssize_t ReadFd(int fd, int* savedErrno) {
        // 栈上准备 64KB 的临时缓冲区
        char extrabuf[65536];

        // 使用 readv 一次性读取到两个缓冲区
        struct iovec vec[2];
        const size_t writable = WritableBytes();

        // 第一块：buffer 的可写空间
        vec[0].iov_base = BeginWrite();
        vec[0].iov_len = writable;

        // 第二块：栈上的临时缓冲区
        vec[1].iov_base = extrabuf;
        vec[1].iov_len = sizeof(extrabuf);

        // 如果可写空间很大（>=64KB），就不需要 extrabuf
        const int iovcnt = (writable < sizeof(extrabuf)) ? 2 : 1;

        // 一次性读取
        const ssize_t n = ::readv(fd, vec, iovcnt);

        if (n < 0) {
            *savedErrno = errno;
        } else if (static_cast<size_t>(n) <= writable) {
            // 数据全部读到 buffer 内部空间
            writerIndex_ += n;
        } else {
            // 数据溢出，部分读到了 extrabuf
            writerIndex_ = buffer_.size();
            Append(extrabuf, n - writable);
        }

        return n;
    }

    /**
     * 向 fd 写入数据
     * @return 写入的字节数，-1 表示错误
     */
    ssize_t WriteFd(int fd, int* savedErrno) {
        ssize_t n = ::write(fd, Peek(), ReadableBytes());
        if (n < 0) {
            *savedErrno = errno;
        }
        return n;
    }

    // ==================== 调试接口 ====================

    /**
     * 打印 buffer 状态（用于调试）
     */
    void DebugPrint() const {
        DBG_LOG("Buffer: size=%zu, readable=%zu, writable=%zu, prependable=%zu",
                buffer_.size(), ReadableBytes(), WritableBytes(), PrependableBytes());
    }

private:
    /**
     * 返回 buffer 的起始地址
     */
    char* Begin() {
        return &*buffer_.begin();
    }

    const char* Begin() const {
        return &*buffer_.begin();
    }

    /**
     * 扩容或整理空间
     *
     * 策略：
     * 1. 如果 prependable + writable 空间足够，就整理空间（把数据移到前面）
     * 2. 否则，扩容
     */
    void MakeSpace(size_t len) {
        if (WritableBytes() + PrependableBytes() < len + kCheapPrepend) {
            // 空间不够，需要扩容
            buffer_.resize(writerIndex_ + len);
        } else {
            // 空间够，但是分散了，整理空间
            size_t readable = ReadableBytes();
            std::copy(Begin() + readerIndex_,
                     Begin() + writerIndex_,
                     Begin() + kCheapPrepend);
            readerIndex_ = kCheapPrepend;
            writerIndex_ = readerIndex_ + readable;
        }
    }

private:
    std::vector<char> buffer_;     // 数据容器
    size_t readerIndex_;           // 读索引
    size_t writerIndex_;           // 写索引

    static const char kCRLF[];     // "\r\n"
};

// 静态成员定义
const char Buffer::kCRLF[] = "\r\n";

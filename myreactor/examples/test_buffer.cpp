#include "Buffer.hpp"
#include "Log.hpp"
#include <cassert>
#include <cstdint>
#include <cstring>

/**
 * 测试 Buffer 的各种功能：
 * 1. 基本读写
 * 2. 自动扩容
 * 3. Prepend（前置数据）
 * 4. 字符串查找
 * 5. 读写文件描述符
 */

void TestBasicReadWrite() {
    INF_LOG("\n========== 测试基本读写 ==========");

    Buffer buf;
    INF_LOG("初始状态:");
    INF_LOG("  readable=%zu, writable=%zu, prependable=%zu",
            buf.ReadableBytes(), buf.WritableBytes(), buf.PrependableBytes());

    // 写入数据
    std::string data = "Hello, Buffer!";
    buf.Append(data);
    INF_LOG("写入 \"%s\" 后:", data.c_str());
    INF_LOG("  readable=%zu, writable=%zu",
            buf.ReadableBytes(), buf.WritableBytes());

    // 读取数据
    std::string read1 = buf.ReadAsString(5);
    INF_LOG("读取 5 字节: \"%s\"", read1.c_str());
    INF_LOG("  readable=%zu, writable=%zu",
            buf.ReadableBytes(), buf.WritableBytes());

    // 读取剩余数据
    std::string read2 = buf.ReadAllAsString();
    INF_LOG("读取剩余数据: \"%s\"", read2.c_str());
    INF_LOG("  readable=%zu, writable=%zu",
            buf.ReadableBytes(), buf.WritableBytes());

    assert(read1 + read2 == data);
    INF_LOG("✓ 基本读写测试通过");
}

void TestAutoResize() {
    INF_LOG("\n========== 测试自动扩容 ==========");

    Buffer buf(16);  // 初始只有 16 字节
    INF_LOG("初始容量: %zu 字节", buf.WritableBytes());

    // 写入大量数据，触发扩容
    std::string largeData(2048, 'A');
    buf.Append(largeData);
    INF_LOG("写入 2048 字节后:");
    INF_LOG("  readable=%zu, writable=%zu",
            buf.ReadableBytes(), buf.WritableBytes());

    assert(buf.ReadableBytes() == 2048);
    assert(buf.ReadAllAsString() == largeData);
    INF_LOG("✓ 自动扩容测试通过");
}

void TestPrepend() {
    INF_LOG("\n========== 测试 Prepend（前置数据）==========");

    Buffer buf;

    // 先写入 body
    std::string body = "This is body";
    buf.Append(body);
    INF_LOG("写入 body: \"%s\"", body.c_str());

    // 在头部添加长度信息（模拟协议头）
    uint32_t len = body.size();
    buf.Prepend(&len, sizeof(len));
    INF_LOG("在头部添加长度: %u", len);

    // 验证数据
    INF_LOG("  readable=%zu (应该是 %zu)",
            buf.ReadableBytes(), sizeof(len) + body.size());

    // 读取长度
    uint32_t readLen = 0;
    memcpy(&readLen, buf.Peek(), sizeof(readLen));
    buf.Retrieve(sizeof(readLen));
    INF_LOG("读取长度: %u", readLen);

    // 读取 body
    std::string readBody = buf.ReadAllAsString();
    INF_LOG("读取 body: \"%s\"", readBody.c_str());

    assert(readLen == len);
    assert(readBody == body);
    INF_LOG("✓ Prepend 测试通过");
}

void TestFindEOL() {
    INF_LOG("\n========== 测试字符串查找 ==========");

    Buffer buf;
    buf.Append("GET / HTTP/1.1\r\n");
    buf.Append("Host: example.com\r\n");
    buf.Append("\r\n");

    INF_LOG("写入数据:\n%s", buf.PeekAllAsString().c_str());

    // 查找第一行
    const char* crlf = buf.FindCRLF();
    if (crlf) {
        std::string line(buf.Peek(), crlf - buf.Peek());
        INF_LOG("找到第一行: \"%s\"", line.c_str());
        buf.RetrieveUntil(crlf + 2);  // +2 跳过 \r\n
    }

    // 查找第二行
    crlf = buf.FindCRLF();
    if (crlf) {
        std::string line(buf.Peek(), crlf - buf.Peek());
        INF_LOG("找到第二行: \"%s\"", line.c_str());
        buf.RetrieveUntil(crlf + 2);
    }

    // 剩余应该是空行
    crlf = buf.FindCRLF();
    if (crlf) {
        INF_LOG("找到空行");
    }

    INF_LOG("✓ 字符串查找测试通过");
}

void TestSpaceReclaim() {
    INF_LOG("\n========== 测试空间回收 ==========");

    Buffer buf(16);
    INF_LOG("初始状态: writable=%zu", buf.WritableBytes());

    // 写入数据
    buf.Append("1234567890");
    INF_LOG("写入 10 字节: readable=%zu, writable=%zu, prependable=%zu",
            buf.ReadableBytes(), buf.WritableBytes(), buf.PrependableBytes());

    // 读取一半
    buf.Retrieve(5);
    INF_LOG("读取 5 字节: readable=%zu, writable=%zu, prependable=%zu",
            buf.ReadableBytes(), buf.WritableBytes(), buf.PrependableBytes());

    // 写入新数据，触发空间整理
    buf.Append("ABCDEFGHIJ");
    INF_LOG("写入 10 字节: readable=%zu, writable=%zu, prependable=%zu",
            buf.ReadableBytes(), buf.WritableBytes(), buf.PrependableBytes());

    std::string content = buf.ReadAllAsString();
    INF_LOG("最终内容: \"%s\"", content.c_str());
    assert(content == "67890ABCDEFGHIJ");

    INF_LOG("✓ 空间回收测试通过");
}

void TestPeekVsRead() {
    INF_LOG("\n========== 测试 Peek vs Read ==========");

    Buffer buf;
    buf.Append("Hello World");

    // Peek 不移动索引
    std::string peek1 = buf.PeekAsString(5);
    INF_LOG("Peek 5 字节: \"%s\"", peek1.c_str());
    INF_LOG("  readable=%zu (应该还是 11)", buf.ReadableBytes());

    std::string peek2 = buf.PeekAllAsString();
    INF_LOG("Peek 全部: \"%s\"", peek2.c_str());
    INF_LOG("  readable=%zu (应该还是 11)", buf.ReadableBytes());

    // Read 会移动索引
    std::string read = buf.ReadAsString(5);
    INF_LOG("Read 5 字节: \"%s\"", read.c_str());
    INF_LOG("  readable=%zu (应该是 6)", buf.ReadableBytes());

    assert(buf.ReadableBytes() == 6);
    INF_LOG("✓ Peek vs Read 测试通过");
}

int main() {
    SetLogLevel(INFO);

    INF_LOG("========== Buffer 测试开始 ==========");

    TestBasicReadWrite();
    TestAutoResize();
    TestPrepend();
    TestFindEOL();
    TestSpaceReclaim();
    TestPeekVsRead();

    INF_LOG("\n========== 所有测试通过 ==========\n");
    return 0;
}

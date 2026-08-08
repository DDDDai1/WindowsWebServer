# Windows 高性能 Web 服务器架构设计

> 目标平台：Windows 10/11 x64  
> 编译环境：Visual Studio 2022、MSVC v143、CMake 3.22+、C++17  
> 网络事件库：wepoll（LT 模式）

## 1. 架构分析

### 1.1 总体分层

项目采用“主 Reactor + 多个子 Reactor”的线程模型，并将网络、HTTP、定时器和日志拆分为独立模块。

```text
应用入口 main
  ├─ WinSockRuntime：WSAStartup / WSACleanup
  ├─ ServerConfig：端口、线程数、资源目录、超时时间
  ├─ AsyncLogger：异步日志服务
  └─ TcpServer
       ├─ Main EventLoop（主 Reactor）
       │    └─ Acceptor：监听、accept、分配连接
       │
       └─ ThreadPool（子 Reactor 线程池）
            ├─ Worker EventLoop 0
            ├─ Worker EventLoop 1
            └─ Worker EventLoop N
                  ├─ Channel：事件与回调绑定
                  ├─ TcpConnection：连接生命周期
                  │    ├─ InputBuffer
                  │    ├─ OutputBuffer
                  │    └─ HttpRequestParser
                  └─ TimerHeap：本线程连接超时管理

HttpRequestParser
  └─ HttpRequest
       └─ StaticFileService / POST Handler
            └─ HttpResponse
                 └─ TcpConnection::Send()
```

线程职责边界：

```text
Main EventLoop：只操作监听 socket
Worker EventLoop：只操作分配给自己的客户端 socket
Logger Thread：只负责批量写磁盘
```

客户端 socket 一旦分配给某个 Worker EventLoop，主线程和其他工作线程不得直接对其执行 `recv`、`send`、`epoll_ctl` 或 `closesocket`。

### 1.2 Windows 与 wepoll 约束

- wepoll 的 epoll 实例是 Windows `HANDLE`，必须通过 `epoll_close()` 释放。
- wepoll 只能监控 socket。
- 使用水平触发（LT）；wepoll 不支持 `EPOLLET`。
- 关闭 socket 前显式执行 `EPOLL_CTL_DEL`。
- `EPOLLERR`、`EPOLLHUP` 可能在未显式订阅时仍然返回。
- Windows socket 必须使用 `closesocket()`，不能使用标准库 `close()`。

对应资源分别封装为 `EpollHandle` 和 `SocketHandle`，禁止业务代码直接管理裸句柄。

参考资料：

- [wepoll 官方仓库](https://github.com/piscisaureus/wepoll)
- [Microsoft：Windows 上重命名的 Socket 函数](https://learn.microsoft.com/en-us/windows/win32/winsock/renamed-functions-2)

### 1.3 模块职责

| 模块 | 负责 | 不负责 |
|---|---|---|
| `WinSockRuntime` | 初始化和释放 Winsock | 管理具体连接 |
| `SocketHandle` | 独占一个 `SOCKET`，析构时关闭 | HTTP 解析、事件分发 |
| `Buffer` | 保存未解析输入和未发送输出 | 网络事件注册 |
| `Channel` | 保存关注事件和事件回调 | 拥有连接生命周期 |
| `EventLoop` | `epoll_wait`、事件派发、跨线程任务队列 | HTTP 业务逻辑 |
| `Acceptor` | 创建监听 socket、循环 accept | 读取客户端 HTTP 数据 |
| `TcpConnection` | 非阻塞收发、半关闭、连接状态 | 文件路径解析 |
| `TcpServer` | 组织 Acceptor、线程池和连接创建 | 解析 HTTP 字段 |
| `ThreadPool` | 创建子 Reactor 并分配连接 | 执行任意无归属任务 |
| `HttpRequestParser` | HTTP 状态机和报文边界判断 | socket 读写 |
| `HttpResponse` | 状态行、响应头、响应体序列化 | 管理连接超时 |
| `StaticFileService` | 安全路径解析、MIME、静态文件缓存 | 操作 epoll |
| `TimerHeap` | 管理本 EventLoop 的空闲连接超时 | 跨线程关闭连接 |
| `AsyncLogger` | 前台缓冲、后台批量写盘 | 参与连接状态决策 |

### 1.4 请求完整链路

```text
浏览器建立 TCP 连接
  └─ Main EventLoop 收到监听 socket 的 EPOLLIN
       └─ Acceptor::HandleRead()
            ├─ 循环 accept，直到 WSAEWOULDBLOCK
            ├─ 显式设置客户端 socket 为非阻塞
            └─ TcpServer 按 Round-Robin 选择 Worker EventLoop
                 └─ QueueInLoop(NewConnection)
                      └─ UDP loopback wakeup 唤醒 Worker
                           └─ Worker 创建 TcpConnection + Channel
                                └─ EPOLL_CTL_ADD，关注 EPOLLIN/RDHUP
                                     └─ 收到 EPOLLIN
                                          └─ recv → InputBuffer
                                               └─ HttpRequestParser 状态机
                                                    ├─ RequestLine
                                                    ├─ Headers
                                                    ├─ Body
                                                    └─ Complete
                                                         ├─ GET → StaticFileService
                                                         └─ POST /echo → POST Handler
                                                              └─ HttpResponse
                                                                   └─ send / OutputBuffer
                                                                        ├─ 发完：关闭 EPOLLOUT
                                                                        ├─ keep-alive：解析下一请求
                                                                        └─ close：DEL + closesocket
```

LT 模式下每次读写回调仍持续处理到 `WSAEWOULDBLOCK`，减少相同连接的重复事件派发。

### 1.5 主要风险

1. **跨线程 socket 操作**：可能造成并发读写、重复关闭和 use-after-free。通过 Owner EventLoop 约束消除。
2. **静态文件阻塞 Reactor**：热点资源使用内存缓存，避免每次请求同步打开磁盘文件。
3. **永久关注 EPOLLOUT**：可写 socket 会持续触发 LT 事件，造成 CPU 空转；仅在存在待发送数据时启用。
4. **HTTP 内存攻击**：请求行、Header、Body 和连接 Buffer 均设置配置化上限。
5. **路径穿越**：URL 解码和路径规范化后，必须验证目标仍位于资源根目录。
6. **QPS 指标受环境影响**：验收统一使用 Release、缓存预热、明确线程数和日志等级，并记录延迟与错误率。

## 2. 设计决策

### 2.1 所有权与生命周期

```text
main
  ├─ unique_ptr<WinSockRuntime>
  ├─ unique_ptr<AsyncLogger>
  └─ unique_ptr<TcpServer>
       ├─ unique_ptr<Acceptor>
       └─ unique_ptr<ThreadPool>

EventLoop
  ├─ EpollHandle
  ├─ WakeupSocket
  └─ Channel 注册表

TcpConnection
  ├─ SocketHandle
  ├─ unique_ptr<Channel>
  ├─ Buffer
  └─ HttpRequestParser
```

- 独占系统资源使用专用 RAII 类型或 `std::unique_ptr`。
- `TcpConnection` 在异步回调期间用 `std::shared_ptr` 保活。
- 回调反向引用连接使用 `std::weak_ptr`，避免循环引用。
- `Channel` 不拥有 `EventLoop`。
- 连接销毁延迟到当前事件批次派发结束，防止事件数组中的指针失效。

### 2.2 线程池语义

`ThreadPool` 是子 Reactor 池，不是通用业务任务池：

```text
一个 Worker Thread
  = 一个 EventLoop
  = 一个 wepoll HANDLE
  = 一组独占 TcpConnection
  = 一个局部 TimerHeap
```

主 Reactor 只执行 accept，并通过 Round-Robin 将新连接移交给子 Reactor。

### 2.3 跨线程唤醒

wepoll 只能监控 socket，因此每个子 EventLoop 使用 UDP loopback socket 作为唤醒通道：

```text
其他线程 QueueInLoop(task)
  ├─ 将任务压入受保护队列
  └─ 向 wakeup socket 发送一个字节
       └─ EventLoop 收到 EPOLLIN
            ├─ 排空唤醒数据
            └─ 执行待处理任务
```

### 2.4 非阻塞发送

```text
Send(response)
  ├─ socket 当前可写：尽量立即发送
  ├─ 全部发送：保持 EPOLLIN，禁用 EPOLLOUT
  └─ 尚有剩余：保存发送偏移，启用 EPOLLOUT
```

所有发送必须正确处理部分写入、`WSAEWOULDBLOCK`、对端关闭和 socket 错误。

### 2.5 HTTP 状态机

```text
RequestLine
  └─ Headers
       ├─ 无正文 → Complete
       └─ Content-Length > 0
            └─ Body
                 └─ Complete
```

解析结果使用明确枚举：`NeedMoreData`、`Complete`、`BadRequest`、`PayloadTooLarge`、`UnsupportedTransferEncoding`。

首版支持 HTTP/1.0、HTTP/1.1、GET、带 `Content-Length` 的 POST 和 keep-alive；暂不支持 HTTPS、HTTP/2、Chunked request body、Multipart 和 Range。

HTTP/1.1 默认保持连接，收到 `Connection: close` 时关闭；HTTP/1.0 默认关闭，仅在显式 `Connection: keep-alive` 时复用。

### 2.6 静态资源安全

```text
分离 query string
  → 百分号解码
  → 拒绝 NUL 和非法编码
  → filesystem 路径规范化
  → 验证目标位于 document root 内
  → 判断 MIME
  → 返回缓存内容或 404/403
```

`/` 映射为 `/index.html`。未知文件类型使用 `application/octet-stream`。

### 2.7 定时器

每个 Worker EventLoop 独占一个小根堆。连接有有效读写时增加 generation，并插入新的过期节点；旧节点在到达堆顶时通过 generation 不匹配被惰性删除。

```text
客户端发生有效读写
  └─ generation++
       └─ push(expireTime, weakConnection, generation)

处理堆顶
  ├─ generation 已过期 → 丢弃旧节点
  ├─ Connection 已销毁 → 丢弃
  └─ expireTime <= now → 在所属 EventLoop 关闭连接
```

`epoll_wait` 的 timeout 取下一定时器剩余时间与最大轮询间隔的较小值，不增加独立定时器线程。

### 2.8 异步日志

```text
Reactor Threads
  └─ 快速追加到 FrontBuffer
       └─ 达到阈值或刷新周期
            └─ 与 BackBuffer 交换
                 └─ Logger Thread 批量写 logs/server.log
```

日志包含时间、级别、线程 ID、连接 ID、客户端地址和关闭原因。压测时逐连接日志可降为 DEBUG，但启动、错误和超时日志必须保留。

### 2.9 不可破坏的架构约束

- 项目使用 C++17 和 MSVC v143。
- 仅使用 C++ 标准库、Windows API 和 wepoll。
- wepoll 固定使用 LT，不注册 `EPOLLET`。
- 每个客户端连接只有一个 Owner EventLoop。
- 跨线程操作必须进入 Owner EventLoop 的任务队列。
- `EPOLLOUT` 仅在存在待发送数据时开启。
- socket 使用 `closesocket()`；epoll HANDLE 使用 `epoll_close()`。
- HTTP 解析器不直接操作 socket。
- 静态文件服务不直接操作 Channel。
- 定时器只在连接所属 EventLoop 中关闭连接。
- 配置统一通过 `ServerConfig` 注入，禁止散落魔法数字。

## 3. 架构验收清单

```text
□ 主 Reactor、子 Reactor 和日志线程职责边界明确
□ 客户端 socket 只能由一个 EventLoop 操作
□ 系统资源均有明确 RAII 所有者
□ HTTP、静态资源、网络 I/O 相互解耦
□ 定时器关闭发生在连接所属 EventLoop
□ Windows socket 和 wepoll HANDLE 使用正确的释放 API
□ PIE/showdebug 不适用，以连接 ID、线程 ID、事件日志和压测数据验证
```

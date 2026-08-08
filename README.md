# Windows Web Server

基于 C++17、Winsock 和 wepoll 的 Windows Web 服务器学习项目。

当前进度：**阶段 1——工程骨架、资源 RAII、Buffer 与基础 HTTP 通信**。

项目内嵌的 wepoll 固定为官方 `dist` 分支提交
`0598a791bf9cbbf480793d778930fc635b044980`，便于复现构建。

## 环境要求

- Windows 10/11 x64
- Visual Studio 2022，安装“使用 C++ 的桌面开发”工作负载
- MSVC v143
- CMake 3.22+

## 配置和编译

在项目根目录执行：

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Debug
```

Release 构建：

```powershell
cmake --build build --config Release
```

生成的程序位于：

```text
bin/Debug/webserver.exe
bin/Release/webserver.exe
```

## 运行

```powershell
.\bin\Debug\webserver.exe
```

浏览器打开：

```text
http://127.0.0.1:8080/
```

也可以使用：

```powershell
curl.exe -i http://127.0.0.1:8080/
```

阶段 1 使用单线程阻塞式连接处理，只用于验证构建系统、Winsock 环境和 RAII 封装。wepoll 已完成编译接入，Reactor 从阶段 2 开始实现。

## 当前目录

```text
webserver/
├─ ARCHITECTURE.md
├─ CMakeLists.txt
├─ README.md
├─ include/
│  ├─ platform/
│  └─ server/
├─ src/
│  ├─ platform/
│  └─ server/
├─ third_party/wepoll/
├─ resources/
├─ logs/
├─ build/
└─ bin/
```

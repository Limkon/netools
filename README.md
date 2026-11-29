# NetToolPro

轻量级 Windows 原生网络工具，使用 C11、Win32、Winsock、ICMP 和 WinINet API。

## 功能

- IPv4 / IPv6 / 域名批量 Ping：实际收发统计、平均成功响应延迟和丢包率；IPv6 不提供回复 TTL，显示 `N/A`。
- TCP 端口扫描：批量目标或单目标，1–32 个并发工作线程（默认 8），使用界面超时设置，并检查 `SO_ERROR` 避免误报。
- 目标输入：空白、逗号、分号分隔；支持 IPv4 CIDR 和完整 IPv4 起止范围，自动排序去重。
- DNS：通过系统解析器列出 IPv4 / IPv6 地址（A / AAAA）；结果可能来自本地缓存或 hosts 文件。
- IPv4 路由追踪：最多 30 跳，每跳一个 ICMP 请求，显示路由地址、延迟和状态。
- HTTP / HTTPS：单个 URL 的响应状态码和响应头耗时；不跟随重定向、不下载响应正文。省略协议时使用 HTTPS，保留 URL 路径大小写。
- 保留文本 IP / 域名提取、可选 QQWry 归属地、系统代理切换、列表排序/复制和 UTF-8 CSV 导出。CSV 字段转义逗号、引号和换行，并防止常见电子表格公式注入。

## 使用示例

批量任务的文本框中输入（并选择“粘贴文本”）：

```text
192.168.1.0/24
192.168.2.10-192.168.2.20
example.com, ::1
```

- CIDR 按 IPv4 子网展开：`/0`–`/30` 不包含网络和广播地址，`/31`、`/32` 保留全部地址。
- 每次最多 **4096 个展开项（去重前）**，端口在 **1–65535** 之间；重复端口仅检测一次。
- 端口示例：`80,443,8000-8010`。单次主机×端口最多 100 万项；较大任务会要求确认。
- 超时范围 **100–30000ms**，Ping 次数 **1–100**，并发数 **1–32**。并发是同时检测数上限，不是每秒请求速率限制。
- 文件输入最大 4MB，优先读取 UTF-8，失败时使用系统代码页。
- 窗口下方“域名/URL”输入框用于诊断：DNS/路由追踪接受域名、IP 或批量目标；HTTP 接受一个 URL，例如 `https://example.com/Health?Check=A`。
- 只检测自己拥有或获授权的网络。端口扫描仅列出开放端口；不表示服务一定健康，也不执行服务识别或漏洞检测。

## 任务与限制

- 每次运行一个顶层任务，避免共享结果列表和归属地数据库发生冲突；批量任务内部并发执行。
- “中止任务”停止领取新检测项。进行中的同步 ICMP、TCP、HTTP 或系统域名解析调用需返回后才结束；**不是强制立即取消**。系统解析耗时不受检测超时控制，HTTP 各阶段超时也不等于整个请求的总时限。
- 运行中关闭窗口会请求中止，并在任务退出后释放窗口和 Winsock，防止后台线程访问已销毁资源。
- 路由追踪当前仅支持 IPv4；中间节点可能屏蔽 ICMP，因此 `*` 不代表网络一定中断。
- DNS 当前不支持 MX/TXT 等记录或指定 DNS 服务器。
- HTTPS 使用系统默认的证书校验，不忽略证书错误；当前不显示证书到期日期或 TLS 版本。系统代理、网络过滤和 TLS 策略可能影响结果。
- 可选的 `qqwry.dat` 放在程序工作目录中，数据库不随仓库分发。

## Windows 构建与测试

需要 Visual Studio 2022 的 C++ 桌面开发工具（含 C 编译器和 Windows SDK），以及 CMake 3.16+：

```powershell
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
.\build\Release\NetToolPro.exe
```

GitHub Actions 在 PR、master 推送及手动触发时构建 Windows 程序并运行解析器测试。

解析器不依赖 Windows，可在 Linux 上单独测试：

```sh
gcc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -g \
  -Isrc tests/target_parser_tests.c src/target_parser.c -o /tmp/netools-parser-tests
/tmp/netools-parser-tests
```

### Windows 手动验收清单

1. Ping `127.0.0.1` 和 `::1`，确认成功状态、平均延迟和 IPv6 TTL 的 `N/A`；在可控丢包环境验证部分丢包率。
2. 在本机开启已知 TCP 监听端口，扫描该端口和一个未监听端口，确保只报告真实开放端口；比较并发 1 和 8 的结果集合。
3. 输入重叠 CIDR/范围与重复域名，确认去重；输入非法端口、超大网段，确认被拒绝且不清空已有结果。
4. DNS 查询 `localhost`、有效及无效域名；IPv4 路由追踪确认跳数、超时和到达状态，IPv6 显示不支持提示。
5. HTTP 检查 200/404/302 服务；302 不应自动跳转。HTTPS 检查有效及无效证书，确认后者报错。测试包含大写路径和逗号的 URL。
6. 扫描中尝试启动其他任务、中止、关闭窗口，确认不混入其他任务结果、不崩溃；长时间系统解析可能延迟退出。
7. 检查空单元格不导致列错位，复制和 CSV 导出包含逗号/引号的结果仍可正常读取；验证代理只能从端口扫描结果设置，取消后恢复原配置。

本轮在 Linux 上通过了解析器测试及 AddressSanitizer/UndefinedBehaviorSanitizer 检查；尚未在 Windows 上验证完整构建与网络/UI 行为。

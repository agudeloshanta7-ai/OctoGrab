# WebView2 网页宿主与媒体发现

ready-for-agent · 无阻塞。按 plan.md 和 ADR-0016 实现独立 QQuickItem、SDK 供给、运行时检测、会话隔离、代理、清单分析与候选发现。参考阶段 A/B，禁止依赖 Python。负责 src/app/CMakeLists.txt 及新增 WebVideoView 文件。

## Comments

- 2026-12-16：新增按需创建的 WebVideoView，使用 WebView2 1.0.3537.50 的静态加载器、独立临时目录与 InPrivate。CMake 默认校验并缓存 NuGet 包，离线配置可加 `-DOCTOGRAB_WEBVIEW2_PACKAGE=<本地 nupkg 或 zip>`。以离线包构建 octograb 通过，独立工作树暂用空 WebVideoWindow 校验链接，正式 QML 联调由集成票覆盖。
- 真实窗口验证：用 QTcpServer 在 127.0.0.1 随机端口返回标题 Episode 8 的 HTML，响应设测试用 HttpOnly Cookie。脚本先 fetch /v.m3u8，读完再 fetch /v1.m3u8。主清单含 LANGUAGE="en" 的 AUDIO 项及 RESOLUTION=1280x720 指向 v1.m3u8。子清单一片 EXTINF:50 和 ENDLIST。QQuickWindow 中挂 WebVideoView 并 navigate 首页，监听 discovered 后继续观察 1 秒。实收一条主清单，域名 127.0.0.1，标题 Episode 8，音轨 en，高度 720，测试 Cookie 与请求一致。时长首测为 0，修正子清单回填后为 50，退出码 0。可在正式嗅探窗口用同样本地页复查列表及详情，Cookie 仅在组件测试中断言，不进入界面。
- 网页使用设置的代理端点，HTTP(S) 认证由浏览器提示，带认证的 SOCKS5 明示不支持。未覆盖代理认证、无运行时机器、外站登录与播放全屏。关窗后异步释放临时目录，进程提前退出或文件锁延迟时可能留缓存目录。只从媒体请求本身取 Cookie，下载侧须限制同源。

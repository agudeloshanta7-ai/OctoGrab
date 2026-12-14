# dtk 作为抖音的可选后端：真解析 + 服务端下载 + 文件取回，路由表可选

抖音的路由默认表多出一个候选 **dtk**（用户自托管的数据服务，HTTP API，默认
`http://127.0.0.1:8000`），默认仍是 douyin-downloader。选中 dtk 时抖音**翻回真解析**：
单条链接出带标题/封面/作者的条目，作者主页链接 cursor 翻完全部页出整批（图文/直播过滤），
开解析窗、反选、自动下载开关照常规平台运转。下载走 dtk **服务端下载** + **文件取回**：
`POST /downloads`（`skip_existing: true`）→ 轮询进度 → `GET /downloads/{id}/files/{name}`
取回视频进临时区，入库接缝（封面转正、首帧、格式转换）一字不动。设置页新增 dtk 卡
（地址 + API key + 测试连接），不托管供给。档位如实全灰。不自动回退、本票不建取消、只接抖音。

理由是三条事实账（2026-11-17 grilling 十一问定案 + 用户实例 v5.1.11 实测，明细见票 23）：

1. **dtk 有 douyin-downloader 没有的「只取元数据」能力**。它的数据端点（`/douyin/video`、
   `/douyin/user/posts`）真返回归一化的标题/作者/封面/时长，主页能 cursor 翻页——正是 ADR-0010
   里「两步的第一步没有任何后端能承担」那个缺口的补法。于是直投不再是抖音的唯一形状：
   它只在路由到 douyin-downloader 时成立（ADR-0010 随修订）。
2. **下载必须走 dtk 服务端，不能只取直链自己下**。dtk 有 `/tools/sign` 端点就是签名存在的证据；
   绕开它的身份池赌 CDN 直链可下，正是票 17 里 yt-dlp 恒 403 的同款赌局。服务端下载 + 取回
   把签名/身份/代理轮换留在 dtk 内解决。代价是文件双份落盘（dtk 媒体卷 + OctoGrab 库），
   下完即取回不受 dtk 媒体淘汰影响。
3. **取回端点真能用**。`POST /downloads` 的文档那句「files never served back through this API」
   与事实不符：实测 `GET /downloads/{id}/files/video.mp4` 返回 200、字节与下载行自报的 sha256
   逐字一致。路线前提成立。

形状与契约钉死几句：

1. **路由复用现成机制**。`BackendId` 加 `Dtk`（名字 `"dtk"`，sidecar 出处与徽章用），
   `Router::setDefaultBackend` 现成，抖音行候选自动多出 dtk（适配器 `accepts` 抖音 URL）。
   默认不变；手动覆盖逃生门自动获得 dtk 选项。未配置地址时选 dtk 合法、动作时可读失败
   （照 douyin-downloader「目录为空是合法状态」先例）。
2. **解析先认链接形状**。`GET /tools/parse-url` 本地认 id（不花上游身份）：单条 →
   `GET /douyin/video`，主页 → `GET /douyin/user/posts` cursor 翻完全部页；短链
   （`v.douyin.com`）报 `needs_expansion`，交 `POST /parse` 展开。数据端点 `?wait=30`
   减少轮询（上限 30，实测 50 → 400），202 回落 `GET /tasks/{id}` 任务轮询。
   `image_album`/`live` 过滤出批次；单条解析出图文帖 → 可读失败；中途某页失败 → 整次解析失败
   （不交付部分批次，契约无部分结果形状）。
3. **下载逐条各报各进度**。dtk 无批量下载端点，主页批次每条一个任务、各报各的进度、
   一条败不连坐其他条（比整 run 更细，白送的改善）。进度数值照报不补间
   （`progress.bytes/bytes_expected/bytes_per_second`）。取回只取视频文件
   （`kind=="video"` 且 `state=="done"`），核对记录自报的 sha256；cover.jpeg 不取
   （封面走票 21 CoverFetcher 既有路，少一次请求）。单条下载超时照项目先例给足（默认 30 分钟）。
4. **档位如实全灰**。dtk 下载端点无质量参数（openapi 核实 `DownloadRequest` 无质量键），
   解析返回的 streams 有 13 档但选不了——质量阶梯与音频全灰 + 原因短语，照票 06 逐项
   `disabledItems` + `detailTexts` 机制（原因随项显示在下拉里）。「选了但没兑现」是撒谎形状。
5. **不自动回退**。yt-dlp 对抖音必败账没变；跨语义回退 douyin-downloader 会把元数据行突然变
   载体行形状。手动覆盖与路由表仍是逃生门。dtk 的韧性靠它自己的身份池/代理轮换在服务内解决。
6. **配置面轻**。设置页 dtk 卡：地址预填 `127.0.0.1:8000` + API key + 测试连接
   （拿 key 打 `GET /system/status`，如实报连通/鉴权/版本）。不安装不启动不供给，服务不在跑
   如实报连不上。地址存普通设置，key 的存储方式见下方修订。
7. **去重键不变**。dtk 的 `content_id` 就是 `aweme_id`（19 位字符串），与 douyin-downloader
   同键，跨后端同键吸收成立（实测）。封面/首帧/格式转换的入库接缝一字不动。

代价账：① 文件双份落盘（dtk 媒体卷一份、OctoGrab 库一份）——下完即取回，dtk 那份淘汰不影响库。
② 界面行为随路由分岔（dtk 真解析开窗、douyin-downloader 直投不开窗）——如实反映两个后端能力差，
不是 bug。③ 大作者主页解析可能几分钟（cursor 翻完全部页，不加深度旋钮）；dtk 列表缓存 5 分钟 TTL
让重解析便宜。④ 依赖用户自己跑 dtk 服务——服务不在跑/key 失效都是可读失败，不托管不供给。

被否决的替代方案：独立开关切换 dtk（第二套路由事实来源会与路由表打架）；dtk 只解析直链、
OctoGrab 自己下（绕开身份池赌 CDN 直链，票 17 同款赌局）；保持直投形状（白扔 dtk 元数据能力）；
沿用 douyin-downloader 阶梯（每档都是谎）；自动回退（必败 + 跨语义形状突变）；交付部分批次
（部分冒充全部更危险）；图文帖下载（媒体库形状大改）；本票建取消（机制级新面应独立成票，
dtk 取消端点现成，记落地记留给将来）；key 加密存储（初版未做，见下方修订）。

这是一条路由契约的延伸：抖音从「直投唯一」变成「按路由分岔」。上游能力账（dtk v5.1.11 的
端点形状、wait 上限、取回端点、content_id=aweme_id）记在本条与票 23 的 grilling/实测记里；
dtk 版本变更时先重核端点形状再动代码。tiktok/bilibili 接入另开票（dtk 也支持，但本票只接抖音）。
## 2026-12-14 修订 · Windows 凭据存储

沿用原 QSettings 键，首次读到旧字符串时用当前 Windows 用户的 DPAPI 加密并原位替换。
这样无需另存主密钥。API key 和下载代理密码均以字节数组保存，清空时删除。换用户或密文损坏时
提示重新填写，不将密文当成明文重试。服务地址仍按普通字符串存储。见 .scratch/windows-secrets/issues/01-windows-secrets.md。

# 搜狗实时云候选

2026-12-24 已验证从 Fcitx 输入全拼、通过 HTTPS 向搜狗查询、合并候选、按数字键上屏的全过程。服务地址是 `https://shouji.sogou.com/web_ime/mobile.php`。这是搜狗移动端的拼音接口，协议资料来自开源实现。未取得搜狗对外承诺的接口规范或稳定性保证。Windows 客户端有不同的返回结果，不能假设两端共用模型、词表、排序或触发条件。

## 先试再决定是否开启

安装包后以普通用户运行 `souxin-cloud check`。这个命令向搜狗发送一次固定全拼 `guochansuanli`，不读取编辑框或输入法配置。实际返回可能变化。它直接检查 HTTPS 和解码，与插件开关无关。

默认关闭云查询。若希望使用，先启动当前用户的按需监听，再在 Fcitx 配置工具的「搜新拼音」中打开「向搜狗发送当前拼音获取云候选」。没有 systemd 用户会话时可在终端运行 `souxin-cloud serve` 代替下面的两条命令，关闭服务时按 Ctrl+C。一次只用一种启动方式。

```sh
systemctl --user daemon-reload
systemctl --user enable --now souxin-cloud.socket
```

也可编辑 `~/.config/fcitx5/conf/souxin.conf` 顶层的 `EnableCloud=True`、`CloudCount=3`，保留其他设置。文件改动后执行 `souxin-dict reload`。候选上限可选 1 至 3。默认 3，云候选与本地词重复时不会多显示一条。想停用先关闭 Fcitx 里的云选项，再运行 `systemctl --user disable --now souxin-cloud.socket`。服务依赖这个套接字，套接字停止后服务也会退出。

用 `systemctl --user status souxin-cloud.socket` 检查监听状态。首次输入前服务进程尚未启动属于正常情况。如果 `check` 成功却没有云标，试在普通编辑器里输入 `nihaolihuanying`，停一秒，不要翻页。如果仍无结果，查看 `systemctl --user status souxin-cloud.service`。本地已有同词、返回为空、连接超时或服务内容变化都可能使候选栏没有新词。

## 实际发送的内容

- 开启后，当输入框有焦点且停键约 120 毫秒，会把当前连续的 6 至 64 个小写英文字母发给搜狗。停顿时可能发出尚未打完的拼音或英文。请求包含协议头、拼音、长度和校验字节，并使用固定的程序标识。没有附加已上屏的文字、剪贴板、应用名、账号、设备号或 Cookie。搜狗服务器可以看到请求和连接来源。仅更新词库无需开云。
- 输入框声明为密码、敏感、禁用输入法、终端、邮箱或网址时不查询。输入法依赖应用正确声明这些状态。光标不在末尾、存在已选片段、输入含分音符号、已翻页或移动候选、命中自定义短语或其缩写前缀时也不查。可疑或需要保密的环境建议关闭云选项。
- Fcitx 进程只连接 `$XDG_RUNTIME_DIR/souxin-sogou.sock`。要求目录归当前用户且其他用户无权访问，双方验证对端 UID。同 UID 的其他程序仍在信任范围内。每个连接一行拼音。回应为空行，或最多三个以 Tab 分隔的 UTF-8 汉字候选加换行，每词最多 192 字节。
- `souxin-cloud` 使用系统信任的证书并验证域名，固定 HTTPS 站点和路径，拒绝重定向和非二进制响应。服务不写查询日志或词语缓存。网络或报文错误后暂停查询 2 秒。插件等待约 800 毫秒，超时继续使用本地列表。取消输入、改字、切换焦点、切换敏感字段、操作候选都会使旧回复失效。已经发送的请求无法撤回。
- 第一个新云词通常插在第二位。若本地第二位为排序器特意保留的完整导入词，第一条云词放到第三位。其余两条依次尝试第四和第五位。若已存在相同本地项，保留靠前的位置或上移该项，继续使用本地选择和学习逻辑。只有新加的词带 ☁。打开学习时，数字或鼠标明确选中的短云词可和本地词一样记为纠正，之后在相同前文下离线优先，并随时间衰减。前文只在本地参与排序，云请求仍只有当前拼音。服务无权替换本地首选。

## 可复核的联网结果

在本机临时解包 0.1.0 的 DEB，逐例新建隔离配置和服务进程，加载[本次新词库](dictionaries.md)。测试只透传预定样例的请求，从本次实际回复中取期望值，再检查带云标的候选和上屏结果。往返时间从转交本地服务开始计算，包含本地通信、建立 HTTPS 连接和服务响应，不含按键、防抖、界面重绘或人工选择。

| 全拼 | 本地首选 | 搜狗实际返回，依次排列 | 实测选词 | 往返 |
| --- | --- | --- | --- | ---: |
| `nihaolihuanying` | 你好礼欢迎 | 你好李焕英 | 2 → 你好李焕英 | 72 ms |
| `liangwenfeng` | 两文风 | 梁文峰、梁文锋 | 4 → 梁文锋 | 69 ms |
| `yanglikun` | 阳历困 | 杨丽坤、杨立坤、杨立昆 | 5 → 杨立昆 | 90 ms |
| `jushenzhineng` | 具身智能 | 剧甚至能 | 2 → 剧甚至能 | 112 ms |

前三例特意选自本地前五没有目标词的样例。第四例检查本地首选能否抵御低质量的网络结果。测试中主动选择了错误的同音候选，学习已关闭。另一次独立的 GTK 3 输入框测试经 `systemd-socket-activate` 唤起服务，按 2 确认「你好李焕英」进入应用。以上是功能实测，样本不足以统计日常命中率和延迟分布。

从项目根目录执行以下命令。CTest 全程离线。第二条命令会联网下载一份新词库到构建目录，不会覆盖个人词库。最后两条命令会联网，分别使用指定样例和模拟键入的 `nihaolihuanying`。词库和接口返回会变化，复测时先确认离线首选和返回词是否仍符合样例。

```sh
ctest --test-dir build -R 'cloud' --output-on-failure
tools/souxin-dict --directory build/bench/dicts update --boost 1
python3 -B tests/live_cloud.py --dict build/bench/dicts/sogou-weekly.dict \
    --sample liangwenfeng --deb build/deb/fcitx5-souxin_0.2.0_amd64.deb
python3 -B tests/gtk_smoke.py build --cloud
```

## 来源和交叉核对

- 参考 [rime-wenyun 的接口说明](https://github.com/xing133/rime-wenyun)和 [Lua 实现](https://github.com/xing133/rime-wenyun/blob/HEAD/lua/wenyun.lua)中记录的报文结构，独立实现 Python 客户端。参考文件 Git blob 为 `64d036347ab3f7c2668036366cd43019530139f1`。实际验证了 HTTPS 路径不附加查询参数即可返回。没有配置其他厂商回退。只保留通过长度、UTF-16LE、汉字、音节数量和递增边界检查，且覆盖完整输入的第 1、2 类记录。对这些字段的理解来自实测，未知记录会被跳过，结构损坏时丢弃整包。
- [搜狗官方云输入说明](https://pinyin.sogou.com/features/cloud/)描述了按条件请求服务和候选位置。[企业定制平台](https://pinyin.sogou.com/openplatform/)列出 SDK。当前项目未使用企业 SDK。旧版网页入口 `web.pinyin.sogou.com` 在本次连接中没有正常响应。

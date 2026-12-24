# 搜新拼音 · Souxin

**搜新拼音是一个原生 Fcitx 5 中文输入法。** 用 [libime](https://github.com/fcitx/libime) 在本机切分拼音、组词和排序，支持导入搜狗细胞词库、更新网络流行新词，也可以让搜狗云补充候选。可与系统拼音并存，输入法 ID 为 `souxin`。

这是独立社区项目。运行时无需安装搜狗客户端、Wine 或虚拟机。仓库不包含第三方安装器、专有模型、现成词库或个人输入记录。**默认离线**，更新词库和开启云候选是两项独立选择。

## 选词体验

在 Fcitx 5 中打开「搜新拼音」的配置页，可以直接进入词库和标点管理器。

[![搜新拼音词库管理，含四条示例词](docs/images/dictionary.png)](docs/dictionaries.md)

| 想解决的问题 | 可以怎么做 |
| --- | --- |
| 最近的新词总要拆开打 | 导入流行新词或专业 SCEL 词库。实测 `jushenzhineng` 的首选从“句甚至能”变成“具身智能” |
| 常用同音词总要翻页 | 用数字键或鼠标选一次完整短词。再次输入同一串拼音时优先给出个人选择 |
| 本地没有想要的名字 | 按需启用搜狗云候选。新词带 ☁ 标记，最多三条。云响应不会替换本地首选 |
| 分几次才选出想要的词 | 在同一串拼音里分段选词。下次可用简拼，选错后用 Ctrl + 候选数字撤销学习 |
| 经常输入固定短语或特殊标点 | 例如给 `dz` 指定两个不同位置的短语，把方括号映射到「」 |

以上是特定版本和词库下的观察。详见[本地候选对照](docs/evaluation.md)和[联网实测](docs/cloud.md)。

## 编译和安装

需要支持 C++20 的编译器、CMake 3.22+、Fcitx 5.1.13+、libime 1.1.13+ 及对应的简体中文语言模型。已在 Fcitx 5.1.25 和 libime 1.1.18 上验证。以下命令适用于软件源中提供这些版本的 Debian / Ubuntu 系发行版。

```sh
sudo apt install git build-essential cmake ninja-build libboost-dev libfcitx5core-dev \
    libimecore-dev libimepinyin-dev libime-data libime-data-language-model \
    libime-bin python3 python3-gi gir1.2-gtk-3.0 curl ca-certificates libglib2.0-bin dpkg-dev
git clone https://github.com/turtleizzy/fcitx5-souxin.git
cd fcitx5-souxin
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build -j4
ctest --test-dir build --output-on-failure
cpack --config build/CPackConfig.cmake -B build/deb
sudo apt install "./build/deb/fcitx5-souxin_0.2.0_$(dpkg --print-architecture).deb"
```

安装后，完成当前输入，从托盘重启 Fcitx 5。打开配置工具，搜索「搜新拼音」或「Souxin Pinyin」，添加到当前输入法组。如果列表中找不到，检查是否启用了「只显示当前语言」，以及插件和系统 Fcitx 的版本是否匹配。

首次试用建议保留原输入法，在普通文本框中输入 `nihao`，按空格选中“你好”，再按逗号。如果还没添加词库，冷启动时的首选可能与内置拼音很接近。

从 0.1.0 升级时，安装新版包后同样需要重启 Fcitx 5。已有配置、学习结果和导入词库会继续使用。若之前自行导入过名为 `souxin-personal` 的词库，请先备份并改名，新版用这个名称保存手工添加的个人词条。

## 词库与常用短语

打开「个人词条和细胞词库」，也可直接运行 `souxin-dict-gui`。

- **只加一个词**　在「个人词条」填写“搜新拼音”和 `sou xin pin yin`，点击「添加词条」。权重越高越靠前。双击已有词条可以调整权重，选中后可以单独删除。
- **导入整份词库**　在「扩展词库」点击「导入本地词库」，选择搜狗细胞词库 `.scel` 或自定义文本词库 `.tsv`。每份词库可以单独加权、替换或删除。
- **补充新词**　在「扩展词库」点击「更新搜狗新词」，按需下载一次官方网络流行新词。可以只更新词库，保持实时云候选关闭。

图形界面保存后会自动请求重载。词条和搜索框可使用当前输入法，开启云候选时同样适用下文的隐私说明。全拼栏直接输入字母。

### 命令行导入

以下命令均以普通用户运行。按需选用其中的导入和更新命令。改完配置或词库后用 `souxin-dict reload` 通知插件，当前正在组字时会等这一轮结束再切换。

```sh
# 从搜狗官网一次性下载网络流行新词，给这份词库加权
souxin-dict update --boost 1

# 导入自己准备的 .scel 或 UTF-8 表格，按文件名分别管理
souxin-dict import "$HOME/下载/计算机.scel" --name 计算机
souxin-dict import examples/words.tsv --name 我的词库
souxin-dict list
souxin-dict reload
```

同名导入会替换整份词库。用 `souxin-dict remove 计算机` 移除已导入的词库，原文件会保留。下载流行新词只请求固定文件，不会上传输入内容。另见[词库格式、调权与可选的自动周更](docs/dictionaries.md)。

- [自定义词库](examples/words.tsv)每行按「词语、无声调拼音、可选权重」排列，字段用 Tab 分隔，音节之间用空格。一个词可以有多个读音。
- [自定义短语](examples/phrases.tsv)保存在 `~/.config/fcitx5/souxin/phrases.tsv`。例如 `dz,2=备用地址` 会把“备用地址”放到第二位。短语只包含静态文本，不参与学习。

## 输入操作

| 按键 | 功能 |
| --- | --- |
| 轻按左 Shift | 切换中英文。切到英文时上屏已选汉字和剩余拼音原文 |
| Shift + 空格 | 切换全角与半角。例如 `ABC 123` 与 `ＡＢＣ　１２３` |
| Ctrl + . | 在中文输入模式切换中英文标点 |
| Ctrl + 1 到 9 | 忘记当前页对应候选的学习记录 |
| 小写字母、单引号 | 全拼、简拼或分音。例如 `bjdx`、`xi'an` |
| 空格、1 到 9、点击候选 | 上屏或选择片段。没有对应候选的数字会随当前项一起提交 |
| ↑ / ↓、PageUp / PageDown、- / = | 移动候选或翻页 |
| ← / →、Home / End、Delete、退格 | 编辑拼音。已选片段可用退格撤销 |
| 回车、Esc | 回车保留已选汉字并提交剩余拼音原文，Esc 取消整次输入 |
| 逗号、句号、引号等 | 中文标点、左右引号交替和数字后保留小数点 |

中英文、全半角和标点模式按输入框分别保存，也可以从 Fcitx 状态菜单切换。组合键中的 Shift 不触发中英文切换。**Fcitx 的全局快捷键优先。** 如果左 Shift 已绑定全局切换，轻按时可能切到另一输入法。希望留在搜新内部切换时，可在 Fcitx 全局选项中将该绑定改成右 Shift，或解除冲突的绑定。

### 本地组词与忘词

开启「学习选词和组词」后，在**同一次输入**中分段选定 2 到 16 个汉字，就能记住整词的读音。可以这样试用。

1. 输入 `shijiepingguo`，用左方向键把光标移到 `shijie` 后面。
2. 选中“世界”，再选“苹果”。这次一起上屏“世界苹果”。
3. 下次输入 `sjpg`，查看是否能直接选到整词。若候选顺序与示例不同，以屏幕上实际显示的词为准。

想撤销学习时，在没有选定片段且光标位于末尾时，按 **Ctrl + 当前页序号**。支持候选菜单的前端还可以右击该词，选择「忘记此词的学习记录」。这会删除当前读音下的自造词、该词的学习历史和不同拼写下的选词偏好。系统词库和导入词库里的同名词仍可能出现。手工添加的词在「个人词条」中删除。

### 自定义标点

打开「标点符号管理」或运行 `souxin-punctuation`。左栏填写按键的输出，右栏留空表示每次输出相同内容。比如把引号两栏改成 `『` 和 `』`，连续按两次就会得到一对引号。支持粘贴符号、逐键还原和全部还原，点「保存并应用」生效。

![自定义逗号和成对引号](docs/images/punctuation.png)

也可按[标点示例](examples/punctuation.tsv)编辑 `~/.config/fcitx5/souxin/punctuation.tsv`，每行用 Tab 分隔按键和一到两个输出。中文标点模式下显式映射优先于全角转换。要保留英文逗号，可把逗号映射到自身。

在 Fcitx 配置页可调整每页候选数、默认全半角和标点模式、切换快捷键、数字后保留小数点、学习和云候选。也可编辑 `~/.config/fcitx5/conf/souxin.conf` 后重载。自定义了 XDG 目录时，以实际目录为准。

## 可选的搜狗云候选

云服务使用搜狗移动端 HTTPS 接口。它可能变化或停止响应，结果也可能与桌面版不同。网络故障时仍可使用本地候选。

**隐私提示**　开启后，停键约 120 毫秒时，当前 6 到 64 个连续小写英文字母可能发往 `shouji.sogou.com`，包括未打完的拼音或英文。不会附带已上屏文本、应用名称或账号信息。对密码、敏感、终端、邮箱和网址输入框的保护依赖应用正确声明输入类型。使用前请阅读[查询范围和接口说明](docs/cloud.md)。

```sh
# 可选。只发送固定拼音 guochansuanli 来检查 HTTPS 接口
souxin-cloud check

# 为当前用户启用本地按需服务
systemctl --user daemon-reload
systemctl --user enable --now souxin-cloud.socket
```

然后在 Fcitx 的搜新拼音配置中开启「向搜狗发送当前拼音获取云候选」。在普通文本框中输入 `liangwenfeng`，停一秒观察是否有新候选。若没有 systemd 用户会话，可直接运行 `souxin-cloud serve`。

停用时先关闭输入法里的云选项，再执行 `systemctl --user disable --now souxin-cloud.socket`。前台启动的服务用 Ctrl+C 停止。

## 数据与卸载

学习默认开启。用户数据位于 `~/.local/share/fcitx5/souxin/`。其中 `history` 和 `user.dict` 存放学习结果，`corrections.tsv` 明文保存最近最多 1,024 条短词纠正，`dictionaries/` 存放导入词库。关闭学习会停止新增记录。要清空学习数据，先退出 Fcitx，备份并移走前三个文件。

卸载前从输入法组中移除搜新，停用自己启用过的云服务和周更任务，执行 `sudo apt remove fcitx5-souxin` 后重启 Fcitx。用户目录中的数据会保留。

## 开发与验证

`src/` 是插件和本地排序逻辑，`tools/` 是词库命令和独立联网进程，`data/` 提供注册文件和 systemd 用户单元。CTest 只使用临时用户目录、本地 Unix 套接字与合成数据，不需要外网。应用级验证及可选联网测试见[测试记录](docs/evaluation.md)。

当前支持简体中文全拼与简拼。未实现双拼、账号同步、用户备份 BIN 导入和动态脚本短语。每段拼音最多 96 个字符，达到上限后再打一个字母会按原文提交剩余拼音。请勿在公开问题中附上真实词库、学习记录、账号信息或私人输入截图。

# 搜新拼音 · Souxin

原生 Fcitx 5 中文输入法。用 [libime](https://github.com/fcitx/libime) 在本机组词，根据前文和近期选词调整候选顺序。支持个人词条、搜狗细胞词库、自定义标点和可选的搜狗云候选。**默认离线**，可以与系统拼音并存，无需安装搜狗客户端、Wine 或虚拟机。

## 安装与首次使用

### 1. 下载安装包

打开 [GitHub Releases](https://github.com/turtleizzy/fcitx5-souxin/releases/latest)，在 **Assets** 中按系统版本选择**一个** DEB，再下载同一版的 `SHA256SUMS`。从 v0.2.1 起，两份包分别使用对应 Ubuntu LTS 官方源构建，适用于 `dpkg --print-architecture` 输出为 `amd64` 的电脑。

| 系统 | 安装包文件名中的标记 | 构建所用 Fcitx / libime |
| --- | --- | --- |
| Ubuntu 24.04 LTS（Noble） | `ubuntu24.04_amd64.deb` | 5.1.7 / 1.1.5 |
| Ubuntu 26.04 LTS（Resolute） | `ubuntu26.04_amd64.deb` | 5.1.19 / 1.1.14 |

不确定版本时，运行 `grep -E '^(VERSION_ID|UBUNTU_CODENAME)=' /etc/os-release`。Ubuntu 衍生版可根据 `UBUNTU_CODENAME` 选择对应的包。两个包使用相同的包名，不能同时安装。其他平台可尝试[从源码编译](#从源码编译)。

将选好的 DEB 和校验文件放进同一个空目录，在该目录打开终端执行以下命令。校验文件包含两份包的摘要，`--ignore-missing` 只检查下载的那一份。升级时使用同一命令。

```sh
sha256sum --check --ignore-missing SHA256SUMS && sudo apt install ./fcitx5-souxin_*_amd64.deb
```

安装包不会改动当前输入法组，也不会自动启用云候选。**从 0.3.0 升级到 0.3.1，重启 Fcitx 5 即可使用新图标，配置、词库和学习记录保持不变。** 从 0.2.x 升级也会沿用已有数据，但 0.2.x 无法读取 0.3.x 保存的选词记录。若要保留降级选项，请在升级前退出 Fcitx 并[备份学习数据](#数据与卸载)。

### 2. 启用搜新拼音

![搜新拼音图标](data/icons/hicolor/24x24/apps/fcitx-souxin.png) 在输入法列表里，青绿底、白色「新」字的图标代表搜新拼音。托盘使用图标时，中文模式显示「新」，英文模式显示键盘。

1. 完成当前输入，从托盘菜单重启 Fcitx 5。**如果没有「重启」选项，请保存工作，注销桌面后重新登录。** 首次安装 Fcitx 5 时，先将它设为桌面输入法框架再重新登录。
2. 打开「Fcitx 5 配置」，在右侧搜索「搜新拼音」或 `Souxin Pinyin`，选中后点向左的箭头，按「应用」。找不到时取消勾选「仅显示当前语言」。
3. 在普通文本框切换到搜新拼音，输入 `nihao`，按空格选中“你好”，再按逗号，应得到“你好，”。轻按左 Shift 切换中英文。

**升级后仍看到旧图标或旧配置页？** 在由 Cinnamon 管理 Fcitx 5 的 Wayland 会话中，`fcitx5 -rd` 可能无法替换运行中的进程，`souxin-dict reload` 也只会重载配置和词库。注销并重新登录后，再打开搜新拼音的配置页。自 0.3.0 起，配置页中应能看到「选词偏好半衰期（天）」。

下图演示导入[示例词库](examples/words.tsv)后输入 `souxinpinyin` 的效果。下划线标出正在输入的拼音，空格选中首项“搜新拼音”。

![GTK 输入框中的欢迎使用、拼音预编辑和 Fcitx 候选窗](docs/images/typing.png)

### 3. 打开配置

在「当前输入法」列表选中「搜新拼音」，点击两列之间的配置按钮。下图是 Fcitx 5 的 Qt 配置窗口，可直接打开词库和标点管理器，也可调整候选数、快捷键和[选词偏好半衰期](#上下文与选词偏好)。

![搜新拼音的 Fcitx 配置页，包含词库、标点、模式切换和云候选](docs/images/settings.png)

首次使用建议先在[扩展词库](#词库与常用短语)里更新一次网络流行新词。如果还想要实时云候选，请按[云候选说明](#可选的搜狗云候选)启动用户服务，再勾选窗口下方的云选项。**开启后，正在输入的拼音可能发给搜狗。**

从 0.1.0 升级时，重启后即可继续使用已有配置、学习结果和词库，无需重新添加输入法。若原来手动导入过名为 `souxin-personal` 的词库，请先备份并改名，新版用这个名称保存个人词条。

## 选词体验

| 想解决的问题 | 可以怎么做 |
| --- | --- |
| 最近的新词总要拆开打 | 导入流行新词或专业 SCEL 词库。实测 `jushenzhineng` 的首选从“句甚至能”变成“具身智能” |
| 常用同音词总要翻页 | 在相同前文下用数字键或鼠标选定完整短词，下次优先给出个人选择 |
| 本地没有想要的名字 | 按需启用搜狗云候选。新词带 ☁ 标记，最多三条。云响应不会替换本地首选 |
| 分几次才选出想要的词 | 在同一串拼音里分段选词。下次可用简拼，选错后用 Ctrl + 候选数字撤销学习 |
| 经常输入固定短语或特殊标点 | 例如给 `dz` 指定两个不同位置的短语，把方括号映射到「」 |

以上是特定版本和词库下的观察。详见[本地候选对照](docs/evaluation.md)和[联网实测](docs/cloud.md)。

### 上下文与选词偏好

从 0.3.0 起，搜新在 Ubuntu 24.04 和 26.04 都支持按前文学习。默认开启「学习选词和组词」，无需联网。

1. 输入 `wangye`，先让“网页”上屏，再输入 `lianjie`，用数字键或鼠标选“链接”。
2. 输入逗号断开前文。先让“数据库”上屏，再输入 `lianjie`，选“连接”。
3. 分别重复这两组输入。即使最后一次选的是“连接”，在“网页”后仍会优先显示“链接”。

搜新记住同一输入框中最近两次本地上屏的短文本，每次最多 36 个 UTF-8 字节，通常约 12 个汉字。分两次上屏的“网页”“的”和“数据库”“的”也能分别学习。标点、取消输入、切换英文、失焦或粘贴快捷键等会断开前文。搜新不会读取编辑器中的整段文字，鼠标移动光标也不一定会通知输入法。

**在配置页调整「选词偏好半衰期（天）」**，范围为 1 到 180 天，默认 30 天。手选一次的纠正，若一直没有再用，约一个月后退为备选，两个月后不再额外提前。经常选的词保留更久。改选新词会立即降低同一前文下旧选择的权重。空格确认会巩固已有偏好，普通首选不会仅因按空格就写入纠正表。

习惯变化快可以改为 7 天，也可在 `~/.config/fcitx5/conf/souxin.conf` 中设置 `PreferenceHalfLifeDays=7` 后执行 `souxin-dict reload`。此设置只作用于搜新的选词偏好。libime 自身的历史、分段组词、手工词库和指定位置的短语独立保留。

## 词库与常用短语

打开「个人词条和细胞词库」，也可直接运行 `souxin-dict-gui`。

- **只加一个词**　在「个人词条」填写“搜新拼音”和 `sou xin pin yin`，点击「添加词条」。权重越高越靠前。双击已有词条可以调整权重，选中后可以单独删除。
- **导入整份词库**　在「扩展词库」点击「导入本地词库」，选择搜狗细胞词库 `.scel` 或自定义文本词库 `.tsv`。每份词库可以单独加权、替换或删除。
- **补充新词**　在「扩展词库」点击「更新搜狗新词」，按需下载一次官方网络流行新词。可以只更新词库，保持实时云候选关闭。

图形界面保存后会自动请求重载。词条和搜索框可使用当前输入法，开启云候选时同样适用下文的隐私说明。全拼栏直接输入字母。

![个人词条管理和扩展词库入口](docs/images/dictionary.png)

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

两版都支持组词、简拼召回和 Ctrl + 数字忘词。Ubuntu 24.04 的 Fcitx 缺少候选菜单接口，云标和短语标记显示在候选文字末尾，选词时不会一起上屏。两版都有搜新的上下文偏好排序，Ubuntu 26.04 的 libime 还能直接根据前文解码，Fcitx 也支持候选菜单。

开启「学习选词和组词」后，在**同一次输入**中分段选定 2 到 16 个汉字，就能记住整词的读音。可以这样试用。

1. 输入 `shijiepingguo`，用左方向键把光标移到 `shijie` 后面。
2. 选中“世界”，再选“苹果”。这次一起上屏“世界苹果”。
3. 下次输入 `sjpg`，查看是否能直接选到整词。若候选顺序与示例不同，以屏幕上实际显示的词为准。

想撤销学习时，在没有选定片段且光标位于末尾时，按 **Ctrl + 当前页序号**。支持候选菜单的前端还可以右击该词，选择「忘记此词的学习记录」。这会删除当前读音下的自造词、该词的学习历史、不同拼写下的选词偏好，以及以该词为前文的搭配记录。系统词库和导入词库里的同名词仍可能出现。手工添加的词在「个人词条」中删除。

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

用户数据默认位于 `~/.local/share/fcitx5/souxin/`。退出 Fcitx 后可复制整个目录备份。要清空学习数据，请先退出 Fcitx，备份并移走 `history`、`user.dict` 和 `corrections.tsv`。导入的词库保存在 `dictionaries/`。

- `history` 和 `user.dict` 由 libime 管理。关闭学习会停止新增记录并清空当前前文，已有词库、历史和无前文偏好仍可参与排序。
- `corrections.tsv` 最多保存 4,096 条偏好，每串拼音最多 64 条。拼音、候选词、更新小时和权重以明文保存。前两次上屏在此表中只存散列标识，常用词仍可能被猜出。请将整个目录视为私人数据。
- 0.2.x 的两列纠正记录按无前文偏好导入，用旧文件的修改时间估算年龄。首次保存学习结果时写入新格式。降级前请退出 Fcitx 并还原旧版备份。

卸载前从输入法组中移除搜新，停用自己启用过的云服务和周更任务，执行 `sudo apt remove fcitx5-souxin` 后重启 Fcitx。用户目录中的数据会保留。

## 从源码编译

需要支持 C++20 的编译器、CMake 3.22+、Fcitx 5.1.7+、libime 1.1.5+ 及对应的简体中文语言模型。除上表的两种组合外，还在 Fcitx 5.1.25 和 libime 1.1.18 上验证过。以下命令适用于软件源中提供这些版本的 Debian / Ubuntu 系发行版。

```sh
sudo apt install git build-essential cmake ninja-build file pkg-config libboost-dev libfcitx5core-dev \
    libimecore-dev libimepinyin-dev libime-data libime-data-language-model \
    libime-bin python3 python3-gi gir1.2-gtk-3.0 curl ca-certificates libglib2.0-bin dpkg-dev
git clone https://github.com/turtleizzy/fcitx5-souxin.git
cd fcitx5-souxin
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build -j4
ctest --test-dir build --output-on-failure
cpack --config build/CPackConfig.cmake -B build/deb
sudo apt install ./build/deb/fcitx5-souxin_*_"$(dpkg --print-architecture)".deb
```

上述命令适用于全新的构建目录。若目录里有多个版本，请给 `apt install` 指定一个完整的 DEB 文件名。安装完毕后按[启用步骤](#2-启用搜新拼音)重启并添加输入法。

## 开发与验证

搜新拼音是独立社区项目，输入法 ID 为 `souxin`。仓库不包含第三方安装器、专有模型、现成词库或个人输入记录。

`src/` 是插件和本地排序逻辑，`tools/` 是词库命令和独立联网进程，`data/` 提供注册文件和 systemd 用户单元。CTest 只使用临时用户目录、本地 Unix 套接字与合成数据，不需要外网。应用级验证及可选联网测试见[测试记录](docs/evaluation.md)。

当前支持简体中文全拼与简拼。未实现双拼、账号同步、用户备份 BIN 导入和动态脚本短语。每段拼音最多 96 个字符，达到上限后再打一个字母会按原文提交剩余拼音。请勿在公开问题中附上真实词库、学习记录、账号信息或私人输入截图。

### 发布新版

将形如 `v主版本.次版本.修订号` 的稳定版标签推到 GitHub，例如 `v0.3.1`。[发布工作流](https://github.com/turtleizzy/fcitx5-souxin/actions/workflows/release.yml)使用标签确定 DEB、插件和云客户端的版本，在 Ubuntu 24.04 和 26.04 的 amd64 运行器上分别编译、测试和安装。两个环境都验证插件、图形管理器、配置重载和 GTK 输入后，才会创建 GitHub Release，附上两份 DEB 和一个 `SHA256SUMS`。

普通分支推送不会发布。在 Actions 页面点 **Run workflow** 可以只构建并下载测试产物，不创建 Release。正式发布请使用新标签，避免覆盖旧版本。

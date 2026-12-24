# 给搜新拼音添加词库

使用 Python 3 和 `libime_pinyindict`（Debian / Ubuntu 的 `libime-bin`）。以下在项目根目录操作。若已安装命令，可将 `tools/souxin-dict` 改为 `souxin-dict`。转换全程在本机完成。重载命令使用 `gdbus`（Debian 和 Ubuntu 提供于 `libglib2.0-bin`），通过当前桌面会话通知搜新插件。

## 从图形界面管理

安装后进入 Fcitx 5 的「搜新拼音」配置，打开「个人词条和细胞词库」，或者直接运行 `souxin-dict-gui`。

| 想做的操作 | 入口和影响范围 |
| --- | --- |
| 添加单词 | 「个人词条」填写词语、逐字全拼、权重，点击「添加词条」。同词不同读音可分别添加 |
| 修改或删除一条 | 用词语或拼音搜索，双击后调整权重并再次添加。要改读音可以先加新读音，再选中旧读音并删除 |
| 导入 SCEL 或文本 | 「扩展词库」选择「导入本地词库」，核对词库名及加权。替换同名词库时需要确认 |
| 更新官方新词 | 「扩展词库」选择「更新搜狗新词」，确认后联网一次。图形界面默认整库加权 1 |
| 删除整库 | 在「扩展词库」选中并确认删除。保留原始文件、本地学习结果和其他词库 |
| 忘记学习结果 | 在输入时按 Ctrl + 对应候选数字。手工添加的词条和扩展词库不受影响 |

个人词条存为 `souxin-personal.dict`，官方新词存为 `sogou-weekly.dict`，导入命令保留这两个名称。个人词条仅在管理器中逐条删除。建议备份这两个文件和导入词库的源文件，尤其是重装系统前。图形界面保存后自动发出重载请求，手动运行以下命令则需单独执行 `reload`。有尚未完成的组字时请先选词上屏或按 Esc。

## 更新搜狗网络流行新词

```sh
tools/souxin-dict update
tools/souxin-dict reload
```

只有 `update` 会调用 `curl` 联网，从搜狗[网络流行新词下载入口](https://pinyin.sogou.com/d/dict/download_cell.php?id=4&name=网络流行新词&f=detail)获取当前版本。请求参数固定，不上传输入内容、学习记录或已有词库。下载及重定向限 HTTPS，最长 20 秒，最多 32 MiB。若服务器返回错误页、格式无法识别或转换失败，会保留原词库。

每次成功更新都会整体替换 `sogou-weekly.dict`，请将个人词条放在其他词库。若要提高这一整库的优先级，可用 `tools/souxin-dict update --boost 1`。每次更新需重新指定权重。此命令只执行一次，内容及更新频率由搜狗决定。

## 导入本地词库

```sh
printf '具身智能\tju shen zhi neng\n搜新\tsou xin\t0.5\n' > 新词.tsv
tools/souxin-dict import 新词.tsv --boost 1.5
tools/souxin-dict list
tools/souxin-dict reload
```

切回搜新拼音，输入 `jushenzhineng` 或 `souxin` 查看候选。如未刷新，重启 Fcitx 5。修改源文件后用同一个词库名重新导入即可。**同名导入会替换整个词库**，请保留源文件。默认名是文件名去掉最后一个扩展名。用 `--name` 给不同来源分别命名，可单独移除。

```sh
tools/souxin-dict import "$HOME/下载/计算机词汇大全【官方推荐】.scel" --name 计算机
tools/souxin-dict list
tools/souxin-dict reload
```

需要移除时，执行 `tools/souxin-dict remove 计算机` 再重新加载。它只移除已编译的独立词库，保留源文件与学习记录。

默认写入 `${XDG_DATA_HOME:-$HOME/.local/share}/fcitx5/souxin/dictionaries/<名称>.dict`。想先检查转换结果，可以显式指定临时目录，无需重载或改动当前输入法。

```sh
out=$(mktemp -d)
tools/souxin-dict --directory "$out" import 新词.tsv --boost 1.5
libime_pinyindict -d "$out/新词.dict" -
```

## 编写自定义文本词库

UTF-8 文本每行一项，字段之间用一个 Tab 键分隔。第三列可省略。空行和以 `#` 开头的行会跳过。

```text
具身智能	ju shen zhi neng
搜新	sou'xin	0.5
绿幕	lü mu	-0.25
```

- 每个字对应一个无声调音节，用空格或英文单引号分隔。拼音用小写，`ü` 可写成 `v`。例如 `lue` 和 `lüe` 统一成 `lve`。单个大写字母可作拉丁字母音节，如 `X光` 对应 `X'guang`。
- 词语限 1 到 64 个字符，不含空白、控制字符、英文双引号或反斜线。每行限 1024 个字符。多音词可分行写出各个读音。同一个词的相同全拼只留最高权重。
- 一条记录不合格会中止整次导入。报错中的行号或十六进制位置可帮助定位。工具会把编译好的字典再导出，核对每条记录和权重，避免编译器跳过非法拼音后仍返回成功。通过后才原子替换目标文件。

## 新词如何调权重

第三列是该词在 [libime 解码分数](https://github.com/fcitx/libime/blob/master/src/libime/core/decoder.cpp)上的增量，数值越高越优先。全库增量 `--boost` 和单词权重相加。两者均默认为 0，单项和相加后的值都须在 -10 到 10 之间，可用小数。上例的“具身智能”最终为 1.5，“搜新”为 2.0。候选排序还受语言模型、切分和学习记录影响。建议综合大词库先用 0，个人新词小表先试 1 到 2，同音词冲突时单独调低。

在本机 libime 1.1.18 的 `sc.dict` 和 `zh_CN.lm` 上，用空白学习记录逐词输入连续全拼，取首个候选。以下只检验给指定词表加权的效果。样本经过挑选，且测试时已将目标词显式加入词库，结果不能外推为日常输入准确率。

| 词库设置 | 20 个目标词中首选命中数 | `sou xin` | `lian you` | `zhen xiang` |
| --- | ---: | --- | --- | --- |
| 未导入 | 12 | 艘新 | 炼油 | 真相 |
| 导入，增量 0 | 15 | 艘新 | 炼油 | 真相 |
| 增量 1 | 17 | 艘新 | 炼油 | 真相 |
| 增量 2 | 19 | 搜新 | 炼油 | 真香 |
| 增量 3 | 20 | 搜新 | 链游 | 真香 |

样本中的原始单词权重均为 0。

## 支持范围与实测

- 部分旧版 libime（如 Ubuntu 26.04 的 1.1.14）不支持 `X'guang` 中的字母音节。导入 SCEL 或更新官方新词时，工具会用临时样例检查本机编译器。若不支持，跳过带字母音节的词条并显示数量。若没有可用词条，则保留原词库。手工词条和 TSV 仍要求每条都能编译通过。下文同一份 5,900 条新词包，在 libime 1.1.14 下导入 5,869 条并报告跳过 31 条，在 1.1.18 下全部导入。
- 支持两种常见的明文拼音 SCEL 布局。逐项读拼音表和扩展区长度，核对分组数、词条数、索引、字符串长度和文件结尾。扩展字段在样本中可表现为序号或常数，未用作词频。可用 `--boost` 整体调权。
- 另支持官网网络流行新词的 ECS 变体。实测文件共 182,983 字节，主词区 5,730 组、5,900 条，全部通过编译和回读。主词区结束于 `0x2b71e`，其余 5,033 字节根据 `0x5c` 起的三个区段描述检查边界并跳过，未当作词条。样本 SHA-256 为 `b3140aa3e93f41e096cd57e9eb5eca411b0dc7f969ec0cc88ad4e481934975e4`，后续下载可能不同。
- 本机对 macOS 6.25.5.12049 的 `14108.scel` 和 `60393.scel` 完成编译和回读核验，分别为 7,541、7 条。Linux CPIS 10.0.9.0.6 的 `pcpy/scd` 目录 7 份词库共 115,265 条也通过。安装包与词库内容均未附带。
- 单文件限 32 MiB、40 万条。尚未支持其他二进制布局、搜狗账号同步、用户词库 `.bin` 或账号订阅更新。拼音必须能通过本机 libime 版本的校验。此工具仅验证文件转换，候选质量需另行检验。
- 执行 `python3 tests/test_dict.py`，使用合成数据和隔离的 XDG 目录测试，不依赖上述样本。

## 可选的每周更新

安装 DEB 后，可选择将示例复制到当前用户的 systemd 目录。包不会自动启动定时任务。示例每周四中午起 30 分钟内执行一次，错过时下次登录补跑。每次使用权重 1，成功后请求重新加载。Fcitx 没在运行时，下次启动会读取新词库。

```sh
mkdir -p ~/.config/systemd/user
cp -n /usr/share/doc/fcitx5-souxin/examples/systemd/souxin-weekly.* ~/.config/systemd/user/
systemctl --user daemon-reload
systemctl --user enable --now souxin-weekly.timer
```

用 `systemctl --user list-timers souxin-weekly.timer` 检查下次运行时间，或用 `systemctl --user disable --now souxin-weekly.timer` 停止。定时器不上传用户输入。系统记录命令执行状态，手动导入的其他词库不受影响。

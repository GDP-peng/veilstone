# Veilstone

**简体中文** | [English](README.en.md)

**GDP-peng** · [v0.4.0 预发行版](https://github.com/GDP-peng/veilstone/releases/tag/v0.4.0) · [MIT 许可证](LICENSE) · [版本记录](CHANGELOG.md)

Veilstone 是一款离线压缩加密工具，支持 macOS 和 Windows。选中一个文件或整个文件夹，设置密码，即可生成一个加密包。

## 加密后，二进制扫描能看出原文件格式吗？

**没有密码，普通二进制扫描工具无法直接从加密包中读出原文件格式。** Veilstone 把原文件名、扩展名、目录结构和文件内容一起加密，连文件头和内部格式标记也包含在内。

以 Word 和 Excel 为例。加密后，用十六进制查看器打开压缩包，无法从中直接读到 `.docx`、`.xlsx` 或文档内部的 `word/document.xml`、`xl/workbook.xml` 等明文标记。输入正确密码解压后，文件会恢复原名和扩展名。

## 下载与使用

| 平台 | 下载 v0.4.0 预发行版 | 完整解压后双击 |
| --- | --- | --- |
| Windows 10 / 11（x64） | [Windows x64 ZIP](https://github.com/GDP-peng/veilstone/releases/download/v0.4.0/Veilstone-0.4.0-Windows-x64.zip) | `Veilstone-Desktop.exe` |
| macOS 13 及以上版本（Apple Silicon） | [macOS arm64 ZIP](https://github.com/GDP-peng/veilstone/releases/download/v0.4.0/Veilstone-0.4.0-macOS-arm64.zip) | `Veilstone.app` |

两个版本均提供中文桌面界面和命令行工具，无需安装。可在[发布页](https://github.com/GDP-peng/veilstone/releases/tag/v0.4.0)下载对应的 SHA-256 校验文件。

<p align="center">
  <img src="docs/images/compress.png" width="47%" alt="选择文件或文件夹并设置密码">
  <img src="docs/images/extract.png" width="47%" alt="解密与解压时的实时进度">
</p>

选择 **压缩文件**，拖入一个文件或文件夹，也可以点击 **选择文件** 或 **选择文件夹**。

输入两次相同的密码，点击 **压缩并加密**。密码不能为空。请妥善保管密码，遗忘后无法找回。程序没有默认密码。

- **查看进度**　压缩前先统计文件大小和项目数。处理时显示当前文件、已处理大小、项目数和总进度。解压总进度包含校验和写入两部分，保存成功后才显示 100%。空文件及空目录组成的包按项目数计进度。
- **找到结果**　默认保存在原件旁，点击 **更改** 可以指定其他目录。在 Mac 的“文稿”“桌面”“下载”等位置，首次保存时请在文件夹选择框中确认 **保存到这里**。压缩包使用 20 位随机名称，没有扩展名，可以重命名。完成后点击 **在文件夹中显示** 即可找到它。
- **解压或校验**　切到 **解压文件** 或 **校验文件**，窗口会选中刚生成的压缩包，也可以拖入其他包。两项操作都要输入原密码。校验不写出内容，解压会生成新的 `restored-…` 文件夹。
- **取消处理**　请等待窗口返回输入界面再退出。原件不会被删除，已有文件不会被覆盖。
- **跨平台使用**　只支持加密的 v2 格式。Mac 和 Windows 可以互相解压，请使用两边都允许的文件名。

Windows 试用包还包含自测脚本 `Veilstone-Test.cmd`，详见 [Windows 操作说明](https://github.com/GDP-peng/veilstone/blob/main/windows/README.md)。

## Mac 命令行试用

从源码试用时，请先在项目根目录运行 `make`。构建完成或解压 Mac 试用包后，可双击 `Veilstone.command`，或在此目录打开终端，运行 `./veilstone`。

1. 选择 **1 · 压缩并加密**，拖入 `试用样本.txt`，按回车。
2. 按提示输入两次相同的密码。输入时屏幕上不会显示字符。
3. 选择 **3 · 校验文件** 或 **2 · 解压文件**，再按一次回车使用刚生成的压缩包。按提示输入原密码。
4. 输入 `Q` 退出。重新打开后可以拖入之前保存的压缩包。

## 直接使用命令

以下示例演示压缩加密、校验、解压和比对。前三步均需输入同一密码。

```sh
./veilstone compress "试用样本.txt" -o shared
./veilstone verify shared
./veilstone extract shared -o recovered
cmp "试用样本.txt" "recovered/试用样本.txt"
```

`compress` 与 `encrypt` 都会压缩并加密，`extract` 与 `decrypt` 都会解密并解压。`cmp` 没有输出表示文件逐字节相同。

省略 `-o` 时自动命名。压缩的输出是文件，解压的输出始终是新目录，父目录须已存在。使用 `--` 可传入以短横线开头的路径。

脚本处理加密包时可用 `--password-stdin` 从非交互输入读取一行密码，无需二次确认。缺少密码或传入空行都会停止操作。不要把密码写进命令行或脚本。密码为 1 至 1024 字节，区分大小写和空格，无 Unicode 归一化。请使用密码管理器生成和保存强密码。压缩或解压成功时标准输出只含结果路径，提示和终端进度写入标准错误，失败返回非零状态。

## 适用范围

- 一次压缩一个普通文件或一个完整文件夹，包含空文件、空目录、隐藏文件和子目录。最大层级为 128。遇到符号链接、设备等特殊文件时停止，避免跨出选择范围。
- 保留名称、层次、文件内容和普通文件的修改时间（精度依归档格式及文件系统而定）。还原文件权限为 0600，目录为 0700。不会保留执行位、资源分支、扩展属性、Finder 标签、硬链接关系或 ACL。暂不用于备份应用包和系统目录。
- 统计后流式归档、压缩并加密。小文件、DOCX、JPEG、视频等可能变大。处理前后不删除输入，不合并文件夹，不覆盖已有目标。
- 校验会检查密码、加密包的认证记录和结束标记。解压前先校验整个压缩包，解压时再检查一次，成功后才将临时目录改名为结果目录。断电或强制终止可能留下临时文件，请检查目标目录。
- 每次加密都会使用新的随机盐和流头。加密包没有固定的明文格式标识。工具会保留原件，不会清除系统缓存。
- 这是未经独立安全审计的自定义容器试用版。只接收可信来源的归档。请同时保留可用的 Veilstone 程序和独立备份。

## 格式记录与构建

v2 的数据部分由 24 字节的统计信息和 Zstandard 级别 3 压缩的受限 PAX TAR 流组成。统计信息依次记录文件数、文件夹数、原始总字节数，每项为 64 位小端无符号整数。解压时核对统计信息和实际输出。

加密包使用 libsodium 的 secretstream XChaCha20-Poly1305 对整个数据部分进行认证加密。文件保存 16 字节随机盐和 24 字节随机流头，随后是顺序认证记录。密码经 Argon2id 1.3 派生 32 字节密钥，固定 3 次运算、128 MiB 内存。每条记录的附加认证数据为 UTF-8 文本 `Veilstone/v2/tar+zstd`，无结尾空字符。

每条完整记录含 256 KiB 数据和 17 字节认证开销，标记为 MESSAGE。最后一条记录必须短于完整记录并带 FINAL 标记，正好对齐时仍需写入认证过的空结束记录。参考 [libsodium 流式认证加密](https://doc.libsodium.org/secret-key_cryptography/secretstream) 和 [密码派生](https://doc.libsodium.org/password_hashing/default_phf)。

源码版在 macOS 上使用 Xcode Command Line Tools，执行 `make` 即可构建。首次构建会从上游下载固定版本并检查 SHA-256，只在项目内的 `.build` 构建静态依赖。运行 `make test` 执行命令行和桌面流程回归测试，`VEILSTONE_LARGE=1 make test` 额外执行 1 GiB 往返测试。发布包已含可执行文件，无需构建。第三方许可随附于 `Notices`。

依赖为 libsodium 1.0.23、Zstandard 1.6.0 和 libarchive 3.8.12。程序采用本地临时签名，未经 Apple 公证。

## 版本与署名

[VERSION](VERSION) 是应用版本号来源，版权年份和作者来自 [LICENSE](LICENSE)。发布时更新 `VERSION` 和 [CHANGELOG.md](CHANGELOG.md)，重新构建两个发行包。构建脚本会同步窗口、命令行、Mac 应用信息、Windows 程序属性和压缩包名称。文件格式单独管理，本版使用 v2。

## 开源许可

Veilstone 的原创代码和文档采用 [MIT 许可证](LICENSE)，允许使用、修改、分发及商用。分发副本或软件的实质性部分时，请保留版权声明和许可声明。

第三方组件沿用各自的许可条款，详见 [Notices](Notices/) 和各平台发行包中的第三方声明。

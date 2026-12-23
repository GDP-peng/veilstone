# Veilstone 0.1.0

Veilstone 是一款采用 [MIT 许可证](LICENSE) 的离线文件压缩加密工具。命令行试用版支持 Apple Silicon Mac 和 Windows x64。无需安装，不联网。使用文件副本试用，重要数据请保留独立备份。

本仓库提供源码和构建脚本。可执行文件和试用包由本地构建生成。两个版本使用相同的 v1 容器，跨平台时请采用双方都允许的文件名。

**Windows 用户**可在 Mac 上运行 `sh scripts/package-windows.sh` 生成 `dist/Veilstone-0.1.0-Windows-x64.zip`。将试用包复制到 Windows 并完整解压，双击 `Veilstone-Test.cmd` 完成自测，再打开 `veilstone.exe`。详见 [Windows 操作说明](windows/README.md)。

## Mac 首次试用

从源码试用时，请先在项目根目录运行 `make`。构建完成或解压 Mac 试用包后，可双击 `Veilstone.command`，或在此目录打开终端，运行 `./veilstone`。

1. 按回车选择 **1 · 压缩加密**。将随附的 `试用样本.txt` 拖入终端，按回车。
2. 输入两次密码。屏幕上不会显示字符。请妥善保存密码，遗失后无法重置。
3. 终端会显示新文件的完整路径。默认保存在原件旁，名称为 20 个随机十六进制字符，没有扩展名。
4. 选择 **3 · 校验文件**，回车后再按一次回车即可使用刚才的加密文件，输入密码。校验不会写出明文。
5. 选择 **2 · 解密还原**，同样回车选用刚才的文件。到终端显示的 `restored-…` 新目录中查看还原的原件。
6. 输入 `Q` 退出。重新打开后可以拖入之前保存的加密文件，文件名可更改。每次运行仅在内存中记住最近选中的加密文件路径。

## 直接使用命令

在此目录内可依次执行以下命令。每次执行时按提示输入同一个密码。输出名称可以自定，已有的文件或目录不会被替换。

```sh
./veilstone encrypt "试用样本.txt" -o sample
./veilstone verify sample
./veilstone decrypt sample -o recovered
cmp "试用样本.txt" "recovered/试用样本.txt"
```

`cmp` 没有输出表示两个文件逐字节相同。加密或还原时省略 `-o` 会自动生成新名称。加密的输出是文件，还原的输出始终是新目录。父目录必须已存在。使用 `--` 可传入以短横线开头的路径。

脚本可通过 `--password-stdin` 从非交互输入读取一行密码，无需二次确认。不要把密码写进命令行或脚本。密码为 1 至 1024 字节，区分大小写和空格，无 Unicode 归一化。请使用密码管理器生成和保存强密码。加密或还原成功时标准输出只含结果路径，提示写入标准错误，失败返回非零状态。

## 适用范围

- 一次加密一个普通文件或一个完整文件夹，包含空文件、空目录、隐藏文件和子目录。最大层级为 128。遇到符号链接、设备等特殊文件时停止，避免跨出选择范围。
- 保留名称、层次、文件内容和普通文件的修改时间（精度依归档格式及文件系统而定）。还原文件权限为 0600，目录为 0700。不会保留执行位、资源分支、扩展属性、Finder 标签、硬链接关系或 ACL。暂不用于备份应用包和系统目录。
- 一次操作完成流式归档、压缩与加密。小文件、DOCX、JPEG、视频等可能变大。加密前后不删除输入，不合并文件夹，不覆盖已有目标。
- 校验会完整检查密文认证和结束标记，不会展开或检验归档的业务内容。还原先校验整份密文，再重新认证并展开到私有临时目录，成功后才发布。常规错误会清理临时项目，断电或强制终止可能留下临时文件，请检查目标目录。
- 文件内容没有固定的明文格式标识，文件总长度、外部名称、时间戳和操作系统记录仍可见。无法承诺任意扫描都不能识别加密数据。工具不会抹除原件或系统缓存。
- 这是未经独立安全审计的自定义容器试用版。只接收可信来源的归档。请同时保留可用的 Veilstone 程序和独立备份。

## 格式记录与构建

v1 以 libarchive 写入受限 PAX TAR 流，经 Zstandard 级别 3 压缩，随后使用 libsodium 的 secretstream XChaCha20-Poly1305 认证加密。文件保存 16 字节随机盐和 24 字节随机流头，随后是顺序认证记录。密码经 Argon2id 1.3 派生 32 字节密钥，固定 3 次运算、128 MiB 内存。每条记录的附加认证数据为 UTF-8 文本 `Veilstone/v1/tar+zstd`，无结尾空字符。

每条完整记录含 256 KiB 压缩数据和 17 字节认证开销，标记为 MESSAGE。最后一条记录必须短于完整记录并带 FINAL 标记，正好对齐时仍需写入认证过的空结束记录。更改密钥派生参数或分帧规则时需要保留旧版读取逻辑。参考 [libsodium 流式认证加密](https://doc.libsodium.org/secret-key_cryptography/secretstream) 和 [密码派生](https://doc.libsodium.org/password_hashing/default_phf)。

源码版在 macOS 上使用 Xcode Command Line Tools，执行 `make` 即可构建。首次构建会从上游下载固定版本并检查 SHA-256，只在项目内的 `.build` 构建静态依赖。运行 `make test` 执行回归测试，`VEILSTONE_LARGE=1 make test` 额外执行 1 GiB 往返测试。发布包已含可执行文件，无需构建。第三方许可随附于 `Notices`。

依赖为 libsodium 1.0.23、Zstandard 1.6.0 和 libarchive 3.8.12。程序采用本地临时签名，未经 Apple 公证。

## 在 Mac 上构建 Windows 版

`make windows` 使用 LLVM-MinGW 交叉编译 x64 控制台程序，产物为项目根目录的 `veilstone.exe`。脚本下载并校验固定版本的依赖，将它们保存在 `.build/windows`，不修改系统安装。Windows 与 Mac 两端共用归档和加密实现。

`sh scripts/package-windows.sh` 生成 Windows ZIP 与 SHA-256 校验文件。打包时使用 Mac 版加密公开样本，供 Windows 自测脚本验证互操作性。自测使用公开测试密码，不能用于保护个人资料。

双向兼容性测试见 `tests/test_windows.py`。在能运行 Windows x64 程序的 Wine 测试环境中，设置 `WINE` 为 wine 可执行文件路径，使用独立的 `WINEPREFIX`，执行 `VEILSTONE_LARGE=1 python3 tests/test_windows.py`。脚本仅使用临时样本。

## 开源许可

Veilstone 的原创代码和文档采用 [MIT 许可证](LICENSE)，允许使用、修改、分发及商用。分发副本或软件的实质性部分时，请保留版权声明和许可声明。

第三方组件沿用各自的许可条款，详见 [Notices](Notices/) 和各平台发行包中的第三方声明。

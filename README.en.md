# Veilstone

[简体中文](README.md) | **English**

**GDP-peng** · [v0.4.0 pre-release](https://github.com/GDP-peng/veilstone/releases/tag/v0.4.0) · [MIT License](LICENSE) · [Changelog (Chinese)](CHANGELOG.md)

Veilstone compresses a file or folder into a single encrypted archive on macOS and Windows. Choose your files, set a password and keep everything offline.

## Can a binary scanner identify the original file type?

**Without the password, a standard binary scanner cannot read the original file type directly from the archive.** Veilstone encrypts filenames, extensions, folder structure and contents, including file headers and internal format markers.

For example, a hex viewer cannot read a Word or Excel document’s original `.docx` or `.xlsx` extension or internal paths such as `word/document.xml` and `xl/workbook.xml` as plaintext. Extracting with the correct password restores the original filename and extension.

## Download and get started

| Platform | Download v0.4.0 pre-release | Open after extracting the ZIP |
| --- | --- | --- |
| Windows 10 or 11 on x64 | [Windows x64 ZIP](https://github.com/GDP-peng/veilstone/releases/download/v0.4.0/Veilstone-0.4.0-Windows-x64.zip) | `Veilstone-Desktop.exe` |
| macOS 13 or later on Apple Silicon | [macOS arm64 ZIP](https://github.com/GDP-peng/veilstone/releases/download/v0.4.0/Veilstone-0.4.0-macOS-arm64.zip) | `Veilstone.app` |

Both packages include a desktop app and a command-line tool with a Chinese interface. No installation is required. The [release page](https://github.com/GDP-peng/veilstone/releases/tag/v0.4.0) includes SHA-256 checksums for both downloads.

<p align="center">
  <img src="docs/images/compress.png" width="47%" alt="Selecting a file or folder and setting a password">
  <img src="docs/images/extract.png" width="47%" alt="Live decryption and extraction progress">
</p>

Select **压缩文件** (compress). Drag in a file or folder, or click **选择文件** (choose file) or **选择文件夹** (choose folder).

- **Set a password.** Enter the same password twice and click **压缩并加密** (compress and encrypt). Veilstone rejects empty passwords and has no default password. Keep the password safe. It cannot be reset.
- **Track progress.** Veilstone first counts the items and their total size. The window shows the current file, bytes processed, item count and overall percentage. Extraction progress includes verification and writing. An archive with no file data uses item counts. The operation reaches 100% when the result is saved.
- **Find the result.** Click **更改** (change) to select a different destination. On macOS, confirm **保存到这里** (save here) the first time you save to a location such as Documents, Desktop or Downloads. By default the archive appears beside the original with a random 20-character name and no extension. Click **在文件夹中显示** (show in folder) to locate it. You can rename it.
- **Extract or verify.** Choose **解压文件** (extract) or **校验文件** (verify). The app selects the archive you just created, or you can drop in another. Both operations require the original password. Verification writes no files. Extraction creates a new `restored-…` folder.
- **Cancel.** Click **取消处理** (cancel) and wait until the form returns. Veilstone keeps your originals and never overwrites existing files.
- **Compatibility.** Veilstone only accepts encrypted v2 archives. Choose filenames that both platforms support.

The Windows package includes a self-test called `Veilstone-Test.cmd`. See the [Windows guide](https://github.com/GDP-peng/veilstone/blob/main/windows/README.en.md).

## Trying the command-line tool on macOS

If you’re building from source, run `make` in the project root. After building or unzipping the Mac package, double-click `Veilstone.command` or open Terminal in the same folder and run `./veilstone`.

The interactive menu is in Chinese. Use the numbers below to try it with the included sample.

1. Press Return for **1 · 压缩并加密** (compress and encrypt). Drag `试用样本.txt` into Terminal and press Return.
2. Enter the same nonempty password twice. Terminal hides the password.
3. Type `3` to verify or `2` to extract. Press Return twice to reuse the most recent archive. Enter the original password when prompted.
4. Type `Q` to quit. To open an archive in a later session, drag it into Terminal when prompted.

## Command-line usage

Use the same password when prompted in the first three steps.

```sh
./veilstone compress "试用样本.txt" -o shared
./veilstone verify shared
./veilstone extract shared -o recovered
cmp "试用样本.txt" "recovered/试用样本.txt"
```

`compress` and `encrypt` both create encrypted archives. `extract` and `decrypt` both decrypt and restore them. If `cmp` prints nothing, the files are identical byte for byte.

Omit `-o` for automatic naming. Compression creates a file. Extraction creates a new folder. The parent directory must exist. Use `--` before paths beginning with a hyphen.

Scripts can use `--password-stdin` to read one line from non-interactive input without confirmation. Missing or empty passwords stop the operation. Keep passwords out of arguments and scripts. Passwords contain 1–1024 UTF-8 bytes. Case, spaces, and the exact Unicode representation matter.

Successful compression and extraction write just the output path to standard output. Prompts and terminal progress go to standard error. A nonzero exit status indicates failure.

## Features and limitations

- **Files and folders.** Each operation accepts one regular file or one folder. Empty files, empty folders, hidden files, and subfolders are included, up to 128 levels deep. Veilstone stops if it encounters a symbolic link, device, or other special file.
- **Metadata.** Veilstone preserves names, folder structure, file contents, and modification times for regular files. Timestamp precision depends on the archive format and filesystem. On macOS, restored files have mode `0600` and directories have mode `0700`. Executable bits, resource forks, extended attributes, Finder tags, hard-link relationships, and ACLs are lost. Avoid using Veilstone to back up app bundles or system directories.
- **Compression.** After counting items, Veilstone streams the archive through compression and encryption. Small files and already compressed formats such as DOCX, JPEG, and many videos can grow in size. Veilstone keeps the input, never merges folders, and never overwrites an existing destination.
- **Verification and recovery.** Verification checks the password, the authenticated records and the end marker. During a restore, Veilstone first verifies the entire stream, then checks it again while extracting into a private temporary folder. It moves the folder into place only after success. Veilstone cleans up after normal errors. After a power loss or forced shutdown, check the destination folder for temporary files.
- **Privacy.** Veilstone generates a new random salt and stream header for every archive. The encrypted file has no fixed plaintext format identifier. Veilstone leaves original files and system caches intact.
- **Preview status.** This custom archive format has not undergone an independent security audit. Open archives only from trusted sources. Keep a working copy of Veilstone and an independent backup of your data.

## Archive format and build instructions

The v2 payload contains three unsigned 64-bit little-endian integers (file count, folder count and original byte count), followed by a restricted PAX tar stream compressed with Zstandard level 3. The extractor checks the actual output against these totals.

Encrypted archives protect the full payload using libsodium’s XChaCha20-Poly1305 secretstream API. Each encrypted file starts with a 16-byte random salt and a 24-byte random stream header, followed by a sequence of authenticated records. Argon2id 1.3 derives a 32-byte key from the password using three iterations and 128 MiB of memory. Each record uses the UTF-8 string `Veilstone/v2/tar+zstd` as additional authenticated data, without a trailing null byte.

Each full record carries the `MESSAGE` tag and contains 256 KiB of payload plus 17 bytes of authentication overhead. The last record must be shorter and carry the `FINAL` tag. If the data fills an exact number of records, the writer appends an authenticated empty final record. See libsodium’s documentation on [encrypted streams](https://doc.libsodium.org/secret-key_cryptography/secretstream) and [password hashing](https://doc.libsodium.org/password_hashing/default_phf).

To build on macOS, install the Xcode Command Line Tools and run `make`. The first build downloads pinned dependencies from upstream, checks their SHA-256 hashes, and builds static libraries under `.build` in the project directory. Run `make test` for desktop and command-line regression tests or `VEILSTONE_LARGE=1 make test` to include a 1 GiB round-trip test. The preview package includes a prebuilt executable and third-party notices in `Notices`.

Veilstone uses libsodium 1.0.23, Zstandard 1.6.0, and libarchive 3.8.12. The Mac executable has an ad hoc signature and has not been notarized by Apple.

## Version and credits

[VERSION](VERSION) contains the application version. [LICENSE](LICENSE) provides the copyright year and author. To prepare a release, update `VERSION` and [CHANGELOG.md](CHANGELOG.md) and rebuild both packages. The build scripts apply the same version to the desktop window, command-line tool, Mac app metadata, Windows file properties, and package names. The archive format has its own version number and is now at v2.

## License

Veilstone’s original code and documentation are available under the [MIT License](LICENSE). You may use, modify, and distribute them, including commercially. Keep the copyright and license notices with all copies or substantial portions of the software.

Third-party components retain their own licenses. See [Notices](Notices/) and the third-party notices in each platform’s package.

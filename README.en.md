# Veilstone 0.1.0

[简体中文](README.md) | **English**

Veilstone compresses and encrypts a file or an entire folder into a single password-protected file. It encrypts the original filenames and folder structure, too. You can check the archive’s integrity without extracting it, or restore its contents to a new folder.

This command-line preview runs offline on Apple Silicon Macs and Windows x64. No installation is required. Either platform can open archives created on the other, provided the filenames are valid on both. Try it with copies first and keep separate backups of important files.

This repository contains the source code and build scripts. If you have the Windows preview package, see the [Windows guide](windows/README.en.md).

## Getting started on macOS

If you’re building from source, run `make` in the project root. After building or unzipping the Mac package, double-click `Veilstone.command` or open Terminal in the same folder and run `./veilstone`.

The interactive menu is in Chinese. Use the numbers below to try it with the included sample.

1. Press Return to accept **1 · 压缩加密** (compress and encrypt). Drag `试用样本.txt` into Terminal and press Return.
2. Enter your password twice. The terminal hides your input. Keep the password somewhere safe. There’s no way to reset it.
3. Veilstone prints the full path to the encrypted file. By default, it saves the file beside the original with a random 20-character hexadecimal name and no extension.
4. Type `3` for **校验文件** (verify), press Return, then press Return again to use the file you just created. Enter your password. Verification writes no plaintext to disk.
5. Type `2` for **解密还原** (decrypt and restore). Press Return twice to reuse the same file, then enter your password. Open the new `restored-…` folder shown in Terminal to find the restored sample.
6. Type `Q` and press Return to quit. During a session, Veilstone keeps the most recent encrypted file’s path in memory. Next time, drag the file into Terminal again. You can rename it between sessions.

## Command-line usage

Run these commands from the same folder. Enter the same password at each prompt. You can choose your own output paths. Veilstone never overwrites an existing file or folder.

```sh
./veilstone encrypt "试用样本.txt" -o sample
./veilstone verify sample
./veilstone decrypt sample -o recovered
cmp "试用样本.txt" "recovered/试用样本.txt"
```

If `cmp` prints nothing, the files are identical byte for byte. Omit `-o` to let Veilstone choose an output name. Encryption creates a file. Decryption always creates a new folder. The parent directory must already exist. Place `--` before a path that starts with a hyphen.

For scripts, `--password-stdin` reads one line from non-interactive standard input and skips password confirmation. Keep passwords out of command arguments and script files. Passwords must be 1–1024 bytes long. Case and spaces matter, and Veilstone does no Unicode normalization. Use a password manager to generate and store a strong password.

On successful encryption or decryption, standard output contains only the resulting path. Prompts go to standard error. A nonzero exit status indicates failure.

## Features and limitations

- **Files and folders.** Each operation accepts one regular file or one folder. Empty files, empty folders, hidden files, and subfolders are included, up to 128 levels deep. Veilstone stops if it encounters a symbolic link, device, or other special file.
- **Metadata.** Veilstone preserves names, folder structure, file contents, and modification times for regular files. Timestamp precision depends on the archive format and filesystem. On macOS, restored files have mode `0600` and directories have mode `0700`. Executable bits, resource forks, extended attributes, Finder tags, hard-link relationships, and ACLs are lost. Avoid using Veilstone to back up app bundles or system directories.
- **Compression.** Veilstone archives, compresses, and encrypts in a single streaming operation. Small files and already compressed formats such as DOCX, JPEG, and many videos can grow in size. Veilstone keeps the input, never merges folders, and never overwrites an existing destination.
- **Verification and recovery.** Verification authenticates the entire encrypted stream and its end marker without extracting or inspecting the files inside. During a restore, Veilstone first verifies the entire stream, then authenticates it again while extracting into a private temporary folder. It moves the folder into place only after success. Veilstone cleans up after normal errors. After a power loss or forced shutdown, check the destination folder for temporary files.
- **Privacy.** The encrypted file has no fixed plaintext format identifier. Its size, external filename, timestamps, and operating system records can still reveal information. Scanners may recognize encrypted data. Veilstone leaves original files and system caches intact.
- **Preview status.** This custom archive format has not undergone an independent security audit. Open archives only from trusted sources. Keep a working copy of Veilstone and an independent backup of your data.

## Archive format and build instructions

Veilstone v1 uses libarchive to write a restricted PAX tar stream, compresses it with Zstandard at level 3, and encrypts it with libsodium’s XChaCha20-Poly1305 secretstream API. Each file starts with a 16-byte random salt and a 24-byte random stream header, followed by a sequence of authenticated records. Argon2id 1.3 derives a 32-byte key from the password using three iterations and 128 MiB of memory. Each record uses the UTF-8 string `Veilstone/v1/tar+zstd` as additional authenticated data, without a trailing null byte.

Each full record carries the `MESSAGE` tag and contains 256 KiB of compressed data plus 17 bytes of authentication overhead. The last record must be shorter and carry the `FINAL` tag. If the data fills an exact number of records, the writer appends an authenticated empty final record. Changes to key derivation or framing must preserve the ability to read older files. See libsodium’s documentation on [encrypted streams](https://doc.libsodium.org/secret-key_cryptography/secretstream) and [password hashing](https://doc.libsodium.org/password_hashing/default_phf).

To build on macOS, install the Xcode Command Line Tools and run `make`. The first build downloads pinned dependencies from upstream, checks their SHA-256 hashes, and builds static libraries under `.build` in the project directory. Run `make test` for the regression suite or `VEILSTONE_LARGE=1 make test` to include a 1 GiB round-trip test. The preview package includes a prebuilt executable and third-party notices in `Notices`.

Veilstone uses libsodium 1.0.23, Zstandard 1.6.0, and libarchive 3.8.12. The Mac executable has an ad hoc signature and has not been notarized by Apple.

## License

Veilstone’s original code and documentation are available under the [MIT License](LICENSE). You may use, modify, and distribute them, including commercially. Keep the copyright and license notices with all copies or substantial portions of the software.

Third-party components retain their own licenses. See [Notices](Notices/) and the third-party notices in each platform’s package.

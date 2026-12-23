# Veilstone · Windows x64

[简体中文](README.md) | **English**

GDP-peng · [v0.4.0 pre-release](https://github.com/GDP-peng/veilstone/releases/tag/v0.4.0) · MIT License

**Without the password, a standard binary scanner cannot read the original file type directly from the archive.** Veilstone encrypts filenames, extensions, folder structure, headers and contents together. For example, a hex viewer cannot read a Word or Excel document’s original `.docx` or `.xlsx` extension or internal format markers as plaintext.

Veilstone runs on 64-bit Windows 10 and 11. Extract the entire ZIP file, then double-click **Veilstone-Desktop.exe**. The app uses a Chinese interface and requires no installation or administrator privileges.

## Getting started

1. Optionally, double-click `Veilstone-Test.cmd` to run the self-test. It uses only the public files in `Samples` and writes to the system’s temporary folder. A final `PASS` confirms that Veilstone can extract an encrypted Mac sample, encrypt and verify files, reject blank or incorrect passwords, and restore a file byte for byte.
2. Open the desktop app, choose **压缩文件** (compress), and drag `Samples\sample.txt` into the window. You can also choose a file or folder of your own.
3. Enter the same nonempty password twice and click **压缩并加密** (compress and encrypt). Use a long password and keep it safe because you cannot reset it. The public self-test password is for testing only.
4. Click **在文件夹中显示** (show in folder) to locate the new file. By default, it appears beside the original with a random 20-character hexadecimal name and no extension. You can rename it. To choose a different destination, click **更改** (change) before starting compression.
5. Switch to **解压文件** (extract) or **校验文件** (verify). Use the file you just created or drag in a different archive. Both operations require the original password. Verification writes no files. Restoring creates a new folder whose name starts with `restored-`.

The window shows the current file, byte and item counts, and overall progress. Extraction progress includes verification and writing. It reaches 100% when the result is saved. To cancel an operation, click **取消处理** (cancel) and wait for the input screen to return. Keep separate backups of important files and a working copy of Veilstone.

For the command-line tool, double-click `veilstone.exe` to open the interactive menu. Enter `1` to compress and encrypt, `2` to extract, `3` to verify, or `Q` to quit.

## PowerShell

Open PowerShell in the extracted folder. Use the same password when prompted in the first three commands. Confirm it once when creating the archive.

```powershell
.\veilstone.exe compress ".\Samples\sample.txt" -o ".\sample"
.\veilstone.exe verify ".\sample"
.\veilstone.exe extract ".\sample" -o ".\recovered"
.\veilstone.exe compare ".\Samples\sample.txt" ".\recovered\sample.txt"
```

Choose an unused name for each output, or omit `-o` to let Veilstone generate one. Compression creates a file. Extraction creates a folder. The parent directory must already exist.

For automated use with encrypted archives, `--password-stdin` reads a single UTF-8 line without a byte order mark from non-interactive standard input. Keep passwords out of commands, scripts, and logs. Passwords must be 1–1024 UTF-8 bytes long. Case, spaces, and the exact Unicode representation matter. Use a password manager to generate and store a long password.

## Compatibility and limitations

- The Windows and macOS apps only open encrypted v2 archives. Use filenames that both platforms accept. Reserved Windows device names, colons, trailing spaces or periods, and reparse points can stop an operation. Some cloud placeholders and directory junctions are reparse points. Try a regular local folder instead.
- Veilstone supports regular files and folders up to 128 levels deep, including empty folders and hidden files. It restores file contents, names, folder structure, and modification times for regular files. It does not preserve ACLs, NTFS alternate data streams, hard-link relationships, resource forks, or extended attributes. Avoid using it to back up a whole drive, system directories, or installed applications.
- Verification checks the password and the integrity of the encrypted archive. A restore first verifies the stream, then checks it again while extracting into a temporary folder. Veilstone moves the folder into place only on success. A power loss or forced shutdown may leave temporary files behind. Open archives only from trusted sources.
- Each encryption uses a fresh random salt and stream header. The encrypted file has no fixed plaintext format identifier.
- This preview has not undergone an independent security audit. The Windows software is unsigned. Try the sample first and keep separate backups of important data. On a managed computer, follow your organization’s rules for unsigned software.

Veilstone uses libarchive 3.8.12 for archiving, Zstandard 1.6.0 for compression, and libsodium 1.0.23 for encryption. Argon2id key derivation requires about 128 MiB of memory. See `Notices` for third-party licenses.

Veilstone’s original code and documentation use the MIT License. The full text is in the package’s `LICENSE` file. Keep the copyright and license notices with all copies or substantial portions of the software.

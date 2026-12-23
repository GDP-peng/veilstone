# Veilstone 0.1.0 · Windows x64

[简体中文](README.md) | **English**

Veilstone runs on 64-bit Windows 10 and 11. Extract the entire ZIP file first. For everyday use, you only need `veilstone.exe`. No installation or administrator privileges are required.

## Getting started

1. Double-click `Veilstone-Test.cmd` to run the self-test. It uses only the public files in `Samples` and writes to the system’s temporary folder. A final `PASS` confirms that Veilstone can decrypt the Mac sample, encrypt and verify files on Windows, reject a wrong password, and restore a file byte for byte.
2. Double-click `veilstone.exe`. In the Chinese menu, type `1` for **压缩加密** (compress and encrypt) and press Enter.
3. Drag a file or folder into the window, or paste its full path, then press Enter. Avoid selecting a whole drive.
4. Enter your own password twice. The terminal hides your input. Keep the password safe because you cannot reset it. The public self-test password is for testing only.
5. Find the encrypted file beside the original. It has a random 20-character hexadecimal name and no extension. You can rename it. Keep both the original and a copy of Veilstone.
6. Choose `2` for **解密还原** (decrypt and restore) or `3` for **校验文件** (verify). Press Enter, then press Enter again to use the most recent encrypted file. You can also drag in a different one. Restoring creates a new folder whose name starts with `restored-`. Type `Q` to quit.

## PowerShell

Open PowerShell in the extracted folder. Use the same password each time you’re prompted.

```powershell
.\veilstone.exe encrypt ".\Samples\sample.txt" -o ".\sample"
.\veilstone.exe verify ".\sample"
.\veilstone.exe decrypt ".\sample" -o ".\recovered"
.\veilstone.exe compare ".\Samples\sample.txt" ".\recovered\sample.txt"
```

Choose an unused name for each output, or omit `-o` to let Veilstone generate one. Encryption creates a file. Decryption creates a folder. The parent directory must already exist.

For automation, `--password-stdin` reads a single UTF-8 line without a byte order mark from non-interactive standard input. Keep passwords out of commands, scripts, and logs. Passwords must be 1–1024 UTF-8 bytes long. Case, spaces, and the exact Unicode representation matter. Use a password manager to generate and store a long password.

## Compatibility and limitations

- Windows and macOS share the v1 archive format. Use filenames that both platforms accept. Reserved Windows device names, colons, trailing spaces or periods, and reparse points can stop an operation. Some cloud placeholders and directory junctions are reparse points. Try a regular local folder instead.
- Veilstone supports regular files and folders up to 128 levels deep, including empty folders and hidden files. It restores file contents, names, folder structure, and modification times for regular files. It does not preserve ACLs, NTFS alternate data streams, hard-link relationships, resource forks, or extended attributes. Avoid using it to back up a whole drive, system directories, or installed applications.
- Verification checks the password and the entire encrypted stream without extracting files. A restore first verifies the stream, then authenticates it again while extracting into a temporary folder. Veilstone moves the folder into place only on success. A power loss or forced shutdown may leave temporary files behind. Open archives only from trusted sources.
- Each encryption uses a fresh random salt and stream header. The file has no fixed plaintext format identifier. The external filename, total size, and system records remain visible, and scanners may recognize encrypted data. Small or already compressed files can grow in size.
- This preview has not undergone an independent security audit. The Windows software is unsigned. Try the sample first and keep separate backups of important data. On a managed computer, follow your organization’s rules for unsigned software.

Veilstone uses libarchive 3.8.12 for archiving, Zstandard 1.6.0 for compression, and libsodium 1.0.23 for encryption. Argon2id key derivation requires about 128 MiB of memory. See `Notices` for third-party licenses.

Veilstone’s original code and documentation use the MIT License. The full text is in the package’s `LICENSE` file. Keep the copyright and license notices with all copies or substantial portions of the software.

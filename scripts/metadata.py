"""Generate product metadata for both platforms from VERSION and the MIT notice."""
import plistlib
import re
import struct
import sys
from pathlib import Path

build = Path(".build")
build.mkdir(exist_ok=True)
version = Path("VERSION").read_text().strip()
if not re.fullmatch(r"\d+\.\d+\.\d+", version):
    sys.exit("Expected major.minor.patch in VERSION")
year, author = re.search(r"Copyright \(c\) (\d+) (.+)", Path("LICENSE").read_text()).groups()
copyright = f"© {year} {author}"


def metadata():
    (build / "BuildInfo.h").write_text(f'''#pragma once
#define VEILSTONE_VERSION "{version}"
#define VEILSTONE_AUTHOR "{author}"
#define VEILSTONE_COPYRIGHT "{copyright}"
''')
    info = dict(CFBundleName="Veilstone", CFBundleDisplayName="Veilstone",
                CFBundleIdentifier="io.github.gdp-peng.veilstone", CFBundlePackageType="APPL",
                CFBundleExecutable="Veilstone", CFBundleIconFile="Veilstone.icns",
                CFBundleShortVersionString=version, CFBundleVersion=version,
                CFBundleDevelopmentRegion="zh_CN", NSHumanReadableCopyright=copyright,
                LSMinimumSystemVersion="13.0", NSHighResolutionCapable=True,
                NSPrincipalClass="NSApplication")
    (build / "Info.plist").write_bytes(plistlib.dumps(info))


def icons():
    # Both container formats can store PNG directly.
    def png(n, suffix=""):
        return (build / f"Veilstone.iconset/icon_{n}x{n}{suffix}.png").read_bytes()

    def chunk(tag, data):
        return tag.encode() + struct.pack(">I", len(data) + 8) + data

    chunks = (chunk("icp4", png(16)), chunk("icp5", png(32)), chunk("ic07", png(128)),
              chunk("ic08", png(256)), chunk("ic09", png(512)), chunk("ic10", png(512, "@2x")),
              chunk("ic11", png(16, "@2x")), chunk("ic12", png(32, "@2x")),
              chunk("ic13", png(128, "@2x")), chunk("ic14", png(256, "@2x")))
    (build / "Veilstone.icns").write_bytes(chunk("icns", b"".join(chunks)))
    images = [(16, png(16)), (32, png(32)), (64, png(32, "@2x")), (128, png(128)), (256, png(256))]
    header = struct.pack("<HHH", 0, 1, len(images))
    payload = b""
    for size, data in images:
        header += struct.pack("<BBBBHHII", size % 256, size % 256, 0, 0, 1, 32,
                              len(data), 6 + 16 * len(images) + len(payload))
        payload += data
    (build / "Veilstone.ico").write_bytes(header + payload)


def windows(gui):
    name = "Veilstone-Desktop" if gui else "veilstone"
    numbers = version.replace(".", ",") + ",0"
    resources = ""
    if gui:
        resources = '1 24 "windows/Desktop.manifest"\n1 ICON ".build/Veilstone.ico"\n'
        for path in sorted((build / "art").glob("*.png")):
            resources += f'ART_{path.stem.upper().replace("-", "_")} RCDATA "{path}"\n'
    (build / f"{name}.rc").write_text(f'''#pragma code_page(65001)
{resources}
1 VERSIONINFO
FILEVERSION {numbers}
PRODUCTVERSION {numbers}
FILEOS 0x40004
FILETYPE 1
BEGIN
    BLOCK "StringFileInfo"
    BEGIN
        BLOCK "080404b0"
        BEGIN
            VALUE "CompanyName", "{author}\\0"
            VALUE "ProductName", "Veilstone\\0"
            VALUE "FileDescription", "Veilstone{' Desktop' if gui else ' CLI'}\\0"
            VALUE "FileVersion", "{version}\\0"
            VALUE "ProductVersion", "{version}\\0"
            VALUE "OriginalFilename", "{name}.exe\\0"
            VALUE "LegalCopyright", "{copyright}\\0"
        END
    END
    BLOCK "VarFileInfo"
    BEGIN
        VALUE "Translation", 0x0804, 1200
    END
END
''')


if sys.argv[1:] == ["art"]:
    icons()
    windows(True)
else:
    metadata()
    windows(False)

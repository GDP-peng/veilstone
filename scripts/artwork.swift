// Rasterize the same small vector set for AppKit, Windows resources and both app icons.
import AppKit

func write(_ image: NSImage, _ width: Int, _ height: Int, _ name: String) throws {
    let bitmap = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: width, pixelsHigh: height,
        bitsPerSample: 8, samplesPerPixel: 4, hasAlpha: true, isPlanar: false,
        colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0)!
    NSGraphicsContext.saveGraphicsState()
    NSGraphicsContext.current = NSGraphicsContext(bitmapImageRep: bitmap)
    image.draw(in: NSRect(x: 0, y: 0, width: width, height: height))
    NSGraphicsContext.restoreGraphicsState()
    try bitmap.representation(using: .png, properties: [:])!.write(to: URL(fileURLWithPath: ".build/\(name).png"))
}

let logo = NSImage(contentsOfFile: "Desktop/Art/Veilstone.svg")!
try write(logo, 144, 144, "art/logo")
try write(NSImage(contentsOfFile: "Desktop/Art/Folder.svg")!, 504, 300, "art/folder")
for size in [16, 32, 128, 256, 512] {
    let path = "Veilstone.iconset/icon_\(size)x\(size)"
    try write(logo, size, size, path)
    try write(logo, size * 2, size * 2, path + "@2x")
}

let lock = #"<rect x="4" y="10" width="16" height="11" rx="2.5"/><path d="M12 14.5v2"/>"#
let icons = [
    "pack": #"<path d="M4 9l2-5h12l2 5M3 9h18v10a1 1 0 0 1-1 1H4a1 1 0 0 1-1-1ZM9.5 13h5M12 4v5"/>"#,
    "extract": #"<path d="M3 14v5a1 1 0 0 0 1 1h16a1 1 0 0 0 1-1v-5M12 3v12M7 10l5 5 5-5"/>"#,
    "lock": lock + #"<path d="M7 10V7a5 5 0 0 1 10 0v3"/>"#,
    "unlock": lock + #"<path d="M7 10V7a5 5 0 0 1 9.8-1.5"/>"#,
    "shield": #"<path d="M12 2 3.8 5v6c0 5.5 3.9 9.1 8.2 11 4.3-1.9 8.2-5.5 8.2-11V5Z M8.7 11.9l2.3 2.3 4.6-4.8"/>"#,
    "file": #"<path d="M14 2.5H6a2 2 0 0 0-2 2v15a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2v-11ZM14 2.5V9h6M8.5 13H15M8.5 17H13"/>"#,
    "directory": #"<path d="M4 4h5l2.5 2.5H20q2 0 2 2V18q0 2-2 2H4q-2 0-2-2V6q0-2 2-2ZM2 10h20"/>"#,
    "help": #"<circle cx="12" cy="12" r="9.25"/><path d="M9.2 9.3a2.9 2.9 0 1 1 4.6 2.5Q12 12.8 12 14.1M12 17h.01"/>"#,
    "info": #"<circle cx="12" cy="12" r="9.25"/><path d="M12 11v5.4M12 7.5h.01"/>"#,
    "success": ##"<circle cx="12" cy="12" r="11.5" fill="#e1f8f0" stroke="none"/><circle cx="12" cy="12" r="8.3" fill="#079883" stroke="none"/><path d="M8.3 12.1l2.5 2.5 5-5.2" stroke="white" stroke-width="1.55"/>"##,
]
for (name, body) in icons {
    var colors = ["": "#546774"]
    if ["lock", "pack", "extract", "shield"].contains(name) {
        colors["-active"] = "#007f70"
        colors["-primary"] = "#ffffff"
    }
    if name == "directory" { colors["-primary"] = "#ffffff" }
    for (suffix, color) in colors {
        let svg = """
        <svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" viewBox="0 0 24 24">
        <g fill="none" stroke="\(color)" stroke-width="1.85" stroke-linecap="round" stroke-linejoin="round">
        \(body)</g></svg>
        """
        let size = name == "success" ? 240 : 60
        try write(NSImage(data: Data(svg.utf8))!, size, size, "art/" + name + suffix)
    }
}

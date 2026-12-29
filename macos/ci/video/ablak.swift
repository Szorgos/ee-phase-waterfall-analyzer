// CI: egy folyamat legnagyobb látható ablaka, a `screencapture -l` számára.    ablak <pid>
// Kimenet: azonosító szélesség magasság képernyőszélesség képernyőmagasság (pontban); 1-es kód: nincs ilyen ablak.
// Engedély nem kell hozzá: az ablak címét és tartalmát nem kérdezi le.
import CoreGraphics
import Foundation

guard CommandLine.arguments.count > 1, let pid = Int(CommandLine.arguments[1]) else { exit(2) }
let options: CGWindowListOption = [.optionOnScreenOnly, .excludeDesktopElements]
let list = CGWindowListCopyWindowInfo(options, kCGNullWindowID) as? [[String: Any]] ?? []
var best: (id: Int, size: CGSize)?
for window in list {
    guard let owner = window[kCGWindowOwnerPID as String] as? Int, owner == pid,
          let id = window[kCGWindowNumber as String] as? Int,
          let dict = window[kCGWindowBounds as String] as? NSDictionary,
          let bounds = CGRect(dictionaryRepresentation: dict as CFDictionary) else { continue }
    if let b = best, b.size.width * b.size.height >= bounds.width * bounds.height { continue }
    best = (id, bounds.size)
}
guard let found = best else { exit(1) }
let screen = CGDisplayBounds(CGMainDisplayID())
print(found.id, Int(found.size.width), Int(found.size.height), Int(screen.width), Int(screen.height))

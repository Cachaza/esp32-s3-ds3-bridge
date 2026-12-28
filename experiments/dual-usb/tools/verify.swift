// SPDX-License-Identifier: AGPL-3.0-or-later
// Watch the dual USB test through raw HID and Apple's Game Controller API.
// Usage: verify [seconds] [--one | --four] [--gc-only]   or   verify --self-test
import Foundation
import GameController
import IOKit.hid

let product = "S3 Dual Pad Test"

// Pad 1 moves left X with L1. Pad 2 moves right X with R1.
func signature(leftX: Float, rightX: Float, leftY: Float, rightY: Float, l1: Bool, r1: Bool) -> Set<Int> {
    var pads = Set<Int>()
    if abs(leftX) > 0.5 && l1 { pads.insert(1) }
    if abs(rightX) > 0.5 && r1 { pads.insert(2) }
    if abs(leftY) > 0.5 && l1 { pads.insert(3) }
    if abs(rightY) > 0.5 && r1 { pads.insert(4) }
    return pads
}

func rawSignature(_ r: [UInt8]) -> Set<Int> {
    guard r.count >= 10, r[0] == 1 else { return [] }
    func axis(_ v: UInt8) -> Float { (Float(v) - 127.5) / 127.5 }
    return signature(leftX: axis(r[1]), rightX: axis(r[3]), leftY: axis(r[2]), rightY: axis(r[4]), l1: r[6] & 1 != 0, r1: r[6] & 2 != 0)
}

struct Evidence {
    var expected = 2
    var interfaces = 0            // most HID interfaces present at once
    var raw = [Set<Int>]()        // pads seen on each HID interface
    var controllers = [Set<Int>]() // pads seen on each GCController
    var together = false          // all pads active on different GCControllers at once
}

func verdict(_ e: Evidence) -> (ok: Bool, text: String) {
    let moving = e.controllers.filter { !$0.isEmpty }
    if e.interfaces == 0 { return (false, "NO DEVICE: the test interfaces never appeared") }
    if moving.contains(where: { $0.count > 1 }) {
        return (false, "MERGED: one GCController received both pads")
    }
    if moving.isEmpty {
        return e.raw.contains(where: { !$0.isEmpty })
            ? (false, "RAW ONLY: HID input arrived, but no GCController showed it")
            : (false, "NO PATTERN: no test input seen, so this run cannot settle the question")
    }
    if e.interfaces != e.expected {
        return (false, "INTERFACES: expected \(e.expected) interfaces, saw \(e.interfaces)")
    }
    if e.expected == 1 {
        return moving == [[1]] ? (true, "CONTROL OK: one interface, one GCController")
                               : (false, "UNEXPECTED: one interface with other input")
    }
    let pads = moving.reduce(Set<Int>()) { $0.union($1) }
    if pads.count == 1 { return (false, "ONE ONLY: GCController showed only pad \(pads.first!)") }
    if moving.count > e.expected { return (false, "DUPLICATED: a pad appeared on several GCControllers") }
    guard pads == Set(1...e.expected) && e.together else {
        return (false, "PARTIAL: missing simultaneous input, saw pads \(pads.sorted())")
    }
    return (true, "PASS: \(e.expected) GCControllers with independent, simultaneous input")
}

func selfTest() {
    var r = [UInt8](repeating: 0, count: 64)
    r[0] = 1
    for i in 1...4 { r[i] = 128 }
    precondition(rawSignature(r).isEmpty)
    r[1] = 224; r[6] = 1
    precondition(rawSignature(r) == [1])
    r[3] = 32; r[6] = 3
    precondition(rawSignature(r) == [1, 2])
    r[2] = 224; r[4] = 32
    precondition(rawSignature(r) == [1,2,3,4])
    r[0] = 5
    precondition(rawSignature(r).isEmpty)
    func expect(_ start: String, _ ok: Bool, _ e: Evidence) {
        let v = verdict(e)
        precondition(v.ok == ok && v.text.hasPrefix(start), v.text)
    }
    let raw: [Set<Int>] = [[1], [2]]
    expect("NO DEVICE", false, Evidence())
    expect("NO PATTERN", false, Evidence(interfaces: 2, raw: [[], []], controllers: [[], []]))
    expect("RAW ONLY", false, Evidence(interfaces: 2, raw: raw))
    expect("ONE ONLY", false, Evidence(interfaces: 2, raw: raw, controllers: [[1]]))
    expect("ONE ONLY", false, Evidence(interfaces: 2, raw: raw, controllers: [[2], []]))
    expect("MERGED", false, Evidence(interfaces: 2, raw: raw, controllers: [[1, 2]]))
    expect("DUPLICATED", false, Evidence(interfaces: 2, raw: raw, controllers: [[1], [2], [2]], together: true))
    expect("PARTIAL", false, Evidence(interfaces: 2, raw: raw, controllers: [[1], [2]]))
    expect("PASS", true, Evidence(interfaces: 2, raw: raw, controllers: [[1], [2], []], together: true))
    expect("INTERFACES", false, Evidence(interfaces: 1, raw: [[1]], controllers: [[1]]))
    expect("CONTROL OK", true, Evidence(expected: 1, interfaces: 1, raw: [[1]], controllers: [[1]]))
    expect("PASS", true, Evidence(expected: 4, interfaces: 4, controllers: [[4],[3],[1],[2]], together: true))
    expect("PARTIAL", false, Evidence(expected: 4, interfaces: 4, controllers: [[1],[2],[3]]))
    print("PASS verifier report decoding and verdicts (no device opened)")
}

let arguments = Array(CommandLine.arguments.dropFirst())
if arguments == ["--self-test"] { selfTest(); exit(0) }
let gcOnly = arguments.contains("--gc-only")
let seconds = arguments.compactMap(Double.init).first ?? 60
guard !(arguments.contains("--one") && arguments.contains("--four")),
      arguments.allSatisfy({ $0 == "--four" || $0 == "--gc-only" || $0 == "--one" || Double($0) != nil }) else {
    print("Usage: verify [seconds] [--one | --four] [--gc-only] | --self-test")
    exit(2)
}

setvbuf(stdout, nil, _IOLBF, 0)
let start = ProcessInfo.processInfo.systemUptime
func log(_ s: String) { print(String(format: "%7.3f ", ProcessInfo.processInfo.systemUptime - start) + s) }

final class Interface {
    let name: String
    var pads = Set<Int>()
    init(_ name: String) { self.name = name }
}
var interfaces = [IOHIDDevice: Interface]()
var present = Set<IOHIDDevice>()
var evidence = Evidence(expected: arguments.contains("--one") ? 1 : arguments.contains("--four") ? 4 : 2)
// Start the verifier before arming the firmware. An unrelated pad that was
// already connected can never supply either half of a successful test.
let baseline = GCController.controllers()

let manager = IOHIDManagerCreate(kCFAllocatorDefault, IOOptionBits(kIOHIDOptionsTypeNone))
IOHIDManagerSetDeviceMatching(manager, [kIOHIDVendorIDKey: 0x054c, kIOHIDProductIDKey: 0x09cc,
                                        kIOHIDProductKey: product] as CFDictionary)
IOHIDManagerRegisterDeviceMatchingCallback(manager, { _, _, _, device in
    let service = IOHIDDeviceGetService(device)
    let number = IORegistryEntrySearchCFProperty(service, kIOServicePlane, "bInterfaceNumber" as CFString, nil,
        IOOptionBits(kIORegistryIterateRecursively | kIORegistryIterateParents)) as? Int
    let name = "interface \(number.map(String.init) ?? "?")"
    interfaces[device] = Interface(name)
    present.insert(device)
    evidence.interfaces = max(evidence.interfaces, present.count)
    log("HID added \(name), \(present.count) present")
}, nil)
IOHIDManagerRegisterDeviceRemovalCallback(manager, { _, _, _, device in
    present.remove(device)
    log("HID removed \(interfaces[device]?.name ?? "?")")
}, nil)
IOHIDManagerScheduleWithRunLoop(manager, CFRunLoopGetMain(), CFRunLoopMode.defaultMode.rawValue)
if !gcOnly {
    // Shared access. Shows whether reports reach macOS even if GC ignores them.
    IOHIDManagerRegisterInputReportCallback(manager, { _, _, sender, _, _, report, length in
        guard let sender else { return }
        let device = Unmanaged<IOHIDDevice>.fromOpaque(sender).takeUnretainedValue()
        guard let i = interfaces[device] else { return }
        let new = rawSignature(Array(UnsafeBufferPointer(start: report, count: length))).subtracting(i.pads)
        if !new.isEmpty { i.pads.formUnion(new); log("HID \(i.name) shows pad \(new.sorted())") }
    }, nil)
    let result = IOHIDManagerOpen(manager, IOOptionBits(kIOHIDOptionsTypeNone))
    if result != kIOReturnSuccess { log(String(format: "Raw HID unavailable (0x%08x), continuing with GC", result)) }
}

GCController.shouldMonitorBackgroundEvents = true
final class Seen {
    let controller: GCController
    var pads = Set<Int>()
    init(_ c: GCController) { controller = c }
}
var seen = [Seen]()
while ProcessInfo.processInfo.systemUptime - start < seconds {
    RunLoop.main.run(until: Date().addingTimeInterval(1.0 / 120))
    var active = [Set<Int>]()
    let current = GCController.controllers()
    for c in current where !present.isEmpty && c.vendorName == product && !baseline.contains(where: { $0 === c }) {
        let s: Seen
        if let old = seen.first(where: { $0.controller === c }) { s = old } else {
            s = Seen(c)
            seen.append(s)
            log("GC \(seen.count) added: \(c.vendorName ?? "?") category=\(c.productCategory) extended=\(c.extendedGamepad != nil), \(current.count) present")
        }
        guard let g = c.extendedGamepad else { continue }
        let now = signature(leftX: g.leftThumbstick.xAxis.value, rightX: g.rightThumbstick.xAxis.value,
                            leftY: g.leftThumbstick.yAxis.value, rightY: g.rightThumbstick.yAxis.value,
                            l1: g.leftShoulder.isPressed, r1: g.rightShoulder.isPressed)
        let new = now.subtracting(s.pads)
        if !new.isEmpty {
            s.pads.formUnion(new)
            log("GC \(seen.firstIndex { $0 === s }! + 1) shows pad \(new.sorted())")
        }
        if !now.isEmpty { active.append(now) }
    }
    if !evidence.together && (1...evidence.expected).allSatisfy({ active.contains([$0]) }) {
        evidence.together = true
        log("GC all pads active on separate controllers")
    }
}
evidence.raw = interfaces.values.map(\.pads)
evidence.controllers = seen.map(\.pads)
let v = verdict(evidence)
log("HID interfaces at once: \(evidence.interfaces). GCControllers seen: \(seen.count), matching the test board.")
log(v.text)
exit(v.ok ? 0 : 1)

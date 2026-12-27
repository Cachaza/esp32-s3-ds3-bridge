// Exercise the same public Game Controller API a native game uses.
import Foundation
import GameController

GCController.shouldMonitorBackgroundEvents = true
let start = ProcessInfo.processInfo.systemUptime
func elapsed() -> Double { ProcessInfo.processInfo.systemUptime - start }
func log(_ text: String) {
    print(String(format: "%.3f ", elapsed()) + text)
    fflush(stdout)
}
func state(_ g: GCExtendedGamepad) -> [Float] {
    [g.leftThumbstick.xAxis.value, g.leftThumbstick.yAxis.value,
     g.rightThumbstick.xAxis.value, g.rightThumbstick.yAxis.value,
     g.leftTrigger.value, g.rightTrigger.value,
     g.dpad.xAxis.value, g.dpad.yAxis.value,
     g.buttonA.value, g.buttonB.value, g.buttonX.value, g.buttonY.value,
     g.leftShoulder.value, g.rightShoulder.value,
     g.buttonOptions?.value ?? 0, g.buttonMenu.value,
     g.leftThumbstickButton?.value ?? 0, g.rightThumbstickButton?.value ?? 0,
     g.buttonHome?.value ?? 0]
}
var last = [Float]()
var observed: GCController?
let timeout = CommandLine.arguments.dropFirst().first.flatMap(Double.init) ?? 15
log("fields LX LY RX RY L2 R2 DX DY A B X Y L1 R1 Select Start L3 R3 Home")
while elapsed() < timeout {
    // Poll a little faster than a 60 Hz game to see each ~45 Hz wireless update.
    RunLoop.main.run(until: Date().addingTimeInterval(1.0/120))
    let controllers = GCController.controllers()
    if let current = observed, !controllers.contains(current) {
        log("disconnected")
        break
    }
    guard let c = controllers.first(where: { $0.vendorName == "S3 DualShock 3 Bridge" }) else { continue }
    if observed == nil {
        observed = c
        log("connected \(c.vendorName ?? "?") category=\(c.productCategory) extended=\(c.extendedGamepad != nil)")
    }
    guard let g = c.extendedGamepad else { continue }
    let input = state(g)
    if input != last {
        log("input " + input.map { String(format:"%.3f",$0) }.joined(separator:" "))
        last = input
    }
}
if observed == nil { log("No GCController during observation") }

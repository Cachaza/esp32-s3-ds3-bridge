// Use Apple's public APIs on this bridge only. Run with --rumble for two
// short, separate handle effects, otherwise only observe motion.
import Foundation
import CoreHaptics
import GameController

GCController.shouldMonitorBackgroundEvents = true
func log(_ s: String) { print(s); fflush(stdout) }
let start = ProcessInfo.processInfo.systemUptime
var found: GCController?
var engines = [CHHapticEngine]()
var players = [CHHapticPatternPlayer]()
var next = 0
var began = 0.0
let handles: [GCHapticsLocality] = [.leftHandle, .rightHandle]
var last = ""
while ProcessInfo.processInfo.systemUptime - start < 180 {
    RunLoop.main.run(until: Date().addingTimeInterval(0.02))
    guard let c=GCController.controllers().first(where: {$0.vendorName == "S3 DualShock 3 Bridge"}) else {
        if found != nil { log("disconnected"); break }
        continue
    }
    let now=ProcessInfo.processInfo.systemUptime
    if found == nil {
        found=c
        began=now
        log("attached extended=\(c.extendedGamepad != nil) motion=\(c.motion != nil) haptics=\(c.haptics != nil)")
        if let m=c.motion, m.sensorsRequireManualActivation { m.sensorsActive=true }
    }
    if CommandLine.arguments.contains("--rumble"), next<2, now-began>Double(2+2*next) {
        let handle=handles[next]
        next+=1
        guard let h=c.haptics, let engine=h.createEngine(withLocality:handle) else {
            log("No engine for \(handle)")
            continue
        }
        do {
            try engine.start()
            let event=CHHapticEvent(eventType:.hapticContinuous,parameters:[
                CHHapticEventParameter(parameterID:.hapticIntensity,value:0.7),
                CHHapticEventParameter(parameterID:.hapticSharpness,value:next==1 ? 0 : 1)
            ],relativeTime:0,duration:0.35)
            let pattern=try CHHapticPattern(events:[event],parameters:[])
            let player=try engine.makePlayer(with:pattern)
            try player.start(atTime:CHHapticTimeImmediate)
            engines.append(engine)
            players.append(player)
            log("started \(handle)")
        } catch { log("haptic error \(error)") }
    }
    if let m=c.motion {
        let a=m.acceleration, r=m.rotationRate
        let text=String(format:"motion %.3f %.3f %.3f %.3f %.3f %.3f",a.x,a.y,a.z,r.x,r.y,r.z)
        if last != text { log(text); last=text }
    }
}

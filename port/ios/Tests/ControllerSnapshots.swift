// SPDX-License-Identifier: GPL-2.0-or-later
import GameController
import Foundation

@main
struct ControllerSnapshots {
    @MainActor static func main() {
        // Names describe the exposed profiles, not physical USB or Bluetooth tests.
        let profiles = ["Lossless XInput", "Mayflash PC", "Nintendo Switch Pro", "DualShock 4", "Generic"]
        let pads = profiles.map { _ in GCController.withExtendedGamepad() }
        var list = [(String, GCController)]()
        let input = Controllers(storage: nil) { list }
        input.setActive(true)
        defer { input.setActive(false) }
        let masks: [UInt16] = [256,512,1024,2048,16,4096,64,32,8,4,1,2,0]
        for (name,pad) in zip(profiles,pads) {
            list = [(name,pad)]
            input.refresh()
            input.move(name,to:0)
            let p = pad.extendedGamepad!
            let keys = [p.buttonA,p.buttonB,p.buttonX,p.buttonY,p.rightShoulder,p.buttonMenu,
                        p.leftTrigger,p.rightTrigger,p.dpad.up,p.dpad.down,p.dpad.left,p.dpad.right,p.leftShoulder]
            for (index,button) in keys.enumerated() {
                let axes: [(Float,Float)] = [(0,1),(0,-1),(-1,0),(1,0)]
                if (8...11).contains(index) {
                    let (x,y) = axes[index-8]
                    p.dpad.setValueForXAxis(x,yAxis:y)
                } else { button.setValue(1) }
                input.refresh()
                let mapped = mu_ios_read_port(0)
                precondition(mapped.err == 0 && mapped.button == masks[index], "button \(index) on \(name), got \(mapped.button)")
                if index == 12 { precondition(mapped.trigger_r == 89) }
                p.dpad.setValueForXAxis(0,yAxis:0)
                button.setValue(0)
                input.refresh()
                precondition(mu_ios_read_port(0).button == 0)
            }
            p.leftTrigger.setValue(0.5)
            p.rightTrigger.setValue(0.9)
            p.leftThumbstick.setValueForXAxis(1,yAxis:0)
            p.rightThumbstick.setValueForXAxis(0,yAxis:-1)
            input.refresh()
            let raw = mu_ios_read_port(0)
            precondition(raw.trigger_l == 128 && raw.trigger_r >= 229 && raw.button == 32)
            precondition(raw.stick_x == 80 && raw.sub_y == -80)
            var profile = Profile()
            profile.assign(.a,to:.z)
            profile.swapSticks = true
            p.buttonA.setValue(1)
            input.update(name,profile)
            let remap = mu_ios_read_port(0)
            precondition(remap.button == 48 && remap.stick_y == -80 && remap.sub_x == 80)
            input.setActive(false)
            precondition(mu_ios_read_port(0).err == -1 && mu_ios_read_port(0).button == 0)
            input.setActive(true)
            precondition(mu_ios_read_port(0).button == 48)
            list = []
            input.refresh()
            precondition(mu_ios_read_port(0).button == 0 && !input.samples.keys.contains(name))
            print("PASS  \(name) virtual extended profile, buttons, partial triggers, sticks, swap, rebind, suspend and removal")
        }
        let quad = (0..<4).map { _ in GCController.withExtendedGamepad() }
        list = quad.map { ("Adapter port",$0) }
        input.refresh()
        let buttons = [quad[0].extendedGamepad!.buttonA,quad[1].extendedGamepad!.buttonB,
                       quad[2].extendedGamepad!.buttonX,quad[3].extendedGamepad!.buttonY]
        for i in 0..<4 {
            buttons[i].setValue(1)
            input.move(i == 0 ? "Adapter port" : "Adapter port \(i+1)",to:i)
        }
        input.refresh()
        for i in 0..<4 { precondition(mu_ios_read_port(Int32(i)).button == masks[i]) }
        list.remove(at:1)
        input.refresh()
        precondition(mu_ios_read_port(1).button == 0)
        list.append(("Adapter port",quad[1]))
        input.refresh()
        for i in 0..<4 { precondition(mu_ios_read_port(Int32(i)).button == masks[i]) }
        input.move(Seats.touch,to:2)
        input.changeTouch { $0[.start]=1; $0[.a]=1; $0.cy=1 }
        precondition(mu_ios_read_port(2).button == 4352 && mu_ios_read_port(2).sub_y == 80)
        input.releaseTouch()
        precondition(mu_ios_read_port(2).button == 0 && mu_ios_read_port(2).sub_y == 0)
        print("PASS  four simultaneous identical devices, hot-plug, reconnect, mixed touch and physical profiles")
        let micro = GCController.withMicroGamepad()
        list = [("Micro",micro)]
        input.refresh()
        input.move("Micro",to:0)
        micro.microGamepad!.buttonA.setValue(1)
        micro.microGamepad!.buttonX.setValue(1)
        micro.microGamepad!.dpad.setValueForXAxis(-1,yAxis:0)
        input.refresh()
        precondition(mu_ios_read_port(0).button == 1280 && mu_ios_read_port(0).stick_x == -80)
        print("PASS  micro gamepad")
    }
}

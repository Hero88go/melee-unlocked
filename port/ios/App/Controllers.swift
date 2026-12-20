// SPDX-License-Identifier: GPL-2.0-or-later
import GameController
import SwiftUI
import UIKit

struct TouchLayout: Codable {
    struct Position: Codable { var x: Double, y: Double }
    var positions: [String: Position] = [:]
    var opacity = 0.86
    var scale = 1.0
}

@MainActor
final class Controllers: NSObject, ObservableObject {
    @Published private(set) var seats = Seats()
    @Published private(set) var devices = [String: GCController]()
    @Published private(set) var samples = [String: Sample]()
    @Published var layout: TouchLayout {
        didSet { save(layout, "touch.layout") }
    }
    @Published private var profiles = [String: Profile]()
    private var reservations = [String: Int]()
    private var active = false
    private var display: CADisplayLink?
    private(set) var touch = Sample()

    private let discover: () -> [(String, GCController)]
    private let storage: UserDefaults?
    override convenience init() {
        self.init(storage: .standard) {
            GCController.controllers().map { ($0.vendorName ?? $0.productCategory, $0) }
        }
    }
    init(storage: UserDefaults?, discover: @escaping () -> [(String, GCController)]) {
        self.discover = discover
        self.storage = storage
        func load<T: Decodable>(_ key: String) -> T? {
            guard let data = storage?.data(forKey: key) else { return nil }
            return try? JSONDecoder().decode(T.self, from: data)
        }
        layout = load("touch.layout") ?? TouchLayout()
        super.init()
        profiles = load("input.profiles") ?? [:]
        profiles = profiles.filter { $0.value.targets.count == Action.buttons.count }
        reservations = load("input.ports") ?? [:]
        let nc = NotificationCenter.default
        for name in [Notification.Name.GCControllerDidConnect, .GCControllerDidDisconnect] {
            nc.addObserver(self, selector: #selector(refresh), name: name, object: nil)
        }
        refresh()
    }
    private func save<T: Encodable>(_ value: T, _ key: String) {
        if let data = try? JSONEncoder().encode(value) { storage?.set(data, forKey: key) }
    }
    var ids: [String] { [Seats.touch] + devices.keys.sorted() }
    func title(_ id: String) -> String { id == Seats.touch ? "Touch" : id }
    func inputName(_ source: Action, on id: String) -> String? {
        guard let p = devices[id]?.extendedGamepad else { return nil }
        let button: GCControllerButtonInput
        switch source {
        case .a: button = p.buttonA
        case .b: button = p.buttonB
        case .x: button = p.buttonX
        case .y: button = p.buttonY
        case .start: button = p.buttonMenu
        case .l: button = p.leftTrigger
        case .r: button = p.rightTrigger
        case .z: button = p.rightShoulder
        case .light: button = p.leftShoulder
        default: return nil
        }
        return button.localizedName
    }
    func profile(_ id: String) -> Profile { profiles[id] ?? Profile() }
    func update(_ id: String, _ p: Profile) {
        profiles[id] = p
        save(profiles, "input.profiles")
        poll()
    }
    func move(_ id: String?, to index: Int) {
        seats.move(id, to: index)
        reservations = reservations.filter { !ids.contains($0.key) }
        for (port, source) in seats.ids.enumerated() {
            if let source { reservations[source] = port }
        }
        save(reservations, "input.ports")
        releaseTouch()
        syncLEDs()
    }
    private func syncLEDs() {
        for (key, device) in devices {
            device.playerIndex = seats.ids.firstIndex(of: key).flatMap { GCControllerPlayerIndex(rawValue: $0) } ?? .indexUnset
        }
    }
    @objc func refresh() {
        let pads = discover().filter { $0.1.extendedGamepad != nil || $0.1.microGamepad != nil }
        for (id, pad) in devices where !pads.contains(where: { $0.1 === pad }) {
            devices.removeValue(forKey: id)
            seats.disconnect(id)
        }
        if devices.isEmpty && !seats.ids.contains(Seats.touch) {
            seats.connect(Seats.touch, preferred: reservations[Seats.touch])
        }
        if let port = reservations[Seats.touch], !devices.keys.contains(where: { reservations[$0] == port }) {
            seats.move(Seats.touch, to: port)
        }
        for (base,pad) in pads where !devices.values.contains(where: { $0 === pad }) {
            var id = base, n = 1
            while devices[id] != nil || id == Seats.touch {
                n += 1
                id = "\(base) \(n)"
            }
            devices[id] = pad
            if let port = reservations[id], seats.ids.indices.contains(port), seats.ids[port] == Seats.touch {
                seats.disconnect(Seats.touch)
                seats.connect(id, preferred: port)
                if seats.ids.contains(nil) { seats.connect(Seats.touch, preferred: reservations[Seats.touch]) }
            } else {
                seats.connect(id, preferred: reservations[id])
            }
        }
        syncLEDs()
        poll()
    }
    func setActive(_ value: Bool) {
        active = value
        display?.invalidate()
        display = nil
        touch = Sample()
        if active {
            refresh()
            let link = CADisplayLink(target: self, selector: #selector(poll))
            link.preferredFrameRateRange = CAFrameRateRange(minimum: 60, maximum: 120, preferred: 120)
            link.add(to: .main, forMode: .common)
            display = link
        }
        poll()
    }
    func changeTouch(_ change: (inout Sample) -> Void) {
        change(&touch)
        poll()
    }
    func releaseTouch() { changeTouch { $0 = Sample() } }
    @objc private func poll() {
        var raw = [String: Sample]()
        if active {
            raw[Seats.touch] = touch
            for (id,pad) in devices { raw[id] = read(pad) }
        }
        let pads: [MuPadStatus] = seats.ids.map { id in
            guard let id, let input = raw[id] else {
                var missing = MuPadStatus()
                missing.err = -1
                return missing
            }
            return profile(id).translate(input)
        }
        pads.withUnsafeBufferPointer { mu_ios_publish($0.baseAddress) }
        if raw != samples { samples = raw }
    }
    private func read(_ pad: GCController) -> Sample {
        var s = Sample()
        if let p = pad.extendedGamepad {
            s.x = p.leftThumbstick.xAxis.value
            s.y = p.leftThumbstick.yAxis.value
            s.cx = p.rightThumbstick.xAxis.value
            s.cy = p.rightThumbstick.yAxis.value
            s[.a] = p.buttonA.value
            s[.b] = p.buttonB.value
            s[.x] = p.buttonX.value
            s[.y] = p.buttonY.value
            s[.l] = p.leftTrigger.value
            s[.r] = p.rightTrigger.value
            s[.z] = p.rightShoulder.value
            s[.light] = p.leftShoulder.value
            s[.start] = p.buttonMenu.value
            s[.up] = p.dpad.up.value
            s[.down] = p.dpad.down.value
            s[.left] = p.dpad.left.value
            s[.right] = p.dpad.right.value
        } else if let p = pad.microGamepad {
            s.x = p.dpad.xAxis.value
            s.y = p.dpad.yAxis.value
            s[.a] = p.buttonA.value
            s[.x] = p.buttonX.value
            s[.start] = p.buttonMenu.value
        }
        return s
    }
}

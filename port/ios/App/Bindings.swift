// SPDX-License-Identifier: GPL-2.0-or-later
import Foundation

// Keep the first twelve indices aligned with host::BindAction.
enum Action: Int, Codable, CaseIterable, Identifiable {
    case a, b, x, y, z, start, l, r, up, down, left, right, light, none
    var id: Int { rawValue }
    var title: String {
        ["A","B","X","Y","Z","Start","L","R","↑","↓","←","→","Light","Off"][rawValue]
    }
    static let buttons = Array(allCases.dropLast())
}
struct Sample: Equatable {
    var x: Float = 0, y: Float = 0, cx: Float = 0, cy: Float = 0
    var pressure = [Float](repeating: 0, count: Action.buttons.count)
    subscript(_ button: Action) -> Float {
        get { button == .none ? 0 : pressure[button.id] }
        set { if button != .none { pressure[button.id] = newValue } }
    }
}
struct Profile: Codable, Equatable {
    var targets = Action.buttons
    var deadzone: Float = 0.12
    var click: Float = 0.85
    var swapSticks = false

    mutating func assign(_ source: Action, to target: Action) {
        guard source != .none else { return }
        if target != .none, let old = targets.firstIndex(of: target) {
            targets[old] = targets[source.id]
        }
        targets[source.id] = target
    }

    func translate(_ input: Sample) -> MuPadStatus {
        var bits: UInt32 = 0
        var left: Float = 0, right: Float = 0
        for source in Action.buttons {
            let value = input[source]
            guard value > 0 else { continue }
            let target = targets[source.id]
            switch target {
            case .none: continue
            case .light: right = max(right, 0.35); continue
            case .l: left = max(left, value)
            case .r: right = max(right, value)
            default: break
            }
            if value >= ((target == .l || target == .r) ? click : 0.5) {
                bits |= 1 << target.id
            }
        }
        return mu_ios_pad(bits, swapSticks ? input.cx : input.x, swapSticks ? input.cy : input.y,
                          swapSticks ? input.x : input.cx, swapSticks ? input.y : input.cy,
                          left, right, deadzone)
    }
}
struct Seats {
    static let touch = "touch"
    private(set) var ids: [String?] = [touch, nil, nil, nil]
    mutating func move(_ id: String?, to index: Int) {
        guard ids.indices.contains(index) else { return }
        if let id, let from = ids.firstIndex(of: id) { ids.swapAt(from, index) }
        else { ids[index] = id }
    }
    mutating func connect(_ id: String, preferred: Int? = nil) {
        guard !ids.contains(id) else { return }
        if let p = preferred, ids.indices.contains(p), ids[p] == nil { ids[p] = id }
        else if let free = ids.firstIndex(of: nil) { ids[free] = id }
        else if let touch = ids.firstIndex(of: Self.touch) { ids[touch] = id }
    }
    mutating func disconnect(_ id: String) {
        if let i = ids.firstIndex(of: id) { ids[i] = nil }
    }
}

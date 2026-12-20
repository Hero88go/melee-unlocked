// SPDX-License-Identifier: GPL-2.0-or-later
import SwiftUI

private struct Control: Identifiable {
    let id: String
    let action: Action?
    let x, y, diameter: CGFloat
    init(_ button: Action, _ x: CGFloat, _ y: CGFloat, _ size: CGFloat = 0.16) {
        id = button.title; action = button; self.x = x; self.y = y; diameter = size
    }
    init(stick: String, _ x: CGFloat, _ y: CGFloat) {
        id = stick; action = nil; self.x = x; self.y = y; diameter = 0.32
    }
    static let all: [Control] = [
        Control(.l,0.08,0.13), Control(.light,0.21,0.13,0.17), Control(.start,0.50,0.13),
        Control(.z,0.79,0.13), Control(.r,0.92,0.13),
        Control(stick:"Main",0.13,0.51), Control(stick:"C",0.62,0.76),
        Control(.up,0.31,0.55,0.14), Control(.down,0.31,0.86,0.14),
        Control(.left,0.235,0.705,0.14), Control(.right,0.385,0.705,0.14),
        Control(.a,0.85,0.58,0.25), Control(.b,0.80,0.82),
        Control(.x,0.95,0.48), Control(.y,0.84,0.325)
    ]
    var color: Color {
        switch action {
        case .a: return Color(red:0.15,green:0.82,blue:0.55)
        case .b: return .coral
        case .z: return .purple
        case nil: return id == "C" ? .yellow : .white
        default: return .mist
        }
    }
}

private struct TouchKey: View {
    @EnvironmentObject private var pads: Controllers
    let key: Control
    let size: CGSize
    let editing: Bool
    @GestureState private var finger: DragGesture.Value?
    private var diameter: CGFloat {
        max(40, min(size.width/2, size.height) * key.diameter * pads.layout.scale)
    }
    private func clamped(_ x: CGFloat, _ y: CGFloat) -> CGPoint {
        let r = diameter/2
        return CGPoint(x: min(max(r,x),max(r,size.width-r)), y:min(max(r,y),max(r,size.height-r)))
    }
    private var origin: CGPoint {
        let pos = pads.layout.positions[key.id]
        return clamped((pos?.x ?? key.x)*size.width,(pos?.y ?? key.y)*size.height)
    }
    private var location: CGPoint {
        guard editing, let drag = finger else { return origin }
        return clamped(origin.x+drag.translation.width,origin.y+drag.translation.height)
    }
    private var axis: CGPoint {
        guard let drag = finger, !editing else { return .zero }
        let dx = (drag.location.x-origin.x)/(diameter*0.38)
        let dy = (drag.location.y-origin.y)/(diameter*0.38)
        let scale = max(1,hypot(dx,dy))
        return CGPoint(x:dx/scale,y:dy/scale)
    }
    private func publish() {
        guard !editing else { return }
        let point = axis, down = finger != nil
        pads.changeTouch { sample in
            if let a = key.action { sample[a] = down ? 1 : 0 }
            else if key.id == "Main" { sample.x = Float(point.x); sample.y = -Float(point.y) }
            else { sample.cx = Float(point.x); sample.cy = -Float(point.y) }
        }
    }
    var body: some View {
        let pressed = finger != nil && !editing
        ZStack {
            Circle().fill(LinearGradient(colors:[key.color.opacity(pressed ? 1 : 0.38),key.color.opacity(pressed ? 0.86 : 0.12)],startPoint:.top,endPoint:.bottom))
            Circle().stroke(key.color.opacity(0.8),style: StrokeStyle(lineWidth: 2, dash:editing ? [5,4] : []))
            if let a = key.action {
                let target = pads.profile(Seats.touch).targets[a.id]
                Text(target.title).font(.system(size:diameter*0.38,weight:.bold,design:.rounded))
                    .lineLimit(1).minimumScaleFactor(0.5).padding(5).foregroundColor(pressed ? .ink : .white)
            } else {
                Circle().fill(key.color).frame(width:diameter*0.47,height:diameter*0.47)
                    .overlay(Text(key.id == "C" ? "C" : "").bold().foregroundColor(.ink))
                    .offset(x:axis.x*diameter*0.28,y:axis.y*diameter*0.28)
            }
        }
        .frame(width:diameter,height:diameter).contentShape(Circle())
        .accessibilityElement(children:.ignore).accessibilityLabel(key.id).accessibilityIdentifier("key." + key.id)
        .gesture(DragGesture(minimumDistance:0,coordinateSpace:.named("deck"))
            .updating($finger) { value,state,_ in state = value }
            .onEnded { drag in
                guard editing, size.width > 0, size.height > 0 else { return }
                let point = clamped(origin.x+drag.translation.width,origin.y+drag.translation.height)
                pads.layout.positions[key.id] = .init(x:point.x/size.width,y:point.y/size.height)
            })
        .onChange(of:finger) { _ in publish() }
        .position(location)
    }
}

struct TouchDeck: View {
    @EnvironmentObject private var pads: Controllers
    @Environment(\.dismiss) private var dismiss
    @Environment(\.verticalSizeClass) private var height
    @State private var editing = false
    @State private var selected = 0
    @State private var previous = ""
    private var assigned: Bool { pads.seats.ids.contains(Seats.touch) }
    var body: some View {
        VStack(spacing:4) {
            HStack {
                Button { dismiss() } label: {
                    Image(systemName:"xmark.circle.fill").font(.title2).frame(width:44,height:44)
                }.accessibilityLabel("Close")
                MobileLabel()
                Spacer()
                Button(editing ? "Done" : "Edit layout") { pads.releaseTouch(); editing.toggle() }
                    .frame(minHeight:44)
            }
            if editing {
                HStack {
                    Image(systemName:"arrow.up.left.and.arrow.down.right")
                    Slider(value:$pads.layout.scale,in:0.75...1.35).accessibilityLabel("Button size")
                    Image(systemName:"circle.lefthalf.filled")
                    Slider(value:$pads.layout.opacity,in:0.25...1).accessibilityLabel("Opacity")
                    Button("Reset") { pads.layout = TouchLayout() }
                }
            } else {
                HStack {
                    Picker("Port",selection:$selected) {
                        ForEach(0..<4,id:\.self) { i in Text("P\(i+1)").tag(i) }
                    }.pickerStyle(.segmented).frame(maxWidth:240)
                    if height == .compact { readings }
                }
                if height != .compact { readings }
            }
            if height != .compact {
                Spacer()
                Label(editing ? "Drag a control to move it" : "Rotate for a wider touch layout",systemImage:"rotate.right")
                    .foregroundColor(.mist).font(.subheadline)
            }
            if !assigned && !editing {
                Button("Assign touch to P\(selected+1)") { pads.move(Seats.touch,to:selected) }
            }
            GeometryReader { geo in
                ZStack {
                    if editing || assigned {
                        ForEach(Control.all) { key in
                            TouchKey(key:key,size:geo.size,editing:editing).opacity(pads.layout.opacity)
                        }
                    }
                }.frame(width:geo.size.width,height:geo.size.height).coordinateSpace(name:"deck")
            }
            if height != .compact { Spacer() }
        }
        .padding(.horizontal,12)
        .background(RadialGradient(colors:[Color.panel,Color.ink],center:.center,startRadius:0,endRadius:380)
            .ignoresSafeArea())
        .onAppear { selected = pads.seats.ids.firstIndex(of:Seats.touch) ?? 0 }
        .onChange(of: selected) { _ in previous = "" }
        .onChange(of: pads.seats.ids) { _ in previous = "" }
        .onDisappear { pads.releaseTouch() }
        .statusBarHidden()
        .persistentSystemOverlays(.hidden)
    }

    @ViewBuilder private var readings: some View {
        if let id = pads.seats.ids[selected], let raw = pads.samples[id] {
            let profile = pads.profile(id)
            let p = mu_ios_read_port(Int32(selected))
            let down = Action.buttons.compactMap { source in
                raw[source] > 0 && profile.targets[source.id] != .none ? profile.targets[source.id].title : nil
            }.joined(separator:" ")
            VStack(spacing:2) {
                let label = down.isEmpty ? (previous.isEmpty ? "—" : "Last \(previous)") : down
                Text("\(pads.title(id))   \(label)").foregroundColor(.foam).lineLimit(1)
                    .accessibilityIdentifier("pad.last")
                    .onChange(of:down) { if !$0.isEmpty { previous = $0 } }
                Text("X \(p.stick_x) Y \(p.stick_y)  C \(p.sub_x) \(p.sub_y)  L \(p.trigger_l) R \(p.trigger_r)")
                    .lineLimit(1).minimumScaleFactor(0.65)
            }.font(.system(.caption,design:.monospaced)).frame(maxWidth:.infinity)
        } else { Text("Port available").foregroundColor(.mist).frame(maxWidth:.infinity) }
    }
}

struct PlayControls: View {
    @EnvironmentObject private var pads: Controllers
    var body: some View {
        if pads.seats.ids.contains(Seats.touch) {
            GeometryReader { geo in
                ZStack {
                    ForEach(Control.all) { key in
                        TouchKey(key:key,size:geo.size,editing:false).opacity(pads.layout.opacity)
                    }
                }.frame(width:geo.size.width,height:geo.size.height).coordinateSpace(name:"deck")
            }
            .onDisappear { pads.releaseTouch() }
        }
    }
}

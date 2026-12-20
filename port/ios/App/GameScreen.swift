// SPDX-License-Identifier: GPL-2.0-or-later
import SwiftUI
import UIKit
import Metal
import AVFAudio

private final class GameSurface: UIView {
    override class var layerClass: AnyClass { CAMetalLayer.self }
}

private struct Display: UIViewRepresentable {
    let play: (CAMetalLayer) -> Void
    func makeUIView(context: Context) -> GameSurface {
        let view = GameSurface()
        let layer = view.layer as! CAMetalLayer
        layer.device = MTLCreateSystemDefaultDevice()
        layer.pixelFormat = .bgra8Unorm
        layer.drawableSize = CGSize(width:640,height:480)
        layer.maximumDrawableCount = 3
        layer.allowsNextDrawableTimeout = true
        play(layer)
        return view
    }
    func updateUIView(_ view: GameSurface, context: Context) {}
}

private enum GameLayout: String, CaseIterable {
    case automatic = "Auto", full = "Full screen", split = "Stacked"
}

// Keep one Metal layer alive as the window rotates or moves across displays.
private struct GameFrames {
    let video, controls: CGRect
    let header: Bool
    init(_ geo: GeometryProxy, mode: GameLayout, touch: Bool) {
        let w=geo.size.width, h=geo.size.height
        let bounds=CGRect(origin:.zero,size:geo.size)
        var upper=bounds, lower=bounds
        var separate=false
        if #available(iOS 27.1, *), mode != .full {
            for region in geo.reservedRegions(kind:.division,options:.includeInactive) {
                let fold=region.frame
                let m=region.margins
                if fold.width > fold.height && fold.midY > 140 && h-fold.midY > 140 && (touch || region.isActive) {
                    upper.size.height=max(0,fold.minY-max(8,m.top))
                    let y=min(h,fold.maxY+max(8,m.bottom))
                    lower=CGRect(x:0,y:y,width:w,height:h-y)
                    separate=true
                } else if region.isActive && mode == .automatic && fold.height > fold.width && fold.midX > 180 && w-fold.midX > 180 {
                    upper.size.width=max(0,fold.minX-max(8,m.leading))
                    let x=min(w,fold.maxX+max(8,m.trailing))
                    lower=CGRect(x:x,y:0,width:w-x,height:h)
                    separate=true
                }
            }
        }
        if !separate && (mode == .split || (mode == .automatic && touch && (h>w || h>=560))) {
            let y=mode == .automatic && h > 1.5*w ? min(h*0.55,w*0.75+51) : h*0.5
            upper.size.height=max(0,y-3)
            lower=CGRect(x:0,y:y+3,width:w,height:max(0,h-y-3))
            separate=true
        }
        header=separate && upper.height >= upper.width*0.75+48
        if header { upper.origin.y+=48; upper.size.height-=48 }
        let width=min(upper.width,upper.height*4/3)
        video=CGRect(x:upper.midX-width/2,y:upper.midY-width*0.375,width:width,height:width*0.75)
        controls=lower
    }
}

struct GameScreen: View {
    let iso: URL
    var replay: URL? = nil
    var direct: String? = nil
    var completed: ((Int32)->Void)? = nil
    @Environment(\.dismiss) private var dismiss
    @Environment(\.scenePhase) private var phase
    @EnvironmentObject private var pads: Controllers
    @State private var error: String?
    @State private var running = false
    @AppStorage("play.layout") private var layout = GameLayout.automatic
    @AppStorage("play.hideTouch") private var hideTouch = false
    @State private var menu = false
    @State private var quitting = false
    @State private var connected=false
    @State private var wasIdleDisabled = false

    private func begin(_ layer: CAMetalLayer) {
        guard layer.device != nil else { error = "Metal isn’t available on this device."; return }
        guard mu_ios_begin() != 0 else { error = "A previous game is still closing."; return }
        running = true
        wasIdleDisabled = UIApplication.shared.isIdleTimerDisabled
        UIApplication.shared.isIdleTimerDisabled = true
        #if !targetEnvironment(simulator)
        let audio = AVAudioSession.sharedInstance()
        try? audio.setCategory(.ambient, mode:.default)
        try? audio.setActive(true)
        #endif
        let path = iso.path
        let recording = replay?.path
        let card = iso.deletingLastPathComponent().appendingPathComponent("Card A").path
        let surface = Unmanaged.passRetained(layer)
        let thread = Thread {
            var outcome:Int32 = -1
            let result = mu_ios_run(path, card, recording, surface.toOpaque(),direct,&outcome).map { String(cString:$0) }
            let finalOutcome=outcome
            surface.release()
            DispatchQueue.main.async {
                running = false
                UIApplication.shared.isIdleTimerDisabled = wasIdleDisabled
                #if !targetEnvironment(simulator)
                try? audio.setActive(false,options:.notifyOthersOnDeactivation)
                #endif
                if let result { error = result } else { completed?(finalOutcome); dismiss() }
            }
        }
        thread.name = "MU native game"
        thread.stackSize = 16 * 1024 * 1024
        thread.qualityOfService = .userInteractive
        thread.start()
    }
    private func pause(_ flag: Bool) {
        if flag { pads.releaseTouch() }
        if running && direct==nil { mu_ios_pause(flag || phase != .active ? 1 : 0) }
    }

    var body: some View {
        GeometryReader { geo in
            let assigned = replay == nil && pads.seats.ids.contains(Seats.touch)
            let show = assigned && !hideTouch
            let frames = GameFrames(geo,mode:layout,touch:show)
            ZStack(alignment: .top) {
                if frames.controls.size == geo.size { Color.black.ignoresSafeArea() } else { MUBackdrop() }
                Display { layer in DispatchQueue.main.async { begin(layer) } }
                    .frame(width:frames.video.width,height:frames.video.height)
                    .position(x:frames.video.midX,y:frames.video.midY)
                    .accessibilityElement(children:.ignore).accessibilityLabel("Game display")
                    .accessibilityIdentifier("game.display")
                    .allowsHitTesting(false)
                if show && !menu && !quitting {
                    PlayControls()
                        .frame(width:frames.controls.width,height:frames.controls.height)
                        .position(x:frames.controls.midX,y:frames.controls.midY)
                        .id(frames.controls.size)
                }
                HStack {
                    if frames.header {
                        Image("MUBrand").resizable().scaledToFit().frame(height:35).padding(.leading,16)
                    }
                    Spacer()
                    Button { menu = true; pause(true) } label: {
                        HStack(spacing:6) {
                            Image(systemName:"pause.fill")
                            Text("MOBILE").font(.caption2.bold())
                        }
                        .padding(9).background(.black.opacity(0.74),in:Capsule())
                        .frame(minHeight:44)
                    }.accessibilityLabel("Pause game").accessibilityIdentifier("game.pause")
                    if frames.controls == CGRect(origin:.zero,size:geo.size) && show { Spacer() }
                }.padding(.trailing,12)
                .offset(x:frames.controls.size == geo.size && show ? -geo.size.width * 0.14 : 0)
                if direct != nil && !connected && !quitting {
                    MUBackdrop()
                    VStack(spacing:20) {
                        Image("MUBrand").resizable().scaledToFit().frame(height:80)
                        MobileLabel()
                        ProgressView("Connecting to opponent…")
                        Button("Cancel search",role:.cancel) { quitting=true; mu_ios_end() }
                    }.frame(maxHeight:.infinity)
                    .task {
                        while !Task.isCancelled && mu_ios_connected()==0 {
                            do { try await Task.sleep(nanoseconds:100_000_000) } catch { return }
                        }
                        connected=true
                    }
                }
                if menu || quitting {
                    Color.black.opacity(0.68).ignoresSafeArea()
                    ViewThatFits(in:.vertical) {
                        pausePanel(assigned)
                        ScrollView { pausePanel(assigned) }
                    }.frame(maxWidth:380,maxHeight:.infinity)
                }
            }
        }
        .interactiveDismissDisabled()
        .statusBarHidden()
        .persistentSystemOverlays(.hidden)
        .onChange(of:phase) { next in
            if next == .background && direct != nil { quitting=true; mu_ios_end() }
            else if next != .active && direct==nil { menu = true; pause(true) }
        }
        .onDisappear { if running { mu_ios_end() }; pads.releaseTouch() }
        .alert("Couldn’t start MU",isPresented:Binding(get:{error != nil},set:{_ in})) {
            Button("Back to launcher") { dismiss() }
        } message: { Text(error ?? "") }
    }

    private func pausePanel(_ assigned: Bool) -> some View {
        VStack(spacing:10) {
            MobileLabel()
            if quitting { ProgressView("Closing game…") }
            else {
                if direct != nil { Text("Online play continues while this menu is open.") }
                Picker("Display",selection:$layout) {
                    ForEach(GameLayout.allCases,id:\.self) { option in Text(option.rawValue).tag(option) }
                }.pickerStyle(.segmented)
                if assigned {
                    Toggle("Hide touch controls",isOn:$hideTouch)
                        .tint(.accentMU).accessibilityIdentifier("game.hideTouch")
                }
                Button("Resume") { menu = false; pause(false) }.buttonStyle(MainAction())
                Button("Return to launcher",role:.destructive) {
                    quitting = true
                    mu_ios_end()
                }.frame(minHeight:44)
            }
        }.card()
    }
}

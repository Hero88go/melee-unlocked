// SPDX-License-Identifier: GPL-2.0-or-later
import SwiftUI
import MetalKit
import CoreImage

// One native GX RGB5A3 texture from the mounted disc. No prepackaged disc art.
struct DiscDisplay: UIViewRepresentable {
    let rgba: Data

    final class Presenter: NSObject, MTKViewDelegate {
        var pixels: Data?
        var queue: MTLCommandQueue?
        var context: CIContext?
        private let rgb = CGColorSpaceCreateDeviceRGB()
        func mtkView(_ view: MTKView, drawableSizeWillChange size: CGSize) { view.setNeedsDisplay() }
        func draw(in view: MTKView) {
            guard let pixels, pixels.count == 96*32*4, let context,
                  let target = view.currentDrawable, let buffer = queue?.makeCommandBuffer() else { return }
            let size = CGSize(width:96,height:32)
            let image = CIImage(bitmapData:pixels,bytesPerRow:384,size:size,format:.RGBA8,colorSpace:rgb)
            let bounds = CGRect(origin:.zero,size:view.drawableSize)
            let frame = image.samplingNearest().transformed(by:.init(scaleX:bounds.width/size.width,
                                                                    y:bounds.height/size.height))
            context.render(frame,to:target.texture,commandBuffer:buffer,bounds:bounds,colorSpace:rgb)
            buffer.present(target)
            buffer.commit()
        }
    }
    func makeCoordinator() -> Presenter { Presenter() }
    func makeUIView(context:Context) -> MTKView {
        let view = MTKView(frame:.zero,device:MTLCreateSystemDefaultDevice())
        view.isPaused = true
        view.enableSetNeedsDisplay = true
        view.framebufferOnly = false
        if let device = view.device {
            context.coordinator.queue = device.makeCommandQueue()
            context.coordinator.context = CIContext(mtlDevice:device)
        }
        view.delegate = context.coordinator
        return view
    }
    func updateUIView(_ view:MTKView,context:Context) {
        if context.coordinator.pixels != rgba {
            context.coordinator.pixels = rgba
            view.setNeedsDisplay()
        }
    }
}

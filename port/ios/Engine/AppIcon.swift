// Native vector artwork for the iOS asset catalog. Run from the project root.
// SPDX-License-Identifier: GPL-2.0-or-later
import CoreGraphics
import Foundation
import ImageIO

let rgb = CGColorSpace(name:CGColorSpace.sRGB)!
let c = CGContext(data:nil,width:1024,height:1024,bitsPerComponent:8,bytesPerRow:4096,
                  space:rgb,bitmapInfo:CGImageAlphaInfo.noneSkipLast.rawValue)!
func color(_ code:Int) -> CGColor {
    CGColor(red:CGFloat(code>>16)/255,green:CGFloat(code>>8&255)/255,
            blue:CGFloat(code&255)/255,alpha:1)
}
func paint(_ a:Int, _ b:Int) {
    let gradient = CGGradient(colorsSpace:rgb,colors:[color(a),color(b)] as CFArray,locations:nil)!
    c.drawLinearGradient(gradient,start:CGPoint(x:240,y:960),end:CGPoint(x:690,y:120),
                         options:[.drawsBeforeStartLocation,.drawsAfterEndLocation])
}
paint(0x172e49,0x060f20)
c.concatenate(CGAffineTransform(a:1,b:0,c:0.175,d:1,tx:-96,ty:0))
c.saveGState()
let m = CGMutablePath()
m.addLines(between:[(124,290),(124,714),(245,714),(335,535),(423,714),
    (537,714),(537,290),(422,290),(422,498),(332,335),(324,335),(238,498),(238,290)].map {
    CGPoint(x:$0.0,y:$0.1)
})
m.closeSubpath()
c.addPath(m); c.clip()
paint(0xffffff,0xcbdcea)
c.restoreGState()
let u = CGMutablePath()
u.move(to:CGPoint(x:573,y:714)); u.addLine(to:CGPoint(x:573,y:443))
u.addCurve(to:CGPoint(x:744,y:278),control1:CGPoint(x:573,y:333),control2:CGPoint(x:634,y:278))
u.addCurve(to:CGPoint(x:915,y:443),control1:CGPoint(x:854,y:278),control2:CGPoint(x:915,y:333))
u.addLine(to:CGPoint(x:915,y:714)); u.addLine(to:CGPoint(x:798,y:714))
u.addLine(to:CGPoint(x:798,y:443))
u.addCurve(to:CGPoint(x:690,y:443),control1:CGPoint(x:798,y:361),control2:CGPoint(x:690,y:361))
u.addLine(to:CGPoint(x:690,y:714)); u.closeSubpath()
c.addPath(u); c.clip()
paint(0xa6ffe9,0x1adabf)
let path = "port/ios/App/Assets.xcassets/AppIcon.appiconset/MU.png"
let out = CGImageDestinationCreateWithURL(URL(fileURLWithPath:path) as CFURL,"public.png" as CFString,1,nil)!
CGImageDestinationAddImage(out,c.makeImage()!,nil)
precondition(CGImageDestinationFinalize(out))

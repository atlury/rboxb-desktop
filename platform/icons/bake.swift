// Build on macOS with the pinned Olo SVG directory as the first argument.
import AppKit
let folder=URL(fileURLWithPath:CommandLine.arguments[1])
let names=try String(contentsOfFile:"names",encoding:.utf8).split(separator:"\n")
var atlas=Data()
for size in [16,44] {
    for name in names.prefix(size==16 ? names.count : 12) {
        let file=folder.appendingPathComponent("\(name).svg")
        guard let image=NSImage(contentsOf:file) else { fatalError(file.path) }
        let bits=NSBitmapImageRep(bitmapDataPlanes:nil,pixelsWide:size,pixelsHigh:size,bitsPerSample:8,
          samplesPerPixel:4,hasAlpha:true,isPlanar:false,colorSpaceName:.deviceRGB,
          bitmapFormat:[],bytesPerRow:4*size,bitsPerPixel:32)!
        NSGraphicsContext.saveGraphicsState()
        NSGraphicsContext.current=NSGraphicsContext(bitmapImageRep:bits)
        image.draw(in:NSRect(x:0,y:0,width:size,height:size),from:.zero,operation:.copy,fraction:1)
        NSGraphicsContext.restoreGraphicsState()
        let p=bits.bitmapData!
        var visible=0
        for i in stride(from:0,to:4*size*size,by:4) {
            let a=Int(p[i+3])
            if a>0 { visible+=1 }
            func channel(_ j:Int) -> UInt8 { UInt8(min(15,(15*Int(p[i+j])+a/2)/max(1,a))) }
            atlas.append(channel(0)<<4 | channel(1))
            atlas.append(channel(2)<<4 | UInt8((a+8)/17))
        }
        precondition(visible>size && visible<size*size)
    }
}
try atlas.write(to:URL(fileURLWithPath:"icons.rba"))

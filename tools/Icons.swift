import AppKit

// Original Harbor menu artwork. Draw large, then downsample for hbmenu and
// the short in-app header. Coordinates use a top-left origin.
let apps=["HarborMedia","HarborSports"]
let light=[0x6de9ff,0xbdff5a]
let base=[0x2873ed,0x038361]
let dark=[0x0e2950,0x0e3141]
let ink=0x111834, navy=0x232e55, snow=0xf7faff
let rgb=CGColorSpace(name:CGColorSpace.sRGB)!
func col(_ n:Int,_ a:CGFloat=1)->CGColor {
    CGColor(colorSpace:rgb,components:[CGFloat(n>>16)/255,CGFloat((n>>8)&255)/255,CGFloat(n&255)/255,a])!
}
typealias P=CGPoint
func pt(_ x:CGFloat,_ y:CGFloat)->P { P(x:x,y:y) }
func rect(_ x:CGFloat,_ y:CGFloat,_ w:CGFloat,_ h:CGFloat,_ r:CGFloat=0)->CGPath {
    CGPath(roundedRect:CGRect(x:x,y:y,width:w,height:h),cornerWidth:r,cornerHeight:r,transform:nil)
}
func circle(_ x:CGFloat,_ y:CGFloat,_ r:CGFloat)->CGPath {CGPath(ellipseIn:CGRect(x:x-r,y:y-r,width:2*r,height:2*r),transform:nil)}
func poly(_ a:[P])->CGPath {
    let s=CGMutablePath();s.addLines(between:a);s.closeSubpath();return s
}
func surface(_ w:Int,_ h:Int)->CGContext {
    CGContext(data:nil,width:w,height:h,bitsPerComponent:8,bytesPerRow:w*4,space:rgb,bitmapInfo:CGImageAlphaInfo.premultipliedLast.rawValue)!
}
var c=surface(1,1)
func group(_ x:CGFloat=0,_ y:CGFloat=0,_ a:CGFloat=0,_ size:CGFloat=1,_ draw:()->Void){
    c.saveGState()
    c.translateBy(x:x,y:y);c.rotate(by:a * .pi / 180);c.scaleBy(x:size,y:size)
    draw();c.restoreGState()
}
func fill(_ p:CGPath,_ n:Int,_ alpha:CGFloat=1){c.setFillColor(col(n,alpha));c.addPath(p);c.fillPath()}
func stroke(_ p:CGPath,_ n:Int,_ w:CGFloat,_ alpha:CGFloat=1){
    c.setStrokeColor(col(n,alpha));c.setLineWidth(w);c.addPath(p);c.strokePath()
}
func stroke(_ pts:[P],_ n:Int,_ w:CGFloat,_ alpha:CGFloat=1){
    let p=CGMutablePath();p.addLines(between:pts);stroke(p,n,w,alpha)
}
func ramp(_ p:CGPath,_ colors:[Int],_ dx:CGFloat=0){
    let r=p.boundingBox
    group {
        c.addPath(p);c.clip()
        let g=CGGradient(colorsSpace:rgb,colors:colors.map{col($0)} as CFArray,locations:nil)!
        c.drawLinearGradient(g,start:pt(r.midX-dx*r.width/2,r.minY),end:pt(r.midX+dx*r.width/2,r.maxY),options:[.drawsBeforeStartLocation,.drawsAfterEndLocation])
    }
}
func sparkle(_ x:CGFloat,_ y:CGFloat,_ s:CGFloat,_ n:Int){
    group(x,y,0,s){
        fill(poly([pt(0,-1),pt(0.22,-0.22),pt(0.86,0),pt(0.22,0.22),pt(0,1),pt(-0.22,0.22),pt(-0.86,0),pt(-0.22,-0.22)]),n)
    }
}
func raised(_ p:CGPath,_ face:[Int],_ bottom:Int,_ h:CGFloat){
    group(0,h+4){stroke(p,ink,8,0.22);fill(p,ink,0.4)}
    group(0,h){stroke(p,ink,6);fill(p,bottom)}
    stroke(p,ink,5);ramp(p,face,0.4);stroke(p,snow,1.5,0.57)
}
func cap(_ x:CGFloat,_ y:CGFloat,_ r:CGFloat,_ color:Int){
    fill(circle(x,y+2,r+1.8),ink)
    ramp(circle(x,y,r),[color,color,0x293260],0.18)
    stroke(circle(x,y,r-0.7),snow,1.3,0.5)
    fill(circle(x-0.25*r,y-0.3*r,r*0.26),snow,0.68)
}
func cinema(){
    group(0,-1,-10){
        raised(rect(-65,-29,122,78,11),[0x53578b,0x202443],0x3d75d6,7)
        fill(rect(-58,-10,108,51,6),0x111931)
        for i in 0..<2{group(-64,-28+CGFloat(i)*4,i==0 ? -10:0){
            let bar=rect(0,-11,121,19,4)
            raised(bar,[0x354172,ink],ink,3)
            for k in 0...3{
                group(CGFloat(6+29*k),-11){
                    if i==1{c.translateBy(x:21,y:0);c.scaleBy(x:-1,y:1)}
                    fill(poly([pt(0,0),pt(14,0),pt(23,19),pt(9,19)]),snow)
                }
            }
        }}
        cap(-58,-22,6,0x96b8ef)
        let p=poly([pt(-18,-3),pt(-18,34),pt(13,15)])
        stroke(p,0x68f6ff,5);fill(p,0x68f6ff)
        group(49,27,6){
            raised(circle(0,0,31),[0xf4f6ff,0xa78dff,0x68deff],0x495cd4,6)
            stroke(circle(0,0,24),snow,1.3,0.55)
            for a:CGFloat in [10,180] {group(0,0,a){
                fill(poly([pt(4,-4),pt(17,-24),pt(26,-13)]),snow,0.65)
            }}
            fill(circle(0,0,10),0x5256b9);fill(circle(0,0,6),ink)
        }
    }
}
func football(){
    // A fast-spinning ball with five stitched panels, outlined like the other menu icons.
    group(0,0,-17){
        for j in 0..<3 {
            let y = CGFloat(j-1)*20
            let x = -90+abs(y)*0.8
            let strip=rect(x,y-5,74,11,5.5)
            stroke(strip,ink,6);fill(strip,j==1 ? 0xffc049:0x9fff73)
            stroke([pt(x+6,y-2),pt(x+36,y-2)],snow,2.8,0.8)
        }
        group(12,-2,10){
            let ball=circle(0,0,57)
            raised(ball,[snow,0xeffaff,0x73c7ec],0x307abc,5)
            group {
                c.addPath(ball);c.clip()
                for j in 0..<5 {
                    group(0,0,CGFloat(72*j)){
                        stroke([pt(0,-18),pt(0,-39)],ink,3.9)
                        let side=poly([pt(0,-36),pt(17,-44),pt(15,-60),pt(-15,-60),pt(-17,-44)])
                        ramp(side,[ink,0x274e75])
                        stroke([pt(15,-44),pt(33,-44),pt(46,-27)],ink,2.6)
                    }
                }
                let patch=poly([pt(0,-22),pt(21,-7),pt(13,17),pt(-13,17),pt(-21,-7)])
                ramp(patch,[0x345988,ink]);stroke(patch,ink,2)
                stroke([pt(-14,-6),pt(-1,-15),pt(6,-12)],0x88bed9,3.4,0.64)
                stroke(circle(-9,-14,63),0x125a88,9,0.24)
                fill(circle(-22,-30,14),snow,0.24)
            }
            stroke(ball,ink,4)
            sparkle(-27,-34,10,snow)
        }
    }
}
func draw(_ i:Int,_ menu:Bool)throws {
    let w=menu ? 256:620,h=menu ? 256:132
    let width=CGFloat(w), height=CGFloat(h)
    c=surface(w*3,h*3);c.scaleBy(x:3,y:3);c.translateBy(x:0,y:height);c.scaleBy(x:1,y:-1)
    c.setLineJoin(.round);c.setLineCap(.round)
    let canvas=rect(0,0,width,height)
    if menu {ramp(canvas,[light[i],base[i]],0.8)}
    else {
        c.saveGState();c.translateBy(x:0,y:height);c.scaleBy(x:1,y:-1)
        let g=CGGradient(colorsSpace:rgb,colors:[col(dark[i]),col(dark[i]),col(base[i])] as CFArray,locations:[0,0.4,1])!
        c.drawLinearGradient(g,start:pt(0,height),end:pt(width,0),options:[])
        c.restoreGState()
    }
    let x:CGFloat=menu ? 128:498,y:CGFloat=menu ? 128:64
    group(x,y,0,menu ? 1.4:1){
        for a in stride(from:-3,through:3,by:1){
            group(CGFloat(a*80),0){
                fill(poly([pt(-80,100),pt(16,-100),pt(56,-100),pt(-40,100)]),snow,0.053)
            }
        }
        for k in 0...15{group(0,0,CGFloat(k)*22.5){
            fill(poly([pt(0,0),pt(190,-9),pt(190,7)]),snow,0.11)
        }}
        for j in 0..<18{for k in 0..<28 {
            let rx=CGFloat(k*10-135),ry=CGFloat(j*10-85)
            let d=hypot(rx,ry)
            if d>68 && d<138 {fill(circle(rx,ry,(138-d)*0.034),snow,0.43)}
        }}
        stroke(circle(0,0,79),snow,2,0.4)
        stroke(circle(0,0,85),snow,0.9,0.4)
        fill(circle(0,0,68),snow,0.16)
        group(0,0,0,menu ? 0.86:0.91){
            if i==0{cinema()}else{football()}
        }
        sparkle(-92,-31,12,snow);sparkle(-108,-17,5.5,light[i])
        sparkle(93,24,12,snow);sparkle(-92,40,6,snow);sparkle(84,-36,6,light[i])
        for a in [pt(97,-8),pt(-79,20),pt(-64,-49),pt(70,46)]{fill(circle(a.x,a.y,2.5),snow)}
    }
    let dest=surface(w,h);dest.interpolationQuality = .high
    dest.draw(c.makeImage()!,in:CGRect(x:0,y:0,width:w,height:h))
    if menu {
        let image=NSBitmapImageRep(cgImage:dest.makeImage()!)
        try image.representation(using:.jpeg,properties:[.compressionFactor:0.96])!.write(to:URL(fileURLWithPath:"assets/"+apps[i]+".jpg"))
    }else{
        try Data(bytes:dest.data!,count:w*h*4).write(to:URL(fileURLWithPath:"assets/"+apps[i]+".rgba"))
    }
}
for i in apps.indices where CommandLine.arguments.count==1 || CommandLine.arguments.contains(apps[i]) {try draw(i,true);try draw(i,false)}

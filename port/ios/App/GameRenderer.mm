// Native Metal backend for the same captured GX frames used on Mac.
// Blend, depth, scissor and primitive setup follow port/mac/gx_metal.mm.
// SPDX-License-Identifier: GPL-2.0-or-later
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#if TARGET_OS_OSX
#import <ImageIO/ImageIO.h>
#endif
#include "gx_core.h"
#include "gx_shader.h"
#include "gx_texture.h"
#include "MobileShader.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <unordered_map>

namespace {
using namespace gx;
void check(bool ok, NSString *message) {
    if(!ok) throw std::runtime_error(message.UTF8String ?: "Metal unavailable");
}
struct Registers {
    uint32_t components, channels, count, dual, light[4], tex[8], post[8];
    uint32_t stages, test, destAlpha, flags;
    int32_t colors[4][4], k[4][4];
    uint32_t stage[16][4], swaps[4][4];
    explicit Registers(const DrawCall& draw) {
        const auto &bp=draw.bp;
        components=draw.components;
        channels=draw.xf_regs[9]&3;
        count=std::min(bp.numtexgens(),8u); dual=draw.xf_regs[0x12]&1;
        memcpy(light,draw.xf_regs+14,sizeof light);
        memcpy(tex,draw.xf_regs+0x40,sizeof tex);
        memcpy(post,draw.xf_regs+0x50,sizeof post);
        stages=bp.numtevstages()+1;
        test=bp.alpha_test(); destAlpha=bp.dstalpha(); flags=0;
        memcpy(colors,draw.tev_colors,sizeof colors); memcpy(k,draw.tev_kcolors,sizeof k);
        for(unsigned i=0;i<stages;i++) {
            stage[i][0]=bp.tev_color(i); stage[i][1]=bp.tev_alpha(i);
            stage[i][2]=(bp.tref(i/2)>>(12*(i&1)))&1023;
            stage[i][3]=bp.ksel_kc(i)|(bp.ksel_ka(i)<<5);
        }
        for(unsigned i=0;i<4;i++) {
            swaps[i][0]=bp.ksel_swap1(i*2); swaps[i][1]=bp.ksel_swap2(i*2);
            swaps[i][2]=bp.ksel_swap1(i*2+1); swaps[i][3]=bp.ksel_swap2(i*2+1);
        }
    }
};
static_assert(sizeof(Registers)==560);
struct Texture { id<MTLTexture> image; uint64_t last; };
struct Slot {
    id<MTLCommandBuffer> fence;
    id<MTLBuffer> upload;
};
void describe_blend(MTLRenderPipelineColorAttachmentDescriptor* rt, uint32_t bm, uint32_t format) {
  static const MTLBlendFactor src[] = {MTLBlendFactorZero, MTLBlendFactorOne, MTLBlendFactorDestinationColor,
    MTLBlendFactorOneMinusDestinationColor, MTLBlendFactorSourceAlpha, MTLBlendFactorOneMinusSourceAlpha,
    MTLBlendFactorDestinationAlpha, MTLBlendFactorOneMinusDestinationAlpha};
  static const MTLBlendFactor dst[] = {MTLBlendFactorZero, MTLBlendFactorOne, MTLBlendFactorSourceColor,
    MTLBlendFactorOneMinusSourceColor, MTLBlendFactorSourceAlpha, MTLBlendFactorOneMinusSourceAlpha,
    MTLBlendFactorDestinationAlpha, MTLBlendFactorOneMinusDestinationAlpha};
  auto s = src[bits(bm, 8, 3)], d = dst[bits(bm, 5, 3)];
  if (format != 1) {
    if (s == MTLBlendFactorDestinationAlpha) s = MTLBlendFactorOne;
    if (s == MTLBlendFactorOneMinusDestinationAlpha) s = MTLBlendFactorZero;
    if (d == MTLBlendFactorDestinationAlpha) d = MTLBlendFactorOne;
    if (d == MTLBlendFactorOneMinusDestinationAlpha) d = MTLBlendFactorZero;
  }
  rt.blendingEnabled = (bm & 1) != 0;
  rt.sourceRGBBlendFactor = s; rt.destinationRGBBlendFactor = d;
  rt.rgbBlendOperation = (bm & (1 << 11)) ? MTLBlendOperationReverseSubtract : MTLBlendOperationAdd;
  rt.sourceAlphaBlendFactor = MTLBlendFactorOne; rt.destinationAlphaBlendFactor = MTLBlendFactorZero;
  rt.alphaBlendOperation = MTLBlendOperationAdd;
  rt.writeMask = MTLColorWriteMaskNone;
  if (bm & 8) rt.writeMask |= MTLColorWriteMaskRed | MTLColorWriteMaskGreen | MTLColorWriteMaskBlue;
  if (bm & 16) rt.writeMask |= MTLColorWriteMaskAlpha;
}

class Renderer final : public Backend {
    CAMetalLayer *layer;
    id<MTLDevice> gpu;
    id<MTLCommandQueue> queue;
    id<MTLLibrary> library;
    id<MTLTexture> white,color,z;
    id<MTLRenderPipelineState> blit;
    std::unordered_map<uint64_t,Texture> images,copies;
    std::unordered_map<uint32_t,id<MTLRenderPipelineState>> pipelines;
    std::unordered_map<uint32_t,id<MTLDepthStencilState>> depths;
    std::unordered_map<uint32_t,id<MTLSamplerState>> samplers;
    std::vector<uint8_t> rgba;
    std::vector<uint32_t> indices;
    Slot slots[3]{};
    uint64_t sequence=0;
    static constexpr size_t stride=(sizeof(VSConstants)+sizeof(Registers)+255)&~size_t(255);

    id<MTLTexture> texture(int w,int h,bool depth=false,bool target=true) {
        auto descriptor=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:
            depth?MTLPixelFormatDepth32Float:MTLPixelFormatBGRA8Unorm width:w height:h mipmapped:NO];
        if(target) {
            descriptor.storageMode=MTLStorageModePrivate;
            descriptor.usage=MTLTextureUsageRenderTarget|MTLTextureUsageShaderRead;
        } else {
            descriptor.pixelFormat=MTLPixelFormatRGBA8Unorm;
            descriptor.storageMode=MTLStorageModeShared;
            descriptor.usage=MTLTextureUsageShaderRead;
        }
        auto result=[gpu newTextureWithDescriptor:descriptor];
        check(result!=nil,@"Out of texture memory.");
        return result;
    }
    id<MTLTexture> image(const TextureRef &t) {
        if(!t.used) return white;
        if(auto it=copies.find(t.addr&0x3fffffff);it!=copies.end()) {
            it->second.last=sequence; return it->second.image;
        }
        if(!t.data || !t.width || !t.height || texture_level_bytes(t.width,t.height,t.format)>t.data->image.size()) return white;
        const uint64_t key=t.data->hash^(uint64_t(t.width)<<40)^(uint64_t(t.height)<<24)^(t.format<<8)^t.tlut_format;
        auto& entry=images[key]; entry.last=sequence;
        if(!entry.image) {
            decode_texture(t.data->image.data(),t.width,t.height,t.format,
                t.data->palette.empty()?nullptr:t.data->palette.data(),t.tlut_format,rgba);
            entry.image=texture(t.width,t.height,false,false);
            [entry.image replaceRegion:MTLRegionMake2D(0,0,t.width,t.height) mipmapLevel:0
                withBytes:rgba.data() bytesPerRow:t.width*4];
        }
        return entry.image;
    }
    id<MTLRenderPipelineState> pipeline(uint32_t blend,uint32_t format,bool copy=false) {
        uint32_t key=(blend&4095)|(format<<12);
        if(!copy && pipelines.count(key)) return pipelines.at(key);
        auto d=[MTLRenderPipelineDescriptor new];
        d.vertexFunction=[library newFunctionWithName:copy?@"muQuad":@"muVertex"];
        d.fragmentFunction=[library newFunctionWithName:copy?@"muBlit":@"muPixel"];
        d.colorAttachments[0].pixelFormat=MTLPixelFormatBGRA8Unorm;
        if(!copy) {
            d.depthAttachmentPixelFormat=MTLPixelFormatDepth32Float;
            describe_blend(d.colorAttachments[0],blend,format);
        }
        NSError *error=nil;
        auto p=[gpu newRenderPipelineStateWithDescriptor:d error:&error];
        check(p!=nil,error.localizedDescription);
        if(!copy) pipelines.emplace(key,p);
        return p;
    }
    id<MTLDepthStencilState> depth(uint32_t zm) {
        zm &= 31;
        if(depths.count(zm)) return depths.at(zm);
        const MTLCompareFunction compare[]={MTLCompareFunctionNever,MTLCompareFunctionGreater,
            MTLCompareFunctionEqual,MTLCompareFunctionGreaterEqual,MTLCompareFunctionLess,
            MTLCompareFunctionNotEqual,MTLCompareFunctionLessEqual,MTLCompareFunctionAlways};
        auto d=[MTLDepthStencilDescriptor new];
        d.depthCompareFunction=(zm&1)?compare[(zm>>1)&7]:MTLCompareFunctionAlways;
        d.depthWriteEnabled=(zm&1)&&(zm&16);
        return depths[zm]=[gpu newDepthStencilStateWithDescriptor:d];
    }
    id<MTLSamplerState> sampler(uint32_t mode) {
        mode&=0x9f;
        if(samplers.count(mode)) return samplers.at(mode);
        auto d=[MTLSamplerDescriptor new];
        const MTLSamplerAddressMode wrap[]={MTLSamplerAddressModeClampToEdge,MTLSamplerAddressModeRepeat,
            MTLSamplerAddressModeMirrorRepeat,MTLSamplerAddressModeRepeat};
        d.sAddressMode=wrap[mode&3]; d.tAddressMode=wrap[(mode>>2)&3];
        d.magFilter=mode&16?MTLSamplerMinMagFilterLinear:MTLSamplerMinMagFilterNearest;
        d.minFilter=mode&128?MTLSamplerMinMagFilterLinear:MTLSamplerMinMagFilterNearest;
        return samplers[mode]=[gpu newSamplerStateWithDescriptor:d];
    }
    void draw(const Frame &frame,const DrawCall& draw,id<MTLRenderCommandEncoder> encoder,
              id<MTLBuffer> buffer,size_t base,size_t &cursor) {
        if(size_t(draw.first_vertex)+draw.vertex_count>frame.vertices.size()) return;
        indices.clear();
        auto topology=DrawTopology::Unsupported;
        if(draw.segment_count) {
            if(size_t(draw.first_segment)+draw.segment_count>frame.segments.size()) return;
            for(unsigned i=0;i<draw.segment_count;++i) {
                const auto &s=frame.segments[draw.first_segment+i];
                topology=append_segment_indices(indices,s.primitive,s.vertex_count,s.first_vertex);
            }
        } else topology=append_segment_indices(indices,draw.primitive,draw.vertex_count,draw.first_vertex);
        if(indices.empty()) return;
        constexpr int scale_=1;
        const float* vp = reinterpret_cast<const float*>(&draw.xf_regs[0x1a]);
        float x = (vp[3] - vp[0] - 342) * scale_, y = (vp[4] + vp[1] - 342) * scale_;
        float w = 2 * vp[0] * scale_, h = -2 * vp[1] * scale_;
        if (w < 0) { x += w; w = -w; } if (h < 0) { y += h; h = -h; }
        float near = std::clamp(1 - vp[5] / 16777216.0f, 0.0f, 1.0f);
        float far = std::clamp(1 - (vp[5] - vp[2]) / 16777216.0f, 0.0f, 1.0f);
        if (far < near) std::swap(near, far);
        if (!std::isfinite(x + y + w + h + near + far)) return;
        const uint32_t tl = draw.bp.reg[BP_SCISSORTL], br = draw.bp.reg[BP_SCISSORBR], so = draw.bp.reg[BP_SCISSOROFFSET];
        const int xoff = int(bits(so, 0, 10)) * 2 - 342, yoff = int(bits(so, 10, 10)) * 2 - 342;
        const int left = std::clamp(int(bits(tl, 12, 12)) - xoff - 342, 0, EFB_WIDTH) * scale_;
        const int top = std::clamp(int(bits(tl, 0, 12)) - yoff - 342, 0, EFB_HEIGHT) * scale_;
        const int right = std::clamp(int(bits(br, 12, 12)) - xoff - 341, 0, EFB_WIDTH) * scale_;
        const int bottom = std::clamp(int(bits(br, 0, 12)) - yoff - 341, 0, EFB_HEIGHT) * scale_;
        if (right <= left || bottom <= top) return;
        const uint32_t cull = draw.bp.cullmode();
        if (cull == 3) return; // GX_CULL_ALL
        auto *bytes=static_cast<uint8_t*>(buffer.contents);
        const size_t regs=base+sizeof(VSConstants);
        const size_t indexBytes=indices.size()*4;
        if(cursor+indexBytes>buffer.length) throw std::runtime_error("The geometry buffer is full.");
        auto *constants=new (bytes+base) VSConstants;
        fill_vs_constants(draw,*constants,1);
        new (bytes+regs) Registers(draw);
        memcpy(bytes+cursor,indices.data(),indexBytes);
        [encoder setRenderPipelineState:pipeline(draw.bp.blendmode(),draw.bp.zcontrol()&7)];
        [encoder setDepthStencilState:depth(draw.bp.zmode())];
        [encoder setFrontFacingWinding:MTLWindingClockwise];
        [encoder setCullMode:cull==1?MTLCullModeBack:cull==2?MTLCullModeFront:MTLCullModeNone];
        [encoder setViewport:MTLViewport{x,y,std::max(w,1.0f),std::max(h,1.0f),near,far}];
        [encoder setScissorRect:MTLScissorRect{NSUInteger(left),NSUInteger(top),NSUInteger(right-left),NSUInteger(bottom-top)}];
        [encoder setVertexBuffer:buffer offset:0 atIndex:0];
        [encoder setVertexBuffer:buffer offset:base atIndex:1];
        [encoder setVertexBuffer:buffer offset:regs atIndex:2];
        [encoder setFragmentBuffer:buffer offset:regs atIndex:0];
        id<MTLTexture> textures[8];
        id<MTLSamplerState> states[8];
        for(unsigned i=0;i<8;++i) {
            textures[i]=image(draw.textures[i]); states[i]=sampler(draw.textures[i].mode0);
        }
        [encoder setFragmentTextures:textures withRange:NSMakeRange(0,8)];
        [encoder setFragmentSamplerStates:states withRange:NSMakeRange(0,8)];
        [encoder drawIndexedPrimitives:topology==DrawTopology::Lines?MTLPrimitiveTypeLine:MTLPrimitiveTypeTriangle
           indexCount:indices.size() indexType:MTLIndexTypeUInt32 indexBuffer:buffer indexBufferOffset:cursor];
        cursor+=indexBytes;
    }
    id<MTLRenderCommandEncoder> begin(id<MTLCommandBuffer> cmd,bool clear,uint32_t argb,uint32_t value) {
        auto pass=[MTLRenderPassDescriptor renderPassDescriptor];
        auto c=pass.colorAttachments[0];
        c.texture=color;
        c.loadAction=clear?MTLLoadActionClear:MTLLoadActionLoad; c.storeAction=MTLStoreActionStore;
        c.clearColor=MTLClearColorMake(((argb>>16)&255)/255.,((argb>>8)&255)/255.,(argb&255)/255.,(argb>>24)/255.);
        auto d=pass.depthAttachment;
        d.texture=z; d.loadAction=c.loadAction; d.storeAction=MTLStoreActionStore;
        d.clearDepth=1.-(value&0xffffff)/16777216.;
        return [cmd renderCommandEncoderWithDescriptor:pass];
    }
    void resolve(id<MTLCommandBuffer> cmd,const EfbCopy &copy,id<MTLTexture> destination) {
        auto pass=[MTLRenderPassDescriptor renderPassDescriptor];
        auto c=pass.colorAttachments[0]; c.texture=destination;
        c.loadAction=MTLLoadActionDontCare; c.storeAction=MTLStoreActionStore;
        auto e=[cmd renderCommandEncoderWithDescriptor:pass];
        [e setRenderPipelineState:blit];
        float rect[4]={float(copy.src_x)/EFB_WIDTH,float(copy.src_y)/EFB_HEIGHT,
                       float(copy.src_w)/EFB_WIDTH,float(copy.src_h)/EFB_HEIGHT};
        uint32_t opaque=copy.to_xfb || !copy.efb_alpha;
        [e setVertexBytes:rect length:sizeof rect atIndex:0];
        [e setFragmentTexture:color atIndex:0];
        [e setFragmentBytes:&opaque length:sizeof opaque atIndex:0];
        [e drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
        [e endEncoding];
    }
public:
    explicit Renderer(CAMetalLayer *surface):layer(surface),gpu(surface.device) {
#if TARGET_OS_OSX
        if(!surface) gpu=MTLCreateSystemDefaultDevice();
#endif
        check(gpu!=nil,@"Metal is unavailable.");
        queue=[gpu newCommandQueue]; NSError *error=nil;
        library=[gpu newLibraryWithSource:[NSString stringWithUTF8String:mobileShader] options:nil error:&error];
        check(library!=nil,error.localizedDescription);
        blit=pipeline(0,0,true);
        white=texture(1,1,false,false);
        const uint32_t pixel=0xffffffff;
        [white replaceRegion:MTLRegionMake2D(0,0,1,1) mipmapLevel:0 withBytes:&pixel bytesPerRow:4];
        color=texture(EFB_WIDTH,EFB_HEIGHT); z=texture(EFB_WIDTH,EFB_HEIGHT,true);
    }
    void submit_frame(const Frame& frame) override {
        @autoreleasepool {
            auto &slot=slots[sequence++%3];
            [slot.fence waitUntilCompleted];
            check(slot.fence.status!=MTLCommandBufferStatusError,slot.fence.error.localizedDescription);
            auto drawable=[layer nextDrawable];
            id<MTLTexture> destination=drawable.texture;
#if TARGET_OS_OSX
            if (!layer) {
                auto d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                    width:640 height:480 mipmapped:NO];
                d.storageMode=MTLStorageModeShared;
                d.usage=MTLTextureUsageRenderTarget;
                destination=[gpu newTextureWithDescriptor:d];
            }
#endif
            if(!destination) return;
            size_t length=frame.vertices.size()*sizeof(Vertex);
            size_t constants=(length+255)&~size_t(255);
            size_t cursor=constants+frame.draws.size()*stride;
            size_t required=cursor+frame.vertices.size()*12+256;
            if(slot.upload.length<required) {
                slot.upload=[gpu newBufferWithLength:((required+65535)&~size_t(65535)) options:MTLResourceStorageModeShared];
                check(slot.upload!=nil,@"Couldn’t allocate the GPU frame buffer.");
            }
            if(length) memcpy(slot.upload.contents,frame.vertices.data(),length);
            auto cmd=[queue commandBuffer];
            id<MTLRenderCommandEncoder> encoder=nil;
            bool presented=false, clear=sequence==1;
            uint32_t bg=0,depthValue=0xffffff;
            for(const auto &op:frame.commands) {
                if(op.kind==FrameCommand::Draw) {
                    if(op.index>=frame.draws.size()) continue;
                    if(!encoder) { encoder=begin(cmd,clear,bg,depthValue); clear=false; }
                    draw(frame,frame.draws[op.index],encoder,slot.upload,constants+op.index*stride,cursor);
                } else if(op.index<frame.copies.size()) {
                    const auto &copy=frame.copies[op.index];
                    if(!encoder && clear) encoder=begin(cmd,true,bg,depthValue);
                    [encoder endEncoding]; encoder=nil;
                    if(copy.to_xfb) {
                        resolve(cmd,copy,destination); presented=true;
                    } else if(!copy.is_depth && copy.src_w && copy.src_h && copy.live_slot<0) {
                        auto &entry=copies[copy.dest_addr&0x3fffffff];
                        auto width=std::max(1u,copy.src_w>>copy.half_scale);
                        auto height=std::max(1u,copy.src_h>>copy.half_scale);
                        if(entry.image.width!=width || entry.image.height!=height) entry.image=texture(width,height);
                        entry.last=sequence; resolve(cmd,copy,entry.image);
                    }
                    clear=copy.clear; bg=copy.clear_color; depthValue=copy.clear_z;
                }
            }
            [encoder endEncoding];
            if(clear) [begin(cmd,true,bg,depthValue) endEncoding];
            if(presented && drawable) [cmd presentDrawable:drawable];
            [cmd commit]; slot.fence=cmd;
#if TARGET_OS_OSX
            if(!layer && (sequence%10==0 || sequence==1)) {
                [cmd waitUntilCompleted];
                check(cmd.status!=MTLCommandBufferStatusError,cmd.error.localizedDescription);
                std::vector<uint32_t> pixels(640*480);
                [destination getBytes:pixels.data() bytesPerRow:2560 fromRegion:MTLRegionMake2D(0,0,640,480) mipmapLevel:0];
                if(std::getenv("MU_RENDER_DIAGNOSTICS")) {
                    NSString *name=[NSString stringWithFormat:@"build-ios/native/frame-%llu.png",sequence];
                    auto rgb=CGColorSpaceCreateDeviceRGB();
                    auto context=CGBitmapContextCreate(pixels.data(),640,480,8,2560,rgb,
                        kCGBitmapByteOrder32Little|kCGImageAlphaNoneSkipFirst);
                    auto frameImage=CGBitmapContextCreateImage(context);
                    auto file=CGImageDestinationCreateWithURL((__bridge CFURLRef)[NSURL fileURLWithPath:name],
                        CFSTR("public.png"),1,nullptr);
                    if(file) {
                        CGImageDestinationAddImage(file,frameImage,nullptr);
                        CGImageDestinationFinalize(file); CFRelease(file);
                    }
                    CGImageRelease(frameImage); CGContextRelease(context); CGColorSpaceRelease(rgb);
                }
                size_t visible=0;
                for(auto p:pixels) visible+=(p&0x00ffffff)!=0;
                std::fprintf(stderr,"Metal frame %llu, %zu lit pixels, %zu textures, %zu pipelines\n",
                             sequence,visible,images.size(),pipelines.size());
            }
#endif
            if(sequence%30==0) {
                for(auto *cache:{&images,&copies}) {
                    for(auto it=cache->begin();it!=cache->end();) {
                        if(it->second.last+90<sequence) it=cache->erase(it); else ++it;
                    }
                }
            }
        }
    }
};
}
std::unique_ptr<gx::Backend> mu_create_renderer(CAMetalLayer *layer) {
    return std::make_unique<Renderer>(layer);
}

#if TARGET_OS_OSX
std::unique_ptr<gx::Backend> mu_test_renderer() {
    @autoreleasepool { return mu_create_renderer(nil); }
}
#endif

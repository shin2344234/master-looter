#pragma once
#include "crimson_mod_menu_api.h"
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable: 4996)
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#endif
// 兼容旧导出声明；当前 C++ 操作全部使用连接的统一函数表。
// Preserve legacy declarations; current C++ operations all use the connected unified table.
#include "crimson_mod_menu_enable_api.h"
// v1 的纯数据构造与绑定辅助函数，不依赖宿主导出解析。
// Pure v1 data builders and binding helpers, independent of host export resolution.
#include <windows.h>
#include <unknwn.h>
#include <xinput.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdint>
#include <deque>
#include <exception>
#include <functional>
#include <initializer_list>
#include <limits>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include <type_traits>

namespace crimson {

// 批量绘制与离屏图像辅助工具。
// Drawing batches and offscreen image helpers.
enum class Blend { Clear, Src, Dst, SrcOver, DstOver, SrcIn, DstIn, SrcOut, DstOut,
                   SrcAtop, DstAtop, Xor, Multiply, Screen, Add };
enum class Gradient { Linear, Radial, Conic };
struct Point { float x, y; };
struct Vertex {
    Point position;
    CrimsonColorRGBA color{255,255,255,255};
    Point uv{};
};
enum class Tile { Clamp, Repeat, Mirror };

// 离屏图像持有预乘 BGRA 像素，可在工作线程预计算并在绘制时借用。
// An offscreen image owns premultiplied BGRA pixels. Prepare it on a worker and borrow it during drawing.
class Surface {
    using Pixel = std::array<float, 4>;
    int w_, h_;
    std::vector<uint8_t> bytes_;
    static float Unit(float x) { return x > 0 ? (std::min)(x, 1.f) : 0.f; }
    static Pixel Color(CrimsonColorRGBA c) {
        const float a = c.a / 255.f;
        return {c.b * a / 255.f, c.g * a / 255.f, c.r * a / 255.f, a};
    }
    Pixel Read(int x, int y) const {
        if (x < 0 || y < 0 || x >= w_ || y >= h_) return {};
        const auto* p = bytes_.data() + 4 * (y * w_ + x);
        return {p[0] / 255.f, p[1] / 255.f, p[2] / 255.f, p[3] / 255.f};
    }
    void Put(int x, int y, Pixel p) {
        auto* dst = bytes_.data() + 4 * (y * w_ + x);
        for (int i = 0; i < 4; ++i) dst[i] = uint8_t(Unit((std::min)(p[i], p[3])) * 255.f + .5f);
    }
    static Pixel Composite(Pixel s, Pixel d, Blend mode) {
        const float a = s[3], b = d[3];
        float fs = 1, fd = 1-a;
        switch (mode) {
        case Blend::Clear: return {};
        case Blend::Src: return s;
        case Blend::Dst: return d;
        case Blend::SrcOver: break;
        case Blend::DstOver: fs=1-b; fd=1; break;
        case Blend::SrcIn: fs=b; fd=0; break;
        case Blend::DstIn: fs=0; fd=a; break;
        case Blend::SrcOut: fs=1-b; fd=0; break;
        case Blend::DstOut: fs=0; fd=1-a; break;
        case Blend::SrcAtop: fs=b; fd=1-a; break;
        case Blend::DstAtop: fs=1-b; fd=a; break;
        case Blend::Xor: fs=1-b; fd=1-a; break;
        case Blend::Add: fd=1; break;
        case Blend::Multiply:
        case Blend::Screen:
            for (int i=0; i<3; ++i)
                s[i] = mode == Blend::Multiply ? s[i]*(1-b) + d[i]*(1-a) + s[i]*d[i]
                                             : s[i]+d[i]-s[i]*d[i];
            s[3] = a+b-a*b;
            return s;
        }
        for (int i=0; i<4; ++i) s[i] = s[i]*fs+d[i]*fd;
        return s;
    }
    static float Wrap(float t, Tile mode) {
        if (mode == Tile::Clamp) return Unit(t);
        if (mode == Tile::Repeat) return t-std::floor(t);
        return 1-std::abs(t-2*std::floor(t*.5f)-1);
    }
public:
    Surface(int width, int height) : w_(width), h_(height) {
        if (width <= 0 || height <= 0 || int64_t(width)*height > 16777216)
            throw std::invalid_argument("Invalid surface dimensions");
        bytes_.resize(size_t(w_)*h_*4);
    }
    int Width() const { return w_; }
    int Height() const { return h_; }
    uint8_t* Data() { return bytes_.data(); }
    const uint8_t* Data() const { return bytes_.data(); }
    CrimsonDrawCommand Image(float x, float y, float width, float height) const & {
        CrimsonDrawCommand c{};
        c.kind=CRIMSON_DRAW_BGRA; c.left=x; c.top=y; c.right=x+width; c.bottom=y+height;
        c.pixels=Data(); c.pixel_width=w_; c.pixel_height=h_; c.stride=4*w_;
        c.byte_count=static_cast<uint32_t>(bytes_.size());
        return c;
    }
    CrimsonDrawCommand Image(float, float, float, float) const && = delete;
    void Clear(CrimsonColorRGBA color = {}) {
        const auto p = Color(color);
        for (int y=0; y<h_; ++y) for (int x=0; x<w_; ++x) Put(x,y,p);
    }
    void Layer(const Surface& source, int left=0, int top=0, Blend mode=Blend::SrcOver, float opacity=1) {
        if (&source == this) { Layer(Surface(source), left, top, mode, opacity); return; }
        for (int y=(std::max)(0,top); y<h_ && int64_t(y)-top<source.h_; ++y)
            for (int x=(std::max)(0,left); x<w_ && int64_t(x)-left<source.w_; ++x) {
                auto p=source.Read(x-left,y-top);
                for (auto& v:p) v*=Unit(opacity);
                Put(x,y,Composite(p,Read(x,y),mode));
            }
    }
    // 使用遮罩图像的 alpha 通道乘以当前图像的预乘颜色；遮罩外区域变为透明。
    // Multiply the current premultiplied pixels by the mask image alpha; pixels outside the mask become transparent.
    void Mask(const Surface& mask, int left=0, int top=0) {
        if (&mask == this) {
            const Surface copy(mask);
            Mask(copy, left, top);
            return;
        }
        for (int y=0; y<h_; ++y) for (int x=0; x<w_; ++x) {
            const int64_t maskX = int64_t(x) - left;
            const int64_t maskY = int64_t(y) - top;
            const Pixel source = maskX >= 0 && maskY >= 0 && maskX < mask.w_ && maskY < mask.h_
                ? mask.Read(static_cast<int>(maskX), static_cast<int>(maskY)) : Pixel{};
            const float alpha = source[3];
            Pixel pixel = Read(x, y);
            for (float& channel : pixel) channel *= alpha;
            Put(x, y, pixel);
        }
    }
    // 在像素中心按重心坐标插值，采用左上边规则，避免共享边重复混合。
    // Interpolate at pixel centers with the top-left rule to avoid double blending shared edges.
    bool Mesh(const Vertex* vertices, size_t count, const uint32_t* indices, size_t indexCount,
              const Surface* texture=nullptr, Blend mode=Blend::SrcOver) {
        if (!vertices || !indices || !indexCount || indexCount%3) return false;
        for (size_t i=0; i<indexCount; ++i) {
            if (indices[i]>=count) return false;
            const auto& v=vertices[indices[i]];
            if (!std::isfinite(v.position.x) || !std::isfinite(v.position.y) ||
                !std::isfinite(v.uv.x) || !std::isfinite(v.uv.y)) return false;
        }
        if (texture==this) {
            const Surface copy(*this);
            return Mesh(vertices,count,indices,indexCount,&copy,mode);
        }
        const auto edge=[](Point a,Point b,double x,double y) {
            return (double(b.x)-a.x)*(y-a.y)-(double(b.y)-a.y)*(x-a.x);
        };
        const auto inside=[](Point a,Point b,double v) {
            return v>0 || (v==0 && (b.y<a.y || (a.y==b.y && b.x>a.x)));
        };
        for (size_t n=0; n<indexCount; n+=3) {
            Vertex a=vertices[indices[n]], b=vertices[indices[n+1]], c=vertices[indices[n+2]];
            double area=edge(a.position,b.position,c.position.x,c.position.y);
            if (area==0) continue;
            if (area<0) { std::swap(b,c); area=-area; }
            const Point p=a.position,q=b.position,r=c.position;
            const auto ca=Color(a.color),cb=Color(b.color),cc=Color(c.color);
            const int x0=int(std::clamp((std::min)({p.x,q.x,r.x}),0.f,float(w_)));
            const int y0=int(std::clamp((std::min)({p.y,q.y,r.y}),0.f,float(h_)));
            const int x1=int(std::ceil(std::clamp((std::max)({p.x,q.x,r.x}),0.f,float(w_))));
            const int y1=int(std::ceil(std::clamp((std::max)({p.y,q.y,r.y}),0.f,float(h_))));
            for (int y=y0; y<y1; ++y) for (int x=x0; x<x1; ++x) {
                const double u=edge(q,r,x+.5,y+.5),v=edge(r,p,x+.5,y+.5),w=edge(p,q,x+.5,y+.5);
                if (!inside(q,r,u) || !inside(r,p,v) || !inside(p,q,w)) continue;
                const auto mix=[&](float s,float t,float z){ return float((s*u+t*v+z*w)/area); };
                Pixel value{};
                for (int k=0;k<4;++k) value[k]=mix(ca[k],cb[k],cc[k]);
                if (texture) {
                    const int tx=(std::min)(texture->w_-1,int(Unit(mix(a.uv.x,b.uv.x,c.uv.x))*float(texture->w_)));
                    const int ty=(std::min)(texture->h_-1,int(Unit(mix(a.uv.y,b.uv.y,c.uv.y))*float(texture->h_)));
                    const auto sample=texture->Read(tx,ty);
                    for (int k=0;k<4;++k) value[k]*=sample[k];
                }
                Put(x,y,Composite(value,Read(x,y),mode));
            }
        }
        return true;
    }
    void Pattern(const Surface& tile, Tile mode=Tile::Repeat) {
        for (int y=0; y<h_; ++y) for (int x=0; x<w_; ++x) {
            const int u=(std::min)(tile.w_-1,int(Wrap((float(x)+.5f)/float(tile.w_),mode)*float(tile.w_)));
            const int v=(std::min)(tile.h_-1,int(Wrap((float(y)+.5f)/float(tile.h_),mode)*float(tile.h_)));
            Put(x,y,tile.Read(u,v));
        }
    }
    // 起点与终点定义方向或半径。描边宽度为零时填充整个圆角框。
    // Endpoints specify direction or radius. A zero stroke fills the entire rounded box.
    void GradientRect(Gradient kind, CrimsonColorRGBA start, CrimsonColorRGBA end,
                      float x0, float y0, float x1, float y1, float radius=0, float stroke=0,
                      Tile mode=Tile::Clamp) {
        const float dx=x1-x0, dy=y1-y0, len=std::hypot(dx,dy);
        if (!std::isfinite(len) || len<=0) throw std::invalid_argument("Invalid gradient axis");
        const float hw=float(w_)*.5f, hh=float(h_)*.5f;
        radius=std::clamp(radius,0.f,(std::min)(hw,hh));
        const auto a=Color(start), b=Color(end);
        const float angle=std::atan2(dy,dx);
        for (int y=0; y<h_; ++y) for (int x=0; x<w_; ++x) {
            const float px=float(x)+.5f, py=float(y)+.5f;
            const float qx=std::abs(px-hw)-hw+radius, qy=std::abs(py-hh)-hh+radius;
            const float distance=std::hypot((std::max)(qx,0.f),(std::max)(qy,0.f))+
                (std::min)((std::max)(qx,qy),0.f)-radius;
            const float coverage=Unit(.5f-distance)*(stroke>0 ? Unit(.5f+distance+stroke) : 1.f);
            float t=((px-x0)*dx+(py-y0)*dy)/(len*len);
            if (kind==Gradient::Radial) t=std::hypot(px-x0,py-y0)/len;
            if (kind==Gradient::Conic) t=Wrap((std::atan2(py-y0,px-x0)-angle)/6.283185307f,Tile::Repeat);
            t=Wrap(t,mode);
            Pixel p{};
            for (int i=0; i<4; ++i) p[i]=(a[i]+(b[i]-a[i])*t)*coverage;
            Put(x,y,Composite(p,Read(x,y),Blend::SrcOver));
        }
    }
    void GaussianBlur(float sigma) {
        if (!std::isfinite(sigma) || sigma<0 || sigma>64) throw std::invalid_argument("Invalid blur sigma");
        if (sigma<.01f) return;
        const int r=int(std::ceil(3*sigma));
        std::vector<float> weights(2*r+1);
        float total=0;
        for (int i=-r; i<=r; ++i) total+=(weights[i+r]=std::exp(-float(i*i)/(2*sigma*sigma)));
        for (auto& weight:weights) weight/=total;
        Surface tmp(w_,h_);
        for (int pass=0; pass<2; ++pass) {
            for (int y=0; y<h_; ++y) for (int x=0; x<w_; ++x) {
                Pixel p{};
                for (int i=-r; i<=r; ++i) {
                    const auto sample=Read(std::clamp(x+(pass?0:i),0,w_-1),std::clamp(y+(pass?i:0),0,h_-1));
                    for (int j=0; j<4; ++j) p[j]+=sample[j]*weights[i+r];
                }
                tmp.Put(x,y,p);
            }
            bytes_.swap(tmp.bytes_);
        }
    }
    void BackdropBlur(const Surface& background, int left, int top, float sigma) {
        if (left<0 || top<0 || left>background.w_-w_ || top>background.h_-h_)
            throw std::out_of_range("Invalid backdrop region");
        Surface sample(w_,h_);
        for (int y=0;y<h_;++y) for (int x=0;x<w_;++x) sample.Put(x,y,background.Read(left+x,top+y));
        sample.GaussianBlur(sigma);
        Layer(sample,0,0,Blend::DstOver);
    }
    void DropShadow(int dx, int dy, float sigma, CrimsonColorRGBA color) {
        Surface shadow(*this);
        const auto tint=Color(color);
        for (int y=0;y<h_;++y) for (int x=0;x<w_;++x) {
            auto p=tint;
            const float alpha=Read(x,y)[3];
            for (auto& v:p) v*=alpha;
            shadow.Put(x,y,p);
        }
        shadow.GaussianBlur(sigma);
        Layer(shadow,dx,dy,Blend::DstOver);
    }
    // 颜色矩阵布局与宿主图层滤镜（CrimsonLayerFilter.matrix）一致：5 行 4 列行主序，
    // 前四行是 R/G/B/A 输出通道对 (R,G,B,A) 输入的系数，最后一行（下标 16 到 19）是加性偏移。
    // The matrix layout matches the host layer filter (CrimsonLayerFilter.matrix): 5 rows by 4 columns,
    // row major; the first four rows hold the R/G/B/A output coefficients over (R,G,B,A) inputs and the
    // last row (indices 16 to 19) is the additive offset.
    void ColorMatrix(const std::array<float,20>& matrix) {
        for (int y=0; y<h_; ++y) for (int x=0; x<w_; ++x) {
            const auto p=Read(x,y);
            float v[4]={0,0,0,p[3]};
            if (p[3]>0) for (int i=0;i<3;++i) v[i]=p[2-i]/p[3];
            float out[4]{};
            for (int i=0;i<4;++i) {
                float value=matrix[16+i];
                for (int j=0;j<4;++j) value+=matrix[i*4+j]*v[j];
                out[i]=Unit(value);
            }
            Put(x,y,{out[2]*out[3],out[1]*out[3],out[0]*out[3],out[3]});
        }
    }
};

struct Paint {
    CrimsonColorRGBA color;
    float stroke = 0;
    Blend blend = Blend::SrcOver;
    Gradient gradient = Gradient::Linear;
    Tile tiling = Tile::Clamp;
    float gradientAngle = 0.0f;
    float repeatScale = 1.0f;
    float repeatOffset = 0.0f;
    bool gradientEnabled = false;
    CrimsonColorRGBA colorSecondary{};
    bool gradientVertical = true;
};

// 文字样式：CrimsonDrawTextParams 的 C++ 包装，Apply 自动填写 struct_size 首字段，
// 调用方不必手工维护版本字段；bold/strokeWidth/strokeColor/noWrap 对应新增尾字段，
// 旧宿主按 struct_size 守卫自动忽略它们。DrawList::Text 保持借用语义：批次用户把 Apply 填好的
// 存储交给自己保管到 Flush 返回（与传原始 CrimsonDrawTextParams* 相同），Client::Text 同步提交,
// 直接传 TextStyle 即可。
// Text style: C++ wrapper of CrimsonDrawTextParams whose Apply fills the struct_size first field
// automatically, so callers never maintain the version field by hand; bold/strokeWidth/strokeColor/noWrap map to the
// new tail fields, which older hosts ignore behind the struct_size guard. DrawList::Text keeps its borrow
// semantics: batch users keep the Apply-filled storage alive until Flush returns (same as passing a raw
// CrimsonDrawTextParams*); Client::Text submits synchronously, so passing a TextStyle directly is enough.
struct TextStyle {
    float fontSize = 0.0f;                  // <=0 取宿主默认 18 / <=0 takes the host default of 18
    const CrimsonColorRGBA* color = nullptr; // nullptr 取纯白 / nullptr takes pure white
    int shadowed = 0;                       // 1 开启 2px #181818 原生阴影 / 1 enables the 2px #181818 native shadow
    int textAlignment = 0;                  // 0 左对齐 1 居中 2 右对齐 / 0 leading 1 center 2 trailing
    int paragraphAlignment = 0;             // 0 顶对齐 1 居中 2 底对齐 / 0 near 1 center 2 far
    const wchar_t* fontFamily = nullptr;    // nullptr 绑定游戏原生提取字体 / nullptr binds the extracted game font
    bool bold = false;                      // 合成加粗，不改变 advance 与度量 / synthetic bold, advances and metrics unchanged
    float strokeWidth = 0.0f;               // 逻辑像素；>0 时在填充外叠加描边 / logical pixels; >0 strokes in addition to the fill
    CrimsonColorRGBA strokeColor{0, 0, 0, 255};
    bool noWrap = false;                    // true 禁用自动换行，超宽文本裁剪在一行 / true disables word wrap, overflow clipped to one line
    // 填入调用方提供的存储并返回其指针；storage 必须在提交返回前保持有效。
    // Fills caller-provided storage and returns its pointer; storage must stay alive until the submission returns.
    const CrimsonDrawTextParams* Apply(CrimsonDrawTextParams& storage) const {
        storage = CrimsonDrawTextParams{};
        storage.struct_size = sizeof(CrimsonDrawTextParams);
        storage.font_size = fontSize;
        storage.color = color;
        storage.shadowed = shadowed;
        storage.text_alignment = textAlignment;
        storage.paragraph_alignment = paragraphAlignment;
        storage.custom_font_family = fontFamily;
        storage.bold = bold ? 1u : 0u;
        storage.stroke_width = strokeWidth;
        storage.stroke_color = strokeColor;
        storage.no_wrap = noWrap ? 1u : 0u;
        return &storage;
    }
};

// 批次借用调用方的文字、样式与图片，提交前保持它们有效。
// A batch borrows text, styles and images. Keep them alive through submission.
// 二维仿射变换：行向量约定，等价于 (m11 m12 / m21 m22 / dx dy)，与宿主矩阵同序。
// A 2D affine transform in row-vector order, matching the host matrix.
struct Transform2D {
    float m11 = 1.0f, m12 = 0.0f, m21 = 0.0f, m22 = 1.0f, dx = 0.0f, dy = 0.0f;
    static Transform2D Identity() { return {}; }
    static Transform2D Translation(float x, float y) {
        Transform2D t; t.dx = x; t.dy = y; return t;
    }
    static Transform2D Scale(float x, float y) {
        Transform2D t; t.m11 = x; t.m22 = y; return t;
    }
    static Transform2D Rotation(float radians) {
        const float c = std::cos(radians), s = std::sin(radians);
        Transform2D t; t.m11 = c; t.m12 = s; t.m21 = -s; t.m22 = c; return t;
    }
};

// 层滤镜构造器：每个工厂返回一条与 C 侧 CrimsonLayerFilter 一一对应的滤镜。
// Layer filter builders: each factory returns one filter exactly matching the C CrimsonLayerFilter.
struct LayerFilter {
    CrimsonLayerFilter value{};
    static LayerFilter Blur(float radius, float quality = 0.5f, int edge = CRIMSON_BLUR_EDGE_CLAMP) {
        LayerFilter f;
        f.value.struct_size = sizeof(CrimsonLayerFilter);
        f.value.kind = CRIMSON_LAYER_BLUR;
        f.value.radius = radius;
        f.value.quality = quality;
        f.value.edge = edge;
        return f;
    }
    static LayerFilter Shadow(float radius, Point offset, CrimsonColorRGBA color, float spread = 0.0f) {
        LayerFilter f;
        f.value.struct_size = sizeof(CrimsonLayerFilter);
        f.value.kind = CRIMSON_LAYER_SHADOW;
        f.value.radius = radius;
        f.value.offset[0] = offset.x;
        f.value.offset[1] = offset.y;
        f.value.color = color;
        f.value.spread = spread;
        return f;
    }
    // 矩阵布局与 C 侧 CrimsonLayerFilter.matrix 及 CPU 的 Surface::ColorMatrix 一致：
    // 5 行 4 列行主序，最后一行是加性偏移。
    // The matrix layout matches C-side CrimsonLayerFilter.matrix and the CPU Surface::ColorMatrix helper:
    // 5 rows by 4 columns, row major, last row additive.
    static LayerFilter ColorMatrix(const std::array<float, 20>& matrix, float amount = 1.0f) {
        LayerFilter f;
        f.value.struct_size = sizeof(CrimsonLayerFilter);
        f.value.kind = CRIMSON_LAYER_COLOR_MATRIX;
        for (size_t i = 0; i < 20; ++i) f.value.matrix[i] = matrix[i];
        f.value.matrix_amount = amount;
        return f;
    }
    static LayerFilter Tint(CrimsonColorRGBA color) {
        LayerFilter f;
        f.value.struct_size = sizeof(CrimsonLayerFilter);
        f.value.kind = CRIMSON_LAYER_TINT;
        f.value.color = color;
        return f;
    }
    static LayerFilter Noise(float amount, uint32_t seed = 0) {
        LayerFilter f;
        f.value.struct_size = sizeof(CrimsonLayerFilter);
        f.value.kind = CRIMSON_LAYER_NOISE;
        f.value.amount = amount;
        f.value.seed = seed;
        return f;
    }
};

// 游戏画面图层的兜底色：没有默认值，调用方必须显式给出，因此失败无法被忽略。
// The fallback colour of a game-frame layer: no default value exists, so the caller must supply one and a
// failure cannot be ignored.
struct LayerFallback {
    CrimsonColorRGBA color;
    explicit LayerFallback(CrimsonColorRGBA value) : color(value) {}
};

// 常驻图像：构造时登记，析构或 Release 时释放，因此一帧里反复绘制只上传一次像素。
// A resident image registers on construction and releases on destruction or Release, so repeated draws in one frame
// upload pixels once.
// 与 DrawList::Image 的原始像素重载相比，这个包装不会每帧重传，行材质等反复绘制的图像应当用它。
// Unlike the raw-pixel Image overload, this wrapper never re-uploads, which is what repeatedly drawn artwork such
// as row materials needs.
class ResidentImage {
public:
    ResidentImage() = default;
    ResidentImage(const CrimsonModMenuApiV1& api, const std::uint8_t* pixels, uint32_t width, uint32_t height,
                  uint32_t stride, uint32_t byte_count) : api_(&api) {
        if (pixels && width && height && stride >= width * 4u && std::uint64_t(stride) * height <= byte_count)
            id_ = CRIMSON_API_HAS(api, create_image) ? api.create_image(pixels, width, height, stride, byte_count) : 0;
    }
    ResidentImage(ResidentImage&& other) noexcept : api_(other.api_), id_(other.id_) {
        other.api_ = nullptr;
        other.id_ = 0;
    }
    ResidentImage& operator=(ResidentImage&& other) noexcept {
        if (this != &other) {
            Release();
            api_ = other.api_;
            id_ = other.id_;
            other.api_ = nullptr;
            other.id_ = 0;
        }
        return *this;
    }
    ResidentImage(const ResidentImage&) = delete;
    ResidentImage& operator=(const ResidentImage&) = delete;
    ~ResidentImage() { Release(); }
    // 原地更新已登记常驻图像的像素（要求宽高与创建时一致）。
    // Update the registered resident image's pixels in place (width and height must match creation).
    bool Update(const std::uint8_t* pixels, uint32_t width, uint32_t height, uint32_t stride,
                uint32_t byte_count) const {
        return api_ && id_ && pixels && width && height && stride >= width * 4u &&
               std::uint64_t(stride) * height <= byte_count && CRIMSON_API_HAS(*api_, update_image) &&
               api_->update_image(id_, pixels, width, height, stride, byte_count) != 0;
    }
    // 提前释放；重复调用无副作用，析构时不会二次释放。
    // Release early; a repeated call has no effect and destruction will not release twice.
    void Release() {
        if (api_ && id_ && CRIMSON_API_HAS(*api_, destroy_image)) api_->destroy_image(id_);
        id_ = 0;
    }
    bool Valid() const { return id_ != 0; }
    std::uint64_t Id() const { return id_; }
private:
    const CrimsonModMenuApiV1* api_ = nullptr;
    std::uint64_t id_ = 0;
};

class PathBuilder;

class DrawList {
    std::vector<CrimsonDrawCommand> commands_;
    // 路径点由批次持有副本，链式写法在提交前一直有效；deque 保证既有缓冲区地址稳定。
    // The batch owns a copy of every path point set so a chained call stays valid through submission; a deque
    // keeps existing buffers at stable addresses.
    std::deque<std::vector<CrimsonPathPoint>> paths_;
    // 网格顶点与索引由批次复制并持有，纹理像素仍由调用方借用至同步提交结束。
    // The batch copies and owns mesh vertices and indices; texture pixels remain borrowed until synchronous submission ends.
    std::deque<std::vector<CrimsonDrawMeshVertex>> meshVertices_;
    std::deque<std::vector<uint32_t>> meshIndices_;
    std::deque<std::vector<CrimsonPathPoint>> clipPaths_;
    // 图层与绘制参数的所有权：指针随命令一起提交，因此批次的副本要覆盖到提交返回为止。
    // Ownership of layer and paint data: pointers travel with the command, so the batch copy lives until the
    // submission returns.
    std::deque<CrimsonDrawPaint> paints_;
    std::deque<CrimsonLayerEffect> layers_;
    std::deque<std::vector<CrimsonLayerFilter>> filterChains_;
    CrimsonDrawCommand& Add(CrimsonDrawKind kind, Point a, Point b) {
        auto& c=commands_.emplace_back();
        c.kind=kind; c.left=a.x; c.top=a.y; c.right=b.x; c.bottom=b.y;
        return c;
    }
    // 将 SDK 样式映射到统一绘图参数块，并由批次拥有其生命周期。
    // Map SDK paint options to the unified paint block and let the batch own its lifetime.
    void AttachPaint(CrimsonDrawCommand& command, const Paint& style) {
        command.color_secondary = style.colorSecondary;
        command.gradient_vertical = style.gradientVertical ? 1.0f : 0.0f;
        CrimsonDrawPaint options{};
        options.struct_size = sizeof(options);
        switch (style.blend) {
        case Blend::Clear: options.blend_mode = CRIMSON_BLEND_CLEAR; break;
        case Blend::Src: options.blend_mode = CRIMSON_BLEND_SRC; break;
        case Blend::Dst: options.blend_mode = CRIMSON_BLEND_DST; break;
        case Blend::DstOver: options.blend_mode = CRIMSON_BLEND_DST_OVER; break;
        case Blend::SrcOut: options.blend_mode = CRIMSON_BLEND_SRC_OUT; break;
        case Blend::SrcAtop: options.blend_mode = CRIMSON_BLEND_SRC_ATOP; break;
        case Blend::DstAtop: options.blend_mode = CRIMSON_BLEND_DST_ATOP; break;
        case Blend::Xor: options.blend_mode = CRIMSON_BLEND_XOR; break;
        case Blend::Multiply: options.blend_mode = CRIMSON_BLEND_MULTIPLY; break;
        case Blend::Screen: options.blend_mode = CRIMSON_BLEND_SCREEN; break;
        case Blend::Add: options.blend_mode = CRIMSON_BLEND_ADD; break;
        case Blend::DstOut: options.blend_mode = CRIMSON_BLEND_DST_OUT; break;
        case Blend::DstIn: options.blend_mode = CRIMSON_BLEND_DST_IN; break;
        case Blend::SrcIn: options.blend_mode = CRIMSON_BLEND_SRC_IN; break;
        case Blend::SrcOver: options.blend_mode = CRIMSON_BLEND_NORMAL; break;
        default: throw std::invalid_argument("Blend mode is not supported by Crimson Mod Menu drawing commands");
        }
        switch (style.gradient) {
        case Gradient::Radial: options.gradient_mode = CRIMSON_GRADIENT_RADIAL; break;
        case Gradient::Conic: options.gradient_mode = CRIMSON_GRADIENT_CONIC; break;
        default: options.gradient_mode = CRIMSON_GRADIENT_LINEAR; break;
        }
        options.gradient_tiling = static_cast<int32_t>(style.tiling);
        if (options.gradient_tiling < CRIMSON_GRADIENT_CLAMP || options.gradient_tiling > CRIMSON_GRADIENT_MIRROR ||
            !std::isfinite(style.gradientAngle) || !std::isfinite(style.repeatScale) || !std::isfinite(style.repeatOffset))
            throw std::invalid_argument("Invalid gradient paint options");
        options.gradient_angle = style.gradientAngle;
        options.gradient_repeat_scale = style.repeatScale;
        options.gradient_repeat_offset = style.repeatOffset;
        options.gradient_enabled = style.gradientEnabled ? 1u : 0u;
        paints_.push_back(options);
        command.paint = &paints_.back();
    }
    // 复制或移动后把路径命令重新绑定到本批次的缓冲区，避免指向源批次。
    // Rebind path commands to this batch's buffers after a copy or move so none points at the source batch.
    void RebindPaths() {
        size_t next=0;
        size_t nextClip=0;
        for (auto& c : commands_) {
            // 裁剪路径命令从 clipPaths_ 重绑，填充与描边路径从 paths_ 重绑，两套存储分别按记录顺序对应。
            // Clip path commands rebind from clipPaths_ while fill and stroke paths rebind from paths_; the two
            // stores correspond in recording order separately.
            if (c.kind==CRIMSON_DRAW_STATE_CLIP_PATH) {
                if (nextClip>=clipPaths_.size()) { c.path_points=nullptr; c.path_point_count=0; continue; }
                const auto& stored=clipPaths_[nextClip++];
                c.path_points=stored.data();
                c.path_point_count=static_cast<uint32_t>(stored.size());
                continue;
            }
            if (c.kind!=CRIMSON_DRAW_PATH_FILL && c.kind!=CRIMSON_DRAW_PATH_STROKE) continue;
            if (next>=paths_.size()) { c.path_points=nullptr; c.path_point_count=0; continue; }
            const auto& stored=paths_[next++];
            c.path_points=stored.data();
            c.path_point_count=static_cast<uint32_t>(stored.size());
        }
    }
    // 复制或移动后把绘制参数重新绑定到本批次，避免命令引用源批次内存。
    // Rebind paint blocks after copy or move so commands do not reference source batch memory.
    void RebindPaints() {
        size_t next = 0;
        size_t nextLayer = 0;
        for (auto& command : commands_) {
            if (!command.paint) continue;
            if (next >= paints_.size()) { command.paint = nullptr; continue; }
            auto& paint = paints_[next++];
            command.paint = &paint;
            if (command.kind != CRIMSON_DRAW_LAYER_BEGIN) continue;
            if (nextLayer >= layers_.size()) { paint.layer = nullptr; continue; }
            auto& layer = layers_[nextLayer];
            paint.layer = &layer;
            if (layer.filter_count) {
                if (nextLayer < filterChains_.size()) layer.filters = filterChains_[nextLayer].data();
                else layer.filters = nullptr;
            } else {
                layer.filters = nullptr;
            }
            ++nextLayer;
        }
    }
    // 复制或移动后重新绑定网格数组，确保命令继续引用当前批次的存储。
    // Rebind mesh arrays after copy or move so commands keep pointing into this batch's storage.
    void RebindMeshes() {
        size_t next = 0;
        for (auto& command : commands_) {
            if (command.kind != CRIMSON_DRAW_MESH) continue;
            if (next >= meshVertices_.size() || next >= meshIndices_.size()) {
                command.mesh_vertices = nullptr;
                command.mesh_indices = nullptr;
                continue;
            }
            command.mesh_vertices = meshVertices_[next].data();
            command.mesh_indices = meshIndices_[next].data();
            ++next;
        }
    }
public:
    DrawList() = default;
    DrawList(const DrawList& other) : commands_(other.commands_), paths_(other.paths_),
        meshVertices_(other.meshVertices_), meshIndices_(other.meshIndices_), clipPaths_(other.clipPaths_),
        paints_(other.paints_),
        layers_(other.layers_), filterChains_(other.filterChains_) {
        RebindPaths(); RebindPaints(); RebindMeshes();
    }
    DrawList& operator=(const DrawList& other) {
        if (this!=&other) {
            commands_=other.commands_; paths_=other.paths_; meshVertices_=other.meshVertices_;
            meshIndices_=other.meshIndices_; clipPaths_=other.clipPaths_; paints_=other.paints_; layers_=other.layers_;
            filterChains_=other.filterChains_;
            RebindPaths(); RebindPaints(); RebindMeshes();
        }
        return *this;
    }
    DrawList(DrawList&& other) noexcept : commands_(std::move(other.commands_)), paths_(std::move(other.paths_)),
        meshVertices_(std::move(other.meshVertices_)), meshIndices_(std::move(other.meshIndices_)),
        clipPaths_(std::move(other.clipPaths_)),
        paints_(std::move(other.paints_)), layers_(std::move(other.layers_)),
        filterChains_(std::move(other.filterChains_)) {
        other.commands_.clear(); other.paths_.clear(); other.meshVertices_.clear(); other.meshIndices_.clear();
        other.clipPaths_.clear();
        other.paints_.clear(); other.layers_.clear(); other.filterChains_.clear();
        RebindPaths(); RebindPaints(); RebindMeshes();
    }
    DrawList& operator=(DrawList&& other) noexcept {
        if (this!=&other) {
            commands_=std::move(other.commands_); paths_=std::move(other.paths_);
            meshVertices_=std::move(other.meshVertices_); meshIndices_=std::move(other.meshIndices_);
            clipPaths_=std::move(other.clipPaths_);
            paints_=std::move(other.paints_); layers_=std::move(other.layers_);
            filterChains_=std::move(other.filterChains_);
            other.commands_.clear(); other.paths_.clear(); other.meshVertices_.clear(); other.meshIndices_.clear();
            other.clipPaths_.clear();
            other.paints_.clear(); other.layers_.clear(); other.filterChains_.clear();
            RebindPaths(); RebindPaints(); RebindMeshes();
        }
        return *this;
    }
    void Clear() {
        commands_.clear();
        paths_.clear();
        meshVertices_.clear();
        meshIndices_.clear();
        clipPaths_.clear();
        paints_.clear();
        layers_.clear();
        filterChains_.clear();
        hasLayerFallback_ = false;
    }
    size_t Size() const { return commands_.size(); }
    // 只读访问已记录的命令：调用方可在提交前检查或按宿主能力回退，引用在下次追加或清空后失效。
    // Read-only access to the recorded commands so a caller can inspect them or fall back per host capability;
    // the reference lapses on the next append or clear.
    const CrimsonDrawCommand& At(size_t index) const { return commands_.at(index); }
    const std::vector<CrimsonDrawCommand>& Commands() const { return commands_; }
    void Line(Point a, Point b, Paint paint) {
        auto& c=Add(CRIMSON_DRAW_LINE,a,b);
        c.color=paint.color; c.stroke_width=paint.stroke;
        AttachPaint(c, paint);
    }
    void Polyline(const Point* points, size_t count, Paint paint, bool closed=false) {
        if (!points || count < 2) return;
        for (size_t i=1; i<count; ++i) Line(points[i-1],points[i],paint);
        if (closed && count>2) Line(points[count-1],points[0],paint);
    }
    // 曲线复用直线批次，分段上限与单次提交上限一致。
    // Curves reuse line batches with the same segment limit as a single submission.
    template<class Evaluate>
    void Curve(Evaluate evaluate, Paint paint, unsigned segments=24) {
        segments=std::clamp(segments,1u,unsigned(CRIMSON_DRAW_MAX_COMMANDS));
        Point prev=evaluate(0.f);
        for (unsigned i=1;i<=segments;++i) {
            const Point next=evaluate(float(i)/float(segments));
            Line(prev,next,paint);
            prev=next;
        }
    }
    void Arc(Point center, float radius, float start, float end, Paint paint, unsigned segments=24) {
        Curve([=](float t) {
            const float angle=start+(end-start)*t;
            return Point{center.x+radius*std::cos(angle),center.y+radius*std::sin(angle)};
        },paint,segments);
    }
    void Bezier(Point a, Point b, Point c, Point d, Paint paint, unsigned segments=24) {
        Curve([=](float t) {
            const float s=1-t;
            return Point{s*s*s*a.x+3*s*s*t*b.x+3*s*t*t*c.x+t*t*t*d.x,
                         s*s*s*a.y+3*s*s*t*b.y+3*s*t*t*c.y+t*t*t*d.y};
        },paint,segments);
    }
    void Bezier(Point a, Point b, Point c, Paint paint, unsigned segments=24) {
        Curve([=](float t) {
            const float s=1-t;
            return Point{s*s*a.x+2*s*t*b.x+t*t*c.x,s*s*a.y+2*s*t*b.y+t*t*c.y};
        },paint,segments);
    }
    // 填充一个简单多边形：点集在提交前拷贝到批次内部，首尾自动闭合。
    // Fill one simple polygon: the point set is copied into the batch, which closes the outline implicitly.
    // 点数少于 3 或超过 CRIMSON_DRAW_MAX_PATH_POINTS 时返回 false 且不追加命令。
    // Returns false without appending a command when the count is below 3 or above CRIMSON_DRAW_MAX_PATH_POINTS.
    bool FillPath(const CrimsonPathPoint* points, size_t count, CrimsonColorRGBA color) {
        return AddPath(CRIMSON_DRAW_PATH_FILL,points,count,color,0.f);
    }
    // 描边一条开放折线：线宽取 width，端点与拐点均为圆头圆角。
    // Stroke one open polyline: width supplies the line width, with round caps and round joins.
    // 点数少于 2 或超过 CRIMSON_DRAW_MAX_STROKE_POINTS 时返回 false 且不追加命令。
    // Returns false without appending a command when the count is below 2 or above CRIMSON_DRAW_MAX_STROKE_POINTS.
    bool StrokePath(const CrimsonPathPoint* points, size_t count, CrimsonColorRGBA color, float width) {
        return AddPath(CRIMSON_DRAW_PATH_STROKE,points,count,color,width);
    }
    // 两种路径共用同一份尾字段：几何写在 path_points，包围框取点集范围。
    // Both path kinds share the same tail fields: the geometry lives in path_points and the bounding box covers
    // the point set, so a degenerate horizontal or vertical path stays valid.
    bool AddPath(CrimsonDrawKind kind, const CrimsonPathPoint* points, size_t count, CrimsonColorRGBA color, float width) {
        const bool stroke = kind == CRIMSON_DRAW_PATH_STROKE;
        if (!points || count < (stroke ? 2u : 3u) ||
            count > (stroke ? CRIMSON_DRAW_MAX_STROKE_POINTS : CRIMSON_DRAW_MAX_PATH_POINTS)) return false;
        float left=points[0].x, top=points[0].y, right=left, bottom=top;
        for (size_t i=0;i<count;++i) {
            const auto& p=points[i];
            // 非有限坐标会让三角化与线段失效，因此在记录命令前丢弃。
            // Non-finite coordinates would corrupt the triangulation and the segments, so drop them before recording.
            if (!std::isfinite(p.x) || !std::isfinite(p.y)) return false;
            left=(std::min)(left,p.x); top=(std::min)(top,p.y);
            right=(std::max)(right,p.x); bottom=(std::max)(bottom,p.y);
        }
        paths_.emplace_back(points,points+count);
        auto& c=commands_.emplace_back();
        c.kind=kind; c.left=left; c.top=top; c.right=right; c.bottom=bottom;
        c.color=color; c.stroke_width=width;
        c.path_points=paths_.back().data();
        c.path_point_count=static_cast<uint32_t>(count);
        return true;
    }
    // 路径构建器：从起点开始追加直线与曲线段，最后提交填充或描边。
    // A path builder: start at a point, append line and curve segments, then submit a fill or a stroke.
    PathBuilder Path(Point start);
    void Rect(Point a, Point b, Paint paint, float radius=0) {
        auto& c=Add(radius>0 ? (paint.stroke>0 ? CRIMSON_DRAW_ROUNDED_RECT : CRIMSON_DRAW_FILL_ROUNDED_RECT)
                             : (paint.stroke>0 ? CRIMSON_DRAW_RECT : CRIMSON_DRAW_FILL_RECT),a,b);
        c.color=paint.color; c.stroke_width=paint.stroke; c.radius=radius;
        AttachPaint(c, paint);
    }
    void Ellipse(Point center, float rx, float ry, Paint paint) {
        auto& c=Add(paint.stroke>0 ? CRIMSON_DRAW_ELLIPSE : CRIMSON_DRAW_FILL_ELLIPSE,
                    {center.x-rx,center.y-ry},{center.x+rx,center.y+ry});
        c.color=paint.color; c.stroke_width=paint.stroke;
        AttachPaint(c, paint);
    }
    // 双色线性渐变矩形：vertical 为真时自顶向底从 first 过渡到 second，否则自左向右。
    // 需要重新编译才能使用新类型；旧宿主拒绝时 Flush 返回 false。
    // Two-stop linear gradient rectangle: vertical fades from first to second top to bottom, otherwise left to right.
    // Requires a rebuild; an older host rejects the kind and Flush returns false.
    void Gradient(Point a, Point b, CrimsonColorRGBA first, CrimsonColorRGBA second, bool vertical=true) {
        auto& c=Add(CRIMSON_DRAW_FILL_RECT_GRADIENT,a,b);
        c.color=first; c.color_secondary=second; c.gradient_vertical=vertical ? 1.f : 0.f;
        Paint style{};
        style.color = first;
        style.gradient = Gradient::Linear;
        AttachPaint(c, style);
    }
    void Text(Point a, Point b, const char* value, const CrimsonDrawTextParams* style=nullptr) {
        // 空指针文本会让宿主拒绝整批，与 Polyline 一样在记录前跳过。
        // A null string makes the host reject the whole batch, so skip it before recording, as Polyline does.
        if (!value) return;
        auto& c=Add(CRIMSON_DRAW_TEXT_UTF8,a,b);
        c.utf8=value; c.text_style=style;
    }
    void Text(Point a, Point b, const wchar_t* value, const CrimsonDrawTextParams* style=nullptr) {
        // 同上：空指针不记录，避免一次笔误丢掉整批命令。
        // Same as above: record nothing for a null string so one typo cannot drop the whole batch.
        if (!value) return;
        auto& c=Add(CRIMSON_DRAW_TEXT_WIDE,a,b);
        c.wide=value; c.text_style=style;
    }
    void Image(Point a, Point b, const Surface& image) {
        commands_.push_back(image.Image(a.x,a.y,b.x-a.x,b.y-a.y));
    }
    void Image(Point,Point,Surface&&) = delete;
    // 圆是椭圆的等半径写法，落在既有椭圆类型上。
    // A circle is an ellipse with equal radii on the existing ellipse kind.
    void Circle(Point center, float radius, Paint paint) { Ellipse(center, radius, radius, paint); }
    // 三角形、四边形与一般多边形都是简单多边形填充，不需要新的绘制类型。
    // Triangles, quadrilaterals and general polygons are simple polygon fills and need no draw kind.
    void Triangle(Point a, Point b, Point c, Paint paint) {
        const Point points[3] = {a, b, c};
        PaintPolygon(points, 3, paint);
    }
    void Quad(Point a, Point b, Point c, Point d, Paint paint) {
        const Point points[4] = {a, b, c, d};
        PaintPolygon(points, 4, paint);
    }
    void Polygon(const Point* points, size_t count, Paint paint) { PaintPolygon(points, count, paint); }
    // 此 DrawList 重载把无纹理三角形提交为多边形填充；带 BGRA 像素的重载提交 GPU CRIMSON_DRAW_MESH。
    // This DrawList overload submits untextured triangles as polygon fills; the BGRA pixel overload submits GPU CRIMSON_DRAW_MESH.
    // CPU Surface::Mesh 是独立的软件栅格器，不是 DrawList GPU 网格重载的实现路径。
    // CPU Surface::Mesh is a separate software rasterizer, not the implementation path for the DrawList GPU mesh overload.
    // 网格：逐顶点 UV 的三角形走 GPU 实例批次（CRIMSON_DRAW_MESH），比逐三角形填充少一次三角化。
    // Mesh: triangles with per-vertex UV go to the GPU instance batch as CRIMSON_DRAW_MESH, saving the per-triangle
    // fill triangulation.
    // 不支持该类型的宿主整批返回 0，调用方据此回退到 Surface::Mesh 的 CPU 栅格化。
    // A host without the kind rejects the whole batch, which tells the caller to fall back to Surface::Mesh.
    bool Mesh(const Vertex* vertices, size_t count, const uint32_t* indices, size_t indexCount, Paint paint) {
        if (!vertices || !indices || count == 0 || indexCount < 3 || indexCount % 3) return false;
        meshIndices_.emplace_back(indices, indices + indexCount);
        auto& meshIndices = meshIndices_.back();
        std::vector<CrimsonDrawMeshVertex> converted;
        converted.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            CrimsonDrawMeshVertex v{};
            v.x = vertices[i].position.x;
            v.y = vertices[i].position.y;
            v.color = vertices[i].color;
            v.u = vertices[i].uv.x;
            v.v = vertices[i].uv.y;
            converted.push_back(v);
        }
        meshVertices_.push_back(std::move(converted));
        auto& mesh = meshVertices_.back();
        auto& c = commands_.emplace_back();
        c.kind = CRIMSON_DRAW_MESH;
        // 包围框只描述顶点范围，供裁剪与诊断使用。
        // The bounding box only describes the vertex extent, for clipping and diagnostics.
        float left = mesh[0].x, top = mesh[0].y, right = mesh[0].x, bottom = mesh[0].y;
        for (const auto& v : mesh) {
            left = (std::min)(left, v.x);
            top = (std::min)(top, v.y);
            right = (std::max)(right, v.x);
            bottom = (std::max)(bottom, v.y);
        }
        c.left = left;
        c.top = top;
        c.right = right;
        c.bottom = bottom;
        c.color = paint.color;
        c.mesh_vertices = mesh.data();
        c.mesh_vertex_count = static_cast<uint32_t>(mesh.size());
        c.mesh_indices = meshIndices.data();
        c.mesh_index_count = static_cast<uint32_t>(meshIndices.size());
        return true;
    }
    // 圆角图像：用闭合多边形裁剪作用域把图像裁成圆角，因此圆角在光栅化处生效而不是贴一张蒙版。
    // Rounded image: a closed polygon clip scope rounds the image where the quad is rasterised instead of
    // compositing a mask texture.
    // 宿主不支持多边形裁剪时整批返回 0，调用方改用 Image 或预先圆角化像素。
    // A host without polygon clipping rejects the batch, so the caller uses Image or pre-rounded pixels.
    void ImageRounded(Point a, Point b, const Surface& image, float radius,
                      CrimsonColorRGBA tint = CrimsonColorRGBA{0, 0, 0, 0}) {
        if (radius <= 0.0f) {
            Image(a, b, image, a, b, tint);
            return;
        }
        clipPaths_.push_back(RoundedRectOutline(a, b, radius));
        auto& outline = clipPaths_.back();
        auto& clip = commands_.emplace_back();
        clip.kind = CRIMSON_DRAW_STATE_CLIP_PATH;
        clip.left = a.x; clip.top = a.y; clip.right = b.x; clip.bottom = b.y;
        clip.path_points = outline.data();
        clip.path_point_count = static_cast<uint32_t>(outline.size());
        Image(a, b, image, a, b, tint);
        commands_.emplace_back().kind = CRIMSON_DRAW_STATE_POP;
    }
    // 圆角矩形轮廓：四条边加四段四分之一圆，圆角半径收窄到短边的一半。
    // Rounded-rectangle outline: four edges plus four quarter circles, with the radius clamped to half the short
    // side.
    static std::vector<CrimsonPathPoint> RoundedRectOutline(Point a, Point b, float radius) {
        const float limit = 0.5f * (std::min)(std::fabs(b.x - a.x), std::fabs(b.y - a.y));
        const float r = (std::max)(0.0f, (std::min)(radius, limit));
        std::vector<CrimsonPathPoint> points;
        const float quarter = 1.5707963268f;
        const int steps = 6;
        const auto arc = [&](float cx, float cy, float start) {
            for (int i = 0; i <= steps; ++i) {
                const float t = start + quarter * static_cast<float>(i) / static_cast<float>(steps);
                points.push_back({cx + r * std::cos(t), cy + r * std::sin(t)});
            }
        };
        arc(b.x - r, a.y + r, -quarter);
        arc(b.x - r, b.y - r, 0.0f);
        arc(a.x + r, b.y - r, quarter);
        arc(a.x + r, a.y + r, 2.0f * quarter);
        return points;
    }
    // 记录带 BGRA 纹理的网格；几何数组会复制，像素缓冲区须保持有效到 Flush 返回。
    // Record a textured BGRA mesh; geometry arrays are copied, and the pixel buffer must stay valid until Flush returns.
    bool Mesh(const Vertex* vertices, size_t count, const uint32_t* indices, size_t indexCount,
              const uint8_t* pixels, uint32_t width, uint32_t height, uint32_t stride,
              uint32_t byteCount, Paint paint) {
        if (!vertices || !indices || !pixels || count < 3 || count > CRIMSON_DRAW_MAX_PATH_POINTS ||
            !indexCount || indexCount % 3 || indexCount > CRIMSON_DRAW_MAX_PATH_POINTS * 3u ||
            !width || !height || width > UINT32_MAX / 4u || stride < width * 4u ||
            height > UINT32_MAX / stride || byteCount < stride * height) return false;
        for (size_t i = 0; i < indexCount; ++i) if (indices[i] >= count) return false;
        float left = vertices[0].position.x, right = left;
        float top = vertices[0].position.y, bottom = top;
        auto& storedVertices = meshVertices_.emplace_back();
        storedVertices.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            const auto& v = vertices[i];
            if (!std::isfinite(v.position.x) || !std::isfinite(v.position.y) ||
                !std::isfinite(v.uv.x) || !std::isfinite(v.uv.y)) {
                meshVertices_.pop_back();
                return false;
            }
            left = (std::min)(left, v.position.x); right = (std::max)(right, v.position.x);
            top = (std::min)(top, v.position.y); bottom = (std::max)(bottom, v.position.y);
            storedVertices.push_back({v.position.x, v.position.y, v.color, v.uv.x, v.uv.y});
        }
        meshIndices_.emplace_back(indices, indices + indexCount);
        auto& command = Add(CRIMSON_DRAW_MESH, {left, top}, {right, bottom});
        command.pixels = pixels;
        command.pixel_width = width;
        command.pixel_height = height;
        command.stride = stride;
        command.byte_count = byteCount;
        command.mesh_vertices = storedVertices.data();
        command.mesh_vertex_count = static_cast<uint32_t>(storedVertices.size());
        command.mesh_indices = meshIndices_.back().data();
        command.mesh_index_count = static_cast<uint32_t>(meshIndices_.back().size());
        AttachPaint(command, paint);
        return true;
    }
    // 带源矩形与乘算色的图像：源矩形退化时取整张图，tint.a 为零表示不着色。
    // An image with a source box and a multiply tint: a degenerate box takes the whole image and a zero tint.a
    // means no tinting.
    // 常驻图像绘制：只按标识取图，每帧不再上传像素。
    // Draw a resident image by identity alone, so no pixels travel each frame.
    void Image(Point a, Point b, const ResidentImage& image, Point source0, Point source1,
               CrimsonColorRGBA tint = CrimsonColorRGBA{0, 0, 0, 0}, float opacity = 1.0f) {
        if (!image.Valid()) return;
        auto& c = Add(CRIMSON_DRAW_IMAGE, a, b);
        c.image_id = image.Id();
        c.image_opacity = opacity;
        c.source_left = source0.x;
        c.source_top = source0.y;
        c.source_right = source1.x;
        c.source_bottom = source1.y;
        c.tint = tint;
    }
    void Image(Point a, Point b, const ResidentImage& image) {
        Image(a, b, image, a, b);
    }
    void Image(Point a, Point b, const Surface& image, Point source0, Point source1,
               CrimsonColorRGBA tint = CrimsonColorRGBA{0, 0, 0, 0}) {
        CrimsonDrawCommand c = image.Image(a.x, a.y, b.x - a.x, b.y - a.y);
        c.source_left = source0.x;
        c.source_top = source0.y;
        c.source_right = source1.x;
        c.source_bottom = source1.y;
        c.tint = tint;
        commands_.push_back(c);
    }
    // 将图像映射到任意四边形；图像像素仍由调用方持有至 Flush 返回。
    // Map an image onto an arbitrary quadrilateral; the caller keeps its pixels alive until Flush returns.
    bool ImageQuad(const std::array<Point, 4>& corners, const Surface& image, Paint paint,
                   Point source0 = {0, 0}, Point source1 = {-1, -1}) {
        if (image.Width() <= 0 || image.Height() <= 0 || !image.Data()) return false;
        const float u0 = source0.x / static_cast<float>(image.Width());
        const float v0 = source0.y / static_cast<float>(image.Height());
        const float u1 = source1.x < 0 ? 1.0f : source1.x / static_cast<float>(image.Width());
        const float v1 = source1.y < 0 ? 1.0f : source1.y / static_cast<float>(image.Height());
        const uint64_t stride64 = static_cast<uint64_t>(image.Width()) * 4u;
        const uint64_t bytes64 = stride64 * static_cast<uint64_t>(image.Height());
        for (const Point& p : corners) if (!std::isfinite(p.x) || !std::isfinite(p.y)) return false;
        if (!std::isfinite(u0) || !std::isfinite(v0) || !std::isfinite(u1) || !std::isfinite(v1) ||
            u0 < 0 || v0 < 0 || u1 > 1 || v1 > 1 || u0 >= u1 || v0 >= v1 ||
            bytes64 > UINT32_MAX) return false;
        const Vertex vertices[4] = {
            {corners[0], paint.color, {u0, v0}}, {corners[1], paint.color, {u1, v0}},
            {corners[2], paint.color, {u1, v1}}, {corners[3], paint.color, {u0, v1}}
        };
        const uint32_t indices[6] = {0, 1, 2, 0, 2, 3};
        return Mesh(vertices, 4, indices, 6, image.Data(), static_cast<uint32_t>(image.Width()),
                    static_cast<uint32_t>(image.Height()), static_cast<uint32_t>(stride64),
                    static_cast<uint32_t>(bytes64), paint);
    }
    // 圆角图像通过 GPU 路径裁切多边形实现；角半径按矩形短边限制。
    // Rounded images use GPU path clipping with a polygon; the radius is limited by the shorter rectangle edge.
    bool RoundedImage(Point a, Point b, const Surface& image, float radius) {
        if (image.Width() <= 0 || image.Height() <= 0 || !image.Data() ||
            !std::isfinite(a.x) || !std::isfinite(a.y) || !std::isfinite(b.x) || !std::isfinite(b.y) ||
            !std::isfinite(radius) || radius < 0 || b.x <= a.x || b.y <= a.y) return false;
        if (radius == 0) { Image(a, b, image); return true; }
        radius = (std::min)(radius, (std::min)(b.x-a.x, b.y-a.y) * 0.5f);
        constexpr int segments = 6;
        constexpr float halfPi = 1.5707963267948966f;
        std::array<Point, 4 * segments> points{};
        const Point centers[4] = {{b.x-radius,a.y+radius},{b.x-radius,b.y-radius},
                                  {a.x+radius,b.y-radius},{a.x+radius,a.y+radius}};
        for (int corner=0; corner<4; ++corner) {
            const float start = -halfPi + corner * halfPi;
            for (int step=0; step<segments; ++step) {
                const float angle = start + halfPi * step / segments;
                points[corner*segments+step] = {centers[corner].x + std::cos(angle)*radius,
                                                centers[corner].y + std::sin(angle)*radius};
            }
        }
        auto scope = ClipPath(points.data(), points.size());
        if (!scope.Active()) return false;
        Image(a,b,image);
        return true;
    }
    // 文本编辑器：复用既有句柄绘制，不建立第二条生命周期。
    // Text editor: draws through an existing handle, creating no second lifetime.
    void Editor(CrimsonTextEditorHandle editor, Point a, Point b, const CrimsonTextEditorStyle* style = nullptr) {
        if (!editor) return;
        auto& c = Add(CRIMSON_DRAW_EDITOR, a, b);
        c.editor = editor;
        c.editor_style = style;
    }

    // 状态作用域：析构时自动弹出，提前 return 也不会把状态留给下一条命令。
    // A state scope pops itself in its destructor, so an early return cannot leave state for the next command.
    class StateScope {
    public:
        StateScope() = default;
        StateScope(DrawList* list, bool active, CrimsonDrawKind closeKind = CRIMSON_DRAW_STATE_POP)
            : list_(list), active_(active), closeKind_(closeKind) {}
        StateScope(StateScope&& other) noexcept
            : list_(other.list_), active_(other.active_), closeKind_(other.closeKind_) {
            other.active_ = false;
        }
        StateScope(const StateScope&) = delete;
        StateScope& operator=(const StateScope&) = delete;
        StateScope& operator=(StateScope&&) = delete;
        ~StateScope() { Close(); }
        void Close() {
            if (active_ && list_) {
                // 图层作用域必须用 LAYER_END 收尾：GPU 实例批次路线只有 LAYER_END 会弹出图层操作栈，
                // STATE_POP 只弹状态/裁剪栈，会让图层悬空未闭合，导致整帧叠加层渲染失败。
                // A layer scope must close with LAYER_END: on the GPU instance-batch route only LAYER_END pops
                // the layer operation stack; STATE_POP pops the state/clip stacks only, leaving the layer
                // unclosed and breaking the whole overlay frame.
                if (closeKind_ == CRIMSON_DRAW_LAYER_END) list_->EndLayer();
                else list_->PopState();
            }
            active_ = false;
        }
        bool Active() const { return active_; }
    private:
        DrawList* list_ = nullptr;
        bool active_ = false;
        CrimsonDrawKind closeKind_ = CRIMSON_DRAW_STATE_POP;
    };

    // 裁剪：与当前裁剪相交，作用域结束时自动弹出。
    // Clip: intersects with the active clip and pops when the scope ends.
    StateScope Clip(Point a, Point b) {
        Add(CRIMSON_DRAW_STATE_CLIP, a, b);
        return StateScope(this, true);
    }
    // 椭圆裁剪：按包围框定义设备空间椭圆，支持最多八层嵌套并在作用域结束时恢复。
    // Ellipse clip: the bounds define a device-space ellipse, with up to eight nested scopes restored on exit.
    StateScope ClipEllipse(Point a, Point b) {
        Add(CRIMSON_DRAW_STATE_CLIP_ELLIPSE, a, b);
        return StateScope(this, true);
    }
    // 闭合多边形裁剪：坐标会复制进 DrawList，最多支持四层路径裁剪与三十二个顶点。
    // Closed polygon clip: points are copied into the DrawList, with up to four path clips and thirty-two vertices.
    StateScope ClipPath(const Point* points, size_t count) {
        if (!points || count < 3 || count > CRIMSON_DRAW_MAX_CLIP_PATH_POINTS) return StateScope();
        float left = points[0].x, top = points[0].y, right = left, bottom = top;
        float twiceArea = 0.0f;
        std::vector<CrimsonPathPoint> stored;
        stored.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            if (!std::isfinite(points[i].x) || !std::isfinite(points[i].y)) return StateScope();
            left = (std::min)(left, points[i].x); top = (std::min)(top, points[i].y);
            right = (std::max)(right, points[i].x); bottom = (std::max)(bottom, points[i].y);
            const auto& next = points[(i + 1) % count];
            twiceArea += points[i].x * next.y - points[i].y * next.x;
            stored.push_back({points[i].x, points[i].y});
        }
        if (right <= left || bottom <= top || !std::isfinite(twiceArea) ||
            std::fabs(twiceArea) <= 1.0e-6f) return StateScope();
        paths_.push_back(std::move(stored));
        auto& command = commands_.emplace_back();
        command.kind = CRIMSON_DRAW_STATE_CLIP_PATH;
        command.left = left; command.top = top; command.right = right; command.bottom = bottom;
        command.path_points = paths_.back().data();
        command.path_point_count = static_cast<uint32_t>(count);
        return StateScope(this, true);
    }
    // 变换：与当前变换复合，子变换先作用于几何。
    // Transform: composes with the active transform, applying the child transform to geometry first.
    StateScope Transform(const Transform2D& matrix) {
        auto& c = Add(CRIMSON_DRAW_STATE_TRANSFORM, {0.0f, 0.0f}, {0.0f, 0.0f});
        c.state[0] = matrix.m11;
        c.state[1] = matrix.m12;
        c.state[2] = matrix.m21;
        c.state[3] = matrix.m22;
        c.state[4] = matrix.dx;
        c.state[5] = matrix.dy;
        return StateScope(this, true);
    }
    // 不透明度作用域：后续图元 alpha 乘以该值，析构时自动弹出；当前不会隔离重叠图元再合成。
    // Opacity scope: multiply later primitive alpha by this value and pop on destruction; overlapping primitives are not isolated for group compositing.
    StateScope Opacity(float value) {
        Add(CRIMSON_DRAW_STATE_OPACITY, {0.0f, 0.0f}, {0.0f, 0.0f}).state[0] = value;
        return StateScope(this, true);
    }
    // 简单图层：Surface 回调逐图元应用裁剪与透明度，GPU 后端隔离离屏结果后统一按透明度合成。
    // Simple layer: Surface callbacks apply clipping and opacity per primitive; GPU backends isolate the content offscreen and composite it once with the layer opacity.
    StateScope Layer(float opacity) { return Opacity(opacity); }
    void PopState() { commands_.emplace_back().kind = CRIMSON_DRAW_STATE_POP; }

    // 自有内容图层：两条路线都支持离屏隔离与统一透明度，滤镜在 D3D11 与 D3D12 上都已接入并逐像素验证；
    // 取不到滤镜能力的后端按不带滤镜绘制（或按 fallback 跳过），畸形滤镜链整条作废且只记录一条日志。
    // 只有游戏画面请求仍会被当前所有宿主拒绝，调用方必须检查 Flush 结果并自行绘制兜底。
    // Own-content layer: both routes support offscreen isolation and group opacity, and the filters are connected
    // and pixel-verified on D3D11 and D3D12 alike; a backend without filter support draws unfiltered (or skips, per
    // the fallback) and a malformed chain is dropped whole with one logged line. Only the game-frame request is
    // still refused by every current host, so the caller must check Flush and draw its own fallback.
    StateScope Layer(Point a, Point b, float opacity, std::initializer_list<LayerFilter> filters) {
        if (!BeginLayer(a, b, opacity, filters, nullptr, 0)) return StateScope();
        return StateScope(this, true, CRIMSON_DRAW_LAYER_END);
    }
    // 游戏画面图层请求当前会被所有宿主拒绝：整批提交失败时 SDK 用调用方给定的兜底色填充图层范围重试一次，
    // Flush 仍返回 false，调用方仍须检查返回值并决定是否再绘制自己的兜底内容。
    // Every current host rejects a game-frame layer request: when the whole batch fails the SDK retries once by
    // filling the layer bounds with the caller-supplied fallback colour, Flush still returns false, and the caller
    // must still check the return value and decide whether to draw its own fallback content.
    StateScope GameFrameLayer(Point a, Point b, float opacity, std::initializer_list<LayerFilter> filters,
                              LayerFallback fallback) {
        if (!BeginLayer(a, b, opacity, filters, &fallback.color, 1)) return StateScope();
        return StateScope(this, true, CRIMSON_DRAW_LAYER_END);
    }
    // 结束最近打开的图层；StateScope 析构也会调用它。
    // End the innermost open layer; a StateScope destructor calls it too.
    void EndLayer() { commands_.emplace_back().kind = CRIMSON_DRAW_LAYER_END; }

private:
    // 多边形填充：描边宽度为零时填充，否则按闭合折线描边。
    // Polygon fill: a zero stroke width fills, and any width strokes the closed polyline.
    void PaintPolygon(const Point* points, size_t count, Paint paint) {
        if (!points || count < 3 || count > CRIMSON_DRAW_MAX_PATH_POINTS) return;
        std::vector<CrimsonPathPoint> converted;
        converted.reserve(count + 1);
        for (size_t i = 0; i < count; ++i) converted.push_back({points[i].x, points[i].y});
        if (paint.stroke > 0) {
            converted.push_back(converted.front());
            StrokePath(converted.data(), converted.size(), paint.color, paint.stroke);
            return;
        }
        FillPath(converted.data(), converted.size(), paint.color);
    }
    bool BeginLayer(Point a, Point b, float opacity, std::initializer_list<LayerFilter> filters,
                    const CrimsonColorRGBA* fallback, int includeGameFrame) {
        // 超过接口限制的滤镜链在记录前拒绝，绝不静默丢掉效果后继续绘制。
        // Reject a filter chain above the interface limit before recording instead of silently dropping its effects.
        if (filters.size() > CRIMSON_MAX_LAYER_FILTERS) return false;
        filterChains_.emplace_back();
        auto& chain = filterChains_.back();
        for (const auto& filter : filters) chain.push_back(filter.value);
        CrimsonLayerEffect layer{};
        layer.struct_size = sizeof(CrimsonLayerEffect);
        layer.left = a.x;
        layer.top = a.y;
        layer.right = b.x;
        layer.bottom = b.y;
        layer.opacity = opacity;
        layer.include_game_frame = includeGameFrame;
        layer.filter_count = static_cast<uint32_t>(chain.size());
        layer.filters = chain.empty() ? nullptr : chain.data();
        layers_.push_back(layer);
        CrimsonDrawPaint paint{};
        paint.struct_size = sizeof(CrimsonDrawPaint);
        paint.blend_mode = CRIMSON_BLEND_NORMAL;
        paint.gradient_mode = CRIMSON_GRADIENT_AXIS;
        paint.layer = &layers_.back();
        paints_.push_back(paint);
        auto& command = Add(CRIMSON_DRAW_LAYER_BEGIN, a, b);
        command.paint = &paints_.back();
        command.state[0] = opacity;
        if (fallback) {
            // 兜底色与图层范围随本层记下，Flush 整批失败时用兜底色填充该范围重试一次。
            // The fallback colour and the layer bounds are remembered with the layer so a failed Flush retries
            // once by filling those bounds with the fallback colour.
            layerFallback_ = *fallback;
            layerFallbackLeft_ = a.x;
            layerFallbackTop_ = a.y;
            layerFallbackRight_ = b.x;
            layerFallbackBottom_ = b.y;
            hasLayerFallback_ = true;
        }
        return true;
    }

    CrimsonColorRGBA layerFallback_{};
    float layerFallbackLeft_ = 0.0f;
    float layerFallbackTop_ = 0.0f;
    float layerFallbackRight_ = 0.0f;
    float layerFallbackBottom_ = 0.0f;
    bool hasLayerFallback_ = false;

public:
    // 仅含几何、文字、图片和椭圆裁剪的列表允许分批提交，裁剪作用域在批次边界恢复。
    // Geometry, text and image lists with ellipse clips can submit in batches, replaying clips at each boundary.
    // 超限列表分批时已接受的批次会保留；任一批次失败返回 false。
    // For an oversized list, accepted batches remain visible and a rejected batch returns false.
    bool FlushClipBatches(const CrimsonModMenuApiV1& api) {
        if (commands_.size() <= CRIMSON_DRAW_MAX_COMMANDS) return Flush(api);
        if (!CRIMSON_API_HAS(api, submit_draw_commands)) {
            Clear();
            return false;
        }
        unsigned depth = 0;
        for (const auto& command : commands_) {
            if (command.kind == CRIMSON_DRAW_STATE_CLIP_ELLIPSE) {
                if (++depth <= CRIMSON_MAX_CLIP_DEPTH) continue;
            } else if (command.kind == CRIMSON_DRAW_STATE_POP) {
                if (depth) { --depth; continue; }
            } else if (command.kind == CRIMSON_DRAW_TEXT_UTF8 || command.kind == CRIMSON_DRAW_TEXT_WIDE ||
                       command.kind == CRIMSON_DRAW_BGRA || command.kind == CRIMSON_DRAW_IMAGE ||
                       command.kind == CRIMSON_DRAW_PATH_FILL || command.kind == CRIMSON_DRAW_PATH_STROKE ||
                       command.kind == CRIMSON_DRAW_FILL_RECT || command.kind == CRIMSON_DRAW_FILL_ROUNDED_RECT ||
                       command.kind == CRIMSON_DRAW_FILL_ELLIPSE) {
                continue;
            }
            Clear();
            return false;
        }
        if (depth) {
            Clear();
            return false;
        }

        std::vector<CrimsonDrawCommand> clips;
        std::vector<CrimsonDrawCommand> batch;
        clips.reserve(CRIMSON_MAX_CLIP_DEPTH);
        batch.reserve(CRIMSON_DRAW_MAX_COMMANDS);
        CrimsonDrawCommand pop{};
        pop.kind = CRIMSON_DRAW_STATE_POP;
        bool accepted = true;
        for (const auto& command : commands_) {
            if (batch.size() == CRIMSON_DRAW_MAX_COMMANDS - CRIMSON_MAX_CLIP_DEPTH) {
                batch.insert(batch.end(), clips.size(), pop);
                accepted &= api.submit_draw_commands(batch.data(), static_cast<uint32_t>(batch.size())) != 0;
                batch.assign(clips.begin(), clips.end());
            }
            batch.push_back(command);
            if (command.kind == CRIMSON_DRAW_STATE_CLIP_ELLIPSE) clips.push_back(command);
            else if (command.kind == CRIMSON_DRAW_STATE_POP) clips.pop_back();
        }
        accepted &= api.submit_draw_commands(batch.data(), static_cast<uint32_t>(batch.size())) != 0;
        Clear();
        return accepted;
    }

    bool Flush(const CrimsonModMenuApiV1& api) {
        if (commands_.empty()) return true;
        // 状态与图层会跨命令保持；分块提交会让超限批次只画一部分或拆断作用域。
        // State and layer scopes span commands; chunking would partially draw an oversized batch or split a scope.
        if (commands_.size() > CRIMSON_DRAW_MAX_COMMANDS || !CRIMSON_API_HAS(api, submit_draw_commands)) {
            Clear();
            return false;
        }
        // 宿主同步复制本批次及嵌套指针；调用返回后无论成功与否都释放本地借用存储。
        // The host copies the batch and nested pointers synchronously; release borrowed storage after the call,
        // whether it succeeds or fails.
        const bool submitted = api.submit_draw_commands(commands_.data(), static_cast<uint32_t>(commands_.size())) != 0;
        // 整批被拒且本层登记了兜底色：用兜底色填充图层范围提交一次，让失败可见而不是静默丢帧；返回值仍报告
        // 内容未提交，调用方照旧检查 Flush 结果。
        // The batch was refused and this layer registered a fallback colour: submit one fill of the layer bounds
        // with that colour so the failure stays visible instead of silently dropping the frame; the return value
        // still reports the content as not submitted, so the caller keeps checking the Flush result.
        if (!submitted && hasLayerFallback_) {
            CrimsonDrawCommand fallbackCommand{};
            fallbackCommand.kind = CRIMSON_DRAW_FILL_RECT;
            fallbackCommand.left = layerFallbackLeft_;
            fallbackCommand.top = layerFallbackTop_;
            fallbackCommand.right = layerFallbackRight_;
            fallbackCommand.bottom = layerFallbackBottom_;
            fallbackCommand.color = layerFallback_;
            api.submit_draw_commands(&fallbackCommand, 1);
        }
        Clear();
        return submitted;
    }
};

// 路径构建器：从起点开始记录折线点，曲线段在内部展平，最后按填充或描边提交。
// A path builder: start at a point, record polyline points, flatten curve segments internally and then submit
// the run as a fill or a stroke.
// 点集由批次拥有副本，因此链式写法在提交前一直有效，不需要调用方保留数组。
// The batch owns a copy of the points, so a chained call needs no caller-owned array and stays valid through
// submission.
//     batch.Path({24, 80}).LineTo({80, 62}).CubicTo({120, 40}, {180, 96}, {252, 58}).Stroke(color, 2.0f);
class PathBuilder {
public:
    PathBuilder(DrawList& list, Point start) : list_(&list) { MoveTo(start); }

    // 开始新的单轮廓路径。此前的点不会再参与下一次提交。
    // Start a new single-contour path. Previous points are discarded from the next submission.
    PathBuilder& MoveTo(Point start) {
        points_.clear();
        overflowed_ = false;
        Append(start);
        return *this;
    }

    // 用弧度描述圆弧，连接当前点与圆弧起点。
    // Append a circular arc in radians, connecting the current point to its start.
    PathBuilder& ArcTo(Point center, float radius, float start, float end, unsigned segments = 24) {
        if (!std::isfinite(radius) || radius <= 0 || !std::isfinite(start) || !std::isfinite(end) ||
            !std::isfinite(end - start)) {
            overflowed_ = true;
            return *this;
        }
        segments = std::clamp(segments, 1u, 128u);
        for (unsigned i = 0; i <= segments; ++i) {
            const float t = float(i) / float(segments);
            const float angle = start + (end - start) * t;
            Append({center.x + radius * std::cos(angle), center.y + radius * std::sin(angle)});
        }
        return *this;
    }

    PathBuilder& BezierTo(Point control, Point to, unsigned segments = 16) {
        return QuadraticTo(control, to, segments);
    }
    PathBuilder& BezierTo(Point first, Point second, Point to, unsigned segments = 16) {
        return CubicTo(first, second, to, segments);
    }
    // 追加一段直线到新端点。
    // Append a straight segment to a new endpoint.
    PathBuilder& LineTo(Point to) {
        Append(to);
        return *this;
    }
    // 追加一段二次贝塞尔曲线，展平为 segments 段直线，默认 16 段。
    // Append one quadratic Bezier segment flattened into segments straight segments, 16 by default.
    PathBuilder& QuadraticTo(Point control, Point to, unsigned segments=16) {
        const Point from=Last();
        segments=std::clamp(segments,1u,128u);
        for (unsigned i=1;i<=segments;++i) {
            const float t=float(i)/float(segments), s=1.f-t;
            Append({s*s*from.x+2.f*s*t*control.x+t*t*to.x,
                    s*s*from.y+2.f*s*t*control.y+t*t*to.y});
        }
        return *this;
    }
    // 追加一段三次贝塞尔曲线，展平为 segments 段直线，默认 16 段。
    // Append one cubic Bezier segment flattened into segments straight segments, 16 by default.
    PathBuilder& CubicTo(Point control1, Point control2, Point to, unsigned segments=16) {
        const Point from=Last();
        segments=std::clamp(segments,1u,128u);
        for (unsigned i=1;i<=segments;++i) {
            const float t=float(i)/float(segments), s=1.f-t;
            Append({s*s*s*from.x+3.f*s*s*t*control1.x+3.f*s*t*t*control2.x+t*t*t*to.x,
                    s*s*s*from.y+3.f*s*s*t*control1.y+3.f*s*t*t*control2.y+t*t*t*to.y});
        }
        return *this;
    }
    // 描边时回到起点形成闭合轮廓；填充本来就自动闭合，因此对填充没有影响。
    // Return to the start point so a stroke closes its outline; a fill closes implicitly and needs no call.
    PathBuilder& Close() {
        if (points_.size()>2 && !overflowed_) Append({points_.front().x, points_.front().y});
        return *this;
    }
    // 将已展平路径用作闭合多边形裁剪；路径点复制到 DrawList 后可继续安全修改构建器。
    // Use the flattened path as a closed polygon clip; the DrawList copies its points so the builder may be reused.
    DrawList::StateScope Clip() {
        if (overflowed_ || !list_ || points_.size() < 3 ||
            points_.size() > CRIMSON_DRAW_MAX_CLIP_PATH_POINTS) return DrawList::StateScope();
        size_t count = points_.size();
        if (count > 1 && points_.front().x == points_.back().x && points_.front().y == points_.back().y) --count;
        std::vector<Point> points;
        points.reserve(count);
        for (size_t i = 0; i < count; ++i) points.push_back({points_[i].x, points_[i].y});
        return list_->ClipPath(points.data(), points.size());
    }
    // 提交简单多边形填充；点数不足 3 个或已超上限时返回 false。
    // Submit a simple polygon fill; returns false when fewer than 3 points or the cap is exceeded.
    bool Fill(CrimsonColorRGBA color) { return Submit(CRIMSON_DRAW_PATH_FILL,color,0.f); }
    // 提交圆头折线描边，线宽取 width；点数不足 2 个时返回 false。
    // Submit a round-capped polyline stroke with the given width; returns false with fewer than 2 points.
    bool Stroke(CrimsonColorRGBA color, float width) { return Submit(CRIMSON_DRAW_PATH_STROKE,color,width); }
    // 当前记录的点数。
    // The number of points recorded so far.
    size_t Size() const { return points_.size(); }
    // 点数是否已超单条路径上限，此时提交必然失败。
    // Whether the point count already exceeds the per-path cap, in which case every submission fails.
    bool Overflowed() const { return overflowed_; }
private:
    Point Last() const { return {points_.back().x, points_.back().y}; }
    void Append(Point p) {
        if (overflowed_ || points_.size()>=CRIMSON_DRAW_MAX_PATH_POINTS) { overflowed_=true; return; }
        points_.push_back({p.x, p.y});
    }
    bool Submit(CrimsonDrawKind kind, CrimsonColorRGBA color, float width) {
        if (overflowed_ || !list_) return false;
        size_t count=points_.size();
        // 填充忽略重复的闭合点，避免三角化出现零面积三角形。
        // A fill ignores a repeated closing point so the triangulation never sees a zero-area triangle.
        if (kind==CRIMSON_DRAW_PATH_FILL && count>1 &&
            points_.front().x==points_.back().x && points_.front().y==points_.back().y) --count;
        return list_->AddPath(kind,points_.data(),count,color,width);
    }
    DrawList* list_;
    std::vector<CrimsonPathPoint> points_;
    bool overflowed_=false;
};

inline PathBuilder DrawList::Path(Point start) { return PathBuilder(*this,start); }

// 宿主和 SDK 共用的语言代码。Auto 和系统语言检测由宿主处理。
// Shared by the host and SDK. Auto and locale detection belong to the host.
namespace language {
inline constexpr char English[] = "eng";
inline constexpr char SimplifiedChinese[] = "zho-cn";
inline constexpr char TraditionalChinese[] = "zho-tw";
inline constexpr char Korean[] = "kor";
inline constexpr char Japanese[] = "jpn";
inline constexpr char German[] = "ger";
inline constexpr char French[] = "fre";
inline constexpr char SpanishSpain[] = "spa-es";
inline constexpr char SpanishMexico[] = "spa-mx";
inline constexpr char BrazilianPortuguese[] = "por-br";
inline constexpr char Russian[] = "rus";
inline constexpr char Italian[] = "ita";
inline constexpr char Polish[] = "pol";
inline constexpr char Turkish[] = "tur";
inline constexpr char Arabic[] = "ara";

struct Entry {
    const char* code;
    const char* aliases[10];
};

inline constexpr Entry Languages[] = {
    {English, {"en", "en-us", "en-gb", "english"}},
    {SimplifiedChinese, {"zh", "zh-cn", "zh-hans", "zh-sg", "chs", "cn", "schinese", "simplifiedchinese"}},
    {TraditionalChinese, {"zh-tw", "zh-hk", "zh-mo", "zh-hant", "cht", "tw", "tchinese", "traditionalchinese"}},
    {Korean, {"ko", "ko-kr", "kr", "korean", "koreana"}},
    {Japanese, {"ja", "ja-jp", "jp", "japanese"}},
    {German, {"de", "de-de", "deu", "german"}},
    {French, {"fr", "fr-fr", "fra", "french"}},
    {SpanishSpain, {"es", "es-es", "spanish"}},
    {SpanishMexico, {"es-mx", "es-419", "latam"}},
    {BrazilianPortuguese, {"pt", "pt-br", "pt-pt", "brazilian", "brazilianportuguese", "portuguese"}},
    {Russian, {"ru", "ru-ru", "russian"}},
    {Italian, {"it", "it-it", "italian"}},
    {Polish, {"pl", "pl-pl", "polish"}},
    {Turkish, {"tr", "tr-tr", "turkish"}},
    {Arabic, {"ar", "ar-sa", "arabic"}},
};

inline std::string Normalize(std::string_view code) {
    while (!code.empty() && (code.front() == ' ' || code.front() == '\t')) code.remove_prefix(1);
    while (!code.empty() && (code.back() == ' ' || code.back() == '\t')) code.remove_suffix(1);
    std::string out(code);
    for (char& c : out) {
        if (c == '_') c = '-';
        else if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
    }
    return out;
}

inline const Entry* Find(std::string_view normalized) {
    for (const auto& entry : Languages)
        if (normalized == entry.code) return &entry;
    for (const auto& entry : Languages) {
        for (const auto* alias : entry.aliases) {
            if (!alias) break;
            if (normalized == alias) return &entry;
        }
    }
    return nullptr;
}
} // namespace language


// 构造字符串值
// Build a string setting value
inline CrimsonSettingValue Value(const char* text) { CrimsonSettingValue v{}; v.type = CRIMSON_VALUE_STRING; v.str_val = text; return v; }
// 构造整数值
// Build an int setting value
inline CrimsonSettingValue Value(int n) { CrimsonSettingValue v{}; v.type = CRIMSON_VALUE_INT; v.int_val = n; return v; }
// 构造浮点值
// Build a float setting value
inline CrimsonSettingValue Value(float n) { CrimsonSettingValue v{}; v.type = CRIMSON_VALUE_FLOAT; v.float_val = n; return v; }
// 构造布尔值（内部存为 0/1）
// Build a bool setting value (stored internally as 0/1)
inline CrimsonSettingValue Value(bool b) { CrimsonSettingValue v{}; v.type = CRIMSON_VALUE_BOOL; v.bool_val = b ? 1 : 0; return v; }
// 构造 RGBA 颜色值
// Build an RGBA color setting value
inline CrimsonSettingValue Value(CrimsonColorRGBA c) { CrimsonSettingValue v{}; v.type = CRIMSON_VALUE_COLOR; v.color_val = c; return v; }

// 构造通用设置项；给定值同时作为默认值与当前值
// Build a generic setting item; the given value becomes both default and current value
inline CrimsonModSettingItem Item(CrimsonControlType kind, const char* key, const char* title, CrimsonSettingValue value = {}) {
    CrimsonModSettingItem i{};
    i.key = key;
    i.title = title;
    i.control_type = kind;
    i.current_value = value;
    i.default_value = value;
    return i;
}

// 标记设置项在保存更改后需要重启游戏；实际延迟应用由模组负责。
// Mark an item as requiring a game restart after saving changes; the mod owns deferred application.
inline CrimsonModSettingItem RequiresRestart(CrimsonModSettingItem item, bool required = true) {
    item.requires_restart = required ? 1 : 0;
    return item;
}

// 构造布尔开关项
// Build a toggle (bool switch) item
inline CrimsonModSettingItem Toggle(const char* key, const char* title, bool def_val, const char* desc = nullptr) {
    auto i = Item(CRIMSON_CONTROL_TOGGLE, key, title, Value(def_val));
    i.description = desc;
    return i;
}

// 构造浮点滑条项（含范围、步进与显示格式）
// Build a float slider item with range, step and display format
inline CrimsonModSettingItem Slider(const char* key, const char* title, float def_val, float min_v, float max_v, float step = 0.05f, const char* fmt = "%.2f", const char* desc = nullptr) {
    auto i = Item(CRIMSON_CONTROL_SLIDER, key, title, Value(def_val));
    i.description = desc;
    i.constraints.min_value = min_v;
    i.constraints.max_value = max_v;
    i.constraints.step = step;
    i.constraints.value_format = fmt;
    return i;
}

// 构造整数滑条项（内部以浮点约束存储并标记 is_integer）
// Build an integer slider item (stored as float constraints with is_integer flag)
inline CrimsonModSettingItem IntSlider(const char* key, const char* title, int def_val, int min_v, int max_v, int step = 1, const char* fmt = "%d", const char* desc = nullptr) {
    auto i = Item(CRIMSON_CONTROL_SLIDER, key, title, Value(def_val));
    i.description = desc;
    i.constraints.min_value = static_cast<float>(min_v);
    i.constraints.max_value = static_cast<float>(max_v);
    i.constraints.step = static_cast<float>(step);
    i.constraints.is_integer = 1;
    i.constraints.value_format = fmt;
    return i;
}

// 构造数字输入项（可选整数模式，未给格式时按是否整数选择 "%d"/"%.2f"）
// Build a number input item (optional integer mode; format defaults to "%d" or "%.2f")
inline CrimsonModSettingItem Number(const char* key, const char* title, float def_val, float min_v, float max_v, float step = 1.0f, bool is_int = false, const char* fmt = nullptr, const char* desc = nullptr) {
    auto i = Item(CRIMSON_CONTROL_NUMBER, key, title, is_int ? Value(static_cast<int>(def_val)) : Value(def_val));
    i.description = desc;
    i.constraints.min_value = min_v;
    i.constraints.max_value = max_v;
    i.constraints.step = step;
    i.constraints.is_integer = is_int ? 1 : 0;
    i.constraints.value_format = fmt ? fmt : (is_int ? "%d" : "%.2f");
    return i;
}

template <size_t N>
// 构造下拉枚举项（选项数量由模板参数 N 在编译期确定）
// Build a dropdown item (option count deduced from template parameter N at compile time)
inline CrimsonModSettingItem Dropdown(const char* key, const char* title, int def_idx, const char* const (&opts)[N], const char* desc = nullptr) {
    auto i = Item(CRIMSON_CONTROL_DROPDOWN, key, title, Value(def_idx));
    i.description = desc;
    i.constraints.options = opts;
    i.constraints.option_count = static_cast<uint32_t>(N);
    return i;
}

template <size_t N>
// 构造“枚举 + 动作按钮”项
// Build an enum-plus-action-button item
inline CrimsonModSettingItem EnumButton(const char* key, const char* title, int def_idx, const char* const (&opts)[N], const char* btn_text = "Apply", const char* desc = nullptr) {
    auto i = Item(CRIMSON_CONTROL_ENUM_BUTTON, key, title, Value(def_idx));
    i.description = desc;
    i.constraints.options = opts;
    i.constraints.option_count = static_cast<uint32_t>(N);
    i.constraints.button_text = btn_text;
    return i;
}

// 构造动作按钮项
// Build an action button item
inline CrimsonModSettingItem Button(const char* key, const char* title, const char* btn_text = "Run", const char* desc = nullptr) {
    auto i = Item(CRIMSON_CONTROL_BUTTON, key, title);
    i.description = desc;
    i.constraints.button_text = btn_text;
    return i;
}

// 构造单行文本输入项
// Build a single-line text input item
inline CrimsonModSettingItem Text(const char* key, const char* title, const char* def_val = "", uint32_t max_len = 64, const char* desc = nullptr) {
    auto i = Item(CRIMSON_CONTROL_TEXT, key, title, Value(def_val));
    i.description = desc;
    i.constraints.max_length = max_len;
    return i;
}

// 构造多行文本输入项
// Build a multi-line text input item
inline CrimsonModSettingItem MultilineText(const char* key, const char* title, const char* def_val = "", uint32_t max_len = 512, const char* desc = nullptr) {
    auto i = Item(CRIMSON_CONTROL_MULTILINE_TEXT, key, title, Value(def_val));
    i.description = desc;
    i.constraints.max_length = max_len;
    return i;
}

// 构造日期项（YYYY-MM-DD，长度上限固定为 10）
// Build a date item (YYYY-MM-DD, max length fixed to 10)
inline CrimsonModSettingItem Date(const char* key, const char* title, const char* def_yyyy_mm_dd = "2026-01-01", const char* desc = nullptr) {
    auto i = Item(CRIMSON_CONTROL_DATE, key, title, Value(def_yyyy_mm_dd));
    i.description = desc;
    i.constraints.max_length = 10;
    return i;
}

// 构造时间项（HH:MM:SS，长度上限固定为 8）
// Build a time item (HH:MM:SS, max length fixed to 8)
inline CrimsonModSettingItem Time(const char* key, const char* title, const char* def_hh_mm_ss = "12:00:00", const char* desc = nullptr) {
    auto i = Item(CRIMSON_CONTROL_TIME, key, title, Value(def_hh_mm_ss));
    i.description = desc;
    i.constraints.max_length = 8;
    return i;
}

// 构造键盘按键绑定项
// Build a keyboard keybind item
inline CrimsonModSettingItem Keybind(const char* key, const char* title, const char* def_val = "", const char* desc = nullptr) {
    auto i = Item(CRIMSON_CONTROL_KEYBIND, key, title, Value(def_val));
    i.description = desc;
    return i;
}

// 构造手柄按键绑定项
// Build a gamepad button bind item
inline CrimsonModSettingItem GamepadBind(const char* key, const char* title, const char* def_val = "", const char* desc = nullptr) {
    auto i = Item(CRIMSON_CONTROL_GAMEPAD_BIND, key, title, Value(def_val));
    i.description = desc;
    return i;
}

// 构造 RGBA 颜色选择项
// Build an RGBA color picker item
inline CrimsonModSettingItem Color(const char* key, const char* title, CrimsonColorRGBA def_val, const char* desc = nullptr) {
    auto i = Item(CRIMSON_CONTROL_COLOR, key, title, Value(def_val));
    i.description = desc;
    return i;
}

// 构造 RGB 颜色选择项
// Build an RGB color picker item
inline CrimsonModSettingItem ColorRgb(const char* key, const char* title, std::uint8_t red,
                                      std::uint8_t green, std::uint8_t blue, const char* desc = nullptr) {
    auto i = Item(CRIMSON_CONTROL_COLOR_RGB, key, title, Value(CrimsonColorRGBA{red, green, blue, 255}));
    i.description = desc;
    return i;
}

// 构造只读长文本说明块（正文放在 description，read_only 置 1）
// Build a read-only long-text block (body goes to description, read_only set to 1)
inline CrimsonModSettingItem LongText(const char* key, const char* title, const char* body) {
    auto i = Item(CRIMSON_CONTROL_LONG_TEXT, key, title);
    i.description = body;
    i.read_only = 1;
    return i;
}

// 构造自绘行，默认纯展示；交互行需显式启用 focusable，初始高度之后可实时修改。
// Build a display-only custom row by default; interactive rows explicitly enable focusable and may update their height later.
inline CrimsonModSettingItem CustomRow(const char* key, const char* title, float height = 64.0f, const char* desc = nullptr, bool focusable = false) {
    auto i = Item(CRIMSON_CONTROL_CUSTOM_ROW, key, title);
    i.description = desc;
    i.constraints.custom_height = height;
    i.read_only = focusable ? 0 : 1;
    return i;
}

// 构造空设置行 / 空动作行（右侧无控件，类似空白按钮；整行可点击激活或作为排版项）
// Build an empty setting / action row (no right-side control, acts like a blank action button)
inline CrimsonModSettingItem EmptyRow(const char* key, const char* title, const char* desc = nullptr) {
    auto i = Item(CRIMSON_CONTROL_EMPTY_ROW, key, title);
    i.description = desc;
    return i;
}

// 构造原生排序项控件（原生支持上下移动调整次序与开关启用）
// Build a native reorder item control (native support for moving up/down and toggling enabled state)
inline CrimsonModSettingItem ReorderItem(const char* key, const char* title, bool enabled, int32_t order_idx, int32_t order_tot, const char* desc = nullptr) {
    auto i = Item(CRIMSON_CONTROL_REORDER_ITEM, key, title, Value(enabled));
    i.description = desc;
    i.constraints.order_index = order_idx;
    i.constraints.order_total = order_tot;
    return i;
}

// 按键绑定描述：手柄使用按钮位掩码，键鼠使用 VK；修饰位 1=Ctrl、2=Alt、4=Shift。
// Binding descriptor: gamepad uses button bits, keyboard and mouse use VK; modifier bits are 1=Ctrl, 2=Alt, 4=Shift.
struct Binding { bool gamepad = false; unsigned code = 0, modifiers = 0; };

namespace binding_detail {

struct NamedCode { std::string_view name; unsigned code; };

// 配置名称与 CrimsonRoute 对齐；额外覆盖鼠标、左右修饰键和标点键。
// Config names match CrimsonRoute, with additional mouse, sided modifier and punctuation keys.
inline constexpr NamedCode kKeys[] = {
    {"MouseLeft", VK_LBUTTON}, {"MouseRight", VK_RBUTTON}, {"Cancel", VK_CANCEL},
    {"MouseMiddle", VK_MBUTTON}, {"MouseX1", VK_XBUTTON1}, {"MouseX2", VK_XBUTTON2},
    {"Backspace", VK_BACK}, {"Tab", VK_TAB}, {"Clear", VK_CLEAR}, {"Enter", VK_RETURN},
    {"Shift", VK_SHIFT}, {"Ctrl", VK_CONTROL}, {"Alt", VK_MENU}, {"Pause", VK_PAUSE},
    {"CapsLock", VK_CAPITAL}, {"Escape", VK_ESCAPE}, {"Space", VK_SPACE},
    {"PageUp", VK_PRIOR}, {"PageDown", VK_NEXT}, {"End", VK_END}, {"Home", VK_HOME},
    {"Left", VK_LEFT}, {"Up", VK_UP}, {"Right", VK_RIGHT}, {"Down", VK_DOWN},
    {"Select", VK_SELECT}, {"Print", VK_PRINT}, {"Execute", VK_EXECUTE},
    {"PrintScreen", VK_SNAPSHOT}, {"Insert", VK_INSERT}, {"Delete", VK_DELETE}, {"Help", VK_HELP},
    {"LeftWin", VK_LWIN}, {"RightWin", VK_RWIN}, {"Apps", VK_APPS}, {"Sleep", VK_SLEEP},
    {"NumpadMultiply", VK_MULTIPLY}, {"NumpadAdd", VK_ADD}, {"NumpadSeparator", VK_SEPARATOR},
    {"NumpadSubtract", VK_SUBTRACT}, {"NumpadDecimal", VK_DECIMAL}, {"NumpadDivide", VK_DIVIDE},
    {"NumLock", VK_NUMLOCK}, {"ScrollLock", VK_SCROLL},
    {"LeftShift", VK_LSHIFT}, {"RightShift", VK_RSHIFT}, {"LeftCtrl", VK_LCONTROL},
    {"RightCtrl", VK_RCONTROL}, {"LeftAlt", VK_LMENU}, {"RightAlt", VK_RMENU},
    {"BrowserBack", VK_BROWSER_BACK}, {"BrowserForward", VK_BROWSER_FORWARD},
    {"BrowserRefresh", VK_BROWSER_REFRESH}, {"BrowserStop", VK_BROWSER_STOP},
    {"BrowserSearch", VK_BROWSER_SEARCH}, {"BrowserFavorites", VK_BROWSER_FAVORITES},
    {"BrowserHome", VK_BROWSER_HOME}, {"VolumeMute", VK_VOLUME_MUTE},
    {"VolumeDown", VK_VOLUME_DOWN}, {"VolumeUp", VK_VOLUME_UP},
    {"MediaNext", VK_MEDIA_NEXT_TRACK}, {"MediaPrevious", VK_MEDIA_PREV_TRACK},
    {"MediaStop", VK_MEDIA_STOP}, {"MediaPlayPause", VK_MEDIA_PLAY_PAUSE},
    {"Semicolon", VK_OEM_1}, {"Plus", VK_OEM_PLUS}, {"Comma", VK_OEM_COMMA},
    {"Minus", VK_OEM_MINUS}, {"Period", VK_OEM_PERIOD}, {"Slash", VK_OEM_2},
    {"Backtick", VK_OEM_3}, {"LeftBracket", VK_OEM_4}, {"Backslash", VK_OEM_5},
    {"RightBracket", VK_OEM_6}, {"Quote", VK_OEM_7}, {"Oem8", VK_OEM_8}, {"Oem102", VK_OEM_102},
};

// 手柄名称及输出次序与 CrimsonRoute 一致，另加本项目支持的左右扳机。
// Gamepad names and output order match CrimsonRoute, extended with this project's trigger support.
inline constexpr NamedCode kButtons[] = {
    {"DPadUp", XINPUT_GAMEPAD_DPAD_UP}, {"DPadDown", XINPUT_GAMEPAD_DPAD_DOWN},
    {"DPadLeft", XINPUT_GAMEPAD_DPAD_LEFT}, {"DPadRight", XINPUT_GAMEPAD_DPAD_RIGHT},
    {"Start", XINPUT_GAMEPAD_START}, {"Back", XINPUT_GAMEPAD_BACK},
    {"LeftStick", XINPUT_GAMEPAD_LEFT_THUMB}, {"RightStick", XINPUT_GAMEPAD_RIGHT_THUMB},
    {"LeftShoulder", XINPUT_GAMEPAD_LEFT_SHOULDER}, {"RightShoulder", XINPUT_GAMEPAD_RIGHT_SHOULDER},
    {"A", XINPUT_GAMEPAD_A}, {"B", XINPUT_GAMEPAD_B},
    {"X", XINPUT_GAMEPAD_X}, {"Y", XINPUT_GAMEPAD_Y},
    {"LeftTrigger", 65536u}, {"RightTrigger", 131072u},
};

inline std::string_view Trim(std::string_view text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == text.npos) return {};
    return text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

inline bool NameEquals(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c; };
    for (std::size_t i = 0; i < a.size(); ++i) if (lower(a[i]) != lower(b[i])) return false;
    return true;
}

inline bool Number(std::string_view text, unsigned& value) {
    if (text.empty()) return false;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return error == std::errc{} && end == text.data() + text.size();
}

inline unsigned KeyCode(std::string_view name) {
    if (name.size() == 1) {
        char c = name.front();
        if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) return c;
    }
    unsigned n = 0;
    if (NameEquals(name.substr(0, 1), "F") && Number(name.substr(1), n) && n >= 1 && n <= 24)
        return VK_F1 + n - 1;
    if (NameEquals(name.substr(0, 6), "Numpad") && Number(name.substr(6), n) && n <= 9)
        return VK_NUMPAD0 + n;
    for (const auto& key : kKeys) if (NameEquals(name, key.name)) return key.code;
    if (NameEquals(name, "Control")) return VK_CONTROL;
    if (NameEquals(name, "Esc")) return VK_ESCAPE;
    if (NameEquals(name, "Menu") || NameEquals(name, "Application")) return VK_APPS;
    // 无通用名称的扩展虚拟键保留明确的 VK_ 名称，确保录制结果可往返。
    // Unnamed extended virtual keys use explicit VK_ names so captured bindings round-trip.
    if (NameEquals(name.substr(0, 3), "VK_") && Number(name.substr(3), n) && n >= 1 && n <= 254) return n;
    return 0;
}

inline std::string KeyName(unsigned code) {
    if ((code >= 'A' && code <= 'Z') || (code >= '0' && code <= '9')) return std::string(1, static_cast<char>(code));
    if (code >= VK_F1 && code <= VK_F24) return "F" + std::to_string(code - VK_F1 + 1);
    if (code >= VK_NUMPAD0 && code <= VK_NUMPAD9) return "Numpad" + std::to_string(code - VK_NUMPAD0);
    for (const auto& key : kKeys) if (code == key.code) return std::string(key.name);
    return "VK_" + std::to_string(code);
}

// 绑定名称内部工具命名空间结束。
// End of the internal binding-name helpers.
}

// 解析可读绑定：键盘用 Ctrl+A，手柄用 A,B；调用方必须按字段类型区分同名按键。
// Parse readable bindings: Ctrl+A for keyboard, A,B for gamepad; callers select the device from the field type.
inline bool ParseBinding(std::string_view text, Binding& out, bool gamepad = false) {
    using namespace binding_detail;
    out = {};
    text = Trim(text);
    if (text.empty()) return false;
    Binding parsed{gamepad};
    while (true) {
        const auto separator = text.find(gamepad ? ',' : '+');
        const auto token = Trim(text.substr(0, separator));
        if (token.empty()) return false;
        if (gamepad) {
            unsigned code = 0;
            for (const auto& button : kButtons) if (NameEquals(token, button.name)) { code = button.code; break; }
            if (!code || (parsed.code & code)) return false;
            parsed.code |= code;
        } else if (separator != text.npos) {
            const unsigned key = KeyCode(token);
            const unsigned modifier = key == VK_CONTROL ? 1u : key == VK_MENU ? 2u : key == VK_SHIFT ? 4u : 0u;
            if (!modifier || (parsed.modifiers & modifier)) return false;
            parsed.modifiers |= modifier;
        } else {
            parsed.code = KeyCode(token);
            if (!parsed.code) return false;
        }
        if (separator == text.npos) break;
        text.remove_prefix(separator + 1);
    }
    out = parsed;
    return true;
}

// 保存统一的可读名称：键盘修饰键以加号连接，手柄按钮以逗号连接，空串表示解绑。
// Save canonical readable names: plus-separated keyboard modifiers, comma-separated gamepad buttons, empty for unbound.
inline std::string SerializeBinding(const Binding& b) {
    if (!b.code) return {};
    std::string text;
    if (b.gamepad) {
        if (b.code & ~0x3f3ffu) return {};
        for (const auto& button : binding_detail::kButtons) {
            if (!(b.code & button.code)) continue;
            if (!text.empty()) text += ',';
            text += button.name;
        }
    } else {
        if (b.code > 254 || b.modifiers > 7) return {};
        if (b.modifiers & 1) text += "Ctrl+";
        if (b.modifiers & 2) text += "Alt+";
        if (b.modifiers & 4) text += "Shift+";
        text += binding_detail::KeyName(b.code);
    }
    return text;
}

// 汇总手柄输入位：保留 wButtons 的 0xf3ff 位，左右扳机超过阈值时分别置位 65536(bit16)/131072(bit17)
// Gather gamepad input bits: keep the 0xf3ff bits of wButtons; left/right trigger past threshold set 65536 (bit16) or 131072 (bit17)
inline unsigned PadButtons(const XINPUT_GAMEPAD& p) {
    return (p.wButtons & 0xf3ffu) | (p.bLeftTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD ? 65536u : 0u) | (p.bRightTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD ? 131072u : 0u);
}

// 判断绑定是否命中当前输入状态
// Check whether the binding matches the current input state
inline bool Matches(const Binding& b, unsigned modifiers, unsigned vk, bool keyDown, unsigned padButtons) {
    // code 为 0 表示未绑定，永不匹配
    // code == 0 means unbound, never matches
    if (!b.code) return false;
    // 手柄按位与命中；键盘要求按键按下且 VK 与修饰键完全一致
    // Gamepad matches by bitwise AND; keyboard requires key down plus exact VK and modifiers
    return b.gamepad ? (padButtons & b.code) == b.code : keyDown && vk == b.code && modifiers == b.modifiers;
}

// 序列化与解析范围双滑块值（"low,high" 格式）
// Serialize and parse dual-thumb range slider values ("low,high" format)
inline std::string FormatRangeValue(float low, float high, bool is_integer = false) {
    if (!std::isfinite(low) || !std::isfinite(high)) return {};
    char buffer[128];
    auto format = [&](char* begin, float value) {
        if (!is_integer) return std::to_chars(begin, buffer + sizeof(buffer), value,
            std::chars_format::general, std::numeric_limits<float>::max_digits10);
        const double rounded = std::round(static_cast<double>(value));
        if (rounded < (std::numeric_limits<int32_t>::min)() || rounded > (std::numeric_limits<int32_t>::max)())
            return std::to_chars_result{begin, std::errc::result_out_of_range};
        return std::to_chars(begin, buffer + sizeof(buffer), static_cast<int32_t>(rounded));
    };
    auto first = format(buffer, low);
    if (first.ec != std::errc{} || first.ptr == buffer + sizeof(buffer)) return {};
    *first.ptr++ = ',';
    const auto second = format(first.ptr, high);
    return second.ec == std::errc{} ? std::string(buffer, second.ptr) : std::string{};
}

// 解析范围双滑块值（支持 "low,high" 或 "low~high"）
// Parse a range slider string (supports "low,high" or "low~high")
inline bool ParseRangeValue(std::string_view text, float& out_low, float& out_high) {
    const std::size_t sep = text.find_first_of(",~");
    if (sep == std::string_view::npos) return false;
    // 使用固定小数点并要求完整消费字段，失败时保留调用方输出。
    // Use a fixed decimal point and consume each complete field, preserving caller outputs on failure.
    const auto parse = [](std::string_view field, float& value) {
        const auto start = field.find_first_not_of(" \t\r\n\f\v");
        if (start == std::string_view::npos) return false;
        field = field.substr(start, field.find_last_not_of(" \t\r\n\f\v") - start + 1);
        if (field.front() == '+') {
            field.remove_prefix(1);
            if (!field.empty() && (field.front() == '-' || field.front() == '+')) return false;
        }
        if (field.empty()) return false;
        const auto result = std::from_chars(field.data(), field.data() + field.size(), value);
        return result.ec == std::errc{} && result.ptr == field.data() + field.size() && std::isfinite(value);
    };
    float a = 0, b = 0;
    if (!parse(text.substr(0, sep), a) || !parse(text.substr(sep + 1), b)) return false;
    out_low = (a <= b) ? a : b;
    out_high = (a <= b) ? b : a;
    return true;
}

// crimson 辅助函数命名空间结束。
// End of the crimson helper namespace.
}

// v1 客户端一次协商后复用函数表；模组对象绑定 ID，减少重复参数。
// The v1 client negotiates once and reuses its table; mod objects bind IDs to reduce repeated arguments.
#include <windows.h>
#include <string>
#include <utility>
#include <cstring>

// 保留调用方的 Win32 宏；类定义不随 ANSI、Unicode 或精简头文件选项变化。
// Preserve caller Win32 macros and keep the class definition identical across ANSI, Unicode and lean-header options.
#pragma push_macro("DrawText")
#pragma push_macro("PlaySound")
#undef DrawText
#undef PlaySound

namespace crimson::v1 {
namespace detail {
inline HMODULE HostModule() {    const auto host = GetModuleHandleW(L"CrimsonModMenu.asi");
    return host ? host : GetModuleHandleW(nullptr);
}
}

// 只接受版本 1 的完整成员前缀；失败清零且可重试。
// Accept only complete member prefixes of version 1; failures clear output and permit retry.
inline bool LoadApi(CrimsonModMenuApiV1& out, HMODULE host = detail::HostModule()) {
    out = {};
    if (!host) return false;
    const auto query = reinterpret_cast<CrimsonModMenuGetApiFn>(GetProcAddress(host, "CrimsonModMenu_GetApi"));
    if (!query) return false;
    CrimsonModMenuApiV1 api{};
    if (!query(CRIMSON_MOD_MENU_API_VERSION_1, &api, sizeof(api)) ||
        api.api_version != CRIMSON_MOD_MENU_API_VERSION_1 || api.struct_size < CRIMSON_MOD_MENU_API_V1_BASE_SIZE ||
        api.struct_size > sizeof(api) || (api.struct_size-CRIMSON_MOD_MENU_API_V1_BASE_SIZE)%sizeof(void*) != 0) return false;
    if (!(api.register_mod &&
        api.unregister_mod &&
        api.set_binding_filter &&
        api.update_item &&
        api.create_text_editor &&
        api.destroy_text_editor &&
        api.default_text_editor_style &&
        api.draw_text_editor &&
        api.get_text_editor_text &&
        api.set_text_editor_text &&
        api.focus_text_editor &&
        api.update_tab_content &&
        api.set_section_visible &&
        api.open_custom_page &&
        api.close_custom_page &&
        api.get_visible_items &&
        api.is_menu_open &&
        api.draw_text_utf8 &&
        api.draw_text_wide &&
        api.refresh &&
        api.set_item_callbacks &&
        api.set_overlay_layer &&
        api.show_dialog &&
        api.close_dialog)) return false;
    // 旧宿主只返回已知前缀；尾部保持清零，声明存在的成员必须非空。
    // Older hosts return a known prefix; keep its tail zero and require every advertised member to be nonnull.
    if (api.struct_size >= offsetof(CrimsonModMenuApiV1,set_tab_actions) + sizeof(api.set_tab_actions) && !api.set_tab_actions) return false;
    if (api.struct_size >= offsetof(CrimsonModMenuApiV1,set_tab_managed) + sizeof(api.set_tab_managed) && !api.set_tab_managed) return false;
    if (api.struct_size >= offsetof(CrimsonModMenuApiV1,set_item_presentation) + sizeof(api.set_item_presentation) && !api.set_item_presentation) return false;
    if (api.struct_size >= offsetof(CrimsonModMenuApiV1,set_item_icon) + sizeof(api.set_item_icon) && !api.set_item_icon) return false;
    if (api.struct_size >= offsetof(CrimsonModMenuApiV1,set_table_cell_styles) + sizeof(api.set_table_cell_styles) && !api.set_table_cell_styles) return false;
    if (api.struct_size >= offsetof(CrimsonModMenuApiV1,copy_active_language) + sizeof(api.copy_active_language) && !api.copy_active_language) return false;
    if (api.struct_size >= offsetof(CrimsonModMenuApiV1,overlay_state) + sizeof(api.overlay_state) && !api.overlay_state) return false;
    if (api.struct_size >= offsetof(CrimsonModMenuApiV1,copy_game_font) + sizeof(api.copy_game_font) && !api.copy_game_font) return false;
    if (api.struct_size >= offsetof(CrimsonModMenuApiV1,game_font_revision) + sizeof(api.game_font_revision) && !api.game_font_revision) return false;
    if (api.struct_size >= offsetof(CrimsonModMenuApiV1,enable_host_persistence) + sizeof(api.enable_host_persistence) && !api.enable_host_persistence) return false;
    if (api.struct_size >= offsetof(CrimsonModMenuApiV1,get_stored_value) + sizeof(api.get_stored_value) && !api.get_stored_value) return false;
    if (api.struct_size >= offsetof(CrimsonModMenuApiV1,set_item_chart) + sizeof(api.set_item_chart) && !api.set_item_chart) return false;
    if (api.struct_size >= offsetof(CrimsonModMenuApiV1,push_chart_sample) + sizeof(api.push_chart_sample) && !api.push_chart_sample) return false;
    if (api.struct_size >= offsetof(CrimsonModMenuApiV1,show_toast) + sizeof(api.show_toast) && !api.show_toast) return false;
    if (api.struct_size >= offsetof(CrimsonModMenuApiV1,cancel_toast) + sizeof(api.cancel_toast) && !api.cancel_toast) return false;
    if (api.struct_size >= offsetof(CrimsonModMenuApiV1,set_hotkey_listener) + sizeof(api.set_hotkey_listener) && !api.set_hotkey_listener) return false;
    if (api.struct_size >= offsetof(CrimsonModMenuApiV1,set_hotkey_enabled) + sizeof(api.set_hotkey_enabled) && !api.set_hotkey_enabled) return false;
    if (api.struct_size >= offsetof(CrimsonModMenuApiV1,audio_is_available) + sizeof(api.audio_is_available) && !api.audio_is_available) return false;
    if (api.struct_size >= offsetof(CrimsonModMenuApiV1,play_ui_sound) + sizeof(api.play_ui_sound) && !api.play_ui_sound) return false;
    if (api.struct_size >= offsetof(CrimsonModMenuApiV1,play_ui_event) + sizeof(api.play_ui_event) && !api.play_ui_event) return false;
    if (api.struct_size >= offsetof(CrimsonModMenuApiV1,ui_sound_event_name) + sizeof(api.ui_sound_event_name) && !api.ui_sound_event_name) return false;
    if (api.struct_size >= offsetof(CrimsonModMenuApiV1,update_toast) + sizeof(api.update_toast) && !api.update_toast) return false;
    if (api.struct_size >= offsetof(CrimsonModMenuApiV1,dismiss_toast) + sizeof(api.dismiss_toast) && !api.dismiss_toast) return false;
    if (api.struct_size >= offsetof(CrimsonModMenuApiV1,set_item_tooltip) + sizeof(api.set_item_tooltip) && !api.set_item_tooltip) return false;
    if (api.struct_size >= offsetof(CrimsonModMenuApiV1,show_knowledge_popup) + sizeof(api.show_knowledge_popup) && !api.show_knowledge_popup) return false;
    if (api.struct_size >= offsetof(CrimsonModMenuApiV1,set_item_radial) + sizeof(api.set_item_radial) && !api.set_item_radial) return false;
    if (api.struct_size >= offsetof(CrimsonModMenuApiV1,show_input_dialog) + sizeof(api.show_input_dialog) && !api.show_input_dialog) return false;
    if (api.struct_size >= offsetof(CrimsonModMenuApiV1,show_multiline_input_dialog) + sizeof(api.show_multiline_input_dialog) && !api.show_multiline_input_dialog) return false;
    if (api.struct_size >= offsetof(CrimsonModMenuApiV1,open_custom_page_ex) + sizeof(api.open_custom_page_ex) && !api.open_custom_page_ex) return false;
    if (api.struct_size >= offsetof(CrimsonModMenuApiV1,is_mod_enabled) + sizeof(api.is_mod_enabled) && !api.is_mod_enabled) return false;
    if (api.struct_size >= offsetof(CrimsonModMenuApiV1,set_enabled_listener) + sizeof(api.set_enabled_listener) && !api.set_enabled_listener) return false;
    if (api.struct_size >= offsetof(CrimsonModMenuApiV1,set_discard_callback) + sizeof(api.set_discard_callback) && !api.set_discard_callback) return false;
    if (api.struct_size >= offsetof(CrimsonModMenuApiV1,set_item_radial_options) + sizeof(api.set_item_radial_options) && !api.set_item_radial_options) return false;
    if (api.struct_size >= offsetof(CrimsonModMenuApiV1,set_item_radial_state) + sizeof(api.set_item_radial_state) && !api.set_item_radial_state) return false;
    if (api.struct_size >= offsetof(CrimsonModMenuApiV1,scroll_tab) + sizeof(api.scroll_tab) && !api.scroll_tab) return false;
    if (api.struct_size >= offsetof(CrimsonModMenuApiV1,get_tab_scroll) + sizeof(api.get_tab_scroll) && !api.get_tab_scroll) return false;
    // 校验 struct_size 覆盖的每一个后续表项，避免宿主宣称支持却返回空指针。
    // Validate every remaining advertised member within struct_size so null function pointers are rejected.
#define CMM_REQUIRE_ADVERTISED(member) \
    if (api.struct_size >= offsetof(CrimsonModMenuApiV1, member) + sizeof(api.member) && !api.member) return false
    CMM_REQUIRE_ADVERTISED(configure_mod_log);
    CMM_REQUIRE_ADVERTISED(log_mod_message);
    CMM_REQUIRE_ADVERTISED(flush_mod_log);
    CMM_REQUIRE_ADVERTISED(copy_mod_log_path);
    CMM_REQUIRE_ADVERTISED(scan_module_info);
    CMM_REQUIRE_ADVERTISED(scan_pattern);
    CMM_REQUIRE_ADVERTISED(scan_resolve);
    CMM_REQUIRE_ADVERTISED(scan_rtti_vtable);
    CMM_REQUIRE_ADVERTISED(install_hook);
    CMM_REQUIRE_ADVERTISED(install_hooks);
    CMM_REQUIRE_ADVERTISED(install_export_hook);
    CMM_REQUIRE_ADVERTISED(install_rtti_vtable_hook);
    CMM_REQUIRE_ADVERTISED(scan_and_install_hook);
    CMM_REQUIRE_ADVERTISED(enable_hook);
    CMM_REQUIRE_ADVERTISED(disable_hook);
    CMM_REQUIRE_ADVERTISED(set_hooks_enabled);
    CMM_REQUIRE_ADVERTISED(set_hook_priority);
    CMM_REQUIRE_ADVERTISED(remove_hook);
    CMM_REQUIRE_ADVERTISED(remove_mod_hooks);
    CMM_REQUIRE_ADVERTISED(get_hook_info);
    CMM_REQUIRE_ADVERTISED(list_target_hooks);
    CMM_REQUIRE_ADVERTISED(inspect_target_detour);
    CMM_REQUIRE_ADVERTISED(list_mod_hooks);
    CMM_REQUIRE_ADVERTISED(get_hook_diagnostics);
    CMM_REQUIRE_ADVERTISED(get_overlay_frame_info);
    CMM_REQUIRE_ADVERTISED(get_mod_data_dir);
    CMM_REQUIRE_ADVERTISED(get_mod_file_path);
    CMM_REQUIRE_ADVERTISED(file_open);
    CMM_REQUIRE_ADVERTISED(file_read);
    CMM_REQUIRE_ADVERTISED(file_write);
    CMM_REQUIRE_ADVERTISED(file_seek);
    CMM_REQUIRE_ADVERTISED(file_size);
    CMM_REQUIRE_ADVERTISED(file_flush);
    CMM_REQUIRE_ADVERTISED(file_close);
    CMM_REQUIRE_ADVERTISED(file_replace);
    CMM_REQUIRE_ADVERTISED(file_delete);
    CMM_REQUIRE_ADVERTISED(file_exists);
    CMM_REQUIRE_ADVERTISED(file_import_legacy);
    CMM_REQUIRE_ADVERTISED(file_copy);
    CMM_REQUIRE_ADVERTISED(ini_parse);
    CMM_REQUIRE_ADVERTISED(ini_release);
    CMM_REQUIRE_ADVERTISED(ini_get);
    CMM_REQUIRE_ADVERTISED(ini_visit);
    CMM_REQUIRE_ADVERTISED(ini_set);
    CMM_REQUIRE_ADVERTISED(ini_append);
    CMM_REQUIRE_ADVERTISED(ini_copy_text);
    CMM_REQUIRE_ADVERTISED(ini_update);
    CMM_REQUIRE_ADVERTISED(memory_is_readable);
    CMM_REQUIRE_ADVERTISED(memory_is_executable);
    CMM_REQUIRE_ADVERTISED(read_mod_log);
    CMM_REQUIRE_ADVERTISED(visit_mod_logs);
    CMM_REQUIRE_ADVERTISED(read_key_down);
    CMM_REQUIRE_ADVERTISED(read_gamepad);
    CMM_REQUIRE_ADVERTISED(memory_query);
    CMM_REQUIRE_ADVERTISED(memory_read);
    CMM_REQUIRE_ADVERTISED(windows_hook_install);
    CMM_REQUIRE_ADVERTISED(windows_hook_remove);
    CMM_REQUIRE_ADVERTISED(scan_imports);
    CMM_REQUIRE_ADVERTISED(prepare_hook_memory);
    CMM_REQUIRE_ADVERTISED(get_overlay_backend);
    CMM_REQUIRE_ADVERTISED(set_mod_key_hints);
    CMM_REQUIRE_ADVERTISED(set_item_function_icon);
    CMM_REQUIRE_ADVERTISED(report_save_failure);
    CMM_REQUIRE_ADVERTISED(is_input_captured);
    CMM_REQUIRE_ADVERTISED(register_mod_owned);
    CMM_REQUIRE_ADVERTISED(unregister_mod_owned);
    CMM_REQUIRE_ADVERTISED(open_custom_page_owned);
    CMM_REQUIRE_ADVERTISED(set_overlay_layer_owned);
    CMM_REQUIRE_ADVERTISED(submit_draw_commands);
    CMM_REQUIRE_ADVERTISED(draw_editor);
    CMM_REQUIRE_ADVERTISED(get_font_info);
    CMM_REQUIRE_ADVERTISED(set_draw_layer);
    CMM_REQUIRE_ADVERTISED(measure_text);
    CMM_REQUIRE_ADVERTISED(create_image);
    CMM_REQUIRE_ADVERTISED(destroy_image);
    CMM_REQUIRE_ADVERTISED(get_output_color_info);
    CMM_REQUIRE_ADVERTISED(get_frame_counter);
    CMM_REQUIRE_ADVERTISED(set_tab_custom_page);
    CMM_REQUIRE_ADVERTISED(set_mod_custom_page);
    CMM_REQUIRE_ADVERTISED(draw_control);
    CMM_REQUIRE_ADVERTISED(focus_control);
    CMM_REQUIRE_ADVERTISED(get_theme_palette);
    CMM_REQUIRE_ADVERTISED(draw_keyguide);
    CMM_REQUIRE_ADVERTISED(draw_scrollbar);
    CMM_REQUIRE_ADVERTISED(draw_tab_bar);
    CMM_REQUIRE_ADVERTISED(draw_section_header);
    CMM_REQUIRE_ADVERTISED(draw_panel_sheet);
    CMM_REQUIRE_ADVERTISED(begin_scroll_area);
    CMM_REQUIRE_ADVERTISED(end_scroll_area);
    CMM_REQUIRE_ADVERTISED(update_image);
    CMM_REQUIRE_ADVERTISED(get_font_size_info);
#undef CMM_REQUIRE_ADVERTISED
    static_assert(offsetof(CrimsonModMenuApiV1, get_font_size_info) + sizeof(api.get_font_size_info) == sizeof(api),
                  "Update LoadApi validation when extending CrimsonModMenuApiV1");
    std::memset(reinterpret_cast<unsigned char*>(&api)+api.struct_size,0,sizeof(api)-api.struct_size);
    out = api;
    return true;
}

// 独立便利调用也通过主表；长期持有的 Client 与 Mod 复用已协商表。
// Standalone convenience calls use the main table; long-lived Client and Mod objects reuse their negotiated table.
inline CrimsonToastHandle ShowToast(const char* mod_id, const CrimsonToast& toast, HMODULE host = detail::HostModule()) {
    CrimsonModMenuApiV1 api{};
    return LoadApi(api,host) && api.show_toast ? api.show_toast(mod_id,&toast) : 0;
}
inline bool CancelToast(const char* mod_id, CrimsonToastHandle handle, HMODULE host = detail::HostModule()) {
    CrimsonModMenuApiV1 api{};
    return LoadApi(api,host) && api.cancel_toast && api.cancel_toast(mod_id,handle);
}
inline bool EnableHostPersistence(const char* mod_id, uint32_t flags = CRIMSON_HOST_PERSISTENCE_DEFAULT,
                                  HMODULE host = detail::HostModule()) {
    CrimsonModMenuApiV1 api{};
    return LoadApi(api,host) && api.enable_host_persistence && api.enable_host_persistence(mod_id,flags);
}

// 安全复制 UTF-8 字符串到宿主提供的输出缓冲区，始终保证空字符结尾。
// Safely copy a UTF-8 string into a host-provided output buffer, always null-terminating.
inline int CopyUtf8Output(std::string_view src, char* out_buf, size_t out_buf_size) noexcept {
    if (!out_buf || out_buf_size == 0) return 0;
    const size_t n = (src.size() < out_buf_size - 1) ? src.size() : (out_buf_size - 1);
    if (n > 0) std::memcpy(out_buf, src.data(), n);
    out_buf[n] = '\0';
    return 1;
}

inline int CopyUtf8Output(const char* src, char* out_buf, size_t out_buf_size) noexcept {
    return CopyUtf8Output(src ? std::string_view(src) : std::string_view(), out_buf, out_buf_size);
}

// 管理可选宿主模组注册会话：仅在 CrimsonModMenu.asi 已加载时注册，并在卸载时安全注销。
// Manage an optional host mod-registration session: registers only when CrimsonModMenu.asi is loaded and unregisters safely on unload.
class ModHostSession {
public:
    // 检测 CrimsonModMenu.asi 并完成 API 协商与模组注册；宿主不存在或注册失败时返回 false。
    // Detect CrimsonModMenu.asi, negotiate the API, and register the mod; returns false when the host is absent or registration fails.
    bool Register(const CrimsonModRegistration& reg) noexcept {
        if (registered_) return true;
        const HMODULE host = GetModuleHandleW(L"CrimsonModMenu.asi");
        if (!host) return false;
        CrimsonModMenuApiV1 api{};
        if (!LoadApi(api, host)) return false;
        if (!api.register_mod || api.register_mod(&reg) != 1) return false;
        host_ = host;
        api_ = api;
        mod_id_ = reg.mod_id;
        registered_ = true;
        return true;
    }

    // 卸载时安全注销；进程退出期间或宿主已卸载时跳过远程调用。
    // Unregister safely on unload; skip host calls during process exit or after the host module has unloaded.
    void Unregister(bool process_exiting = false) noexcept {
        if (!registered_) return;
        if (!process_exiting && host_ && mod_id_ &&
            GetModuleHandleW(L"CrimsonModMenu.asi") == host_ &&
            CRIMSON_API_HAS(api_, unregister_mod)) {
            api_.unregister_mod(mod_id_);
        }
        registered_ = false;
        host_ = nullptr;
        api_ = {};
        mod_id_ = nullptr;
    }

    bool IsRegistered() const noexcept { return registered_; }
    HMODULE Host() const noexcept { return host_; }
    const CrimsonModMenuApiV1& Api() const noexcept { return api_; }

private:
    HMODULE host_ = nullptr;
    CrimsonModMenuApiV1 api_{};
    const char* mod_id_ = nullptr;
    bool registered_ = false;
};

// 读取存储值；字符串复制到 text，value.str_val 指向 text，text 修改或销毁前有效。
// Read a stored value; strings are copied into text and value.str_val points at it until text changes or is destroyed.
inline bool ReadStoredValue(CrimsonModMenuGetStoredValueFn get, const char* mod_id, const char* tab,
                            const char* item, CrimsonSettingValue& value, std::string& text) {
    value = {};
    text.clear();
    if (!get) return false;
    uint32_t required = 0;
    int result = get(mod_id, tab, item, &value, nullptr, 0, &required);
    for (unsigned retry = 0; result == CRIMSON_STORED_VALUE_BUFFER_TOO_SMALL && required && retry < 3; ++retry) {
        text.resize(required);
        result = get(mod_id, tab, item, &value, text.data(), required, &required);
        if (result == CRIMSON_STORED_VALUE_FOUND) {
            // 两次读取之间类型可能改变；仅对带有效长度的字符串缩减缓冲区。
            // The type can change between reads; shrink only strings with a valid returned length.
            if (value.type == CRIMSON_VALUE_STRING && required && required <= text.size()) {
                text.resize(required - 1);
                value.str_val = text.c_str();
            } else if (value.type != CRIMSON_VALUE_STRING) text.clear();
            else result = CRIMSON_STORED_VALUE_MISSING;
        }
    }
    if (result != CRIMSON_STORED_VALUE_FOUND) {
        value = {};
        text.clear();
        return false;
    }
    return true;
}

inline bool GetStoredValue(const char* mod_id, const char* tab, const char* item, CrimsonSettingValue& value,
                           std::string& text, HMODULE host = detail::HostModule()) {
    CrimsonModMenuApiV1 api{};
    LoadApi(api,host);
    return ReadStoredValue(api.get_stored_value,mod_id,tab,item,value,text);
}

// 启停能力来自指定宿主的统一函数表，较短的旧表按不支持处理。
// Enable capability comes from the selected host table; shorter older tables report it unavailable.
inline bool HasEnableSwitch(HMODULE host = detail::HostModule()) {
    CrimsonModMenuApiV1 api{};
    return LoadApi(api, host) && CRIMSON_API_HAS(api, is_mod_enabled) && CRIMSON_API_HAS(api, set_enabled_listener);
}

class Client {
public:
    bool Connect(HMODULE host = detail::HostModule()) { return LoadApi(api_,host); }
    // 等待宿主加载并连接（不可在 DllMain 中调用）
    // Wait for the host to load and connect (never call inside DllMain)
    inline bool WaitAndConnect(std::chrono::milliseconds timeout = std::chrono::milliseconds{15000});
    // 等待宿主、未就绪时提示玩家并连接（不可在 DllMain 中调用）
    // Wait for the host, prompt the player if missing or unloaded, and connect (never call inside DllMain)
    inline bool RequireAndConnect(const char* mod_name, std::chrono::milliseconds timeout = std::chrono::milliseconds{15000});
    bool HasEnableSwitch() const { return CRIMSON_API_HAS(api_, is_mod_enabled) && CRIMSON_API_HAS(api_, set_enabled_listener); }
    explicit operator bool() const noexcept { return api_.register_mod != nullptr; }
    const CrimsonModMenuApiV1& Api() const noexcept { return api_; }
    bool HasHotkeys() const noexcept { return api_.set_hotkey_listener && api_.set_hotkey_enabled; }
    bool HasAudio() const noexcept { return api_.play_ui_sound != nullptr; }
    bool IsAudioAvailable() const { return api_.audio_is_available && api_.audio_is_available(); }
    bool PlayUiSound(CrimsonUiSound sound, float volume = 1.0f) const {
        return api_.play_ui_sound && api_.play_ui_sound(static_cast<uint32_t>(sound),volume);
    }
    bool PlayUiSound(const char* event_name, float volume = 1.0f) const {
        return api_.play_ui_event && api_.play_ui_event(event_name,volume);
    }
    bool RefreshMods() const { return api_.refresh && api_.refresh(nullptr, nullptr, CRIMSON_REFRESH_MOD_LIST); }
    bool IsMenuOpen() const { return api_.is_menu_open && api_.is_menu_open(); }
    bool Submit(const CrimsonDrawCommand* commands, uint32_t count) const {
        return CRIMSON_API_HAS(api_, submit_draw_commands) && api_.submit_draw_commands(commands, count);
    }
    bool Submit(DrawList& batch) const { return batch.Flush(api_); }
    // 旧版 1.1.0 转发层：路径填充转发到当前批量提交接口，行为与最新 SDK 的路径构建器一致。
    // Legacy 1.1.0 forwarding layer: a path fill forwards to the current batch submission and behaves exactly
    // like the latest SDK path builder.
    // 返回 false 表示点数不合法或宿主不认识该类型，此时调用方回退到直线与填充矩形。
    // A false result means the point count is invalid or the host predates the kind, so the caller falls back to
    // lines and fill rectangles.
    //     client.FillPath(points, 3, color);
    // 点集只在本次调用内被读取，返回后不再使用。
    // The point set is read only during this call and is never used after it returns.
    bool FillPath(const CrimsonPathPoint* points, size_t count, CrimsonColorRGBA color) const {
        DrawList batch;
        return batch.FillPath(points, count, color) && Submit(batch);
    }
    // 旧版 1.1.0 转发层：折线描边转发到同一提交接口，线宽取 width，端点与拐点均为圆头圆角。
    // Legacy 1.1.0 forwarding layer: a polyline stroke forwards to the same submission with the given width
    // and round caps and joins.
    // 返回 false 表示点数少于 2 个、超过上限，或宿主不认识该类型。
    // A false result means fewer than 2 points, a count above the cap, or a host that predates the kind.
    //     client.StrokePath(points, 4, color, 2.0f);
    bool StrokePath(const CrimsonPathPoint* points, size_t count, CrimsonColorRGBA color, float width) const {
        DrawList batch;
        return batch.StrokePath(points, count, color, width) && Submit(batch);
    }
    template<class Char>
    bool Text(const Char* text, float x, float y, float width, float height, const CrimsonDrawTextParams* style = nullptr) const {
        CrimsonDrawCommand cmd{};
        if constexpr (std::is_same_v<Char, char>) {
            cmd.kind = CRIMSON_DRAW_TEXT_UTF8;
            cmd.utf8 = text;
        } else {
            cmd.kind = CRIMSON_DRAW_TEXT_WIDE;
            cmd.wide = text;
        }
        cmd.left = x; cmd.top = y; cmd.right = x + width; cmd.bottom = y + height;
        cmd.text_style = style;
        return Submit(&cmd, 1);
    }
    // 同步提交的便利重载：TextStyle::Apply 填好的参数块是局部变量，提交返回前一直有效。
    // Convenience overload for the synchronous submit: the Apply-filled parameter block is a local that stays
    // alive until the submission returns.
    template<class Char>
    bool Text(const Char* text, float x, float y, float width, float height, const TextStyle& style) const {
        CrimsonDrawTextParams storage{};
        return Text(text, x, y, width, height, style.Apply(storage));
    }
    // 精确文字度量：宿主排版结果，可在绘制回调之外调用；out->struct_size 由调用方填写。
    // Exact text metrics from the host layout, callable outside a draw callback; the caller fills
    // out->struct_size.
    bool MeasureText(const char* utf8, const CrimsonDrawTextParams* params, float max_width, float max_height,
                     CrimsonTextMetrics* out) const {
        if (!out) return false;
        out->struct_size = sizeof(CrimsonTextMetrics);
        return CRIMSON_API_HAS(api_, measure_text) && api_.measure_text(utf8, nullptr, params, max_width, max_height, out);
    }
    bool MeasureText(const wchar_t* wide, const CrimsonDrawTextParams* params, float max_width, float max_height,
                     CrimsonTextMetrics* out) const {
        if (!out) return false;
        out->struct_size = sizeof(CrimsonTextMetrics);
        return CRIMSON_API_HAS(api_, measure_text) && api_.measure_text(nullptr, wide, params, max_width, max_height, out);
    }

    // 用已连接的宿主表登记常驻图像；对象析构时自动释放。
    // Register a resident image through the connected host table; the object releases it on destruction.
    ResidentImage CreateImage(const std::uint8_t* pixels, uint32_t width, uint32_t height, uint32_t stride,
                              uint32_t byte_count) const {
        return ResidentImage(api_, pixels, width, height, stride, byte_count);
    }
    // 原地更新已登记常驻图像的像素（要求宽高与创建时一致）。
    // Update a registered resident image's pixels in place (width and height must match creation).
    bool UpdateImage(std::uint64_t image_id, const std::uint8_t* pixels, uint32_t width, uint32_t height,
                     uint32_t stride, uint32_t byte_count) const {
        return image_id && pixels && width && height && stride >= width * 4u &&
               std::uint64_t(stride) * height <= byte_count && CRIMSON_API_HAS(api_, update_image) &&
               api_.update_image(image_id, pixels, width, height, stride, byte_count) != 0;
    }

    bool SetLayer(const char* mod, const char* id, const CrimsonDrawLayer& layer) const {
        return CRIMSON_API_HAS(api_, set_draw_layer) && api_.set_draw_layer(mod, id, &layer);
    }
    bool RemoveLayer(const char* mod, const char* id) const {
        return CRIMSON_API_HAS(api_, set_draw_layer) && api_.set_draw_layer(mod, id, nullptr);
    }
    // 坐标参数接受 int 与 float，调用点的整数不再隐式收窄而触发 C4244。
    // The coordinate parameters accept int and float, so integer call sites no longer narrow implicitly and trigger C4244.
    template<class X,class Y,class W,class H>
    [[deprecated("Use Text without a render target")]] bool DrawOverlayText(void* target, const char* text, X x, Y y, W w, H h, const CrimsonDrawTextParams* params = nullptr) const {
        if (CRIMSON_API_HAS(api_, submit_draw_commands))
            return Text(text, static_cast<float>(x), static_cast<float>(y), static_cast<float>(w), static_cast<float>(h), params);
        return api_.draw_text_utf8 && api_.draw_text_utf8(target, text, static_cast<float>(x), static_cast<float>(y), static_cast<float>(w), static_cast<float>(h), params);
    }
    template<class X,class Y,class W,class H>
    [[deprecated("Use Text without a render target")]] bool DrawOverlayText(void* target, const wchar_t* text, X x, Y y, W w, H h, const CrimsonDrawTextParams* params = nullptr) const {
        if (CRIMSON_API_HAS(api_, submit_draw_commands))
            return Text(text, static_cast<float>(x), static_cast<float>(y), static_cast<float>(w), static_cast<float>(h), params);
        return api_.draw_text_wide && api_.draw_text_wide(target, text, static_cast<float>(x), static_cast<float>(y), static_cast<float>(w), static_cast<float>(h), params);
    }
    // 兼容旧名称以及 Windows 宏展开后的名称，新代码使用上面的无冲突方法。
    // Support legacy names and their Windows macro expansions; new code uses the collision-free methods above.
    template<class... Args> bool PlaySound(Args&&... args) const { return PlayUiSound(std::forward<Args>(args)...); }
    template<class... Args> bool PlaySoundA(Args&&... args) const { return PlayUiSound(std::forward<Args>(args)...); }
    template<class... Args> bool PlaySoundW(Args&&... args) const { return PlayUiSound(std::forward<Args>(args)...); }
    template<class... Args> [[deprecated("Use Text")]] bool DrawText(Args&&... args) const { return DrawOverlayText(std::forward<Args>(args)...); }
    template<class... Args> [[deprecated("Use Text")]] bool DrawTextA(Args&&... args) const { return DrawOverlayText(std::forward<Args>(args)...); }
    template<class... Args> [[deprecated("Use Text")]] bool DrawTextW(Args&&... args) const { return DrawOverlayText(std::forward<Args>(args)...); }

    // 抽象内存与签名扫描辅助方法
    // Abstract memory and signature scanner helpers
    bool ScanModuleInfo(const char* module_name, CrimsonModuleInfo& out_info) const {
        out_info.struct_size = sizeof(out_info);
        return CRIMSON_API_HAS(api_, scan_module_info) && api_.scan_module_info(module_name, &out_info) != 0;
    }
    bool ScanPattern(const CrimsonScanRequest& request, CrimsonScanResult& out_result) const {
        out_result.struct_size = sizeof(out_result);
        return CRIMSON_API_HAS(api_, scan_pattern) && api_.scan_pattern(&request, &out_result) != 0;
    }
    void* ScanUniqueCode(const char* pattern_ida, const char* module_name = nullptr,
                         int32_t result_offset = 0, uint32_t extra_flags = 0,
                         CrimsonScanResult* out_result = nullptr) const {
        CrimsonScanRequest req{};
        req.struct_size = sizeof(req);
        req.module_name = module_name;
        req.scope = CRIMSON_SCAN_SCOPE_EXECUTABLE;
        req.pattern_ida = pattern_ida;
        req.result_offset = result_offset;
        req.flags = CRIMSON_SCAN_REQUIRE_UNIQUE | extra_flags;
        CrimsonScanResult local{};
        CrimsonScanResult* res = out_result ? out_result : &local;
        return ScanPattern(req, *res) ? res->match_address : nullptr;
    }
    bool ScanResolve(const CrimsonScanResolveRequest& request, CrimsonScanResolveResult& out_result) const {
        out_result.struct_size = sizeof(out_result);
        return CRIMSON_API_HAS(api_, scan_resolve) && api_.scan_resolve(&request, &out_result) != 0;
    }
    bool ScanRttiVtable(const CrimsonRttiVtableRequest& request, CrimsonRttiVtableResult& out_result) const {
        out_result.struct_size = sizeof(out_result);
        return CRIMSON_API_HAS(api_, scan_rtti_vtable) && api_.scan_rtti_vtable(&request, &out_result) != 0;
    }
    bool GetHookInfo(CrimsonHookHandle handle, CrimsonHookInfo& out_info) const {
        out_info.struct_size = sizeof(out_info);
        return CRIMSON_API_HAS(api_, get_hook_info) && api_.get_hook_info(handle, &out_info) != 0;
    }
    bool ListTargetHooks(void* target, bool is_vtable_slot, CrimsonHookInfo* out_infos,
                         uint32_t max_count, uint32_t* out_total) const {
        return CRIMSON_API_HAS(api_, list_target_hooks) &&
               api_.list_target_hooks(target, is_vtable_slot ? 1 : 0, out_infos, max_count, out_total) != 0;
    }
    bool InspectTargetDetour(const void* target, CrimsonDetourInfo& out_info) const {
        out_info.struct_size = sizeof(out_info);
        return CRIMSON_API_HAS(api_, inspect_target_detour) && api_.inspect_target_detour(target, &out_info) != 0;
    }
    bool ListModHooks(const char* mod_id, CrimsonHookInfo* out_infos,
                      uint32_t max_count, uint32_t* out_total) const {
        return CRIMSON_API_HAS(api_, list_mod_hooks) &&
               api_.list_mod_hooks(mod_id, out_infos, max_count, out_total) != 0;
    }
    bool GetHookDiagnostics(CrimsonHookDiagnostics& out_diag) const {
        out_diag.struct_size = sizeof(out_diag);
        return CRIMSON_API_HAS(api_, get_hook_diagnostics) && api_.get_hook_diagnostics(&out_diag) != 0;
    }

    // 宿主语言、叠加层帧信息、安全内存访问与物理输入辅助方法
    // Host language, overlay frame info, safe memory access and physical input helpers
    std::string ActiveLanguage() const {
        if (!CRIMSON_API_HAS(api_, copy_active_language)) return {};
        char buf[64]{};
        return api_.copy_active_language(buf, sizeof(buf)) != 0 ? std::string(buf) : std::string{};
    }
    int OverlayState(const char* mod_id, const char* layer_id) const {
        return CRIMSON_API_HAS(api_, overlay_state) ? api_.overlay_state(mod_id, layer_id) : 0;
    }
    bool FontInfo(CrimsonFontInfo& info) const {
        info = {};
        info.struct_size = sizeof(info);
        return CRIMSON_API_HAS(api_, get_font_info) && api_.get_font_info(&info);
    }
    [[deprecated("Use FontInfo")]] uint64_t GameFontRevision() const {
        return CRIMSON_API_HAS(api_, game_font_revision) ? api_.game_font_revision() : 0;
    }
    CrimsonOverlayBackend GetOverlayBackend() const {
        return CRIMSON_API_HAS(api_, get_overlay_backend) ? api_.get_overlay_backend() : CRIMSON_OVERLAY_BACKEND_UNKNOWN;
    }
    // 帧号计数器：自进程启动以来被接受的呈现帧数，单调递增；旧宿主没有该槽位时返回 0。
    // Frame counter: accepted presented frames since process start, monotonically increasing; 0 when the host lacks the slot.
    uint64_t GetFrameCounter() const {
        return CRIMSON_API_HAS(api_, get_frame_counter) ? api_.get_frame_counter() : 0;
    }
    bool IsMemoryReadable(const void* address, size_t bytes) const {
        return CRIMSON_API_HAS(api_, memory_is_readable) && api_.memory_is_readable(address, bytes) != 0;
    }
    bool IsMemoryExecutable(const void* address) const {
        return CRIMSON_API_HAS(api_, memory_is_executable) && api_.memory_is_executable(address) != 0;
    }
    bool QueryMemory(const void* address, CrimsonMemoryRegion& out_region) const {
        out_region = {};
        out_region.struct_size = sizeof(out_region);
        return CRIMSON_API_HAS(api_, memory_query) && api_.memory_query(address, &out_region) != 0;
    }
    template <class T>
    bool ReadMemory(const void* source, T& out_value) const {
        return CRIMSON_API_HAS(api_, memory_read) && api_.memory_read(source, &out_value, sizeof(T)) != 0;
    }
    bool IsKeyDown(uint32_t virtual_key) const {
        return CRIMSON_API_HAS(api_, read_key_down) && api_.read_key_down(virtual_key) != 0;
    }
    bool ReadGamepad(uint32_t controller_index, CrimsonGamepadState& out_state) const {
        out_state = {};
        // 宿主实现要求 struct_size 严格等于 sizeof(*state)，清零后必须重新填写，否则本方法始终返回 0。
        // The host implementation requires struct_size to equal sizeof(*state) exactly, so it must be refilled
        // after zeroing, or this method always returns 0.
        out_state.struct_size = sizeof(out_state);
        return CRIMSON_API_HAS(api_, read_gamepad) && api_.read_gamepad(controller_index, &out_state) != 0;
    }
    bool PrepareHookMemory(const char* module_name = nullptr) const {
        return CRIMSON_API_HAS(api_, prepare_hook_memory) && api_.prepare_hook_memory(module_name) != 0;
    }
private:
    CrimsonModMenuApiV1 api_{};
};

// 一条模组按键提示：宿主将其绘制在模组第三层页面底部，排在返回提示之前。
// One mod key hint: the host draws it in the mod's third-level footer before the Back guide.
// key 是稳定标识，label 由模组本地化，键盘或手柄至少给一个；空列表清除全部提示。
// Use a stable key, a label localized by the mod, and at least one input. An empty list clears the hints.
struct KeyHint {
    std::string key;
    std::string label;
    uint32_t virtual_key = 0;
    uint32_t gamepad_button = 0;
};

// Client 必须比 Mod 活得更久；显式注册与注销，析构不调用宿主。
// Client must outlive Mod; registration and removal are explicit and destruction never calls the host.

class Mod {
public:
    Mod(const Client& client, std::string id) : client_(client), id_(std::move(id)) {}
    bool Register(CrimsonModRegistration registration = {}) const {
        registration.abi_version = CRIMSON_MOD_SETTINGS_ABI_VERSION;
        registration.struct_size = sizeof(registration);
        registration.mod_id = id_.c_str();
        return Api().register_mod && Api().register_mod(&registration);
    }
    bool Unregister() const { return Api().unregister_mod && Api().unregister_mod(id_.c_str()); }
    uint64_t RegisterOwned(CrimsonModRegistration registration, uint64_t owner = 0) const {
        if (!CRIMSON_API_HAS(Api(), register_mod_owned)) return 0;
        registration.abi_version = CRIMSON_MOD_SETTINGS_ABI_VERSION;
        registration.struct_size = sizeof(registration);
        registration.mod_id = id_.c_str();
        return Api().register_mod_owned(&registration, owner);
    }
    bool UnregisterOwned(uint64_t owner) const {
        return owner && CRIMSON_API_HAS(Api(), unregister_mod_owned) && Api().unregister_mod_owned(id_.c_str(), owner);
    }
    bool Refresh(const char* tab = nullptr, CrimsonRefreshScope scope = CRIMSON_REFRESH_MOD) const {
        if (tab && *tab && scope == CRIMSON_REFRESH_MOD) scope = CRIMSON_REFRESH_TAB;
        return Api().refresh && Api().refresh(id_.c_str(), tab, scope);
    }
    bool SetTabContent(const char* tab, const CrimsonModTabContent* content) const {
        return Api().update_tab_content && Api().update_tab_content(id_.c_str(), tab, content);
    }
    bool UpdateItem(const char* tab, const CrimsonModSettingItem& item, const char* target_key = nullptr) const {
        return Api().update_item && Api().update_item(id_.c_str(), tab, target_key ? target_key : item.key, &item);
    }
    bool SetSectionVisible(const char* tab, const char* section, bool visible) const {
        return Api().set_section_visible && Api().set_section_visible(id_.c_str(), tab, section, visible);
    }
    bool SetBindingFilter(const char* tab, const char* item, const CrimsonBindingFilter* filter) const {
        return Api().set_binding_filter && Api().set_binding_filter(id_.c_str(), tab, item, filter);
    }
    bool SetItemCallbacks(const char* item, const CrimsonItemCallbacks* callbacks) const {
        return Api().set_item_callbacks && Api().set_item_callbacks(id_.c_str(), item, callbacks);
    }
    bool SetTabActions(const char* tab, const CrimsonTabAction* actions, uint32_t count) const {
        return Api().set_tab_actions && Api().set_tab_actions(id_.c_str(),tab,actions,count);
    }
    bool ScrollTab(const char* tab, CrimsonTabScrollMode mode, float offset = 0) const {
        return CRIMSON_API_HAS(Api(), scroll_tab) && Api().scroll_tab(id_.c_str(), tab, mode, offset);
    }
    bool GetTabScroll(const char* tab, CrimsonTabScrollState& state) const {
        state = {sizeof(state)};
        return CRIMSON_API_HAS(Api(), get_tab_scroll) && Api().get_tab_scroll(id_.c_str(), tab, &state);
    }
    bool SetTabManaged(const char* tab, bool managed) const {
        return Api().set_tab_managed && Api().set_tab_managed(id_.c_str(),tab,managed);
    }
    bool SetItemPresentation(const char* tab, const char* item, uint32_t flags) const {
        return Api().set_item_presentation && Api().set_item_presentation(id_.c_str(),tab,item,flags);
    }
    // 每个控件独立声明显示位置，使用同一 API 表的可选成员；旧宿主返回 false。
    // Each control independently declares placement through an optional member of the same API table; older hosts return false.
    bool SetItemRadial(const char* tab, const char* item, uint32_t flags) const {
        return CRIMSON_API_HAS(Api(), set_item_radial) && Api().set_item_radial(id_.c_str(), tab, item, flags);
    }
    // 配置轮盘显示标志与状态转换模式（如将按钮或热键转换为开关或多状态控件）。
    // Configure radial display flags and state mode (e.g. turning a button or hotkey into a toggle or multi-state control).
    bool SetItemRadialOptions(const char* tab, const char* item, const CrimsonRadialItemOptions* options) const {
        return CRIMSON_API_HAS(Api(), set_item_radial_options) && Api().set_item_radial_options(id_.c_str(), tab, item, options);
    }
    bool SetItemRadialOptions(const char* tab, const char* item, const CrimsonRadialItemOptions& options) const {
        return SetItemRadialOptions(tab, item, &options);
    }
    bool SetItemRadialToggle(const char* tab, const char* item, bool active, uint32_t flags = CRIMSON_RADIAL_DEFAULT,
                             const char* off_label = nullptr, const char* on_label = nullptr) const {
        const char* labels[2]{off_label ? off_label : "", on_label ? on_label : ""};
        const bool has_labels = (off_label && *off_label) || (on_label && *on_label);
        CrimsonRadialItemOptions opts{};
        opts.struct_size = sizeof(opts);
        opts.flags = flags;
        opts.state_mode = CRIMSON_RADIAL_STATE_TOGGLE;
        opts.states = has_labels ? labels : nullptr;
        opts.state_count = has_labels ? 2u : 0u;
        opts.active_state = active ? 1 : 0;
        opts.is_active = -1;
        return SetItemRadialOptions(tab, item, opts);
    }
    bool SetItemRadialMultiState(const char* tab, const char* item, const char* const* states, uint32_t state_count,
                                 int32_t active_state = 0, uint32_t flags = CRIMSON_RADIAL_DEFAULT,
                                 int32_t is_active = -1) const {
        CrimsonRadialItemOptions opts{};
        opts.struct_size = sizeof(opts);
        opts.flags = flags;
        opts.state_mode = CRIMSON_RADIAL_STATE_MULTI;
        opts.states = states;
        opts.state_count = state_count;
        opts.active_state = active_state;
        opts.is_active = is_active;
        return SetItemRadialOptions(tab, item, opts);
    }
    bool SetItemRadialState(const char* tab, const char* item, const CrimsonRadialItemState& state) const {
        return CRIMSON_API_HAS(Api(), set_item_radial_state) && Api().set_item_radial_state(id_.c_str(), tab, item, &state);
    }
    bool SetItemRadialToggleState(const char* tab, const char* item, bool active, const char* status_text = nullptr) const {
        CrimsonRadialItemState state{};
        state.struct_size = sizeof(state);
        state.active_state = active ? 1 : 0;
        state.is_active = -1;
        state.status_text = status_text;
        return SetItemRadialState(tab, item, state);
    }
    bool SetItemRadialMultiStateIndex(const char* tab, const char* item, int32_t active_state, int32_t is_active = -1,
                                      const char* status_text = nullptr) const {
        CrimsonRadialItemState state{};
        state.struct_size = sizeof(state);
        state.active_state = active_state;
        state.is_active = is_active;
        state.status_text = status_text;
        return SetItemRadialState(tab, item, state);
    }
    bool SetItemIcon(const char* tab, const char* item, const CrimsonItemIcon* icon) const {
        return Api().set_item_icon && Api().set_item_icon(id_.c_str(),tab,item,icon);
    }
    bool SetItemFunctionIcon(const char* tab, const char* item, CrimsonFunctionIcon icon) const {
        return CRIMSON_API_HAS(Api(), set_item_function_icon) && Api().set_item_function_icon(id_.c_str(), tab, item, icon) != 0;
    }
    // 空指针或空串清除该行的提示，宿主在返回前复制文本。
    // A null pointer or empty string clears the row's tooltip, and the host copies the text before returning.
    bool SetItemTooltip(const char* tab, const char* item, const char* text) const {
        return Api().set_item_tooltip && Api().set_item_tooltip(id_.c_str(),tab,item,text);
    }
    bool SetTableCellStyles(const char* tab, const char* item, const CrimsonTableCellStyle* styles, uint32_t count) const {
        return Api().set_table_cell_styles && Api().set_table_cell_styles(id_.c_str(),tab,item,styles,count);
    }
    bool SetItemChart(const char* tab, const char* item, const CrimsonChart* chart) const {
        return Api().set_item_chart && Api().set_item_chart(id_.c_str(),tab,item,chart);
    }
    bool PushChartSample(const char* tab, const char* item, uint32_t series, float value) const {
        return Api().push_chart_sample && Api().push_chart_sample(id_.c_str(),tab,item,series,value);
    }
    bool SetHotkeyListener(const char* id, const CrimsonHotkeyListener* listener) const {
        const auto set = Api().set_hotkey_listener;
        return set && set(id_.c_str(), id, listener);
    }
    bool ListenHotkeys(const char* id, const char* const* bindings, uint32_t count,
                       CrimsonHotkeyCallbackFn callback, void* user = nullptr) const {
        const CrimsonHotkeyListener listener{sizeof(listener), bindings, count, nullptr, nullptr, callback, user, 0, 1};
        return SetHotkeyListener(id, &listener);
    }
    bool ListenHotkey(const char* id, const char* binding, CrimsonHotkeyCallbackFn callback,
                      void* user = nullptr) const {
        return ListenHotkeys(id, &binding, 1, callback, user);
    }
    bool ListenItemHotkey(const char* id, const char* tab, const char* item, CrimsonHotkeyCallbackFn callback,
                          void* user = nullptr) const {
        const CrimsonHotkeyListener listener{sizeof(listener), nullptr, 0, tab, item, callback, user, 0, 1};
        return SetHotkeyListener(id, &listener);
    }
    bool SetHotkeyEnabled(const char* id, bool enabled) const {
        const auto set = Api().set_hotkey_enabled;
        return set && set(id_.c_str(), id, enabled);
    }
    bool RemoveHotkeyListener(const char* id) const { return SetHotkeyListener(id, nullptr); }
    bool SetOverlay(const char* layer, const CrimsonOverlayLayer* config) const {
        if (CRIMSON_API_HAS(Api(), set_draw_layer)) {
            const CrimsonDrawLayer draw{sizeof(CrimsonDrawLayer), config ? *config : CrimsonOverlayLayer{}, nullptr, nullptr};
            return Api().set_draw_layer(id_.c_str(), layer, config ? &draw : nullptr) != 0;
        }
        return Api().set_overlay_layer && Api().set_overlay_layer(id_.c_str(), layer, config);
    }
    bool OpenPage(const char* page, const CrimsonModCustomPageCallbacks& callbacks, void* user = nullptr) const {
        return Api().open_custom_page && Api().open_custom_page(id_.c_str(), page, &callbacks, user);
    }
    bool ClosePage() const { return Api().close_custom_page && Api().close_custom_page(id_.c_str()); }
    bool OpenPage(const char* page, const CrimsonCustomPageOptions& options) const {
        return CRIMSON_API_HAS(Api(), open_custom_page_ex) && Api().open_custom_page_ex(id_.c_str(), page, &options);
    }
    // 为指定页签绑定或解除自绘页面（options 为空时恢复普通设置页签）。
    // Bind or unbind a custom canvas for a settings tab (pass null options to restore a standard tab).
    bool SetTabCustomPage(const char* tab_key, const CrimsonCustomPageOptions* options) const {
        return CRIMSON_API_HAS(Api(), set_tab_custom_page) && Api().set_tab_custom_page(id_.c_str(), tab_key, options) != 0;
    }
    // 声明从模组列表打开模组时直接进入第三层完全自绘页面（options 为空时恢复默认两层）。
    // Declare that opening the mod from the mod list enters a third-level custom page directly (pass null options to restore default).
    bool SetModCustomPage(const char* page_id, const CrimsonCustomPageOptions* options) const {
        return CRIMSON_API_HAS(Api(), set_mod_custom_page) && Api().set_mod_custom_page(id_.c_str(), page_id, options) != 0;
    }
    // 在自绘页面或自绘行内绘制已注册控件并接管输入，返回状态位掩码。
    // Draw a registered control inside a custom page or custom row with host input, returning state flags.
    uint32_t DrawControl(const char* tab_key, const char* item_key, float left, float top, float right, float bottom,
                         const CrimsonControlDrawOptions* options = nullptr) const {
        return CRIMSON_API_HAS(Api(), draw_control)
            ? Api().draw_control(id_.c_str(), tab_key, item_key, left, top, right, bottom, options)
            : 0u;
    }
    // 设置或清除当前自绘页面中嵌入式控件的共享焦点。
    // Set or clear shared focus on an embedded control in the active custom page.
    bool FocusControl(const char* tab_key, const char* item_key) const {
        return CRIMSON_API_HAS(Api(), focus_control) && Api().focus_control(id_.c_str(), tab_key, item_key) != 0;
    }
    // 复制宿主原生主题调色板。
    // Copy the host's native theme palette.
    bool GetThemePalette(CrimsonThemePalette& out_palette) const {
        out_palette.struct_size = sizeof(out_palette);
        return CRIMSON_API_HAS(Api(), get_theme_palette) && Api().get_theme_palette(&out_palette) != 0;
    }
    // 查询宿主当前最小字体大小与游戏最小字体大小设置。
    // Query the host's active minimum font size and game minimum font size setting.
    bool GetFontSizeInfo(CrimsonFontSizeInfo& out_info) const {
        out_info.struct_size = sizeof(out_info);
        return CRIMSON_API_HAS(Api(), get_font_size_info) && Api().get_font_size_info(&out_info) != 0;
    }
    // 获取当前生效的最小字体大小（不支持该槽位时回退 15）。
    // Get the active minimum font size in pixels (falls back to 15 when the slot is unavailable).
    int GetMinFontSize() const {
        CrimsonFontSizeInfo info{};
        return GetFontSizeInfo(info) && info.min_font_size >= 15 ? info.min_font_size : 15;
    }
    // 按当前最小字体大小下限调整基础字号：返回 max(base_size, min_font_size)。
    // Clamp a base font size up to the active minimum font size: returns max(base_size, min_font_size).
    float ApplyMinFontSize(float base_size) const {
        const float min_size = static_cast<float>(GetMinFontSize());
        return base_size >= min_size ? base_size : min_size;
    }
    // 在自绘页面或自绘行内绘制原生按键提示图标或按键按钮。
    // Draw a native keyguide icon or keyguide button inside a custom page or custom row.
    uint32_t DrawKeyguide(float left, float top, float right, float bottom,
                          const CrimsonKeyguideDrawOptions& options) const {
        return CRIMSON_API_HAS(Api(), draw_keyguide)
            ? Api().draw_keyguide(left, top, right, bottom, &options)
            : 0u;
    }
    // 绘制原生设置滚动条并处理拖动/点击/滚轮。
    // Draw a native settings scrollbar with drag, track-click, and wheel handling.
    uint32_t DrawScrollbar(float left, float top, float right, float bottom,
                           const CrimsonScrollbarDrawOptions& options, float* out_new_offset = nullptr) const {
        return CRIMSON_API_HAS(Api(), draw_scrollbar)
            ? Api().draw_scrollbar(left, top, right, bottom, &options, out_new_offset)
            : 0u;
    }
    // 绘制原生页签栏并处理点击与页签切换。
    // Draw a native tab bar with click and tab-switch handling.
    uint32_t DrawTabBar(float left, float top, float right, float bottom,
                        const CrimsonTabBarDrawOptions& options, uint32_t* out_new_index = nullptr) const {
        return CRIMSON_API_HAS(Api(), draw_tab_bar)
            ? Api().draw_tab_bar(left, top, right, bottom, &options, out_new_index)
            : 0u;
    }
    // 绘制原生分组标题行（支持普通装饰线与可折叠标题）。
    // Draw a native section header row (plain deco or collapsible).
    uint32_t DrawSectionHeader(float left, float top, float right, float bottom,
                               const CrimsonSectionHeaderDrawOptions& options) const {
        return CRIMSON_API_HAS(Api(), draw_section_header)
            ? Api().draw_section_header(left, top, right, bottom, &options)
            : 0u;
    }
    // 绘制底板容器。
    // Draw a background panel sheet.
    bool DrawPanelSheet(float left, float top, float right, float bottom, float opacity = 0.95f) const {
        return CRIMSON_API_HAS(Api(), draw_panel_sheet) &&
               Api().draw_panel_sheet(left, top, right, bottom, opacity) != 0;
    }
    // 开启带裁切与滚动条的滚动容器（须与 EndScrollArea 配对）。
    // Begin a clipped scroll container with a scrollbar (pair with EndScrollArea).
    bool BeginScrollArea(float left, float top, float right, float bottom,
                         const CrimsonScrollbarDrawOptions& options, float* out_new_offset = nullptr) const {
        return CRIMSON_API_HAS(Api(), begin_scroll_area) &&
               Api().begin_scroll_area(left, top, right, bottom, &options, out_new_offset) != 0;
    }
    // 结束当前滚动容器裁切。
    // End the current scroll container clip.
    void EndScrollArea() const {
        if (CRIMSON_API_HAS(Api(), end_scroll_area)) Api().end_scroll_area();
    }
    CrimsonDialogHandle ShowInputDialog(const CrimsonInputDialogOptions& options) const {
        return CRIMSON_API_HAS(Api(), show_input_dialog) ? Api().show_input_dialog(id_.c_str(), &options) : 0;
    }
    CrimsonDialogHandle ShowMultilineInputDialog(const CrimsonInputDialogOptions& options) const {
        return CRIMSON_API_HAS(Api(), show_multiline_input_dialog) ? Api().show_multiline_input_dialog(id_.c_str(), &options) : 0;
    }
    bool GetVisibleItems(CrimsonVisibleItemInfo* items, uint32_t capacity, uint32_t* total) const {
        return Api().get_visible_items && Api().get_visible_items(id_.c_str(), items, capacity, total);
    }
    CrimsonDialogHandle ShowDialog(const CrimsonDialogOptions& options) const {
        return Api().show_dialog ? Api().show_dialog(id_.c_str(), &options) : 0;
    }
    // 知识弹窗复用弹窗句柄与结果回调，表尾成员缺失时返回零。
    // Knowledge popups reuse dialog handles and result callbacks, returning zero when the tail member is absent.
    CrimsonDialogHandle ShowKnowledgePopup(const CrimsonKnowledgePopup& popup) const {
        return Api().show_knowledge_popup ? Api().show_knowledge_popup(id_.c_str(), &popup) : 0;
    }
    // 启停状态由宿主保存；旧版宿主或缺省返回行为按未禁用处理。
    // The host stores the enable state; older hosts or failures report an enabled mod.
    bool IsEnabled() const { return !CRIMSON_API_HAS(Api(), is_mod_enabled) || Api().is_mod_enabled(id_.c_str()) != 0; }
    // 宿主将模组按键提示绘制在该模组第三层页面底部，排在返回提示之前。
    // The host draws the mod's key hints in its third-level footer before the Back guide.
    bool SetKeyHints(const std::vector<KeyHint>& hints) const {
        if (!CRIMSON_API_HAS(Api(), set_mod_key_hints)) return false;
        std::vector<CrimsonKeyHint> wire;
        wire.reserve(hints.size());
        for (const auto& hint : hints) {
            wire.push_back({hint.key.c_str(), hint.label.c_str(), hint.virtual_key, hint.gamepad_button});
        }
        return Api().set_mod_key_hints(id_.c_str(), wire.empty() ? nullptr : wire.data(),
                                       static_cast<uint32_t>(wire.size())) != 0;
    }
    bool ClearKeyHints() const { return SetKeyHints({}); }
    bool SetEnabledListener(CrimsonModEnabledChangedFn fn, void* user_data,
                            uint32_t flags = CRIMSON_MOD_ENABLE_DEFAULT) const {
        return CRIMSON_API_HAS(Api(), set_enabled_listener) && Api().set_enabled_listener(id_.c_str(), fn, user_data, flags) != 0;
    }
    bool SetDiscardCallback(CrimsonModDiscardChangesFn callback, void* user_data = nullptr) const {
        return CRIMSON_API_HAS(Api(), set_discard_callback) && Api().set_discard_callback(id_.c_str(), callback, user_data) != 0;
    }
    bool CloseDialog(CrimsonDialogHandle dialog) const {
        return Api().close_dialog && Api().close_dialog(id_.c_str(), dialog);
    }
    CrimsonToastHandle ShowToast(const CrimsonToast& toast) const { return Api().show_toast ? Api().show_toast(id_.c_str(), &toast) : 0; }
    bool CancelToast(CrimsonToastHandle handle) const { return Api().cancel_toast && Api().cancel_toast(id_.c_str(), handle); }
    bool UpdateToast(CrimsonToastHandle handle, const CrimsonToast& toast) const {
        return Api().update_toast && Api().update_toast(id_.c_str(),handle,&toast);
    }
    bool DismissToast(CrimsonToastHandle handle) const {
        return Api().dismiss_toast && Api().dismiss_toast(id_.c_str(),handle);
    }
    bool EnableHostPersistence(uint32_t flags = CRIMSON_HOST_PERSISTENCE_DEFAULT) const {
        return Api().enable_host_persistence && Api().enable_host_persistence(id_.c_str(), flags);
    }
    bool GetStoredValue(const char* tab, const char* item, CrimsonSettingValue& value, std::string& text) const {
        return ReadStoredValue(Api().get_stored_value,id_.c_str(),tab,item,value,text);
    }

    // 托管模组日志辅助方法（默认 5 份轮转、与宿主同格式，无需手动管理文件）
    // Host-managed mod logging helpers (default 5-file rotation in host format, zero manual file handling)
    bool ConfigureLog(uint32_t max_files = 5, CrimsonLogLevel min_level = CRIMSON_LOG_TRACE,
                      uint32_t flags = CRIMSON_MOD_LOG_DEFAULT) const {
        if (!CRIMSON_API_HAS(Api(), configure_mod_log)) return false;
        const CrimsonModLogConfig cfg{sizeof(cfg), max_files, min_level, flags};
        return Api().configure_mod_log(id_.c_str(), &cfg) != 0;
    }
    bool Log(CrimsonLogLevel level, const char* message, const char* category = nullptr) const {
        return CRIMSON_API_HAS(Api(), log_mod_message) &&
               Api().log_mod_message(id_.c_str(), level, category, message) != 0;
    }
    bool LogTrace(const char* message, const char* category = nullptr) const { return Log(CRIMSON_LOG_TRACE, message, category); }
    bool LogDebug(const char* message, const char* category = nullptr) const { return Log(CRIMSON_LOG_DEBUG, message, category); }
    bool LogInfo(const char* message, const char* category = nullptr) const { return Log(CRIMSON_LOG_INFO, message, category); }
    bool LogWarn(const char* message, const char* category = nullptr) const { return Log(CRIMSON_LOG_WARN, message, category); }
    bool LogError(const char* message, const char* category = nullptr) const { return Log(CRIMSON_LOG_ERROR, message, category); }
    bool FlushLog() const {
        return CRIMSON_API_HAS(Api(), flush_mod_log) && Api().flush_mod_log(id_.c_str()) != 0;
    }
    std::string GetLogPath() const {
        if (!CRIMSON_API_HAS(Api(), copy_mod_log_path)) return {};
        const uint32_t required = Api().copy_mod_log_path(id_.c_str(), nullptr, 0);
        if (required <= 1) return {};
        std::string out(required, '\0');
        if (Api().copy_mod_log_path(id_.c_str(), out.data(), required) != required) return {};
        out.pop_back();
        return out;
    }

    // 多模组安全托管 Hook 辅助方法（支持内联、虚表槽、导出函数、RTTI、扫描一体化与批量控制）
    // Multi-mod safe managed Hook helpers (inline, vtable slot, export, RTTI, scan-and-hook, and batch controls)
    CrimsonHookHandle InstallHook(const CrimsonHookRequest& request) const {
        return CRIMSON_API_HAS(Api(), install_hook) ? Api().install_hook(id_.c_str(), &request) : 0;
    }
    CrimsonHookHandle InstallHook(void* target, void* detour, void** original_out,
                                  const char* hook_name = nullptr, int32_t priority = 0,
                                  uint32_t flags = CRIMSON_HOOK_AUTO_DISABLE_WITH_MOD) const {
        CrimsonHookRequest req{};
        req.struct_size = sizeof(req);
        req.hook_name = hook_name;
        req.target = target;
        req.detour = detour;
        req.original_out = original_out;
        req.priority = priority;
        req.flags = flags;
        return InstallHook(req);
    }
    bool InstallHooks(const CrimsonHookRequest* requests, uint32_t count, CrimsonHookHandle* out_handles) const {
        return CRIMSON_API_HAS(Api(), install_hooks) &&
               Api().install_hooks(id_.c_str(), requests, count, out_handles) != 0;
    }
    CrimsonHookHandle InstallExportHook(const char* module_name, const char* proc_name,
                                        void* detour, void** original_out,
                                        const char* hook_name = nullptr, int32_t priority = 0,
                                        uint32_t flags = CRIMSON_HOOK_AUTO_DISABLE_WITH_MOD) const {
        if (!CRIMSON_API_HAS(Api(), install_export_hook)) return 0;
        CrimsonHookRequest req{};
        req.struct_size = sizeof(req);
        req.hook_name = hook_name;
        req.detour = detour;
        req.original_out = original_out;
        req.priority = priority;
        req.flags = flags;
        return Api().install_export_hook(id_.c_str(), module_name, proc_name, &req);
    }
    CrimsonHookHandle InstallRttiVtableHook(const CrimsonRttiVtableRequest& rtti_request,
                                            const CrimsonHookRequest& hook_request,
                                            CrimsonRttiVtableResult* out_rtti = nullptr) const {
        return CRIMSON_API_HAS(Api(), install_rtti_vtable_hook)
            ? Api().install_rtti_vtable_hook(id_.c_str(), &rtti_request, &hook_request, out_rtti) : 0;
    }
    CrimsonHookHandle ScanAndInstallHook(const CrimsonScanRequest& scan_request,
                                         const CrimsonHookRequest& hook_request,
                                         CrimsonScanResult* out_scan = nullptr) const {
        return CRIMSON_API_HAS(Api(), scan_and_install_hook)
            ? Api().scan_and_install_hook(id_.c_str(), &scan_request, &hook_request, out_scan) : 0;
    }
    bool EnableHook(CrimsonHookHandle handle) const {
        return CRIMSON_API_HAS(Api(), enable_hook) && Api().enable_hook(id_.c_str(), handle) != 0;
    }
    bool DisableHook(CrimsonHookHandle handle) const {
        return CRIMSON_API_HAS(Api(), disable_hook) && Api().disable_hook(id_.c_str(), handle) != 0;
    }
    bool SetHooksEnabled(bool enabled, const CrimsonHookHandle* handles = nullptr, uint32_t count = 0) const {
        return CRIMSON_API_HAS(Api(), set_hooks_enabled) &&
               Api().set_hooks_enabled(id_.c_str(), handles, count, enabled ? 1 : 0) != 0;
    }
    bool SetHookPriority(CrimsonHookHandle handle, int32_t new_priority) const {
        return CRIMSON_API_HAS(Api(), set_hook_priority) &&
               Api().set_hook_priority(id_.c_str(), handle, new_priority) != 0;
    }
    bool RemoveHook(CrimsonHookHandle handle) const {
        return CRIMSON_API_HAS(Api(), remove_hook) && Api().remove_hook(id_.c_str(), handle) != 0;
    }
    bool RemoveAllHooks() const {
        return CRIMSON_API_HAS(Api(), remove_mod_hooks) && Api().remove_mod_hooks(id_.c_str()) != 0;
    }

    // 带类型检查的持久化读取辅助方法（无需手动管理 CrimsonSettingValue 与字符串缓冲）
    // Typed persistence read helpers (no manual CrimsonSettingValue or string buffer boilerplate)
    bool GetStoredBool(const char* tab, const char* item, bool fallback = false) const {
        CrimsonSettingValue v{};
        std::string text;
        return GetStoredValue(tab, item, v, text) && v.type == CRIMSON_VALUE_BOOL ? (v.bool_val != 0) : fallback;
    }
    int GetStoredInt(const char* tab, const char* item, int fallback = 0) const {
        CrimsonSettingValue v{};
        std::string text;
        return GetStoredValue(tab, item, v, text) && v.type == CRIMSON_VALUE_INT ? v.int_val : fallback;
    }
    float GetStoredFloat(const char* tab, const char* item, float fallback = 0.0f) const {
        CrimsonSettingValue v{};
        std::string text;
        return GetStoredValue(tab, item, v, text) && v.type == CRIMSON_VALUE_FLOAT ? v.float_val : fallback;
    }
    std::string GetStoredString(const char* tab, const char* item, std::string fallback = {}) const {
        CrimsonSettingValue v{};
        std::string text;
        return GetStoredValue(tab, item, v, text) && v.type == CRIMSON_VALUE_STRING ? text : fallback;
    }
    CrimsonColorRGBA GetStoredColor(const char* tab, const char* item,
                                    CrimsonColorRGBA fallback = {255, 255, 255, 255}) const {
        CrimsonSettingValue v{};
        std::string text;
        return GetStoredValue(tab, item, v, text) && v.type == CRIMSON_VALUE_COLOR ? v.color_val : fallback;
    }

    // 简化 Toast 与确认弹窗提交（有标题或副标题时自动选择 PANEL 样式）
    // Simplified Toast and dialog helpers (automatically selects PANEL style when title or subtitle is non-empty)
    CrimsonToastHandle ShowToast(const char* message, const char* title = nullptr,
                                 uint32_t style = UINT32_MAX, uint32_t duration_ms = 3000,
                                 const char* subtitle = nullptr) const {
        CrimsonToast toast = CrimsonToastDefaults();
        const bool has_header = (title && *title) || (subtitle && *subtitle);
        toast.style = (style == UINT32_MAX) ? (has_header ? CRIMSON_TOAST_PANEL : CRIMSON_TOAST_SHORT) : style;
        // SHORT 风格带标题会被宿主静默作废：标题与副标题一样按风格裁剪
        // A SHORT toast with a title is silently discarded by the host: trim the title like the subtitle by style
        toast.title = (toast.style != CRIMSON_TOAST_SHORT && title && *title) ? title : nullptr;
        toast.subtitle = (toast.style != CRIMSON_TOAST_SHORT && subtitle && *subtitle) ? subtitle : nullptr;
        toast.message = message;
        if (duration_ms > 0) toast.duration_ms = duration_ms;
        return ShowToast(toast);
    }
    CrimsonDialogHandle ShowMessage(const char* title, const char* message,
                                    const char* yes_text = nullptr, const char* no_text = nullptr,
                                    CrimsonDialogResultFn on_result = nullptr, void* user_data = nullptr,
                                    uint32_t yes_hold_ms = 0, uint32_t no_hold_ms = 0) const {
        CrimsonDialogOptions opts{};
        opts.title = title;
        opts.message = message;
        opts.yes_text = yes_text;
        opts.no_text = no_text;
        opts.yes_hold_ms = yes_hold_ms;
        opts.no_hold_ms = no_hold_ms;
        opts.on_result = on_result;
        opts.user_data = user_data;
        return ShowDialog(opts);
    }

    // 带函数指针类型的托管 Hook 安装模板（省去手动填充结构与 void* 强转）
    // Typed managed Hook installation templates (avoids manual struct setup and void* casts)
    template <class Fn>
    CrimsonHookHandle InstallHookT(void* target, Fn detour, Fn* original_out,
                                   const char* hook_name = nullptr, int32_t priority = 0,
                                   uint32_t flags = CRIMSON_HOOK_AUTO_DISABLE_WITH_MOD) const {
        return InstallHook(target, reinterpret_cast<void*>(detour), reinterpret_cast<void**>(original_out),
                           hook_name, priority, flags);
    }
    template <class Fn>
    CrimsonHookHandle InstallExportHookT(const char* module_name, const char* proc_name,
                                         Fn detour, Fn* original_out,
                                         const char* hook_name = nullptr, int32_t priority = 0,
                                         uint32_t flags = CRIMSON_HOOK_AUTO_DISABLE_WITH_MOD) const {
        return InstallExportHook(module_name, proc_name, reinterpret_cast<void*>(detour),
                                 reinterpret_cast<void**>(original_out), hook_name, priority, flags);
    }
    template <class Fn>
    CrimsonHookHandle ScanAndInstallHookT(const char* pattern_ida, Fn detour, Fn* original_out,
                                          const char* hook_name = nullptr, const char* module_name = nullptr,
                                          int32_t result_offset = 0, int32_t priority = 0,
                                          uint32_t scan_flags = CRIMSON_SCAN_REQUIRE_UNIQUE | CRIMSON_SCAN_REQUIRE_FUNCTION_START,
                                          uint32_t hook_flags = CRIMSON_HOOK_AUTO_DISABLE_WITH_MOD,
                                          CrimsonScanResult* out_scan = nullptr) const {
        CrimsonScanRequest scan{};
        scan.struct_size = sizeof(scan);
        scan.module_name = module_name;
        scan.scope = CRIMSON_SCAN_SCOPE_EXECUTABLE;
        scan.pattern_ida = pattern_ida;
        scan.result_offset = result_offset;
        scan.flags = scan_flags;

        CrimsonHookRequest hook{};
        hook.struct_size = sizeof(hook);
        hook.hook_name = hook_name;
        hook.detour = reinterpret_cast<void*>(detour);
        hook.original_out = reinterpret_cast<void**>(original_out);
        hook.priority = priority;
        hook.flags = hook_flags;
        return ScanAndInstallHook(scan, hook, out_scan);
    }

    // 托管模组文件辅助方法（统一使用命名空间相对路径与原子替换写入）
    // Host-managed mod file helpers (relative namespace paths and atomic write-and-replace)
    std::string DataDir() const {
        if (!CRIMSON_API_HAS(Api(), get_mod_data_dir)) return {};
        char buf[1024]{};
        return Api().get_mod_data_dir(id_.c_str(), buf, sizeof(buf)) != 0 ? std::string(buf) : std::string{};
    }
    std::string FilePath(const char* relative) const {
        if (!CRIMSON_API_HAS(Api(), get_mod_file_path) || !relative) return {};
        char buf[1024]{};
        return Api().get_mod_file_path(id_.c_str(), relative, buf, sizeof(buf)) != 0 ? std::string(buf) : std::string{};
    }
    bool FileExists(const char* relative) const {
        return CRIMSON_API_HAS(Api(), file_exists) && relative && Api().file_exists(id_.c_str(), relative) != 0;
    }
    bool ReadModFile(const char* relative, std::string& out_data) const {
        out_data.clear();
        if (!CRIMSON_API_HAS(Api(), file_open) || !CRIMSON_API_HAS(Api(), file_read) ||
            !CRIMSON_API_HAS(Api(), file_size) || !CRIMSON_API_HAS(Api(), file_close) || !relative) {
            return false;
        }
        CrimsonFileHandle h = Api().file_open(id_.c_str(), relative, CRIMSON_FILE_READ);
        if (!h) return false;
        // 打开后立即用 RAII 接管句柄：out_data.resize 抛 bad_alloc 等异常时句柄也会被关闭，不会泄漏。
        // Take the handle over with RAII immediately after opening: if out_data.resize throws bad_alloc the handle
        // is still closed and never leaks.
        struct CloseGuard {
            const CrimsonModMenuApiV1& api;
            CrimsonFileHandle handle;
            ~CloseGuard() { if (handle) api.file_close(handle); }
        } close_guard{Api(), h};
        const int64_t size = Api().file_size(h);
        if (size < 0 || size > 64LL * 1024 * 1024) {
            return false;
        }
        out_data.resize(static_cast<size_t>(size));
        size_t offset = 0;
        bool ok = true;
        while (offset < out_data.size()) {
            const size_t rem = out_data.size() - offset;
            const uint32_t chunk = rem > 65536u ? 65536u : static_cast<uint32_t>(rem);
            const int64_t got = Api().file_read(h, out_data.data() + offset, chunk);
            if (got <= 0) { ok = false; break; }
            offset += static_cast<size_t>(got);
        }
        if (!ok) out_data.clear();
        return ok;
    }
    bool WriteModFile(const char* relative, std::string_view data) const {
        if (!CRIMSON_API_HAS(Api(), file_open) || !CRIMSON_API_HAS(Api(), file_write) ||
            !CRIMSON_API_HAS(Api(), file_flush) || !CRIMSON_API_HAS(Api(), file_close) ||
            !CRIMSON_API_HAS(Api(), file_replace) || !relative || !*relative) {
            return false;
        }
        const std::string tmp = std::string(relative) + ".pending";
        CrimsonFileHandle h = Api().file_open(
            id_.c_str(), tmp.c_str(),
            CRIMSON_FILE_WRITE | CRIMSON_FILE_CREATE | CRIMSON_FILE_TRUNCATE);
        if (!h) return false;
        size_t offset = 0;
        bool ok = true;
        while (offset < data.size()) {
            const size_t rem = data.size() - offset;
            const uint32_t chunk = rem > 65536u ? 65536u : static_cast<uint32_t>(rem);
            const int64_t wrote = Api().file_write(h, data.data() + offset, chunk);
            if (wrote <= 0) { ok = false; break; }
            offset += static_cast<size_t>(wrote);
        }
        if (ok) ok = Api().file_flush(h) != 0;
        Api().file_close(h);
        if (!ok) {
            if (CRIMSON_API_HAS(Api(), file_delete)) Api().file_delete(id_.c_str(), tmp.c_str());
            return false;
        }
        // 替换失败同样删除 .pending 临时文件：除成功替换外的所有退出路径都清理临时文件。
        // A failed replace deletes the .pending temporary file too: every exit path except a successful replace
        // cleans the temporary file up.
        if (Api().file_replace(id_.c_str(), tmp.c_str(), relative) != 0) return true;
        if (CRIMSON_API_HAS(Api(), file_delete)) Api().file_delete(id_.c_str(), tmp.c_str());
        return false;
    }
    bool RemoveModFile(const char* relative) const {
        return CRIMSON_API_HAS(Api(), file_delete) && relative && Api().file_delete(id_.c_str(), relative) != 0;
    }
    bool CopyModFile(const char* source_relative, const char* target_relative, bool overwrite = false) const {
        return CRIMSON_API_HAS(Api(), file_copy) && source_relative && target_relative &&
               Api().file_copy(id_.c_str(), source_relative, target_relative, overwrite ? 1 : 0) != 0;
    }
    bool ImportLegacyFile(const char* source_path, const char* target_relative, bool overwrite = false) const {
        return CRIMSON_API_HAS(Api(), file_import_legacy) && source_path && target_relative &&
               Api().file_import_legacy(id_.c_str(), source_path, target_relative, overwrite ? 1 : 0) != 0;
    }
private:
    const CrimsonModMenuApiV1& Api() const { return client_.Api(); }
    const Client& client_;
    std::string id_;
};

// 编辑器保存创建时的函数表，移动后所有权唯一；宿主卸载前销毁所有编辑器。
// Editors retain their creating table and unique ownership across moves; destroy all editors before unloading the host.
class TextEditor {
public:
    TextEditor(const Client& client, const char* initial = "", uint32_t max_bytes = 4096, bool multiline = false) : api_(client.Api()) {
        if (api_.create_text_editor) handle_ = api_.create_text_editor(initial, max_bytes, multiline);
    }
    ~TextEditor() { Reset(); }
    TextEditor(const TextEditor&) = delete;
    TextEditor& operator=(const TextEditor&) = delete;
    TextEditor(TextEditor&& other) noexcept : api_(other.api_), handle_(std::exchange(other.handle_, 0)) {}
    TextEditor& operator=(TextEditor&& other) noexcept {
        if (this != &other) { Reset(); api_ = other.api_; handle_ = std::exchange(other.handle_, 0); }
        return *this;
    }
    uint32_t Draw(float x, float y, float w, float h, const CrimsonTextEditorStyle* style = nullptr) {
        return handle_ && CRIMSON_API_HAS(api_, draw_editor) ? api_.draw_editor(handle_, x, y, w, h, style) : 0;
    }
    [[deprecated("Use Draw without a render target")]] uint32_t Draw(void* target, float x, float y, float w, float h, const CrimsonTextEditorStyle* style = nullptr) {
        if (handle_ && CRIMSON_API_HAS(api_, draw_editor)) return api_.draw_editor(handle_, x, y, w, h, style);
        return handle_ ? api_.draw_text_editor(handle_, target, x, y, w, h, style) : 0;
    }
    std::string GetText() const {
        const auto size = handle_ ? api_.get_text_editor_text(handle_, nullptr, 0) : 0;
        if (!size) return {};
        std::string text(size, '\0');
        if (api_.get_text_editor_text(handle_, text.data(), size) != size) return {};
        text.pop_back();
        return text;
    }
    bool SetText(const char* text) { return handle_ && api_.set_text_editor_text(handle_, text); }
    bool Focus() { return handle_ && api_.focus_text_editor(handle_); }
    static CrimsonTextEditorStyle DefaultStyle(const Client& client) {
        CrimsonTextEditorStyle style{};
        if (client.Api().default_text_editor_style) client.Api().default_text_editor_style(&style);
        return style;
    }
private:
    void Reset() { if (handle_ && api_.destroy_text_editor) api_.destroy_text_editor(std::exchange(handle_, 0)); }
    CrimsonModMenuApiV1 api_{};
    CrimsonTextEditorHandle handle_ = 0;
};
}

#pragma pop_macro("PlaySound")
#pragma pop_macro("DrawText")

// 宿主自检、安装判定与加载等待：三件事互相独立，模组可以只取需要的部分。
// Host self check, installation detection and load waiting: three independent concerns a mod can use separately.
// 安装判定只看游戏目录里的 CrimsonModMenu.asi 文件，加载等待只看模块句柄，两者不能相互替代。
// Installation detection inspects the CrimsonModMenu.asi file in the game folder; load waiting inspects the module handle, and neither substitutes for the other.
// 等待不得在 DllMain 中进行：加载器锁被占用时模块无法完成加载，休眠只会一直等不到宿主。
// Never wait inside DllMain: with the loader lock held the module cannot finish loading, so sleeping only delays until the timeout.
namespace crimson::v1 {

// 默认等待 15 秒，50 毫秒轮询一次。
// Wait 15 seconds by default, polling every 50 milliseconds.
inline constexpr std::chrono::milliseconds kHostWaitDefault{ 15000 };
inline constexpr std::chrono::milliseconds kHostWaitPoll{ 50 };

namespace detail {

// 宿主模块文件名与下载页地址。
// Host module file name and download page address.
inline constexpr const wchar_t* kHostModuleName = L"CrimsonModMenu.asi";
inline constexpr const char* kRequirementUrl = "https://www.nexusmods.com/crimsondesert/mods/4701";

// 单一语言的提示文案：body 中的 %s 由模组名替换。
// Prompt text for one language; %s inside body is replaced with the mod name.
struct RequirementText {
    const char* code;
    const char* title;
    const char* body;
};

// 宿主缺席：文件不存在，玩家没有安装。
// Host absent: the file is missing, so the player never installed it.
inline constexpr RequirementText kRequirementMissing[15] = {
    { "eng",
      "Crimson Mod Menu Required",
      "%s requires Crimson Mod Menu to run. Install it and restart the game." },
    { "zho-cn",
      "需要 Crimson Mod Menu",
      "%s 需要 Crimson Mod Menu 才能运行，请安装后重新启动游戏。" },
    { "zho-tw",
      "需要 Crimson Mod Menu",
      "%s 需要 Crimson Mod Menu 才能執行，請安裝後重新啟動遊戲。" },
    { "kor",
      "Crimson Mod Menu 필요",
      "%s 모드는 Crimson Mod Menu가 있어야 실행됩니다. 설치한 뒤 게임을 다시 시작하세요." },
    { "jpn",
      "Crimson Mod Menu が必要です",
      "%s を実行するには Crimson Mod Menu が必要です。インストールしてゲームを再起動してください。" },
    { "ger",
      "Crimson Mod Menu erforderlich",
      "%s benötigt Crimson Mod Menu. Installieren Sie es und starten Sie das Spiel neu." },
    { "fre",
      "Crimson Mod Menu requis",
      "%s nécessite Crimson Mod Menu pour fonctionner. Installez-le puis redémarrez le jeu." },
    { "spa-es",
      "Se requiere Crimson Mod Menu",
      "%s necesita Crimson Mod Menu para funcionar. Instálalo y reinicia el juego." },
    { "spa-mx",
      "Se requiere Crimson Mod Menu",
      "%s necesita Crimson Mod Menu para funcionar. Instálalo y reinicia el juego." },
    { "por-br",
      "Crimson Mod Menu necessário",
      "%s precisa do Crimson Mod Menu para funcionar. Instale e reinicie o jogo." },
    { "rus",
      "Требуется Crimson Mod Menu",
      "Для работы %s требуется Crimson Mod Menu. Установите его и перезапустите игру." },
    { "ita",
      "Crimson Mod Menu richiesto",
      "%s richiede Crimson Mod Menu per funzionare. Installalo e riavvia il gioco." },
    { "pol",
      "Wymagany Crimson Mod Menu",
      "%s wymaga Crimson Mod Menu. Zainstaluj go i uruchom grę ponownie." },
    { "tur",
      "Crimson Mod Menu gerekli",
      "%s çalışmak için Crimson Mod Menu gerektirir. Kurup oyunu yeniden başlatın." },
    { "ara",
      "Crimson Mod Menu مطلوب",
      "يتطلب %s وجود Crimson Mod Menu للتشغيل. ثبّته ثم أعد تشغيل اللعبة." }
};

// 宿主已安装但没加载：文件在游戏目录里，模块没有出现，通常是 ASI 加载器或文件位置的问题。
// Host installed but not loaded: the file sits in the game folder yet the module never appeared, which usually means the ASI loader or the file location is wrong.
inline constexpr RequirementText kRequirementUnloaded[15] = {
    { "eng",
      "Crimson Mod Menu Did Not Load",
      "%s found Crimson Mod Menu in the game folder but the menu did not load. Check the ASI loader and restart the game." },
    { "zho-cn",
      "Crimson Mod Menu 未加载",
      "%s 在游戏目录里找到了 Crimson Mod Menu，但菜单没有加载。请检查 ASI 加载器后重新启动游戏。" },
    { "zho-tw",
      "Crimson Mod Menu 未載入",
      "%s 在遊戲目錄裡找到了 Crimson Mod Menu，但選單沒有載入。請檢查 ASI 載入器後重新啟動遊戲。" },
    { "kor",
      "Crimson Mod Menu가 로드되지 않았습니다",
      "%s 모드는 게임 폴더에서 Crimson Mod Menu를 찾았지만 메뉴가 로드되지 않았습니다. ASI 로더를 확인한 뒤 게임을 다시 시작하세요." },
    { "jpn",
      "Crimson Mod Menu が読み込まれていません",
      "%s はゲームフォルダーに Crimson Mod Menu を見つけましたが、メニューが読み込まれていません。ASI ローダーを確認してゲームを再起動してください。" },
    { "ger",
      "Crimson Mod Menu wurde nicht geladen",
      "%s hat Crimson Mod Menu im Spielordner gefunden, aber das Menü wurde nicht geladen. Prüfen Sie den ASI Loader und starten Sie das Spiel neu." },
    { "fre",
      "Crimson Mod Menu ne s'est pas chargé",
      "%s a trouvé Crimson Mod Menu dans le dossier du jeu, mais le menu ne s'est pas chargé. Vérifiez le chargeur ASI puis redémarrez le jeu." },
    { "spa-es",
      "Crimson Mod Menu no se cargó",
      "%s encontró Crimson Mod Menu en la carpeta del juego, pero el menú no se cargó. Comprueba el cargador ASI y reinicia el juego." },
    { "spa-mx",
      "Crimson Mod Menu no se cargó",
      "%s encontró Crimson Mod Menu en la carpeta del juego, pero el menú no se cargó. Revisa el cargador ASI y reinicia el juego." },
    { "por-br",
      "O Crimson Mod Menu não foi carregado",
      "%s encontrou o Crimson Mod Menu na pasta do jogo, mas o menu não foi carregado. Verifique o carregador ASI e reinicie o jogo." },
    { "rus",
      "Crimson Mod Menu не загрузился",
      "%s нашёл Crimson Mod Menu в папке игры, но меню не загрузилось. Проверьте ASI-загрузчик и перезапустите игру." },
    { "ita",
      "Crimson Mod Menu non è stato caricato",
      "%s ha trovato Crimson Mod Menu nella cartella del gioco, ma il menu non è stato caricato. Controlla il loader ASI e riavvia il gioco." },
    { "pol",
      "Crimson Mod Menu nie został wczytany",
      "%s znalazł Crimson Mod Menu w folderze gry, ale menu nie zostało wczytane. Sprawdź loader ASI i uruchom grę ponownie." },
    { "tur",
      "Crimson Mod Menu yüklenmedi",
      "%s oyun klasöründe Crimson Mod Menu buldu ancak menü yüklenmedi. ASI yükleyiciyi denetleyip oyunu yeniden başlatın." },
    { "ara",
      "لم يتم تحميل Crimson Mod Menu",
      "وجد %s ملف Crimson Mod Menu في مجلد اللعبة لكن القائمة لم يتم تحميلها. تحقق من محمّل ASI ثم أعد تشغيل اللعبة." }
};

// 按系统界面语言在当前表中选出文案，未覆盖的语言返回英文。
// Select the text for the system interface language from the given table, returning English for unlisted languages.
inline const RequirementText& TextForSystem(const RequirementText* table) {
    const LANGID language = GetUserDefaultUILanguage();
    switch (PRIMARYLANGID(language)) {
        case LANG_CHINESE:
            switch (SUBLANGID(language)) {
                case SUBLANG_CHINESE_TRADITIONAL:
                case SUBLANG_CHINESE_HONGKONG:
                case SUBLANG_CHINESE_MACAU:
                    return table[2];
                default:
                    return table[1];
            }
        case LANG_KOREAN: return table[3];
        case LANG_JAPANESE: return table[4];
        case LANG_GERMAN: return table[5];
        case LANG_FRENCH: return table[6];
        case LANG_SPANISH:
            return SUBLANGID(language) == SUBLANG_SPANISH_MEXICAN ? table[8] : table[7];
        case LANG_PORTUGUESE: return table[9];
        case LANG_RUSSIAN: return table[10];
        case LANG_ITALIAN: return table[11];
        case LANG_POLISH: return table[12];
        case LANG_TURKISH: return table[13];
        case LANG_ARABIC: return table[14];
        default: return table[0];
    }
}

// UTF-8 转 UTF-16；空输入返回空串。
// Convert UTF-8 to UTF-16, returning an empty string for empty input.
inline std::wstring Widen(const char* text) {
    std::wstring out;
    if (!text || !*text) return out;
    const int size = MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0);
    if (size <= 1) return out;
    out.resize(static_cast<std::size_t>(size - 1));
    MultiByteToWideChar(CP_UTF8, 0, text, -1, out.data(), size);
    return out;
}

// 用模组名替换正文里的 %s；模组名为空时使用 Mod。
// Replace %s in the body with the mod name, using Mod when the name is empty.
inline std::string ReplaceModName(const char* body, const char* mod_name) {
    std::string out = body ? body : "";
    const auto placeholder = out.find("%s");
    if (placeholder == std::string::npos) return out;
    out.replace(placeholder, 2, (mod_name && *mod_name) ? mod_name : "Mod");
    return out;
}

// 组装提示正文：系统语言文案在前，非英文系统再追加英文原文，末尾附下载页地址。
// Assemble the prompt body: the system language text first, then the English copy on non English systems, ending with the download address.
inline std::string RequirementContent(const RequirementText& text, const char* mod_name) {
    static const char kBreak[] = { 10, 10, 0 };
    std::string content = ReplaceModName(text.body, mod_name);
    // 语言代码按内容比较而不是指针地址：同一语言的不同文案表条目指针不同，按地址比较会让英文正文被重复拼接。
    // Compare the language code by content, not by pointer address: entries for the same language in different
    // tables have different addresses, and a pointer comparison would append the English body twice.
    if (std::string_view(text.code ? text.code : "") != kRequirementMissing[0].code) {
        content += kBreak;
        content += ReplaceModName(kRequirementMissing[0].body, mod_name);
    }
    content += kBreak;
    content += kRequirementUrl;
    return content;
}

// 弹窗：使用系统本地化的「是、否」按钮，是表示打开下载页，返回玩家是否接受安装。
// Dialog: use the system localized yes and no buttons, where yes opens the download page, reporting whether the player accepted installation.
inline bool ShowRequirement(const RequirementText& text, const char* mod_name) {
    using MessageBoxWFn = int(WINAPI*)(HWND, LPCWSTR, LPCWSTR, UINT);
    const HMODULE user32 = LoadLibraryW(L"user32.dll");
    if (!user32) return false;
    bool accepted = false;
    if (const auto message_box = reinterpret_cast<MessageBoxWFn>(GetProcAddress(user32, "MessageBoxW"))) {
        const std::wstring title = Widen(text.title);
        const std::wstring body = Widen(RequirementContent(text, mod_name).c_str());
        accepted = message_box(nullptr, body.c_str(), title.c_str(), MB_YESNO | MB_ICONINFORMATION) == IDYES;
    }
    FreeLibrary(user32);
    return accepted;
}

// 在默认浏览器打开下载页；shell32 在运行时解析，成功返回 true。
// Open the download page in the default browser, resolving shell32 at runtime and returning true on success.
inline bool OpenRequirementPage() {
    using ShellExecuteWFn = HINSTANCE(WINAPI*)(HWND, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, INT);
    const HMODULE shell = LoadLibraryW(L"shell32.dll");
    if (!shell) return false;
    bool opened = false;
    if (const auto shell_execute = reinterpret_cast<ShellExecuteWFn>(GetProcAddress(shell, "ShellExecuteW"))) {
        const std::wstring url = Widen(kRequirementUrl);
        opened = reinterpret_cast<INT_PTR>(shell_execute(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) > 32;
    }
    FreeLibrary(shell);
    return opened;
}

// 去掉文件名后的目录，保留末尾反斜杠，便于直接拼接文件名。
// Strip the file name from a path and keep the trailing backslash so a file name can be appended directly.
inline std::wstring DirectoryOf(const std::wstring& path) {
    const auto slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return {};
    return path.substr(0, slash + 1);
}

// 进程主模块目录，即游戏可执行文件所在目录，ASI 加载器默认从该目录取文件。
// Directory of the process main module, the game executable folder that an ASI loader reads by default.
inline std::wstring ProcessDirectory() {
    wchar_t path[MAX_PATH];
    const DWORD length = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) return {};
    return DirectoryOf(std::wstring(path, length));
}

// 指定目录下是否存在宿主文件。
// Whether the host file exists in the given directory.
inline bool HostFileExistsIn(const std::wstring& directory) {
    if (directory.empty()) return false;
    const std::wstring candidate = directory + kHostModuleName;
    const DWORD attributes = GetFileAttributesW(candidate.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

} // namespace detail

// 宿主是否已加载：只查询模块句柄，不做文件访问。
// Whether the host is loaded: queries the module handle without touching the file system.
inline bool IsHostLoaded() {
    return GetModuleHandleW(detail::kHostModuleName) != nullptr;
}

// 宿主是否已安装：已加载，或游戏可执行文件目录中存在 CrimsonModMenu.asi。
// Whether the host is installed: either loaded now, or present as CrimsonModMenu.asi beside the game executable.
inline bool IsInstalled() {
    return IsHostLoaded() || detail::HostFileExistsIn(detail::ProcessDirectory());
}

// 等待宿主加载，超时或收到取消信号返回 false；默认 15 秒，间隔 50 毫秒。
// Wait for the host to load and return false on timeout or cancellation, using 15 seconds by default and a 50 millisecond interval.
// 只能在模块加载回调之外的线程调用，DllMain 里占用加载器锁会等不到宿主。
// Call this outside the module load callback only: holding the loader lock inside DllMain prevents the host from ever appearing.
inline bool WaitForHost(std::chrono::milliseconds timeout = kHostWaitDefault,
                        const std::atomic<bool>* cancel = nullptr) {
    if (IsHostLoaded()) return true;
    if (cancel && cancel->load(std::memory_order_acquire)) return false;
    if (timeout.count() <= 0) return false;
    const ULONGLONG deadline = GetTickCount64() + static_cast<ULONGLONG>(timeout.count());
    for (;;) {
        if (IsHostLoaded()) return true;
        if (cancel && cancel->load(std::memory_order_acquire)) return false;
        const ULONGLONG now = GetTickCount64();
        if (now >= deadline) return false;
        const ULONGLONG remaining = deadline - now;
        const ULONGLONG step = static_cast<ULONGLONG>(kHostWaitPoll.count());
        Sleep(static_cast<DWORD>(remaining < step ? remaining : step));
    }
}

// 检测系统界面语言，返回规范语言代码，例如 zho-cn、eng 或 por-br。
// Detect the system interface language and return its canonical code, for example zho-cn, eng or por-br.
inline std::string DetectSystemLanguage() {
    return detail::TextForSystem(detail::kRequirementMissing).code;
}

// 自检入口：先等待宿主，仍未出现时按安装状态给出对应提示，返回 false 表示模组应停止加载。
// Self check entry point: wait for the host first, then show the prompt that matches the installation state, returning false so the mod stops loading.
// 未安装时提示安装并附下载页；已安装但没加载时提示检查 ASI 加载器，两种情况的「是」都会打开下载页。
// The prompt asks for installation with the download page when absent, and asks to check the ASI loader when installed but not loaded; yes opens the download page in both cases.
inline bool RequireHost(const char* mod_name, std::chrono::milliseconds timeout = kHostWaitDefault,
                        const std::atomic<bool>* cancel = nullptr) {
    if (WaitForHost(timeout, cancel)) return true;
    if (cancel && cancel->load(std::memory_order_acquire)) return false;
    const bool installed = IsInstalled();
    const auto& text = detail::TextForSystem(installed ? detail::kRequirementUnloaded : detail::kRequirementMissing);
    if (detail::ShowRequirement(text, mod_name)) detail::OpenRequirementPage();
    return false;
}

inline bool Client::WaitAndConnect(std::chrono::milliseconds timeout) {
    return WaitForHost(timeout) && Connect();
}

inline bool Client::RequireAndConnect(const char* mod_name, std::chrono::milliseconds timeout) {
    return RequireHost(mod_name, timeout) && Connect();
}

// 声明式高层模组封装：自动托管连接、持久化恢复、回调分发、重置、放弃、本地化、提示与安全挂钩。
// Declarative high-level mod wrapper: handles connection, persistence restore, callback dispatch, reset, discard, localization, tooltips and safe hooking.
// 与 Client / Mod 完全兼容并存，现有模组升级头文件无需修改任何代码。
// Fully additive alongside Client and Mod; existing mods need zero code changes when updating this header.
#pragma push_macro("min")
#pragma push_macro("max")
#undef min
#undef max

// 回调异常边界辅助：捕获全部 C++ 异常，防止异常跨过 C ABI 边界导致游戏崩溃。
// Callback exception guards: contain all C++ exceptions so they never cross the C ABI boundary and crash the game.
template <class Operation>
inline int GuardQuery(std::atomic<bool>& failed, Operation&& operation) noexcept {
    try {
        return operation();
    } catch (...) {
        failed.store(true, std::memory_order_release);
        return 0;
    }
}

template <class Operation>
inline void GuardEvent(std::atomic<bool>& failed, Operation&& operation) noexcept {
    try {
        operation();
    } catch (...) {
        failed.store(true, std::memory_order_release);
    }
}

// 拥有完整字符串所有权的保存记录，可安全移交后台线程而无悬空指针风险。
// Deep-copied save record owning its strings, safe to hand to worker threads without dangling pointers.
struct OwnedConfigEntry {
    std::string tab;
    std::string item;
    CrimsonSettingValue value{};
    std::string text;

    static OwnedConfigEntry FromC(const CrimsonModConfigEntry& entry) {
        OwnedConfigEntry owned{};
        owned.tab = entry.tab_key ? entry.tab_key : "";
        owned.item = entry.item_key ? entry.item_key : "";
        owned.value = entry.value;
        if (entry.value.type == CRIMSON_VALUE_STRING) {
            owned.text = entry.value.str_val ? entry.value.str_val : "";
            owned.value.str_val = nullptr;
        }
        return owned;
    }
};

// 线程安全的设置值容器：标量使用原子操作，字符串与颜色使用互斥锁快照，消除游戏线程与菜单回调的数据竞争。
// Thread-safe setting container: atomics for scalars and mutex snapshots for strings and colors, eliminating data races between gameplay and menu threads.
template <class T>
class Setting {
public:
    Setting() = default;
    explicit Setting(T initial) : value_(std::move(initial)) {}
    Setting(const Setting&) = delete;
    Setting& operator=(const Setting&) = delete;

    T Get() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return value_;
    }
    void Set(T next) {
        std::lock_guard<std::mutex> lock(mutex_);
        value_ = std::move(next);
    }
    operator T() const { return Get(); }
    Setting& operator=(T next) {
        Set(std::move(next));
        return *this;
    }

private:
    mutable std::mutex mutex_;
    T value_{};
};

template <>
class Setting<bool> {
public:
    Setting() = default;
    explicit Setting(bool initial) noexcept : value_(initial) {}
    Setting(const Setting&) = delete;
    Setting& operator=(const Setting&) = delete;
    bool Get() const noexcept { return value_.load(std::memory_order_acquire); }
    void Set(bool next) noexcept { value_.store(next, std::memory_order_release); }
    operator bool() const noexcept { return Get(); }
    Setting& operator=(bool next) noexcept { Set(next); return *this; }
private:
    std::atomic<bool> value_{false};
};

template <>
class Setting<int> {
public:
    Setting() = default;
    explicit Setting(int initial) noexcept : value_(initial) {}
    Setting(const Setting&) = delete;
    Setting& operator=(const Setting&) = delete;
    int Get() const noexcept { return value_.load(std::memory_order_acquire); }
    void Set(int next) noexcept { value_.store(next, std::memory_order_release); }
    operator int() const noexcept { return Get(); }
    Setting& operator=(int next) noexcept { Set(next); return *this; }
private:
    std::atomic<int> value_{0};
};

template <>
class Setting<float> {
public:
    Setting() = default;
    explicit Setting(float initial) noexcept : value_(initial) {}
    Setting(const Setting&) = delete;
    Setting& operator=(const Setting&) = delete;
    float Get() const noexcept { return value_.load(std::memory_order_acquire); }
    void Set(float next) noexcept { value_.store(next, std::memory_order_release); }
    operator float() const noexcept { return Get(); }
    Setting& operator=(float next) noexcept { Set(next); return *this; }
private:
    std::atomic<float> value_{0.0f};
};

// 游戏字体集合的 RAII 封装：自动跟踪字体版本号、失败保留旧字体、析构自动 Release COM 引用。
// RAII wrapper for owned game font collections: tracks font revision, keeps prior valid font on failure, and auto-releases COM refs.
class OwnedFont {
public:
    OwnedFont() = default;
    ~OwnedFont() { Reset(); }
    OwnedFont(const OwnedFont&) = delete;
    OwnedFont& operator=(const OwnedFont&) = delete;
    OwnedFont(OwnedFont&& other) noexcept
        : family_(std::move(other.family_))
        , collection_(std::exchange(other.collection_, nullptr))
        , revision_(std::exchange(other.revision_, 0)) {}
    OwnedFont& operator=(OwnedFont&& other) noexcept {
        if (this != &other) {
            Reset();
            family_ = std::move(other.family_);
            collection_ = std::exchange(other.collection_, nullptr);
            revision_ = std::exchange(other.revision_, 0);
        }
        return *this;
    }

    // 仅在宿主字体版本号变化时重新复制；复制失败时保留当前有效字体。
    // Re-copy only when the host font revision changes; preserves the previous valid font on failure.
    [[deprecated("Use Client::FontInfo")]] bool Refresh(const Client& client) {
        const auto& api = client.Api();
        if (!CRIMSON_API_HAS(api, copy_game_font)) return false;
        const uint64_t rev = CRIMSON_API_HAS(api, game_font_revision) ? api.game_font_revision() : 0;
        if (collection_ && rev != 0 && rev == revision_) return true;
        wchar_t name[256]{};
        void* raw = nullptr;
        if (!api.copy_game_font(name, 256, &raw) || !raw) return false;
        Reset();
        family_ = name;
        collection_ = static_cast<IUnknown*>(raw);
        revision_ = rev;
        return true;
    }

    void Reset() noexcept {
        if (collection_) {
            collection_->Release();
            collection_ = nullptr;
        }
        family_.clear();
        revision_ = 0;
    }

    explicit operator bool() const noexcept { return collection_ != nullptr; }
    const std::wstring& Family() const noexcept { return family_; }
    void* RawCollection() const noexcept { return collection_; }
    uint64_t Revision() const noexcept { return revision_; }

private:
    std::wstring family_;
    IUnknown* collection_ = nullptr;
    uint64_t revision_ = 0;
};

// 宿主托管流式文件的 RAII 封装：移动语义唯一所有权，析构自动关闭句柄。
// RAII wrapper for host-managed streaming files: move-only ownership with automatic close on destruction.
class ManagedFile {
public:
    ManagedFile() = default;
    ManagedFile(const Client& client, const char* mod_id, const char* relative, uint32_t mode) : api_(client.Api()) {
        if (CRIMSON_API_HAS(api_, file_open) && mod_id && relative) {
            handle_ = api_.file_open(mod_id, relative, mode);
        }
    }
    ~ManagedFile() { Close(); }
    ManagedFile(const ManagedFile&) = delete;
    ManagedFile& operator=(const ManagedFile&) = delete;
    ManagedFile(ManagedFile&& other) noexcept
        : api_(other.api_), handle_(std::exchange(other.handle_, nullptr)) {}
    ManagedFile& operator=(ManagedFile&& other) noexcept {
        if (this != &other) {
            Close();
            api_ = other.api_;
            handle_ = std::exchange(other.handle_, nullptr);
        }
        return *this;
    }

    explicit operator bool() const noexcept { return handle_ != nullptr; }
    int64_t Read(void* buffer, uint32_t bytes) const {
        return handle_ && CRIMSON_API_HAS(api_, file_read) ? api_.file_read(handle_, buffer, bytes) : -1;
    }
    int64_t Write(const void* buffer, uint32_t bytes) const {
        return handle_ && CRIMSON_API_HAS(api_, file_write) ? api_.file_write(handle_, buffer, bytes) : -1;
    }
    bool Seek(int64_t offset, int origin) const {
        return handle_ && CRIMSON_API_HAS(api_, file_seek) && api_.file_seek(handle_, offset, origin) != 0;
    }
    int64_t Size() const {
        return handle_ && CRIMSON_API_HAS(api_, file_size) ? api_.file_size(handle_) : -1;
    }
    bool Flush() const {
        return handle_ && CRIMSON_API_HAS(api_, file_flush) && api_.file_flush(handle_) != 0;
    }
    void Close() noexcept {
        if (handle_ && CRIMSON_API_HAS(api_, file_close)) {
            api_.file_close(std::exchange(handle_, nullptr));
        } else {
            handle_ = nullptr;
        }
    }

private:
    CrimsonModMenuApiV1 api_{};
    CrimsonFileHandle handle_ = nullptr;
};

// 宿主托管 INI 文档的 RAII 封装：自动管理 ini_release，提供类型化读写与文本导出。
// RAII wrapper for host-managed INI documents: owns ini_release automatically with typed string access.
class IniDocument {
public:
    IniDocument() = default;
    IniDocument(const Client& client, std::string_view text) : api_(client.Api()) {
        if (CRIMSON_API_HAS(api_, ini_parse) && text.size() <= UINT32_MAX) {
            handle_ = api_.ini_parse(text.data(), static_cast<uint32_t>(text.size()));
        }
    }
    ~IniDocument() { Reset(); }
    IniDocument(const IniDocument&) = delete;
    IniDocument& operator=(const IniDocument&) = delete;
    IniDocument(IniDocument&& other) noexcept
        : api_(other.api_), handle_(std::exchange(other.handle_, 0)) {}
    IniDocument& operator=(IniDocument&& other) noexcept {
        if (this != &other) {
            Reset();
            api_ = other.api_;
            handle_ = std::exchange(other.handle_, 0);
        }
        return *this;
    }

    explicit operator bool() const noexcept { return handle_ != 0; }
    bool Get(const char* section, const char* key, std::string& out) const {
        out.clear();
        if (!handle_ || !CRIMSON_API_HAS(api_, ini_get)) return false;
        const int64_t required = api_.ini_get(handle_, section, key, nullptr, 0);
        if (required <= 0 || required > 16LL * 1024 * 1024) return false;
        out.resize(static_cast<size_t>(required));
        if (api_.ini_get(handle_, section, key, out.data(), static_cast<uint32_t>(required)) != required) {
            out.clear();
            return false;
        }
        if (!out.empty() && out.back() == '\0') out.pop_back();
        return true;
    }
    bool Set(const char* section, const char* key, const char* value) const {
        return handle_ && CRIMSON_API_HAS(api_, ini_set) && api_.ini_set(handle_, section, key, value) != 0;
    }
    bool Append(std::string_view text) const {
        return handle_ && CRIMSON_API_HAS(api_, ini_append) && text.size() <= UINT32_MAX &&
               api_.ini_append(handle_, text.data(), static_cast<uint32_t>(text.size())) != 0;
    }
    std::string CopyText() const {
        if (!handle_ || !CRIMSON_API_HAS(api_, ini_copy_text)) return {};
        const int64_t required = api_.ini_copy_text(handle_, nullptr, 0);
        if (required <= 1 || required > 64LL * 1024 * 1024) return {};
        std::string out(static_cast<size_t>(required), '\0');
        if (api_.ini_copy_text(handle_, out.data(), static_cast<uint32_t>(required)) != required) return {};
        if (!out.empty() && out.back() == '\0') out.pop_back();
        return out;
    }
    void Reset() noexcept {
        if (handle_ && CRIMSON_API_HAS(api_, ini_release)) {
            api_.ini_release(std::exchange(handle_, 0));
        } else {
            handle_ = 0;
        }
    }

private:
    CrimsonModMenuApiV1 api_{};
    CrimsonIniHandle handle_ = 0;
};

// 托管 Hook 句柄的 RAII 封装：移动唯一所有权，析构自动卸载（也可 Release 交由 Mod::Unregister 统一清理）。
// RAII wrapper for a managed Hook handle: move-only ownership with auto-remove on destruction (or Release to let Mod::Unregister clean up).
class ScopedHook {
public:
    ScopedHook() = default;
    ScopedHook(const Mod& mod, CrimsonHookHandle handle) : mod_(&mod), handle_(handle) {}
    ~ScopedHook() { Reset(); }
    ScopedHook(const ScopedHook&) = delete;
    ScopedHook& operator=(const ScopedHook&) = delete;
    ScopedHook(ScopedHook&& other) noexcept
        : mod_(std::exchange(other.mod_, nullptr)), handle_(std::exchange(other.handle_, 0)) {}
    ScopedHook& operator=(ScopedHook&& other) noexcept {
        if (this != &other) {
            Reset();
            mod_ = std::exchange(other.mod_, nullptr);
            handle_ = std::exchange(other.handle_, 0);
        }
        return *this;
    }

    explicit operator bool() const noexcept { return mod_ != nullptr && handle_ != 0; }
    CrimsonHookHandle Handle() const noexcept { return handle_; }
    bool Enable() const { return mod_ && handle_ && mod_->EnableHook(handle_); }
    bool Disable() const { return mod_ && handle_ && mod_->DisableHook(handle_); }
    bool SetPriority(int32_t priority) const { return mod_ && handle_ && mod_->SetHookPriority(handle_, priority); }
    CrimsonHookHandle Release() noexcept { mod_ = nullptr; return std::exchange(handle_, 0); }
    void Reset() noexcept {
        if (mod_ && handle_) {
            try { mod_->RemoveHook(handle_); } catch (...) {}
        }
        mod_ = nullptr;
        handle_ = 0;
    }

private:
    const Mod* mod_ = nullptr;
    CrimsonHookHandle handle_ = 0;
};

// DllMain 加载器锁安全启动器：使用 Win32 CreateThread 与模块引用计数避免在 DllMain 中死锁或提前卸载。
// Loader-lock-safe DllMain bootstrapper: uses Win32 CreateThread and a module reference count to avoid DllMain deadlocks and premature unloads.

class ModRunner {
public:
    using WorkerFn = void (*)(const std::atomic<bool>& stop_requested);

    ModRunner() = default;
    ModRunner(const ModRunner&) = delete;
    ModRunner& operator=(const ModRunner&) = delete;

    // 在 DLL_PROCESS_ATTACH 中调用：禁用线程通知、增加模块引用并启动后台工作线程。
    // Call inside DLL_PROCESS_ATTACH: disables thread notifications, adds a module reference and starts the worker thread.
    bool Attach(HMODULE self_module, WorkerFn worker) noexcept {
        if (!self_module || !worker) return false;
        DisableThreadLibraryCalls(self_module);
        stop_requested_.store(false, std::memory_order_release);
        HMODULE held = nullptr;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                                reinterpret_cast<LPCWSTR>(self_module), &held) || !held) {
            return false;
        }
        auto* ctx = new (std::nothrow) ThreadContext{this, held, worker};
        if (!ctx) {
            FreeLibrary(held);
            return false;
        }
        HANDLE thread = CreateThread(nullptr, 0, &ModRunner::ThreadEntry, ctx, 0, nullptr);
        if (!thread) {
            delete ctx;
            FreeLibrary(held);
            return false;
        }
        CloseHandle(thread);
        return true;
    }

    // 在 DLL_PROCESS_DETACH 中调用：仅发取消信号，不在加载器锁内等待线程。
    // Call inside DLL_PROCESS_DETACH: signals cancellation without blocking or joining under the loader lock.
    void Detach(LPVOID reserved) noexcept {
        stop_requested_.store(true, std::memory_order_release);
        (void)reserved;
    }

    const std::atomic<bool>& StopFlag() const noexcept { return stop_requested_; }
    bool IsStopping() const noexcept { return stop_requested_.load(std::memory_order_acquire); }

private:
    struct ThreadContext {
        ModRunner* runner;
        HMODULE held_module;
        WorkerFn worker;
    };

    static DWORD WINAPI ThreadEntry(LPVOID param) noexcept {
        auto* ctx = static_cast<ThreadContext*>(param);
        HMODULE held = ctx->held_module;
        WorkerFn fn = ctx->worker;
        const std::atomic<bool>& stop_flag = ctx->runner->stop_requested_;
        delete ctx;
        try {
            fn(stop_flag);
        } catch (...) {}
        // 线程退出时原子释放自身持有的模块引用，避免运行中被卸载。
        // Atomically release the worker's module reference on exit so the DLL cannot unmap underneath it.
        FreeLibraryAndExitThread(held, 0);
    }

    std::atomic<bool> stop_requested_{false};
};

class App {
    // 先查规范代码，再依次查别名，与注册顺序无关。
    // Keep registrations separate so canonical text wins regardless of registration order.
    struct Locale {
        std::string key;
        const language::Entry* entry = nullptr;

        Locale() = default;
        explicit Locale(const char* code)
            : key(language::Normalize(code ? code : "")), entry(language::Find(key)) {
            if (entry) key = entry->code;
        }
    };

public:
    struct TabData;
    struct SectionData;
    struct ItemData;
    class TabBuilder;
    class SectionBuilder;
    class ItemBuilder;

    App(std::string mod_id, std::string fallback_name,
        std::string mod_version = "1.0.0", std::string mod_author = "")
        : mod_(client_, mod_id)
        , id_(std::move(mod_id))
        , fallback_name_(std::move(fallback_name))
        , version_(std::move(mod_version))
        , author_(std::move(mod_author)) {}

    App(const App&) = delete;
    App& operator=(const App&) = delete;
    // 析构不主动调用宿主，与 Mod 生命周期约束保持一致；卸载前请显式调用 Stop()。
    // Destruction never calls the host, matching Mod lifetime rules; call Stop() explicitly before unloading.
    ~App() = default;

    // 模组基础信息与多语言配置
    // Mod metadata and localization configuration
    App& Description(std::string description) {
        std::lock_guard<std::mutex> lock(mutex_);
        description_ = std::move(description);
        return *this;
    }
    App& LocalizedInfo(std::string lang_code, std::string name, std::string description = {}) {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto key = language::Normalize(lang_code);
        localized_info_name_[key] = std::move(name);
        localized_info_description_[key] = std::move(description);
        return *this;
    }
    App& Homepage(std::string url, std::string title = {}, std::string summary = {}) {
        std::lock_guard<std::mutex> lock(mutex_);
        has_homepage_ = !title.empty() || !summary.empty();
        has_homepage_callback_ = has_homepage_ || !url.empty();
        homepage_url_ = std::move(url);
        homepage_title_ = std::move(title);
        homepage_summary_ = std::move(summary);
        return *this;
    }
    App& LocalizedHomepage(std::string lang_code, std::string title, std::string summary) {
        std::lock_guard<std::mutex> lock(mutex_);
        has_homepage_ = true;
        has_homepage_callback_ = true;
        const auto key = language::Normalize(lang_code);
        localized_homepage_title_[key] = std::move(title);
        localized_homepage_summary_[key] = std::move(summary);
        return *this;
    }

    // 开启托管日志与托管持久化（Start 时自动配置并加载已保存的设置值）
    // Enable managed logging and host persistence (configured and restored automatically on Start)
    App& EnableLogging(uint32_t max_files = 5, CrimsonLogLevel min_level = CRIMSON_LOG_INFO,
                       uint32_t flags = CRIMSON_MOD_LOG_DEFAULT) {
        std::lock_guard<std::mutex> lock(mutex_);
        auto_logging_ = true;
        log_max_files_ = max_files;
        log_min_level_ = min_level;
        log_flags_ = flags;
        return *this;
    }
    App& EnablePersistence(uint32_t flags = CRIMSON_HOST_PERSISTENCE_DEFAULT) {
        std::lock_guard<std::mutex> lock(mutex_);
        auto_persistence_ = true;
        persistence_flags_ = flags;
        return *this;
    }

    // 全局生命周期事件回调（支持捕获上下文的 lambda）
    // Global lifecycle callbacks (supports capturing lambdas)
    App& OnSave(std::function<void()> callback) {
        std::lock_guard<std::mutex> lock(mutex_);
        on_save_ = std::move(callback);
        return *this;
    }
    // 接收深拷贝后拥有字符串所有权的保存记录，可安全移交后台线程。
    // Receive deep-copied save entries owning their strings, safe to move onto worker threads.
    App& OnSaveEntries(std::function<void(const std::vector<OwnedConfigEntry>&)> callback) {
        std::lock_guard<std::mutex> lock(mutex_);
        on_save_entries_ = std::move(callback);
        return *this;
    }
    App& OnReset(std::function<void(const char*)> callback) {
        std::lock_guard<std::mutex> lock(mutex_);
        on_reset_ = std::move(callback);
        return *this;
    }
    App& OnEnabledChanged(std::function<void(bool)> callback, uint32_t flags = CRIMSON_MOD_ENABLE_DEFAULT) {
        bool apply_now = false;
        bool has_callback = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            on_enabled_changed_ = std::move(callback);
            enabled_listener_flags_ = flags;
            apply_now = started_;
            // 在锁内算出是否有回调，锁外只使用这个布尔，避免在锁外读取 on_enabled_changed_ 造成数据竞争。
            // Compute whether a callback exists while holding the lock and use only that bool outside it,
            // avoiding a data race from reading on_enabled_changed_ unlocked.
            has_callback = static_cast<bool>(on_enabled_changed_);
        }
        if (apply_now) {
            mod_.SetEnabledListener(has_callback ? &App::CallbackEnabledChanged : nullptr, this, flags);
        }
        return *this;
    }

    // 声明页签（同名页签重复调用会复用已有页签）
    // Declare a tab (calling again with the same key reuses the existing tab)
    TabBuilder Tab(std::string key, std::string title);

    // 启动模组：连接宿主、配置托管日志、启用并加载托管持久化、注册模组并应用附加属性。
    // Start the mod: connect to host, configure managed logging, enable and restore host persistence, register the mod and apply extra properties.
    bool Start(HMODULE host = nullptr) {
        if (id_.empty()) return false;
        std::unique_lock lifecycle(lifecycle_mutex_, std::try_to_lock);
        if (!lifecycle) return false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (started_) return true;
            if (retire_pending_.load(std::memory_order_acquire)) return false;
        }
        if (!client_.Connect(host ? host : detail::HostModule())) return false;
        const auto& api = client_.Api();
        const bool owned = CRIMSON_API_HAS(api, register_mod_owned) && CRIMSON_API_HAS(api, unregister_mod_owned);
        auto gate = std::make_shared<CallbackGate>();
        gate->app = this;

        bool do_log = false;
        uint32_t log_files = 5;
        CrimsonLogLevel log_level = CRIMSON_LOG_INFO;
        uint32_t log_flags = CRIMSON_MOD_LOG_DEFAULT;
        bool do_persist = false;
        uint32_t persist_flags = CRIMSON_HOST_PERSISTENCE_DEFAULT;
        bool has_hp = false;
        bool has_hp_cb = false;
        std::string fallback_name;
        std::string version;
        std::string author;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            do_log = auto_logging_;
            log_files = log_max_files_;
            log_level = log_min_level_;
            log_flags = log_flags_;
            do_persist = auto_persistence_;
            persist_flags = persistence_flags_;
            has_hp = has_homepage_;
            has_hp_cb = has_homepage_callback_;
            fallback_name = fallback_name_;
            version = version_;
            author = author_;
        }

        if (!owned) {
            if (do_log) mod_.ConfigureLog(log_files, log_level, log_flags);
            if (do_persist && mod_.EnableHostPersistence(persist_flags)) RestoreAllPersistedValues();
            else SnapshotSavedValues();
        }

        CrimsonModRegistration reg{};
        reg.fallback_name = fallback_name.c_str();
        reg.mod_version = version.empty() ? nullptr : version.c_str();
        reg.mod_author = author.empty() ? nullptr : author.c_str();
        reg.has_homepage = has_hp ? 1u : 0u;
        reg.user_data = this;
        reg.get_mod_info = &App::CallbackGetModInfo;
        reg.get_tabs = &App::CallbackGetTabs;
        reg.get_tab_content = &App::CallbackGetTabContent;
        reg.get_homepage = has_hp_cb ? &App::CallbackGetHomepage : nullptr;
        reg.on_setting_changed = &App::CallbackOnSettingChanged;
        reg.on_item_activated = &App::CallbackOnItemActivated;
        reg.on_button_clicked = &App::CallbackOnButtonClicked;
        reg.reset_defaults = &App::CallbackResetDefaults;
        reg.on_save_config = &App::CallbackOnSaveConfig;
        reg.on_custom_row_enter = &App::CallbackCustomRowEnter;
        reg.on_custom_row_exit = &App::CallbackCustomRowExit;
        reg.on_custom_row_render = &App::CallbackCustomRowRender;
        reg.on_custom_row_input = &App::CallbackCustomRowInput;

        stopping_.store(owned, std::memory_order_release);
        if (owned) {
            owner_ = mod_.RegisterOwned(reg);
            if (!owner_) {
                // 注册失败必须恢复 stopping_：否则重试成功前 CallbackScope 拒绝所有回调，且 StopInternal 因
                // !started_ 提前返回也清理不掉这个标志。
                // A failed registration must restore stopping_: until a retry succeeds CallbackScope would reject
                // every callback, and StopInternal returns early on !started_ without clearing the flag.
                stopping_.store(false, std::memory_order_release);
                return false;
            }
            if (do_log) mod_.ConfigureLog(log_files, log_level, log_flags);
            if (do_persist && mod_.EnableHostPersistence(persist_flags)) RestoreAllPersistedValues();
            else SnapshotSavedValues();
        } else if (!mod_.Register(reg)) {
            return false;
        }

        {
            std::lock_guard<std::mutex> lock(mutex_);
            callback_gate_ = std::move(gate);
            started_ = true;
        }

        mod_.SetDiscardCallback(&App::CallbackDiscard, this);
        ApplyPostRegisterState();
        stopping_.store(false, std::memory_order_release);
        if (owned) mod_.Refresh();
        return true;
    }

    // 等待宿主加载后启动（不可在 DllMain 中调用，支持取消标志提前退出）
    // Wait for the host to load, then start (never call inside DllMain; supports early exit via cancel flag)
    bool WaitAndStart(std::chrono::milliseconds timeout = kHostWaitDefault,
                      const std::atomic<bool>* cancel = nullptr) {
        return WaitForHost(timeout, cancel) && (!cancel || !cancel->load(std::memory_order_acquire)) && Start();
    }

    // 等待宿主、未就绪时自动提示玩家下载或检查加载器，成功后启动（不可在 DllMain 中调用，支持取消标志）
    // Wait for the host, prompt the player if absent or unloaded, and start on success (never call inside DllMain; supports cancel flag)
    bool RequireAndStart(std::chrono::milliseconds timeout = kHostWaitDefault,
                         const std::atomic<bool>* cancel = nullptr) {
        std::string name;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            name = fallback_name_;
        }
        return RequireHost(name.c_str(), timeout, cancel) && (!cancel || !cancel->load(std::memory_order_acquire)) && Start();
    }

    // 在回调与加载器锁之外停止，返回成功后才能卸载。失败时保留状态以供重试。
    // Stop outside callbacks and the loader lock. A successful result permits unload; failure leaves state ready for retry.
    bool TryStop() { return StopInternal(true); }
    // 兼容入口：回调内调用也继续注销，只是不在回调线程上等待排空。
    // Compatibility entry point: keep unregistering even inside a callback, without draining on the callback thread.
    void Stop() { (void)StopInternal(false); }

    // 回调异常诊断接口：异常被 SDK 自动隔离在模组边界内，可通过此接口查询与清除。
    // Callback exception diagnostics: exceptions are contained inside the mod boundary and inspectable here.
    bool HasCallbackError() const noexcept { return callback_error_.load(std::memory_order_acquire); }
    std::string LastCallbackError() const {
        std::lock_guard<std::mutex> lock(error_mutex_);
        return last_callback_error_;
    }
    void ClearCallbackError() {
        callback_error_.store(false, std::memory_order_release);
        std::lock_guard<std::mutex> lock(error_mutex_);
        last_callback_error_.clear();
    }

    bool IsStarted() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return started_;
    }
    bool IsEnabled() const { return mod_.IsEnabled(); }
    // 宿主将模组按键提示绘制在该模组第三层页面底部，排在返回提示之前。
    // The host draws the mod's key hints in its third-level footer before the Back guide.
    bool SetKeyHints(const std::vector<KeyHint>& hints) const { return mod_.SetKeyHints(hints); }
    bool ClearKeyHints() const { return mod_.ClearKeyHints(); }
    crimson::v1::Client& Client() noexcept { return client_; }
    const crimson::v1::Client& Client() const noexcept { return client_; }
    crimson::v1::Mod& Mod() noexcept { return mod_; }
    const crimson::v1::Mod& Mod() const noexcept { return mod_; }

    // 线程安全地读取与更新设置值
    // Thread-safe setting value getters and setters
    bool GetBool(const char* tab_key, const char* item_key, bool fallback = false) const {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto* item = FindItemLocked(tab_key, item_key);
        return item ? ReadBoolLocked(*item) : fallback;
    }
    int GetInt(const char* tab_key, const char* item_key, int fallback = 0) const {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto* item = FindItemLocked(tab_key, item_key);
        return item ? ReadIntLocked(*item) : fallback;
    }
    float GetFloat(const char* tab_key, const char* item_key, float fallback = 0.0f) const {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto* item = FindItemLocked(tab_key, item_key);
        return item ? ReadFloatLocked(*item) : fallback;
    }
    std::string GetString(const char* tab_key, const char* item_key, std::string fallback = {}) const {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto* item = FindItemLocked(tab_key, item_key);
        return item ? ReadStringLocked(*item) : fallback;
    }
    CrimsonColorRGBA GetColor(const char* tab_key, const char* item_key,
                              CrimsonColorRGBA fallback = {255, 255, 255, 255}) const {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto* item = FindItemLocked(tab_key, item_key);
        return item ? ReadColorLocked(*item) : fallback;
    }

    bool SetBool(const char* tab_key, const char* item_key, bool value, bool refresh_ui = true) {
        return SetValueImpl(tab_key, item_key, Value(value), refresh_ui);
    }
    bool SetInt(const char* tab_key, const char* item_key, int value, bool refresh_ui = true) {
        return SetValueImpl(tab_key, item_key, Value(value), refresh_ui);
    }
    bool SetFloat(const char* tab_key, const char* item_key, float value, bool refresh_ui = true) {
        return SetValueImpl(tab_key, item_key, Value(value), refresh_ui);
    }
    bool SetString(const char* tab_key, const char* item_key, const char* value, bool refresh_ui = true) {
        return SetValueImpl(tab_key, item_key, Value(value ? value : ""), refresh_ui);
    }
    bool SetColor(const char* tab_key, const char* item_key, CrimsonColorRGBA value, bool refresh_ui = true) {
        return SetValueImpl(tab_key, item_key, Value(value), refresh_ui);
    }
    bool Refresh(const char* tab_key = nullptr) const { return mod_.Refresh(tab_key); }
    bool SetSectionVisible(const char* tab_key, const char* section_key, bool visible) const {
        return mod_.SetSectionVisible(tab_key, section_key, visible);
    }
    bool ScrollTab(const char* tab_key, CrimsonTabScrollMode mode, float offset = 0.0f) const {
        return mod_.ScrollTab(tab_key, mode, offset);
    }
    bool GetTabScroll(const char* tab_key, CrimsonTabScrollState& out_state) const {
        return mod_.GetTabScroll(tab_key, out_state);
    }
    std::vector<CrimsonVisibleItemInfo> GetVisibleItems() const {
        uint32_t total = 0;
        if (!mod_.GetVisibleItems(nullptr, 0, &total) || total == 0) return {};
        std::vector<CrimsonVisibleItemInfo> items(total);
        // 两次查询之间可见条目可能增长：第二次报告更多条目时扩容并重试（有限次数），避免静默截断。
        // Visible entries may grow between the two queries: grow and retry (bounded) when the second query
        // reports more entries, instead of silently truncating.
        for (int attempt = 0; attempt < 8; ++attempt) {
            const uint32_t capacity = static_cast<uint32_t>(items.size());
            if (!mod_.GetVisibleItems(items.data(), capacity, &total)) return {};
            if (total <= capacity) {
                if (total < capacity) items.resize(total);
                return items;
            }
            items.resize(total);
        }
        return items;
    }

    // 实时更新进度条、状态徽章、表格、图表与轮盘状态（无需重建整个页签模板）
    // Live-update progress bars, status badges, tables, charts and radial states without manual C descriptor plumbing
    bool UpdateProgressBar(const char* tab_key, const char* item_key, float value,
                           std::string overlay_text = {}, int32_t tone = -1) {
        std::string key_copy, title_copy, desc_copy, overlay_copy;
        float def_val = 0.0f, cur_val = 0.0f, min_v = 0.0f, max_v = 100.0f;
        int32_t status_tone = 0;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            const TabData* tab = nullptr;
            auto* item = FindItemLocked(tab_key, item_key, &tab);
            if (!item || item->control_type != CRIMSON_CONTROL_PROGRESS_BAR) return false;
            WriteValueLocked(*item, Value(value));
            if (!overlay_text.empty()) item->overlay_text = std::move(overlay_text);
            if (tone >= 0) item->status_tone = tone;
            if (!started_) return true;
            key_copy = item->key;
            const auto& locale = tab->content_language;
            title_copy = PickLocalized(item->localized_titles, locale, item->title);
            desc_copy = PickLocalized(item->localized_descriptions, locale, item->description);
            overlay_copy = item->overlay_text;
            def_val = item->float_default;
            cur_val = ReadFloatLocked(*item);
            min_v = item->min_value;
            max_v = item->max_value;
            status_tone = item->status_tone;
        }
        CrimsonModSettingItem updated{};
        updated.key = key_copy.c_str();
        updated.title = title_copy.c_str();
        updated.description = desc_copy.empty() ? nullptr : desc_copy.c_str();
        updated.control_type = CRIMSON_CONTROL_PROGRESS_BAR;
        updated.default_value = Value(def_val);
        updated.current_value = Value(cur_val);
        updated.constraints.min_value = min_v;
        updated.constraints.max_value = max_v;
        updated.constraints.status_tone = status_tone;
        updated.constraints.overlay_text = overlay_copy.empty() ? nullptr : overlay_copy.c_str();
        updated.read_only = 1;
        return mod_.UpdateItem(tab_key, updated);
    }
    bool UpdateStatusBadge(const char* tab_key, const char* item_key, std::string value, int32_t tone = -1) {
        std::string key_copy, title_copy, desc_copy, def_copy, cur_copy, overlay_copy;
        int32_t status_tone = 0;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            const TabData* tab = nullptr;
            auto* item = FindItemLocked(tab_key, item_key, &tab);
            if (!item || item->control_type != CRIMSON_CONTROL_STATUS_BADGE) return false;
            WriteValueLocked(*item, Value(value.c_str()));
            if (tone >= 0) item->status_tone = tone;
            if (!started_) return true;
            key_copy = item->key;
            const auto& locale = tab->content_language;
            title_copy = PickLocalized(item->localized_titles, locale, item->title);
            desc_copy = PickLocalized(item->localized_descriptions, locale, item->description);
            def_copy = item->str_default;
            cur_copy = ReadStringLocked(*item);
            overlay_copy = item->overlay_text;
            status_tone = item->status_tone;
        }
        CrimsonModSettingItem updated{};
        updated.key = key_copy.c_str();
        updated.title = title_copy.c_str();
        updated.description = desc_copy.empty() ? nullptr : desc_copy.c_str();
        updated.control_type = CRIMSON_CONTROL_STATUS_BADGE;
        updated.default_value = Value(def_copy.c_str());
        updated.current_value = Value(cur_copy.c_str());
        updated.constraints.status_tone = status_tone;
        updated.constraints.overlay_text = overlay_copy.empty() ? nullptr : overlay_copy.c_str();
        updated.read_only = 1;
        return mod_.UpdateItem(tab_key, updated);
    }
    bool UpdateTable(const char* tab_key, const char* item_key,
                     std::vector<std::string> headers,
                     std::vector<std::vector<std::string>> rows) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            auto* item = FindItemLocked(tab_key, item_key);
            if (!item || item->control_type != CRIMSON_CONTROL_TABLE) return false;
            item->table_headers = std::move(headers);
            item->table_rows = std::move(rows);
            if (!started_) return true;
        }
        return mod_.Refresh(tab_key);
    }
    bool SetTableCellStyles(const char* tab_key, const char* item_key,
                            const std::vector<CrimsonTableCellStyle>& styles) const {
        return mod_.SetTableCellStyles(tab_key, item_key, styles.empty() ? nullptr : styles.data(),
                                       static_cast<uint32_t>(styles.size()));
    }
    bool SetItemFunctionIcon(const char* tab_key, const char* item_key, CrimsonFunctionIcon icon) const {
        return mod_.SetItemFunctionIcon(tab_key, item_key, icon);
    }
    bool PushChartSample(const char* tab_key, const char* item_key, uint32_t series_index, float value) const {
        return mod_.PushChartSample(tab_key, item_key, series_index, value);
    }
    bool UpdateRadialToggle(const char* tab_key, const char* item_key, bool active,
                            const char* status_text = nullptr) const {
        return mod_.SetItemRadialToggleState(tab_key, item_key, active, status_text);
    }
    bool UpdateRadialMultiState(const char* tab_key, const char* item_key, int32_t active_state,
                                int32_t is_active = -1, const char* status_text = nullptr) const {
        return mod_.SetItemRadialMultiStateIndex(tab_key, item_key, active_state, is_active, status_text);
    }

    // 便捷日志、Toast、弹窗与带 lambda 回调的输入/知识弹窗
    // Convenient logging, Toast, dialog and lambda-based input / knowledge popup helpers
    bool LogTrace(const char* msg, const char* category = nullptr) const { return mod_.LogTrace(msg, category); }
    bool LogDebug(const char* msg, const char* category = nullptr) const { return mod_.LogDebug(msg, category); }
    bool LogInfo(const char* msg, const char* category = nullptr) const { return mod_.LogInfo(msg, category); }
    bool LogWarn(const char* msg, const char* category = nullptr) const { return mod_.LogWarn(msg, category); }
    bool LogError(const char* msg, const char* category = nullptr) const { return mod_.LogError(msg, category); }

    CrimsonToastHandle Toast(const char* message, const char* title = nullptr,
                             uint32_t style = UINT32_MAX, uint32_t duration_ms = 3000,
                             const char* subtitle = nullptr) const {
        return mod_.ShowToast(message, title, style, duration_ms, subtitle);
    }
    bool CancelToast(CrimsonToastHandle handle) const { return mod_.CancelToast(handle); }
    bool UpdateToast(CrimsonToastHandle handle, const CrimsonToast& toast) const { return mod_.UpdateToast(handle, toast); }
    bool DismissToast(CrimsonToastHandle handle) const { return mod_.DismissToast(handle); }
    bool CloseDialog(CrimsonDialogHandle handle) const { return mod_.CloseDialog(handle); }

    CrimsonDialogHandle ShowKnowledgePopup(const char* category, const char* title, const char* message,
                                           std::function<void(CrimsonDialogResult)> on_result = {},
                                           const char* close_text = nullptr,
                                           const CrimsonKnowledgePopupImage* image = nullptr) {
        DialogToken* raw_token = nullptr;
        if (on_result) {
            auto token = std::make_unique<DialogToken>();
            token->app = this;
            token->callback = std::move(on_result);
            raw_token = token.get();
            std::lock_guard<std::mutex> lock(mutex_);
            dialog_tokens_[raw_token] = std::move(token);
        }
        CrimsonKnowledgePopup popup{};
        popup.struct_size = sizeof(popup);
        popup.category = category;
        popup.title = title;
        popup.message = message;
        popup.close_text = close_text;
        popup.image = image;
        popup.on_result = raw_token ? &App::CallbackDialogResult : nullptr;
        popup.user_data = raw_token;
        const CrimsonDialogHandle handle = mod_.ShowKnowledgePopup(popup);
        if (!handle && raw_token) {
            std::lock_guard<std::mutex> lock(mutex_);
            dialog_tokens_.erase(raw_token);
        }
        return handle;
    }

    // 自定义页面与游戏叠加层快捷封装（自带异常边界与回调排空保护）
    // Custom page and game overlay shortcuts with automatic exception containment and callback draining
    bool OpenPage(const char* page_id,
                  std::function<void(const CrimsonCustomRenderContext&)> on_render,
                  std::function<bool(const CrimsonCustomInputEvent&)> on_input = {},
                  std::function<void()> on_enter = {},
                  std::function<void()> on_exit = {},
                  bool transparent = false) {
        if (!page_id || !*page_id || !on_render) return false;
        auto token = MakeRetainedToken<CustomPageToken>();
        {
            std::lock_guard<std::mutex> lock(mutex_);
            token->gate = callback_gate_;
        }
        if (!token->gate) return false;
        token->on_render = std::move(on_render);
        token->on_input = std::move(on_input);
        token->on_enter = std::move(on_enter);
        token->on_exit = std::move(on_exit);
        CustomPageToken* raw = token.get();
        CrimsonCustomPageOptions opts{};
        opts.struct_size = sizeof(opts);
        opts.flags = transparent ? CRIMSON_PAGE_TRANSPARENT : CRIMSON_PAGE_DEFAULT;
        opts.user_data = raw;
        opts.callbacks.on_enter = &App::CallbackPageEnter;
        opts.callbacks.on_render = &App::CallbackPageRender;
        opts.callbacks.on_input = &App::CallbackPageInput;
        opts.callbacks.on_exit = &App::CallbackPageExit;
        const auto& api = client_.Api();
        if (CRIMSON_API_HAS(api, open_custom_page_owned)) {
            const auto lifetime = CallbackLifetimeFor<CustomPageToken>();
            return api.open_custom_page_owned(id_.c_str(), page_id, &opts, &lifetime) != 0;
        }
        const bool opened = CRIMSON_API_HAS(api, open_custom_page_ex) ? mod_.OpenPage(page_id, opts)
            : mod_.OpenPage(page_id, opts.callbacks, raw);
        if (opened) {
            std::lock_guard<std::mutex> lock(mutex_);
            legacy_tokens_.push_back(std::move(token));
        }
        return opened;
    }
    bool ClosePage() const { return mod_.ClosePage(); }
    bool OpenControlsPage(const char* tab_key) const {
        CrimsonCustomPageOptions options{};
        options.struct_size = sizeof(options);
        options.flags = CRIMSON_PAGE_HOST_CONTROLS;
        return mod_.OpenPage(tab_key, options);
    }
    // 为指定页签绑定或解除自绘页面。
    // Bind or unbind a custom canvas for a settings tab.
    bool SetTabCustomPage(const char* tab_key,
                          std::function<void(const CrimsonCustomRenderContext&)> on_render,
                          std::function<bool(const CrimsonCustomInputEvent&)> on_input = {},
                          std::function<void()> on_enter = {},
                          std::function<void()> on_exit = {},
                          bool transparent = false) {
        if (!tab_key || !*tab_key) return false;
        if (!on_render) return mod_.SetTabCustomPage(tab_key, nullptr);
        auto token = MakeRetainedToken<CustomPageToken>();
        {
            std::lock_guard<std::mutex> lock(mutex_);
            token->gate = callback_gate_;
        }
        if (!token->gate) return false;
        token->on_render = std::move(on_render);
        token->on_input = std::move(on_input);
        token->on_enter = std::move(on_enter);
        token->on_exit = std::move(on_exit);
        CustomPageToken* raw = token.get();
        CrimsonCustomPageOptions opts{};
        opts.struct_size = sizeof(opts);
        opts.flags = transparent ? CRIMSON_PAGE_TRANSPARENT : CRIMSON_PAGE_DEFAULT;
        opts.user_data = raw;
        opts.callbacks.on_enter = &App::CallbackPageEnter;
        opts.callbacks.on_render = &App::CallbackPageRender;
        opts.callbacks.on_input = &App::CallbackPageInput;
        opts.callbacks.on_exit = &App::CallbackPageExit;
        if (!mod_.SetTabCustomPage(tab_key, &opts)) return false;
        std::lock_guard<std::mutex> lock(mutex_);
        legacy_tokens_.push_back(std::move(token));
        return true;
    }
    // 清除指定页签的自绘页面绑定，恢复为标准设置页签。
    // Clear a settings tab's custom canvas binding and restore a standard tab.
    bool ClearTabCustomPage(const char* tab_key) const {
        return mod_.SetTabCustomPage(tab_key, nullptr);
    }
    // 声明从模组列表打开模组时直接进入第三层完全自绘页面。
    // Declare that opening the mod from the mod list enters a third-level custom page directly.
    bool SetModCustomPage(const char* page_id,
                          std::function<void(const CrimsonCustomRenderContext&)> on_render,
                          std::function<bool(const CrimsonCustomInputEvent&)> on_input = {},
                          std::function<void()> on_enter = {},
                          std::function<void()> on_exit = {},
                          bool transparent = false) {
        if (!page_id || !*page_id) return false;
        if (!on_render) return mod_.SetModCustomPage(page_id, nullptr);
        auto token = MakeRetainedToken<CustomPageToken>();
        {
            std::lock_guard<std::mutex> lock(mutex_);
            token->gate = callback_gate_;
        }
        if (!token->gate) return false;
        token->on_render = std::move(on_render);
        token->on_input = std::move(on_input);
        token->on_enter = std::move(on_enter);
        token->on_exit = std::move(on_exit);
        CustomPageToken* raw = token.get();
        CrimsonCustomPageOptions opts{};
        opts.struct_size = sizeof(opts);
        opts.flags = transparent ? CRIMSON_PAGE_TRANSPARENT : CRIMSON_PAGE_DEFAULT;
        opts.user_data = raw;
        opts.callbacks.on_enter = &App::CallbackPageEnter;
        opts.callbacks.on_render = &App::CallbackPageRender;
        opts.callbacks.on_input = &App::CallbackPageInput;
        opts.callbacks.on_exit = &App::CallbackPageExit;
        if (!mod_.SetModCustomPage(page_id, &opts)) return false;
        std::lock_guard<std::mutex> lock(mutex_);
        legacy_tokens_.push_back(std::move(token));
        return true;
    }
    // 清除模组入口的第三层自绘页面绑定，恢复默认两层设置页。
    // Clear the mod entry custom page binding and restore the default two-level settings view.
    bool ClearModCustomPage() const {
        return mod_.SetModCustomPage(nullptr, nullptr);
    }
    uint32_t DrawControl(const char* tab_key, const char* item_key, float left, float top, float right, float bottom,
                         const CrimsonControlDrawOptions* options = nullptr) const {
        return mod_.DrawControl(tab_key, item_key, left, top, right, bottom, options);
    }
    bool FocusControl(const char* tab_key, const char* item_key) const {
        return mod_.FocusControl(tab_key, item_key);
    }
    bool GetThemePalette(CrimsonThemePalette& out_palette) const {
        return mod_.GetThemePalette(out_palette);
    }
    bool GetFontSizeInfo(CrimsonFontSizeInfo& out_info) const {
        return mod_.GetFontSizeInfo(out_info);
    }
    int GetMinFontSize() const {
        return mod_.GetMinFontSize();
    }
    float ApplyMinFontSize(float base_size) const {
        return mod_.ApplyMinFontSize(base_size);
    }
    uint32_t DrawKeyguide(float left, float top, float right, float bottom,
                          const CrimsonKeyguideDrawOptions& options) const {
        return mod_.DrawKeyguide(left, top, right, bottom, options);
    }
    uint32_t DrawScrollbar(float left, float top, float right, float bottom,
                           const CrimsonScrollbarDrawOptions& options, float* out_new_offset = nullptr) const {
        return mod_.DrawScrollbar(left, top, right, bottom, options, out_new_offset);
    }
    uint32_t DrawTabBar(float left, float top, float right, float bottom,
                        const CrimsonTabBarDrawOptions& options, uint32_t* out_new_index = nullptr) const {
        return mod_.DrawTabBar(left, top, right, bottom, options, out_new_index);
    }
    uint32_t DrawSectionHeader(float left, float top, float right, float bottom,
                               const CrimsonSectionHeaderDrawOptions& options) const {
        return mod_.DrawSectionHeader(left, top, right, bottom, options);
    }
    bool DrawPanelSheet(float left, float top, float right, float bottom, float opacity = 0.95f) const {
        return mod_.DrawPanelSheet(left, top, right, bottom, opacity);
    }
    bool BeginScrollArea(float left, float top, float right, float bottom,
                         const CrimsonScrollbarDrawOptions& options, float* out_new_offset = nullptr) const {
        return mod_.BeginScrollArea(left, top, right, bottom, options, out_new_offset);
    }
    void EndScrollArea() const {
        mod_.EndScrollArea();
    }

    bool SetOverlay(std::string layer_id, std::string display_name,
                    std::function<void(const CrimsonOverlayRenderContext&)> on_render,
                    int32_t z_order = 0, bool enabled = true) {
        if (layer_id.empty() || !on_render) return false;
        auto token = MakeRetainedToken<OverlayToken>();
        {
            std::lock_guard<std::mutex> lock(mutex_);
            token->gate = callback_gate_;
        }
        if (!token->gate) return false;
        token->on_render = std::move(on_render);
        CrimsonOverlayLayer cfg{};
        cfg.fields = CRIMSON_OVERLAY_ALL;
        cfg.display_name = display_name.empty() ? layer_id.c_str() : display_name.c_str();
        cfg.on_render = &App::CallbackOverlayRender;
        cfg.user_data = token.get();
        cfg.z_order = z_order;
        cfg.enabled = enabled ? 1 : 0;
        const auto& api = client_.Api();
        if (CRIMSON_API_HAS(api, set_draw_layer)) {
            const auto lifetime = CallbackLifetimeFor<OverlayToken>();
            const CrimsonDrawLayer draw{sizeof(CrimsonDrawLayer), cfg, nullptr, &lifetime};
            return api.set_draw_layer(id_.c_str(), layer_id.c_str(), &draw) != 0;
        }
        if (CRIMSON_API_HAS(api, set_overlay_layer_owned)) {
            const auto lifetime = CallbackLifetimeFor<OverlayToken>();
            return api.set_overlay_layer_owned(id_.c_str(), layer_id.c_str(), &cfg, &lifetime) != 0;
        }
        if (!mod_.SetOverlay(layer_id.c_str(), &cfg)) return false;
        std::lock_guard<std::mutex> lock(mutex_);
        legacy_tokens_.push_back(std::move(token));
        return true;
    }
    bool SetOverlayEnabled(const char* layer_id, bool enabled) const {
        CrimsonOverlayLayer cfg{};
        cfg.fields = CRIMSON_OVERLAY_ENABLED;
        cfg.enabled = enabled ? 1 : 0;
        return mod_.SetOverlay(layer_id, &cfg);
    }
    bool RemoveOverlay(const char* layer_id) {
        return mod_.SetOverlay(layer_id, nullptr);
    }

    CrimsonDialogHandle ShowDialog(const char* title, const char* message,
                                   std::function<void(CrimsonDialogResult)> on_result = {},
                                   const char* yes_text = nullptr, const char* no_text = nullptr,
                                   uint32_t yes_hold_ms = 0, uint32_t no_hold_ms = 0) {
        DialogToken* raw_token = nullptr;
        if (on_result) {
            auto token = std::make_unique<DialogToken>();
            token->app = this;
            token->callback = std::move(on_result);
            raw_token = token.get();
            std::lock_guard<std::mutex> lock(mutex_);
            dialog_tokens_[raw_token] = std::move(token);
        }
        const CrimsonDialogHandle handle = mod_.ShowMessage(
            title, message, yes_text, no_text,
            raw_token ? &App::CallbackDialogResult : nullptr, raw_token, yes_hold_ms, no_hold_ms);
        if (!handle && raw_token) {
            std::lock_guard<std::mutex> lock(mutex_);
            dialog_tokens_.erase(raw_token);
        }
        return handle;
    }

    CrimsonDialogHandle ShowInputDialog(const char* title, const char* initial_text,
                                        std::function<void(CrimsonDialogResult, const std::string&)> on_result,
                                        uint32_t max_bytes = 256, bool multiline = false) {
        InputDialogToken* raw_token = nullptr;
        if (on_result) {
            auto token = std::make_unique<InputDialogToken>();
            token->app = this;
            token->callback = std::move(on_result);
            raw_token = token.get();
            std::lock_guard<std::mutex> lock(mutex_);
            input_dialog_tokens_[raw_token] = std::move(token);
        }
        CrimsonInputDialogOptions opts{};
        opts.struct_size = sizeof(opts);
        opts.title = title;
        opts.initial_text = initial_text ? initial_text : "";
        opts.max_bytes = max_bytes;
        opts.on_result = raw_token ? &App::CallbackInputDialogResult : nullptr;
        opts.user_data = raw_token;
        const CrimsonDialogHandle handle = multiline ? mod_.ShowMultilineInputDialog(opts) : mod_.ShowInputDialog(opts);
        if (!handle && raw_token) {
            std::lock_guard<std::mutex> lock(mutex_);
            input_dialog_tokens_.erase(raw_token);
        }
        return handle;
    }

    // 监听声明跨 Stop/Start 保留。宿主拒绝替换时保留原回调。
    // Declarations survive Stop/Start. A rejected replacement keeps the previous callback.
    bool OnHotkey(std::string hotkey_id, std::string binding, std::function<void(const CrimsonHotkeyEvent&)> callback) {
        if (hotkey_id.empty() || !callback) return false;
        auto token = std::make_shared<HotkeyToken>();
        token->app = this;
        token->id = std::move(hotkey_id);
        token->binding = std::move(binding);
        token->callback = std::move(callback);
        return InstallHotkey(std::move(token));
    }

    bool OnItemHotkey(std::string hotkey_id, std::string tab_key, std::string item_key,
                      std::function<void(const CrimsonHotkeyEvent&)> callback) {
        if (hotkey_id.empty() || tab_key.empty() || item_key.empty() || !callback) return false;
        auto token = std::make_shared<HotkeyToken>();
        token->app = this;
        token->id = std::move(hotkey_id);
        token->tab_key = std::move(tab_key);
        token->item_key = std::move(item_key);
        token->callback = std::move(callback);
        return InstallHotkey(std::move(token));
    }

    // 带类型的托管 Hook 快捷方法（自动随模组启停，并在 Stop 时由宿主统一清理）
    // Typed managed Hook shortcuts (auto-disable with mod and cleaned up automatically on Stop)
    template <class Fn>
    CrimsonHookHandle ScanAndHook(const char* pattern_ida, Fn detour, Fn* original_out,
                                  const char* hook_name = nullptr, const char* module_name = nullptr,
                                  int32_t result_offset = 0, int32_t priority = 0,
                                  uint32_t scan_flags = CRIMSON_SCAN_REQUIRE_UNIQUE | CRIMSON_SCAN_REQUIRE_FUNCTION_START,
                                  uint32_t hook_flags = CRIMSON_HOOK_AUTO_DISABLE_WITH_MOD,
                                  CrimsonScanResult* out_scan = nullptr) const {
        return mod_.ScanAndInstallHookT(pattern_ida, detour, original_out, hook_name, module_name,
                                        result_offset, priority, scan_flags, hook_flags, out_scan);
    }
    template <class Fn>
    CrimsonHookHandle InstallHook(void* target, Fn detour, Fn* original_out,
                                  const char* hook_name = nullptr, int32_t priority = 0,
                                  uint32_t flags = CRIMSON_HOOK_AUTO_DISABLE_WITH_MOD) const {
        return mod_.InstallHookT(target, detour, original_out, hook_name, priority, flags);
    }
    template <class Fn>
    CrimsonHookHandle InstallExportHook(const char* module_name, const char* proc_name,
                                        Fn detour, Fn* original_out,
                                        const char* hook_name = nullptr, int32_t priority = 0,
                                        uint32_t flags = CRIMSON_HOOK_AUTO_DISABLE_WITH_MOD) const {
        return mod_.InstallExportHookT(module_name, proc_name, detour, original_out, hook_name, priority, flags);
    }

    // 托管文件快捷转发
    // Managed file shortcut forwarders
    std::string DataDir() const { return mod_.DataDir(); }
    bool FileExists(const char* relative) const { return mod_.FileExists(relative); }
    bool ReadModFile(const char* relative, std::string& out_data) const { return mod_.ReadModFile(relative, out_data); }
    bool WriteModFile(const char* relative, std::string_view data) const { return mod_.WriteModFile(relative, data); }
    bool RemoveModFile(const char* relative) const { return mod_.RemoveModFile(relative); }

    struct LocalizedPair {
        std::string first;
        std::string second;
    };

    struct ItemData {
        std::string key;
        std::string title;
        std::string description;
        std::unordered_map<std::string, std::string> localized_titles;
        std::unordered_map<std::string, std::string> localized_descriptions;

        CrimsonControlType control_type = CRIMSON_CONTROL_TOGGLE;
        CrimsonSettingValueType value_type = CRIMSON_VALUE_NONE;

        bool bool_default = false;
        bool bool_val = false;
        bool bool_saved = false;
        int int_default = 0;
        int int_val = 0;
        int int_saved = 0;
        float float_default = 0.0f;
        float float_val = 0.0f;
        float float_saved = 0.0f;
        std::string str_default;
        std::string str_val;
        std::string str_saved;
        CrimsonColorRGBA color_default{255, 255, 255, 255};
        CrimsonColorRGBA color_val{255, 255, 255, 255};
        CrimsonColorRGBA color_saved{255, 255, 255, 255};

        float min_value = 0.0f;
        float max_value = 1.0f;
        float step = 0.05f;
        bool is_integer = false;
        std::string value_format;
        std::string placeholder;
        std::string button_text;
        uint32_t max_length = 0;
        float custom_height = 0.0f;
        int32_t order_index = 0;
        int32_t order_total = 0;
        std::string confirm_title;
        std::string confirm_message;
        std::string confirm_yes_text;
        std::string confirm_no_text;
        int32_t status_tone = CRIMSON_STATUS_NEUTRAL;
        std::string overlay_text;
        std::vector<std::string> options;
        std::vector<std::string> table_headers;
        std::vector<std::vector<std::string>> table_rows;
        uint8_t file_dialog_mode = CRIMSON_FILE_OPEN;
        uint8_t confirm_overwrite = 0;
        std::string file_filter;
        std::string initial_directory;
        bool read_only = false;
        bool requires_restart = false;
        bool hidden = false;

        std::string tooltip;
        std::unordered_map<std::string, std::string> localized_tooltips;
        bool has_radial = false;
        uint32_t radial_flags = CRIMSON_RADIAL_DEFAULT;
        bool has_radial_toggle = false;
        std::string radial_off_label;
        std::string radial_on_label;
        bool has_radial_multi = false;
        std::vector<std::string> radial_states;
        int32_t radial_active_state = 0;
        int32_t radial_is_active = -1;
        bool has_presentation = false;
        uint32_t presentation_flags = 0;
        bool has_binding_filter = false;
        uint32_t binding_categories = CRIMSON_BIND_ALL;
        std::vector<uint32_t> binding_allow;
        std::vector<uint32_t> binding_deny;
        bool has_icon = false;
        uint32_t icon_width = 0;
        uint32_t icon_height = 0;
        std::vector<uint8_t> icon_pixels;
        std::vector<CrimsonTableCellStyle> cell_styles;
        struct ChartSeriesOwned {
            std::string label;
            std::vector<float> values;
            uint32_t capacity = CRIMSON_CHART_DEFAULT_POINTS;
            CrimsonColorRGBA color{};
        };
        bool has_chart = false;
        uint32_t chart_kind = CRIMSON_CHART_LINE;
        uint32_t chart_flags = 0;
        uint32_t chart_height_rows = CRIMSON_CHART_DEFAULT_HEIGHT_ROWS;
        float chart_y_min = 0.0f;
        float chart_y_max = 100.0f;
        std::string chart_format;
        std::vector<ChartSeriesOwned> chart_series;

        bool* bound_bool = nullptr;
        std::atomic<bool>* bound_atomic_bool = nullptr;
        Setting<bool>* bound_setting_bool = nullptr;
        int* bound_int = nullptr;
        std::atomic<int>* bound_atomic_int = nullptr;
        Setting<int>* bound_setting_int = nullptr;
        float* bound_float = nullptr;
        std::atomic<float>* bound_atomic_float = nullptr;
        Setting<float>* bound_setting_float = nullptr;
        std::string* bound_string = nullptr;
        Setting<std::string>* bound_setting_string = nullptr;
        CrimsonColorRGBA* bound_color = nullptr;
        Setting<CrimsonColorRGBA>* bound_setting_color = nullptr;

        std::function<void(const CrimsonSettingValue&)> on_change;
        std::function<void()> on_click;
        std::function<void()> on_enter;
        std::function<void()> on_exit;
        std::function<void(const CrimsonCustomRenderContext&)> on_render;
        std::function<bool(const CrimsonCustomInputEvent&)> on_input;
        std::unordered_map<std::string, std::vector<std::string>> localized_options;
    };

    struct SectionData {
        std::string key;
        std::string title;
        std::unordered_map<std::string, std::string> localized_titles;
        std::deque<ItemData> items;
    };

    struct TabActionData {
        std::string key;
        std::string label;
        uint32_t keyboard_vk = 0;
        uint32_t gamepad_button = 0;
        bool enabled = true;
        std::function<void()> on_click;
    };

    struct TabData {
        std::string key;
        std::string title;
        std::unordered_map<std::string, std::string> localized_titles;
        std::deque<SectionData> sections;
        std::vector<TabActionData> actions;
        bool managed = false;
        Locale content_language;
    };

    class ItemBuilder {
    public:
        ItemBuilder(App& app, TabData& tab, ItemData& item) : app_(app), tab_(tab), item_(item) {}

        ItemBuilder& Description(std::string desc) {
            std::lock_guard<std::mutex> lock(app_.mutex_);
            item_.description = std::move(desc);
            return *this;
        }
        ItemBuilder& Localized(std::string lang_code, std::string title, std::string desc = {}) {
            std::lock_guard<std::mutex> lock(app_.mutex_);
            const std::string norm = language::Normalize(lang_code);
            if (!title.empty()) item_.localized_titles[norm] = std::move(title);
            if (!desc.empty()) item_.localized_descriptions[norm] = std::move(desc);
            return *this;
        }
        // 只替换显示文本，保留原有索引和位掩码。
        // Replace labels only. Indices and bit positions always refer to the original list.
        ItemBuilder& LocalizedOptions(std::string lang_code, std::vector<std::string> labels) {
            std::lock_guard<std::mutex> lock(app_.mutex_);
            if (item_.control_type != CRIMSON_CONTROL_DROPDOWN && item_.control_type != CRIMSON_CONTROL_ENUM_BUTTON &&
                item_.control_type != CRIMSON_CONTROL_MULTI_SELECT) return *this;
            if (labels.size() != item_.options.size()) return *this;
            for (const auto& label : labels) if (label.empty()) return *this;
            item_.localized_options[language::Normalize(lang_code)] = std::move(labels);
            return *this;
        }
        ItemBuilder& Tooltip(std::string text) {
            std::lock_guard<std::mutex> lock(app_.mutex_);
            item_.tooltip = std::move(text);
            return *this;
        }
        ItemBuilder& LocalizedTooltip(std::string lang_code, std::string text) {
            std::lock_guard<std::mutex> lock(app_.mutex_);
            item_.localized_tooltips[language::Normalize(lang_code)] = std::move(text);
            return *this;
        }
        ItemBuilder& RequiresRestart(bool required = true) {
            std::lock_guard<std::mutex> lock(app_.mutex_);
            item_.requires_restart = required;
            return *this;
        }
        ItemBuilder& ReadOnly(bool read_only = true) {
            std::lock_guard<std::mutex> lock(app_.mutex_);
            item_.read_only = read_only;
            return *this;
        }
        ItemBuilder& Radial(uint32_t flags = CRIMSON_RADIAL_DEFAULT) {
            std::lock_guard<std::mutex> lock(app_.mutex_);
            item_.has_radial = true;
            item_.radial_flags = flags;
            return *this;
        }
        ItemBuilder& RadialToggle(std::string off_label = {}, std::string on_label = {},
                                  uint32_t flags = CRIMSON_RADIAL_DEFAULT) {
            std::lock_guard<std::mutex> lock(app_.mutex_);
            item_.has_radial_toggle = true;
            item_.radial_flags = flags;
            item_.radial_off_label = std::move(off_label);
            item_.radial_on_label = std::move(on_label);
            return *this;
        }
        ItemBuilder& Presentation(uint32_t flags) {
            std::lock_guard<std::mutex> lock(app_.mutex_);
            item_.has_presentation = true;
            item_.presentation_flags = flags;
            return *this;
        }
        ItemBuilder& Placeholder(std::string text) {
            std::lock_guard<std::mutex> lock(app_.mutex_);
            item_.placeholder = std::move(text);
            return *this;
        }
        ItemBuilder& Confirm(std::string message, std::string title = {},
                             std::string yes_text = {}, std::string no_text = {}) {
            std::lock_guard<std::mutex> lock(app_.mutex_);
            item_.confirm_message = std::move(message);
            item_.confirm_title = std::move(title);
            item_.confirm_yes_text = std::move(yes_text);
            item_.confirm_no_text = std::move(no_text);
            return *this;
        }
        ItemBuilder& Tone(CrimsonStatusTone tone) {
            std::lock_guard<std::mutex> lock(app_.mutex_);
            item_.status_tone = static_cast<int32_t>(tone);
            return *this;
        }
        ItemBuilder& OverlayText(std::string text) {
            std::lock_guard<std::mutex> lock(app_.mutex_);
            item_.overlay_text = std::move(text);
            return *this;
        }
        ItemBuilder& RadialMultiState(std::vector<std::string> states, int32_t active_state = 0,
                                      uint32_t flags = CRIMSON_RADIAL_DEFAULT, int32_t is_active = -1) {
            std::lock_guard<std::mutex> lock(app_.mutex_);
            item_.has_radial_multi = true;
            item_.radial_states = std::move(states);
            item_.radial_active_state = active_state;
            item_.radial_flags = flags;
            item_.radial_is_active = is_active;
            return *this;
        }
        ItemBuilder& BindingFilter(uint32_t categories,
                                   std::vector<uint32_t> allow_codes = {},
                                   std::vector<uint32_t> deny_codes = {}) {
            std::lock_guard<std::mutex> lock(app_.mutex_);
            item_.has_binding_filter = true;
            item_.binding_categories = categories;
            item_.binding_allow = std::move(allow_codes);
            item_.binding_deny = std::move(deny_codes);
            return *this;
        }
        ItemBuilder& Icon(uint32_t width, uint32_t height, std::vector<uint8_t> pixels_rgba8) {
            std::lock_guard<std::mutex> lock(app_.mutex_);
            if (width > 0 && width <= 256 && height > 0 && height <= 256 &&
                pixels_rgba8.size() >= static_cast<size_t>(width) * height * 4u) {
                item_.has_icon = true;
                item_.icon_width = width;
                item_.icon_height = height;
                item_.icon_pixels = std::move(pixels_rgba8);
            }
            return *this;
        }
        ItemBuilder& CellStyles(std::vector<CrimsonTableCellStyle> styles) {
            std::lock_guard<std::mutex> lock(app_.mutex_);
            item_.cell_styles = std::move(styles);
            return *this;
        }
        ItemBuilder& Chart(CrimsonChartKind kind,
                           std::vector<ItemData::ChartSeriesOwned> series,
                           uint32_t height_rows = CRIMSON_CHART_DEFAULT_HEIGHT_ROWS,
                           std::string value_format = {},
                           float y_min = 0.0f, float y_max = 100.0f,
                           uint32_t flags = 0) {
            std::lock_guard<std::mutex> lock(app_.mutex_);
            item_.has_chart = true;
            item_.chart_kind = static_cast<uint32_t>(kind);
            item_.chart_series = std::move(series);
            item_.chart_height_rows = height_rows;
            item_.chart_format = std::move(value_format);
            item_.chart_y_min = y_min;
            item_.chart_y_max = y_max;
            item_.chart_flags = flags;
            return *this;
        }
        ItemBuilder& OnEnter(std::function<void()> cb) {
            std::lock_guard<std::mutex> lock(app_.mutex_);
            item_.on_enter = std::move(cb);
            return *this;
        }
        ItemBuilder& OnExit(std::function<void()> cb) {
            std::lock_guard<std::mutex> lock(app_.mutex_);
            item_.on_exit = std::move(cb);
            return *this;
        }
        ItemBuilder& OnRender(std::function<void(const CrimsonCustomRenderContext&)> cb) {
            std::lock_guard<std::mutex> lock(app_.mutex_);
            item_.on_render = std::move(cb);
            return *this;
        }
        ItemBuilder& OnInput(std::function<bool(const CrimsonCustomInputEvent&)> cb) {
            std::lock_guard<std::mutex> lock(app_.mutex_);
            item_.on_input = std::move(cb);
            return *this;
        }
        ItemBuilder& OnChange(std::function<void(const CrimsonSettingValue&)> cb) {
            std::lock_guard<std::mutex> lock(app_.mutex_);
            item_.on_change = std::move(cb);
            return *this;
        }
        ItemBuilder& OnBoolChange(std::function<void(bool)> cb) {
            return OnChange([fn = std::move(cb)](const CrimsonSettingValue& v) {
                if (v.type == CRIMSON_VALUE_BOOL && fn) fn(v.bool_val != 0);
            });
        }
        ItemBuilder& OnIntChange(std::function<void(int)> cb) {
            return OnChange([fn = std::move(cb)](const CrimsonSettingValue& v) {
                if (v.type == CRIMSON_VALUE_INT && fn) fn(v.int_val);
            });
        }
        ItemBuilder& OnFloatChange(std::function<void(float)> cb) {
            return OnChange([fn = std::move(cb)](const CrimsonSettingValue& v) {
                if (v.type == CRIMSON_VALUE_FLOAT && fn) fn(v.float_val);
            });
        }
        ItemBuilder& OnStringChange(std::function<void(const std::string&)> cb) {
            return OnChange([fn = std::move(cb)](const CrimsonSettingValue& v) {
                if (v.type == CRIMSON_VALUE_STRING && fn) fn(v.str_val ? std::string(v.str_val) : std::string{});
            });
        }
        ItemBuilder& OnColorChange(std::function<void(CrimsonColorRGBA)> cb) {
            return OnChange([fn = std::move(cb)](const CrimsonSettingValue& v) {
                if (v.type == CRIMSON_VALUE_COLOR && fn) fn(v.color_val);
            });
        }
        ItemBuilder& OnClick(std::function<void()> cb) {
            std::lock_guard<std::mutex> lock(app_.mutex_);
            item_.on_click = std::move(cb);
            return *this;
        }
        ItemBuilder& Hotkey(std::string hotkey_id, std::function<void(const CrimsonHotkeyEvent&)> cb) {
            std::string tab_key;
            std::string item_key;
            {
                std::lock_guard<std::mutex> lock(app_.mutex_);
                tab_key = tab_.key;
                item_key = item_.key;
            }
            app_.OnItemHotkey(std::move(hotkey_id), std::move(tab_key), std::move(item_key), std::move(cb));
            return *this;
        }

    private:
        App& app_;
        TabData& tab_;
        ItemData& item_;
    };

    class SectionBuilder {
    public:
        SectionBuilder(App& app, TabData& tab, SectionData& section) : app_(app), tab_(tab), section_(section) {}

        SectionBuilder& Localized(std::string lang_code, std::string title) {
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.localized_titles[language::Normalize(lang_code)] = std::move(title);
            return *this;
        }

        // 布尔开关：支持 SDK 托管值、bool&、std::atomic<bool>& 或 Setting<bool>&
        // Toggle: supports SDK-owned value, bool&, std::atomic<bool>&, or Setting<bool>&
        ItemBuilder Toggle(std::string key, std::string title, const bool& default_val) {
            auto& it = AddItem(std::move(key), std::move(title), CRIMSON_CONTROL_TOGGLE, CRIMSON_VALUE_BOOL);
            it.bool_default = it.bool_val = it.bool_saved = default_val;
            return ItemBuilder(app_, tab_, it);
        }
        ItemBuilder Toggle(std::string key, std::string title, bool& bound) {
            auto b = Toggle(std::move(key), std::move(title), static_cast<const bool&>(bound));
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_bool = &bound;
            return b;
        }
        ItemBuilder Toggle(std::string key, std::string title, std::atomic<bool>& bound) {
            const bool init = bound.load();
            auto b = Toggle(std::move(key), std::move(title), init);
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_atomic_bool = &bound;
            return b;
        }
        ItemBuilder Toggle(std::string key, std::string title, Setting<bool>& bound) {
            const bool init = bound.Get();
            auto b = Toggle(std::move(key), std::move(title), init);
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_setting_bool = &bound;
            return b;
        }

        // 浮点滑块：支持 SDK 托管值、float&、std::atomic<float>& 或 Setting<float>&
        // Float slider: supports SDK-owned value, float&, std::atomic<float>&, or Setting<float>&
        ItemBuilder Slider(std::string key, std::string title, const float& default_val,
                           float min_v, float max_v, float step = 0.05f, std::string fmt = "%.2f") {
            auto& it = AddItem(std::move(key), std::move(title), CRIMSON_CONTROL_SLIDER, CRIMSON_VALUE_FLOAT);
            it.float_default = it.float_val = it.float_saved = default_val;
            it.min_value = min_v;
            it.max_value = max_v;
            it.step = step;
            it.value_format = std::move(fmt);
            return ItemBuilder(app_, tab_, it);
        }
        ItemBuilder Slider(std::string key, std::string title, float& bound,
                           float min_v, float max_v, float step = 0.05f, std::string fmt = "%.2f") {
            auto b = Slider(std::move(key), std::move(title), static_cast<const float&>(bound), min_v, max_v, step, std::move(fmt));
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_float = &bound;
            return b;
        }
        ItemBuilder Slider(std::string key, std::string title, std::atomic<float>& bound,
                           float min_v, float max_v, float step = 0.05f, std::string fmt = "%.2f") {
            const float init = bound.load();
            auto b = Slider(std::move(key), std::move(title), init, min_v, max_v, step, std::move(fmt));
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_atomic_float = &bound;
            return b;
        }
        ItemBuilder Slider(std::string key, std::string title, Setting<float>& bound,
                           float min_v, float max_v, float step = 0.05f, std::string fmt = "%.2f") {
            const float init = bound.Get();
            auto b = Slider(std::move(key), std::move(title), init, min_v, max_v, step, std::move(fmt));
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_setting_float = &bound;
            return b;
        }

        // 整数滑块：支持 SDK 托管值、int&、std::atomic<int>& 或 Setting<int>&
        // Integer slider: supports SDK-owned value, int&, std::atomic<int>&, or Setting<int>&
        ItemBuilder IntSlider(std::string key, std::string title, const int& default_val,
                              int min_v, int max_v, int step = 1, std::string fmt = "%d") {
            auto& it = AddItem(std::move(key), std::move(title), CRIMSON_CONTROL_SLIDER, CRIMSON_VALUE_INT);
            it.int_default = it.int_val = it.int_saved = default_val;
            it.min_value = static_cast<float>(min_v);
            it.max_value = static_cast<float>(max_v);
            it.step = static_cast<float>(step);
            it.is_integer = true;
            it.value_format = std::move(fmt);
            return ItemBuilder(app_, tab_, it);
        }
        ItemBuilder IntSlider(std::string key, std::string title, int& bound,
                              int min_v, int max_v, int step = 1, std::string fmt = "%d") {
            auto b = IntSlider(std::move(key), std::move(title), static_cast<const int&>(bound), min_v, max_v, step, std::move(fmt));
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_int = &bound;
            return b;
        }
        ItemBuilder IntSlider(std::string key, std::string title, std::atomic<int>& bound,
                              int min_v, int max_v, int step = 1, std::string fmt = "%d") {
            const int init = bound.load();
            auto b = IntSlider(std::move(key), std::move(title), init, min_v, max_v, step, std::move(fmt));
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_atomic_int = &bound;
            return b;
        }
        ItemBuilder IntSlider(std::string key, std::string title, Setting<int>& bound,
                              int min_v, int max_v, int step = 1, std::string fmt = "%d") {
            const int init = bound.Get();
            auto b = IntSlider(std::move(key), std::move(title), init, min_v, max_v, step, std::move(fmt));
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_setting_int = &bound;
            return b;
        }

        // 数字输入框（浮点与整数重载）
        // Numeric input (float and integer overloads)
        ItemBuilder Number(std::string key, std::string title, const float& default_val,
                           float min_v, float max_v, float step = 1.0f, std::string fmt = "%.2f") {
            auto& it = AddItem(std::move(key), std::move(title), CRIMSON_CONTROL_NUMBER, CRIMSON_VALUE_FLOAT);
            it.float_default = it.float_val = it.float_saved = default_val;
            it.min_value = min_v;
            it.max_value = max_v;
            it.step = step;
            it.value_format = std::move(fmt);
            return ItemBuilder(app_, tab_, it);
        }
        ItemBuilder Number(std::string key, std::string title, float& bound,
                           float min_v, float max_v, float step = 1.0f, std::string fmt = "%.2f") {
            auto b = Number(std::move(key), std::move(title), static_cast<const float&>(bound), min_v, max_v, step, std::move(fmt));
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_float = &bound;
            return b;
        }
        ItemBuilder Number(std::string key, std::string title, Setting<float>& bound,
                           float min_v, float max_v, float step = 1.0f, std::string fmt = "%.2f") {
            const float init = bound.Get();
            auto b = Number(std::move(key), std::move(title), init, min_v, max_v, step, std::move(fmt));
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_setting_float = &bound;
            return b;
        }
        ItemBuilder IntNumber(std::string key, std::string title, const int& default_val,
                              int min_v, int max_v, int step = 1, std::string fmt = "%d") {
            auto& it = AddItem(std::move(key), std::move(title), CRIMSON_CONTROL_NUMBER, CRIMSON_VALUE_INT);
            it.int_default = it.int_val = it.int_saved = default_val;
            it.min_value = static_cast<float>(min_v);
            it.max_value = static_cast<float>(max_v);
            it.step = static_cast<float>(step);
            it.is_integer = true;
            it.value_format = std::move(fmt);
            return ItemBuilder(app_, tab_, it);
        }
        ItemBuilder IntNumber(std::string key, std::string title, int& bound,
                              int min_v, int max_v, int step = 1, std::string fmt = "%d") {
            auto b = IntNumber(std::move(key), std::move(title), static_cast<const int&>(bound), min_v, max_v, step, std::move(fmt));
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_int = &bound;
            return b;
        }
        ItemBuilder IntNumber(std::string key, std::string title, Setting<int>& bound,
                              int min_v, int max_v, int step = 1, std::string fmt = "%d") {
            const int init = bound.Get();
            auto b = IntNumber(std::move(key), std::move(title), init, min_v, max_v, step, std::move(fmt));
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_setting_int = &bound;
            return b;
        }

        // 下拉枚举（直接传入选项列表）
        // Dropdown (pass option labels inline)
        ItemBuilder Dropdown(std::string key, std::string title, const int& default_idx, std::vector<std::string> options) {
            auto& it = AddItem(std::move(key), std::move(title), CRIMSON_CONTROL_DROPDOWN, CRIMSON_VALUE_INT);
            it.int_default = it.int_val = it.int_saved = default_idx;
            it.options = std::move(options);
            return ItemBuilder(app_, tab_, it);
        }
        ItemBuilder Dropdown(std::string key, std::string title, int& bound, std::vector<std::string> options) {
            auto b = Dropdown(std::move(key), std::move(title), static_cast<const int&>(bound), std::move(options));
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_int = &bound;
            return b;
        }
        ItemBuilder Dropdown(std::string key, std::string title, std::atomic<int>& bound, std::vector<std::string> options) {
            const int init = bound.load();
            auto b = Dropdown(std::move(key), std::move(title), init, std::move(options));
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_atomic_int = &bound;
            return b;
        }
        ItemBuilder Dropdown(std::string key, std::string title, Setting<int>& bound, std::vector<std::string> options) {
            const int init = bound.Get();
            auto b = Dropdown(std::move(key), std::move(title), init, std::move(options));
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_setting_int = &bound;
            return b;
        }

        // 枚举加动作按钮
        // Enum with action button
        ItemBuilder EnumButton(std::string key, std::string title, const int& default_idx, std::vector<std::string> options,
                               std::string button_text = "Apply", std::function<void()> on_click = {}) {
            auto& it = AddItem(std::move(key), std::move(title), CRIMSON_CONTROL_ENUM_BUTTON, CRIMSON_VALUE_INT);
            it.int_default = it.int_val = it.int_saved = default_idx;
            it.options = std::move(options);
            it.button_text = std::move(button_text);
            it.on_click = std::move(on_click);
            return ItemBuilder(app_, tab_, it);
        }
        ItemBuilder EnumButton(std::string key, std::string title, int& bound, std::vector<std::string> options,
                               std::string button_text = "Apply", std::function<void()> on_click = {}) {
            auto b = EnumButton(std::move(key), std::move(title), static_cast<const int&>(bound), std::move(options),
                                std::move(button_text), std::move(on_click));
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_int = &bound;
            return b;
        }
        ItemBuilder EnumButton(std::string key, std::string title, Setting<int>& bound, std::vector<std::string> options,
                               std::string button_text = "Apply", std::function<void()> on_click = {}) {
            const int init = bound.Get();
            auto b = EnumButton(std::move(key), std::move(title), init, std::move(options),
                                std::move(button_text), std::move(on_click));
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_setting_int = &bound;
            return b;
        }

        // 多选位掩码控件（INT 位掩码）
        // Multi-select bitmask control (INT bitmask)
        ItemBuilder MultiSelect(std::string key, std::string title, const int& default_mask,
                                std::vector<std::string> options) {
            auto& it = AddItem(std::move(key), std::move(title), CRIMSON_CONTROL_MULTI_SELECT, CRIMSON_VALUE_INT);
            it.int_default = it.int_val = it.int_saved = default_mask;
            it.options = std::move(options);
            return ItemBuilder(app_, tab_, it);
        }
        ItemBuilder MultiSelect(std::string key, std::string title, int& bound, std::vector<std::string> options) {
            auto b = MultiSelect(std::move(key), std::move(title), static_cast<const int&>(bound), std::move(options));
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_int = &bound;
            return b;
        }
        ItemBuilder MultiSelect(std::string key, std::string title, std::atomic<int>& bound, std::vector<std::string> options) {
            const int init = bound.load();
            auto b = MultiSelect(std::move(key), std::move(title), init, std::move(options));
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_atomic_int = &bound;
            return b;
        }
        ItemBuilder MultiSelect(std::string key, std::string title, Setting<int>& bound, std::vector<std::string> options) {
            const int init = bound.Get();
            auto b = MultiSelect(std::move(key), std::move(title), init, std::move(options));
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_setting_int = &bound;
            return b;
        }

        // 范围双滑块（STRING "low,high" 格式）
        // Dual-thumb range slider (STRING "low,high" format)
        ItemBuilder RangeSlider(std::string key, std::string title, const std::string& default_range,
                                float min_v, float max_v, float step = 1.0f,
                                bool is_int = false, std::string fmt = {}) {
            auto& it = AddItem(std::move(key), std::move(title), CRIMSON_CONTROL_RANGE_SLIDER, CRIMSON_VALUE_STRING);
            it.str_default = it.str_val = it.str_saved = default_range;
            it.min_value = min_v;
            it.max_value = max_v;
            it.step = step;
            it.is_integer = is_int;
            it.value_format = fmt.empty() ? (is_int ? "%d" : "%.2f") : std::move(fmt);
            return ItemBuilder(app_, tab_, it);
        }
        ItemBuilder RangeSlider(std::string key, std::string title, std::string& bound,
                                float min_v, float max_v, float step = 1.0f,
                                bool is_int = false, std::string fmt = {}) {
            auto b = RangeSlider(std::move(key), std::move(title), static_cast<const std::string&>(bound),
                                 min_v, max_v, step, is_int, std::move(fmt));
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_string = &bound;
            return b;
        }
        ItemBuilder RangeSlider(std::string key, std::string title, Setting<std::string>& bound,
                                float min_v, float max_v, float step = 1.0f,
                                bool is_int = false, std::string fmt = {}) {
            const std::string init = bound.Get();
            auto b = RangeSlider(std::move(key), std::move(title), init, min_v, max_v, step, is_int, std::move(fmt));
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_setting_string = &bound;
            return b;
        }
        ItemBuilder RangeSlider(std::string key, std::string title, float default_low, float default_high,
                                float min_v, float max_v, float step = 1.0f,
                                bool is_int = false, std::string fmt = {}) {
            return RangeSlider(std::move(key), std::move(title),
                               FormatRangeValue(default_low, default_high, is_int),
                               min_v, max_v, step, is_int, std::move(fmt));
        }

        // 动作按钮
        // Action button
        ItemBuilder Button(std::string key, std::string title, std::string button_text = "Run",
                           std::function<void()> on_click = {}) {
            auto& it = AddItem(std::move(key), std::move(title), CRIMSON_CONTROL_BUTTON, CRIMSON_VALUE_NONE);
            it.button_text = std::move(button_text);
            it.on_click = std::move(on_click);
            return ItemBuilder(app_, tab_, it);
        }

        // 单行与多行文本输入
        // Single-line and multiline text input
        ItemBuilder Text(std::string key, std::string title, const std::string& default_val = {}, uint32_t max_len = 64) {
            auto& it = AddItem(std::move(key), std::move(title), CRIMSON_CONTROL_TEXT, CRIMSON_VALUE_STRING);
            it.str_default = it.str_val = it.str_saved = default_val;
            it.max_length = max_len;
            return ItemBuilder(app_, tab_, it);
        }
        ItemBuilder Text(std::string key, std::string title, std::string& bound, uint32_t max_len = 64) {
            auto b = Text(std::move(key), std::move(title), static_cast<const std::string&>(bound), max_len);
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_string = &bound;
            return b;
        }
        ItemBuilder Text(std::string key, std::string title, Setting<std::string>& bound, uint32_t max_len = 64) {
            const std::string init = bound.Get();
            auto b = Text(std::move(key), std::move(title), init, max_len);
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_setting_string = &bound;
            return b;
        }
        ItemBuilder MultilineText(std::string key, std::string title, const std::string& default_val = {}, uint32_t max_len = 512) {
            auto& it = AddItem(std::move(key), std::move(title), CRIMSON_CONTROL_MULTILINE_TEXT, CRIMSON_VALUE_STRING);
            it.str_default = it.str_val = it.str_saved = default_val;
            it.max_length = max_len;
            return ItemBuilder(app_, tab_, it);
        }
        ItemBuilder MultilineText(std::string key, std::string title, std::string& bound, uint32_t max_len = 512) {
            auto b = MultilineText(std::move(key), std::move(title), static_cast<const std::string&>(bound), max_len);
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_string = &bound;
            return b;
        }
        ItemBuilder MultilineText(std::string key, std::string title, Setting<std::string>& bound, uint32_t max_len = 512) {
            const std::string init = bound.Get();
            auto b = MultilineText(std::move(key), std::move(title), init, max_len);
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_setting_string = &bound;
            return b;
        }

        // 日期、时间与按键绑定
        // Date, time, keyboard and gamepad bindings
        ItemBuilder Date(std::string key, std::string title, const std::string& default_val = "2026-01-01") {
            auto& it = AddItem(std::move(key), std::move(title), CRIMSON_CONTROL_DATE, CRIMSON_VALUE_STRING);
            it.str_default = it.str_val = it.str_saved = default_val;
            it.max_length = 10;
            return ItemBuilder(app_, tab_, it);
        }
        ItemBuilder Date(std::string key, std::string title, std::string& bound) {
            auto b = Date(std::move(key), std::move(title), static_cast<const std::string&>(bound));
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_string = &bound;
            return b;
        }
        ItemBuilder Date(std::string key, std::string title, Setting<std::string>& bound) {
            const std::string init = bound.Get();
            auto b = Date(std::move(key), std::move(title), init);
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_setting_string = &bound;
            return b;
        }
        ItemBuilder Time(std::string key, std::string title, const std::string& default_val = "12:00:00") {
            auto& it = AddItem(std::move(key), std::move(title), CRIMSON_CONTROL_TIME, CRIMSON_VALUE_STRING);
            it.str_default = it.str_val = it.str_saved = default_val;
            it.max_length = 8;
            return ItemBuilder(app_, tab_, it);
        }
        ItemBuilder Time(std::string key, std::string title, std::string& bound) {
            auto b = Time(std::move(key), std::move(title), static_cast<const std::string&>(bound));
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_string = &bound;
            return b;
        }
        ItemBuilder Time(std::string key, std::string title, Setting<std::string>& bound) {
            const std::string init = bound.Get();
            auto b = Time(std::move(key), std::move(title), init);
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_setting_string = &bound;
            return b;
        }
        ItemBuilder Keybind(std::string key, std::string title, const std::string& default_val = {}) {
            auto& it = AddItem(std::move(key), std::move(title), CRIMSON_CONTROL_KEYBIND, CRIMSON_VALUE_STRING);
            it.str_default = it.str_val = it.str_saved = default_val;
            return ItemBuilder(app_, tab_, it);
        }
        ItemBuilder Keybind(std::string key, std::string title, std::string& bound) {
            auto b = Keybind(std::move(key), std::move(title), static_cast<const std::string&>(bound));
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_string = &bound;
            return b;
        }
        ItemBuilder Keybind(std::string key, std::string title, Setting<std::string>& bound) {
            const std::string init = bound.Get();
            auto b = Keybind(std::move(key), std::move(title), init);
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_setting_string = &bound;
            return b;
        }
        ItemBuilder GamepadBind(std::string key, std::string title, const std::string& default_val = {}) {
            auto& it = AddItem(std::move(key), std::move(title), CRIMSON_CONTROL_GAMEPAD_BIND, CRIMSON_VALUE_STRING);
            it.str_default = it.str_val = it.str_saved = default_val;
            return ItemBuilder(app_, tab_, it);
        }
        ItemBuilder GamepadBind(std::string key, std::string title, std::string& bound) {
            auto b = GamepadBind(std::move(key), std::move(title), static_cast<const std::string&>(bound));
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_string = &bound;
            return b;
        }
        ItemBuilder GamepadBind(std::string key, std::string title, Setting<std::string>& bound) {
            const std::string init = bound.Get();
            auto b = GamepadBind(std::move(key), std::move(title), init);
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_setting_string = &bound;
            return b;
        }

        // 文件浏览 / 文件夹选择 / 文件保存控件与字体选择器
        // File path picker (open, folder, save) and font picker
        ItemBuilder FilePath(std::string key, std::string title, CrimsonFileDialogMode mode,
                             const std::string& default_path = {}, std::string filter = {},
                             std::string initial_dir = {}, uint8_t confirm_overwrite = 0) {
            auto& it = AddItem(std::move(key), std::move(title), CRIMSON_CONTROL_FILE_PATH, CRIMSON_VALUE_STRING);
            it.str_default = it.str_val = it.str_saved = default_path;
            it.file_dialog_mode = static_cast<uint8_t>(mode);
            it.confirm_overwrite = confirm_overwrite;
            it.file_filter = std::move(filter);
            it.initial_directory = std::move(initial_dir);
            return ItemBuilder(app_, tab_, it);
        }
        ItemBuilder FilePath(std::string key, std::string title, CrimsonFileDialogMode mode,
                             std::string& bound, std::string filter = {},
                             std::string initial_dir = {}, uint8_t confirm_overwrite = 0) {
            auto b = FilePath(std::move(key), std::move(title), mode, static_cast<const std::string&>(bound),
                              std::move(filter), std::move(initial_dir), confirm_overwrite);
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_string = &bound;
            return b;
        }
        ItemBuilder FilePath(std::string key, std::string title, CrimsonFileDialogMode mode,
                             Setting<std::string>& bound, std::string filter = {},
                             std::string initial_dir = {}, uint8_t confirm_overwrite = 0) {
            const std::string init = bound.Get();
            auto b = FilePath(std::move(key), std::move(title), mode, init,
                              std::move(filter), std::move(initial_dir), confirm_overwrite);
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_setting_string = &bound;
            return b;
        }
        ItemBuilder OpenFile(std::string key, std::string title, const std::string& default_path = {},
                             std::string filter = {}, std::string initial_dir = {}) {
            return FilePath(std::move(key), std::move(title), CRIMSON_FILE_OPEN, default_path,
                            std::move(filter), std::move(initial_dir));
        }
        ItemBuilder OpenFile(std::string key, std::string title, Setting<std::string>& bound,
                             std::string filter = {}, std::string initial_dir = {}) {
            return FilePath(std::move(key), std::move(title), CRIMSON_FILE_OPEN, bound,
                            std::move(filter), std::move(initial_dir));
        }
        ItemBuilder SelectFolder(std::string key, std::string title, const std::string& default_dir = {},
                                 std::string initial_dir = {}) {
            return FilePath(std::move(key), std::move(title), CRIMSON_FILE_SELECT_FOLDER, default_dir,
                            {}, std::move(initial_dir));
        }
        ItemBuilder SelectFolder(std::string key, std::string title, Setting<std::string>& bound,
                                 std::string initial_dir = {}) {
            return FilePath(std::move(key), std::move(title), CRIMSON_FILE_SELECT_FOLDER, bound,
                            {}, std::move(initial_dir));
        }
        ItemBuilder SaveFile(std::string key, std::string title, const std::string& default_path = {},
                             std::string filter = {}, std::string initial_dir = {}, uint8_t confirm_overwrite = 0) {
            return FilePath(std::move(key), std::move(title), CRIMSON_FILE_SAVE, default_path,
                            std::move(filter), std::move(initial_dir), confirm_overwrite);
        }
        ItemBuilder SaveFile(std::string key, std::string title, Setting<std::string>& bound,
                             std::string filter = {}, std::string initial_dir = {}, uint8_t confirm_overwrite = 0) {
            return FilePath(std::move(key), std::move(title), CRIMSON_FILE_SAVE, bound,
                            std::move(filter), std::move(initial_dir), confirm_overwrite);
        }

        ItemBuilder Font(std::string key, std::string title, const std::string& default_font = "Auto",
                         bool include_game_font = true) {
            auto& it = AddItem(std::move(key), std::move(title), CRIMSON_CONTROL_FONT, CRIMSON_VALUE_STRING);
            it.str_default = it.str_val = it.str_saved = default_font;
            if (include_game_font) it.options = {"Game"};
            return ItemBuilder(app_, tab_, it);
        }
        ItemBuilder Font(std::string key, std::string title, std::string& bound, bool include_game_font = true) {
            auto b = Font(std::move(key), std::move(title), static_cast<const std::string&>(bound), include_game_font);
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_string = &bound;
            return b;
        }
        ItemBuilder Font(std::string key, std::string title, Setting<std::string>& bound, bool include_game_font = true) {
            const std::string init = bound.Get();
            auto b = Font(std::move(key), std::move(title), init, include_game_font);
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_setting_string = &bound;
            return b;
        }

        // RGBA 与 RGB 颜色选择
        // RGBA and RGB color pickers
        ItemBuilder Color(std::string key, std::string title, const CrimsonColorRGBA& default_val) {
            auto& it = AddItem(std::move(key), std::move(title), CRIMSON_CONTROL_COLOR, CRIMSON_VALUE_COLOR);
            it.color_default = it.color_val = it.color_saved = default_val;
            return ItemBuilder(app_, tab_, it);
        }
        ItemBuilder Color(std::string key, std::string title, CrimsonColorRGBA& bound) {
            auto b = Color(std::move(key), std::move(title), static_cast<const CrimsonColorRGBA&>(bound));
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_color = &bound;
            return b;
        }
        ItemBuilder Color(std::string key, std::string title, Setting<CrimsonColorRGBA>& bound) {
            const CrimsonColorRGBA init = bound.Get();
            auto b = Color(std::move(key), std::move(title), init);
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_setting_color = &bound;
            return b;
        }
        ItemBuilder ColorRgb(std::string key, std::string title, const CrimsonColorRGBA& default_val) {
            CrimsonColorRGBA opaque = default_val;
            opaque.a = 255;
            auto& it = AddItem(std::move(key), std::move(title), CRIMSON_CONTROL_COLOR_RGB, CRIMSON_VALUE_COLOR);
            it.color_default = it.color_val = it.color_saved = opaque;
            return ItemBuilder(app_, tab_, it);
        }
        ItemBuilder ColorRgb(std::string key, std::string title, CrimsonColorRGBA& bound) {
            bound.a = 255;
            auto b = ColorRgb(std::move(key), std::move(title), static_cast<const CrimsonColorRGBA&>(bound));
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_color = &bound;
            return b;
        }
        ItemBuilder ColorRgb(std::string key, std::string title, Setting<CrimsonColorRGBA>& bound) {
            CrimsonColorRGBA init = bound.Get();
            init.a = 255;
            auto b = ColorRgb(std::move(key), std::move(title), init);
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_setting_color = &bound;
            return b;
        }

        // 只读说明块、进度条、状态徽章、表格、排序项、自绘行、空动作行与任意原生控件模板
        // Read-only long text, progress bar, status badge, table, reorder item, custom row, empty row and arbitrary raw template
        ItemBuilder LongText(std::string key, std::string title, std::string body) {
            auto& it = AddItem(std::move(key), std::move(title), CRIMSON_CONTROL_LONG_TEXT, CRIMSON_VALUE_NONE);
            it.description = std::move(body);
            it.read_only = true;
            return ItemBuilder(app_, tab_, it);
        }
        ItemBuilder ProgressBar(std::string key, std::string title, const float& default_val,
                                float min_v = 0.0f, float max_v = 100.0f,
                                std::string overlay_text = {},
                                CrimsonStatusTone tone = CRIMSON_STATUS_OK) {
            auto& it = AddItem(std::move(key), std::move(title), CRIMSON_CONTROL_PROGRESS_BAR, CRIMSON_VALUE_FLOAT);
            it.float_default = it.float_val = it.float_saved = default_val;
            it.min_value = min_v;
            it.max_value = max_v;
            it.overlay_text = std::move(overlay_text);
            it.status_tone = static_cast<int32_t>(tone);
            it.read_only = true;
            return ItemBuilder(app_, tab_, it);
        }
        ItemBuilder ProgressBar(std::string key, std::string title, Setting<float>& bound,
                                float min_v = 0.0f, float max_v = 100.0f,
                                std::string overlay_text = {},
                                CrimsonStatusTone tone = CRIMSON_STATUS_OK) {
            const float init = bound.Get();
            auto b = ProgressBar(std::move(key), std::move(title), init, min_v, max_v, std::move(overlay_text), tone);
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_setting_float = &bound;
            return b;
        }
        ItemBuilder StatusBadge(std::string key, std::string title, std::string value,
                                CrimsonStatusTone tone = CRIMSON_STATUS_NEUTRAL) {
            auto& it = AddItem(std::move(key), std::move(title), CRIMSON_CONTROL_STATUS_BADGE, CRIMSON_VALUE_STRING);
            it.str_default = it.str_val = it.str_saved = std::move(value);
            it.status_tone = static_cast<int32_t>(tone);
            it.read_only = true;
            return ItemBuilder(app_, tab_, it);
        }
        ItemBuilder Table(std::string key, std::string title,
                          std::vector<std::string> headers,
                          std::vector<std::vector<std::string>> rows) {
            auto& it = AddItem(std::move(key), std::move(title), CRIMSON_CONTROL_TABLE, CRIMSON_VALUE_NONE);
            it.table_headers = std::move(headers);
            it.table_rows = std::move(rows);
            it.read_only = true;
            return ItemBuilder(app_, tab_, it);
        }
        ItemBuilder ReorderItem(std::string key, std::string title, const bool& enabled,
                                int32_t order_index, int32_t order_total) {
            auto& it = AddItem(std::move(key), std::move(title), CRIMSON_CONTROL_REORDER_ITEM, CRIMSON_VALUE_BOOL);
            it.bool_default = it.bool_val = it.bool_saved = enabled;
            it.order_index = order_index;
            it.order_total = order_total;
            return ItemBuilder(app_, tab_, it);
        }
        ItemBuilder ReorderItem(std::string key, std::string title, bool& bound,
                                int32_t order_index, int32_t order_total) {
            auto b = ReorderItem(std::move(key), std::move(title), static_cast<const bool&>(bound), order_index, order_total);
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_bool = &bound;
            return b;
        }
        ItemBuilder ReorderItem(std::string key, std::string title, Setting<bool>& bound,
                                int32_t order_index, int32_t order_total) {
            const bool init = bound.Get();
            auto b = ReorderItem(std::move(key), std::move(title), init, order_index, order_total);
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.back().bound_setting_bool = &bound;
            return b;
        }
        ItemBuilder CustomRow(std::string key, std::string title, float height = 64.0f, bool focusable = false) {
            auto& it = AddItem(std::move(key), std::move(title), CRIMSON_CONTROL_CUSTOM_ROW, CRIMSON_VALUE_NONE);
            it.custom_height = height;
            it.read_only = !focusable;
            return ItemBuilder(app_, tab_, it);
        }
        ItemBuilder EmptyRow(std::string key, std::string title, std::function<void()> on_click = {}) {
            auto& it = AddItem(std::move(key), std::move(title), CRIMSON_CONTROL_EMPTY_ROW, CRIMSON_VALUE_NONE);
            it.on_click = std::move(on_click);
            return ItemBuilder(app_, tab_, it);
        }
        ItemBuilder Item(const CrimsonModSettingItem& raw_item) {
            auto& it = AddItem(raw_item.key ? raw_item.key : "", raw_item.title ? raw_item.title : "",
                               raw_item.control_type, raw_item.current_value.type);
            it.description = raw_item.description ? raw_item.description : "";
            it.read_only = raw_item.read_only != 0;
            it.requires_restart = raw_item.requires_restart != 0;
            it.hidden = raw_item.hidden != 0;
            it.bool_default = it.bool_val = it.bool_saved = raw_item.default_value.bool_val != 0;
            it.int_default = it.int_val = it.int_saved = raw_item.default_value.int_val;
            it.float_default = it.float_val = it.float_saved = raw_item.default_value.float_val;
            if (raw_item.default_value.type == CRIMSON_VALUE_STRING && raw_item.default_value.str_val) {
                it.str_default = it.str_val = it.str_saved = raw_item.default_value.str_val;
            }
            it.color_default = it.color_val = it.color_saved = raw_item.default_value.color_val;
            if (raw_item.current_value.type == CRIMSON_VALUE_BOOL) it.bool_val = it.bool_saved = raw_item.current_value.bool_val != 0;
            if (raw_item.current_value.type == CRIMSON_VALUE_INT) it.int_val = it.int_saved = raw_item.current_value.int_val;
            if (raw_item.current_value.type == CRIMSON_VALUE_FLOAT) it.float_val = it.float_saved = raw_item.current_value.float_val;
            if (raw_item.current_value.type == CRIMSON_VALUE_STRING && raw_item.current_value.str_val) {
                it.str_val = it.str_saved = raw_item.current_value.str_val;
            }
            if (raw_item.current_value.type == CRIMSON_VALUE_COLOR) it.color_val = it.color_saved = raw_item.current_value.color_val;
            // raw 模板的所有指针字段深拷贝进自有存储：约束字符串、选项数组与表格单元一律复制，回调时从这些
            // 自有字段重新生成 C 描述，调用方释放原模板后不再留下悬空指针。
            // Every pointer field of the raw template is deep-copied into owned storage: constraint strings, option
            // arrays and table cells are all copied, and the callback regenerates the C descriptor from these owned
            // fields, so freeing the original template leaves no dangling pointer behind.
            const auto& rc = raw_item.constraints;
            it.min_value = rc.min_value;
            it.max_value = rc.max_value;
            it.step = rc.step;
            it.is_integer = rc.is_integer != 0;
            it.value_format = rc.value_format ? rc.value_format : "";
            it.max_length = rc.max_length;
            it.placeholder = rc.placeholder ? rc.placeholder : "";
            it.button_text = rc.button_text ? rc.button_text : "";
            it.custom_height = rc.custom_height;
            it.order_index = rc.order_index;
            it.order_total = rc.order_total;
            it.confirm_title = rc.confirm_title ? rc.confirm_title : "";
            it.confirm_message = rc.confirm_message ? rc.confirm_message : "";
            it.confirm_yes_text = rc.confirm_yes_text ? rc.confirm_yes_text : "";
            it.confirm_no_text = rc.confirm_no_text ? rc.confirm_no_text : "";
            it.status_tone = rc.status_tone;
            it.overlay_text = rc.overlay_text ? rc.overlay_text : "";
            it.file_dialog_mode = rc.file_dialog_mode;
            it.confirm_overwrite = rc.confirm_overwrite;
            it.file_filter = rc.file_filter ? rc.file_filter : "";
            it.initial_directory = rc.initial_directory ? rc.initial_directory : "";
            if (rc.options && rc.option_count) {
                it.options.reserve(rc.option_count);
                for (uint32_t i = 0; i < rc.option_count; ++i)
                    it.options.emplace_back(rc.options[i] ? rc.options[i] : "");
            }
            if (rc.table_headers && rc.table_column_count) {
                const uint32_t cols = rc.table_column_count;
                it.table_headers.reserve(cols);
                for (uint32_t c = 0; c < cols; ++c)
                    it.table_headers.emplace_back(rc.table_headers[c] ? rc.table_headers[c] : "");
                if (rc.table_cells && rc.table_row_count) {
                    it.table_rows.reserve(rc.table_row_count);
                    for (uint32_t r = 0; r < rc.table_row_count; ++r) {
                        auto& row = it.table_rows.emplace_back();
                        row.reserve(cols);
                        for (uint32_t c = 0; c < cols; ++c) {
                            const char* cell = rc.table_cells[std::size_t(r) * cols + c];
                            row.emplace_back(cell ? cell : "");
                        }
                    }
                }
            }
            return ItemBuilder(app_, tab_, it);
        }

    private:
        ItemData& AddItem(std::string key, std::string title, CrimsonControlType ctrl, CrimsonSettingValueType vtype) {
            std::lock_guard<std::mutex> lock(app_.mutex_);
            section_.items.emplace_back();
            auto& it = section_.items.back();
            it.key = std::move(key);
            it.title = std::move(title);
            it.control_type = ctrl;
            it.value_type = vtype;
            return it;
        }
        App& app_;
        TabData& tab_;
        SectionData& section_;
    };

    class TabBuilder {
    public:
        TabBuilder(App& app, TabData& tab) : app_(app), tab_(tab) {}

        TabBuilder& Localized(std::string lang_code, std::string title) {
            std::lock_guard<std::mutex> lock(app_.mutex_);
            tab_.localized_titles[language::Normalize(lang_code)] = std::move(title);
            return *this;
        }
        TabBuilder& Managed(bool managed = true) {
            std::lock_guard<std::mutex> lock(app_.mutex_);
            tab_.managed = managed;
            return *this;
        }
        TabBuilder& Action(std::string key, std::string label, uint32_t keyboard_vk = 0,
                           uint32_t gamepad_button = 0, std::function<void()> on_click = {},
                           bool enabled = true) {
            std::lock_guard<std::mutex> lock(app_.mutex_);
            TabActionData act{};
            act.key = std::move(key);
            act.label = std::move(label);
            act.keyboard_vk = keyboard_vk;
            act.gamepad_button = gamepad_button;
            act.enabled = enabled;
            act.on_click = std::move(on_click);
            tab_.actions.push_back(std::move(act));
            return *this;
        }
        SectionBuilder Section(std::string key, std::string title) {
            std::lock_guard<std::mutex> lock(app_.mutex_);
            for (auto& existing : tab_.sections) {
                if (existing.key == key) return SectionBuilder(app_, tab_, existing);
            }
            tab_.sections.emplace_back();
            auto& sec = tab_.sections.back();
            sec.key = std::move(key);
            sec.title = std::move(title);
            return SectionBuilder(app_, tab_, sec);
        }

    private:
        App& app_;
        TabData& tab_;
    };

private:
    struct DialogToken {
        App* app = nullptr;
        std::function<void(CrimsonDialogResult)> callback;
    };
    struct InputDialogToken {
        App* app = nullptr;
        std::function<void(CrimsonDialogResult, const std::string&)> callback;
    };
    struct HotkeyToken : std::enable_shared_from_this<HotkeyToken> {
        App* app = nullptr;
        std::string id;
        std::string binding;
        std::string tab_key;
        std::string item_key;
        std::function<void(const CrimsonHotkeyEvent&)> callback;
    };
    struct HotkeySlot {
        std::shared_ptr<HotkeyToken> current;
        bool updating = false;
    };

    bool InstallHotkey(std::shared_ptr<HotkeyToken> token, bool restore = false) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            auto& slot = hotkey_tokens_[token->id];
            // 同一 ID 更新中不能等待。宿主可能正等待回调返回。
            // Never wait on a competing update. The host may be draining this callback.
            if (slot.updating || (restore && slot.current != token)) return false;
            if (!started_) {
                slot.current.swap(token);
                return true;
            }
            slot.updating = true;
        }

        // 调用可能等待回调时，先释放应用互斥锁。
        // Release the app mutex before a call that can wait for a callback.
        const bool ok = token->item_key.empty()
            ? mod_.ListenHotkey(token->id.c_str(), token->binding.c_str(), &App::CallbackHotkey, token.get())
            : mod_.ListenItemHotkey(token->id.c_str(), token->tab_key.c_str(), token->item_key.c_str(),
                                    &App::CallbackHotkey, token.get());
        {
            std::lock_guard<std::mutex> lock(mutex_);
            auto& slot = hotkey_tokens_.at(token->id);
            slot.updating = false;
            if (ok) slot.current.swap(token);
            else if (!slot.current) hotkey_tokens_.erase(token->id);
        }
        return ok;
    }

    struct CallbackGate {
        std::mutex mutex;
        App* app = nullptr;
    };
    struct RetainedToken {
        std::atomic<unsigned> references{1};
        std::shared_ptr<CallbackGate> gate;
    };
    struct OverlayToken : RetainedToken {
        std::function<void(const CrimsonOverlayRenderContext&)> on_render;
    };
    struct CustomPageToken : RetainedToken {
        std::function<void()> on_enter;
        std::function<void(const CrimsonCustomRenderContext&)> on_render;
        std::function<bool(const CrimsonCustomInputEvent&)> on_input;
        std::function<void()> on_exit;
    };

    template<class Token>
    static CrimsonCallbackLifetime CallbackLifetimeFor() {
        return {
            [](void* data) { static_cast<Token*>(data)->references.fetch_add(1, std::memory_order_relaxed); },
            [](void* data) {
                auto* token = static_cast<Token*>(data);
                if (token->references.fetch_sub(1, std::memory_order_acq_rel) == 1) delete token;
            }
        };
    }

    template<class Token>
    static std::shared_ptr<Token> MakeRetainedToken() {
        return {new Token(), CallbackLifetimeFor<Token>().release};
    }

    // 停止的共用实现。refuse_inside_callback 为真时拒绝在回调内停止，让调用方在回调结束后重试。
    // Shared stop implementation. When refuse_inside_callback is set, a call from inside a callback is refused so the caller retries afterwards.
    bool StopInternal(bool refuse_inside_callback) {
        if (refuse_inside_callback && CallbackDepth() != 0) return false;
        std::unique_lock lifecycle(lifecycle_mutex_, std::try_to_lock);
        if (!lifecycle) return false;
        std::shared_ptr<CallbackGate> gate;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            gate = callback_gate_;
        }
        if (!gate) {
            std::unique_lock drain(drain_mutex_);
            if (CallbackDepth() != 0) return active_callbacks_.load() == 0;
            drain_cv_.wait(drain, [this] { return active_callbacks_.load() == 0; });
            return true;
        }
        stopping_.store(true, std::memory_order_release);
        if (!(owner_ ? mod_.UnregisterOwned(owner_) : mod_.Unregister())) {
            stopping_.store(false, std::memory_order_release);
            return false;
        }
        owner_ = 0;
        if (gate) {
            std::lock_guard lock(gate->mutex);
            gate->app = nullptr;
        }
        // 回调内不能等待自己所在的线程，宿主的注销结果已保证不会再派发新回调。
        // A callback thread must not wait for itself; the unregister result already guarantees no new callback is dispatched.
        if (CallbackDepth() == 0) {
            std::unique_lock<std::mutex> drain_lock(drain_mutex_);
            drain_cv_.wait(drain_lock, [this] { return active_callbacks_.load(std::memory_order_acquire) == 0; });
            std::lock_guard<std::mutex> lock(mutex_);
            started_ = false;
            callback_gate_.reset();
            dialog_tokens_.clear();
            input_dialog_tokens_.clear();
            legacy_tokens_.clear();
            return true;
        }
        // 回调内停止只标记状态：令牌换入 retired 容器，延迟到全局活跃回调计数归零（最后一个在途回调退出、
        // 任意线程）后统一回收，避免销毁当前正在执行或其他线程仍在执行的 std::function 及其令牌。
        // A stop from inside a callback only marks state: tokens are swapped into retired containers and reclaimed
        // once the global active-callback count reaches zero (when the last in-flight callback exits, on any
        // thread), so no std::function or token executing here or on another thread is destroyed.
        {
            std::lock_guard<std::mutex> lock(mutex_);
            started_ = false;
            callback_gate_.reset();
            retired_dialog_tokens_.swap(dialog_tokens_);
            retired_input_dialog_tokens_.swap(input_dialog_tokens_);
            retired_legacy_tokens_.swap(legacy_tokens_);
        }
        retire_pending_.store(true, std::memory_order_release);
        return true;
    }

    // 回收回调内停止时换出的令牌；只由最后一个在途回调的退出路径调用，此时没有任何回调还在执行。
    // Reclaim the tokens swapped out by a stop from inside a callback; called only from the last in-flight
    // callback's exit path, when no callback is executing anymore.
    void ClearRetiredTokens() noexcept {
        try {
            std::lock_guard<std::mutex> lock(mutex_);
            retired_dialog_tokens_.clear();
            retired_input_dialog_tokens_.clear();
            retired_legacy_tokens_.clear();
        } catch (...) {}
    }

    // 跟踪当前线程回调嵌套深度，避免 Stop() 在回调内被重入调用时死锁。
    // Track per-thread callback nesting depth so Stop() never deadlocks if called re-entrantly from a callback.
    static int& CallbackDepth() noexcept {
        static thread_local int depth = 0;
        return depth;
    }

    // 在途回调屏障守卫：进入回调前检查 stopping_，退出时递减计数并唤醒等待排空的 Stop()。
    // In-flight callback barrier: rejects entry when stopping_ is set, decrements on exit and wakes Stop() waiting to drain.
    struct CallbackScope {
        App* app = nullptr;
        bool active = false;
        explicit CallbackScope(App* owner) noexcept { Enter(owner); }
        explicit CallbackScope(const std::shared_ptr<CallbackGate>& gate) noexcept {
            if (!gate) return;
            std::lock_guard lock(gate->mutex);
            Enter(gate->app);
        }
        void Enter(App* owner) noexcept {
            app = owner;
            if (!app) return;
            app->active_callbacks_.fetch_add(1, std::memory_order_acq_rel);
            if (app->stopping_.load(std::memory_order_acquire)) {
                Release();
                return;
            }
            ++CallbackDepth();
            active = true;
        }
        ~CallbackScope() {
            if (!active) return;
            --CallbackDepth();
            Release();
        }
        void Release() noexcept {
            App* owner = app;
            // 最后一次访问对象与发布排空状态共用一把锁，避免停止线程提前析构对象。
            // Serialize the final owner access with drain publication so Stop cannot return early.
            std::lock_guard drain(owner->drain_mutex_);
            if (owner->active_callbacks_.fetch_sub(1, std::memory_order_acq_rel) == 1) {
                if (owner->retire_pending_.exchange(false, std::memory_order_acq_rel)) owner->ClearRetiredTokens();
                owner->drain_cv_.notify_all();
            }
            app = nullptr;
            active = false;
        }
        explicit operator bool() const noexcept { return active; }
    };

    void RecordCallbackError(const char* detail) noexcept {
        callback_error_.store(true, std::memory_order_release);
        try {
            {
                std::lock_guard<std::mutex> lock(error_mutex_);
                last_callback_error_ = detail ? detail : "unknown callback exception";
            }
            mod_.LogError(detail ? detail : "unknown callback exception", "sdk_callback");
        } catch (...) {}
    }

    template<class T>
    static const T& PickLocalized(const std::unordered_map<std::string, T>& table,
                                  const Locale& locale, const T& fallback) {
        if (table.empty() || locale.key.empty()) return fallback;
        const auto it = table.find(locale.key);
        if (it != table.end() && !it->second.empty()) return it->second;
        if (locale.entry) {
            for (const auto* alias : locale.entry->aliases) {
                if (!alias) break;
                const auto alt = table.find(alias);
                if (alt != table.end() && !alt->second.empty()) return alt->second;
            }
        }
        return fallback;
    }

    static bool ReadBoolLocked(const ItemData& item) {
        if (item.bound_setting_bool) return item.bound_setting_bool->Get();
        if (item.bound_atomic_bool) return item.bound_atomic_bool->load();
        if (item.bound_bool) return *item.bound_bool;
        return item.bool_val;
    }
    static int ReadIntLocked(const ItemData& item) {
        if (item.bound_setting_int) return item.bound_setting_int->Get();
        if (item.bound_atomic_int) return item.bound_atomic_int->load();
        if (item.bound_int) return *item.bound_int;
        return item.int_val;
    }
    static float ReadFloatLocked(const ItemData& item) {
        if (item.bound_setting_float) return item.bound_setting_float->Get();
        if (item.bound_atomic_float) return item.bound_atomic_float->load();
        if (item.bound_float) return *item.bound_float;
        return item.float_val;
    }
    static std::string ReadStringLocked(const ItemData& item) {
        if (item.bound_setting_string) return item.bound_setting_string->Get();
        if (item.bound_string) return *item.bound_string;
        return item.str_val;
    }
    static CrimsonColorRGBA ReadColorLocked(const ItemData& item) {
        if (item.bound_setting_color) return item.bound_setting_color->Get();
        if (item.bound_color) return *item.bound_color;
        return item.color_val;
    }

    static void WriteValueLocked(ItemData& item, const CrimsonSettingValue& val) {
        if (item.value_type == CRIMSON_VALUE_BOOL && val.type == CRIMSON_VALUE_BOOL) {
            const bool b = val.bool_val != 0;
            item.bool_val = b;
            if (item.bound_setting_bool) item.bound_setting_bool->Set(b);
            if (item.bound_atomic_bool) item.bound_atomic_bool->store(b);
            if (item.bound_bool) *item.bound_bool = b;
        } else if (item.value_type == CRIMSON_VALUE_INT && val.type == CRIMSON_VALUE_INT) {
            int v = val.int_val;
            if ((item.control_type == CRIMSON_CONTROL_DROPDOWN || item.control_type == CRIMSON_CONTROL_ENUM_BUTTON) &&
                !item.options.empty()) {
                const int max_idx = static_cast<int>(item.options.size()) - 1;
                if (v < 0) v = 0;
                if (v > max_idx) v = max_idx;
            } else if ((item.control_type == CRIMSON_CONTROL_SLIDER || item.control_type == CRIMSON_CONTROL_NUMBER) &&
                       item.is_integer && item.min_value <= item.max_value) {
                const int lo = static_cast<int>(item.min_value);
                const int hi = static_cast<int>(item.max_value);
                if (v < lo) v = lo;
                if (v > hi) v = hi;
            }
            item.int_val = v;
            if (item.bound_setting_int) item.bound_setting_int->Set(v);
            if (item.bound_atomic_int) item.bound_atomic_int->store(v);
            if (item.bound_int) *item.bound_int = v;
        } else if (item.value_type == CRIMSON_VALUE_FLOAT && val.type == CRIMSON_VALUE_FLOAT) {
            if (!std::isfinite(val.float_val)) return;
            float v = val.float_val;
            if ((item.control_type == CRIMSON_CONTROL_SLIDER || item.control_type == CRIMSON_CONTROL_NUMBER) &&
                item.min_value <= item.max_value) {
                if (v < item.min_value) v = item.min_value;
                if (v > item.max_value) v = item.max_value;
            }
            item.float_val = v;
            if (item.bound_setting_float) item.bound_setting_float->Set(v);
            if (item.bound_atomic_float) item.bound_atomic_float->store(v);
            if (item.bound_float) *item.bound_float = v;
        } else if (item.value_type == CRIMSON_VALUE_STRING && val.type == CRIMSON_VALUE_STRING) {
            std::string s = val.str_val ? val.str_val : "";
            if (item.max_length > 0 && s.size() > item.max_length) s.resize(item.max_length);
            item.str_val = s;
            if (item.bound_setting_string) item.bound_setting_string->Set(s);
            if (item.bound_string) *item.bound_string = s;
        } else if (item.value_type == CRIMSON_VALUE_COLOR && val.type == CRIMSON_VALUE_COLOR) {
            CrimsonColorRGBA c = val.color_val;
            if (item.control_type == CRIMSON_CONTROL_COLOR_RGB) c.a = 255;
            item.color_val = c;
            if (item.bound_setting_color) item.bound_setting_color->Set(c);
            if (item.bound_color) *item.bound_color = c;
        }
    }

    static CrimsonSettingValue CurrentValueForCallbackLocked(const ItemData& item, std::string& str_storage) {
        switch (item.value_type) {
            case CRIMSON_VALUE_BOOL: return Value(ReadBoolLocked(item));
            case CRIMSON_VALUE_INT: return Value(ReadIntLocked(item));
            case CRIMSON_VALUE_FLOAT: return Value(ReadFloatLocked(item));
            case CRIMSON_VALUE_STRING:
                str_storage = ReadStringLocked(item);
                return Value(str_storage.c_str());
            case CRIMSON_VALUE_COLOR: return Value(ReadColorLocked(item));
            default: return {};
        }
    }

    static void ResetItemLocked(ItemData& item) {
        switch (item.value_type) {
            case CRIMSON_VALUE_BOOL: WriteValueLocked(item, Value(item.bool_default)); break;
            case CRIMSON_VALUE_INT: WriteValueLocked(item, Value(item.int_default)); break;
            case CRIMSON_VALUE_FLOAT: WriteValueLocked(item, Value(item.float_default)); break;
            case CRIMSON_VALUE_STRING: WriteValueLocked(item, Value(item.str_default.c_str())); break;
            case CRIMSON_VALUE_COLOR: WriteValueLocked(item, Value(item.color_default)); break;
            default: break;
        }
    }

    static void SnapshotItemSavedLocked(ItemData& item) {
        item.bool_saved = ReadBoolLocked(item);
        item.int_saved = ReadIntLocked(item);
        item.float_saved = ReadFloatLocked(item);
        item.str_saved = ReadStringLocked(item);
        item.color_saved = ReadColorLocked(item);
    }

    static void RestoreItemSavedLocked(ItemData& item) {
        switch (item.value_type) {
            case CRIMSON_VALUE_BOOL: WriteValueLocked(item, Value(item.bool_saved)); break;
            case CRIMSON_VALUE_INT: WriteValueLocked(item, Value(item.int_saved)); break;
            case CRIMSON_VALUE_FLOAT: WriteValueLocked(item, Value(item.float_saved)); break;
            case CRIMSON_VALUE_STRING: WriteValueLocked(item, Value(item.str_saved.c_str())); break;
            case CRIMSON_VALUE_COLOR: WriteValueLocked(item, Value(item.color_saved)); break;
            default: break;
        }
    }

    ItemData* FindItemLocked(const char* tab_key, const char* item_key, const TabData** owner = nullptr) {
        if (!tab_key || !item_key) return nullptr;
        for (auto& tab : tabs_) {
            if (tab.key != tab_key) continue;
            if (owner) *owner = &tab;
            for (auto& sec : tab.sections) {
                for (auto& item : sec.items) {
                    if (item.key == item_key) return &item;
                }
            }
        }
        return nullptr;
    }

    const ItemData* FindItemLocked(const char* tab_key, const char* item_key) const {
        if (!tab_key || !item_key) return nullptr;
        for (const auto& tab : tabs_) {
            if (tab.key != tab_key) continue;
            for (const auto& sec : tab.sections) {
                for (const auto& item : sec.items) {
                    if (item.key == item_key) return &item;
                }
            }
        }
        return nullptr;
    }

    bool SetValueImpl(const char* tab_key, const char* item_key, const CrimsonSettingValue& val, bool refresh_ui) {
        bool started = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            auto* item = FindItemLocked(tab_key, item_key);
            if (!item) return false;
            WriteValueLocked(*item, val);
            started = started_;
        }
        if (refresh_ui && started) mod_.Refresh(tab_key);
        return true;
    }

    void SnapshotSavedValues() {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto& tab : tabs_) {
            for (auto& sec : tab.sections) {
                for (auto& item : sec.items) SnapshotItemSavedLocked(item);
            }
        }
    }

    void RestoreAllPersistedValues() {
        std::vector<std::pair<std::string, std::string>> keys;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            for (const auto& tab : tabs_) {
                if (tab.managed) continue;
                for (const auto& sec : tab.sections) {
                    for (const auto& item : sec.items) {
                        if (item.value_type != CRIMSON_VALUE_NONE) keys.emplace_back(tab.key, item.key);
                    }
                }
            }
        }
        for (const auto& kv : keys) {
            CrimsonSettingValue stored{};
            std::string text;
            if (mod_.GetStoredValue(kv.first.c_str(), kv.second.c_str(), stored, text)) {
                std::lock_guard<std::mutex> lock(mutex_);
                if (auto* item = FindItemLocked(kv.first.c_str(), kv.second.c_str())) {
                    WriteValueLocked(*item, stored);
                }
            }
        }
        SnapshotSavedValues();
    }

    void ApplyPostRegisterState() {
        const Locale locale(client_.ActiveLanguage().c_str());
        struct PostItem {
            std::string tab;
            std::string key;
            std::string tooltip;
            bool has_radial = false;
            uint32_t radial_flags = 0;
            bool has_radial_toggle = false;
            bool active = false;
            std::string off_label;
            std::string on_label;
            bool has_radial_multi = false;
            std::vector<std::string> radial_states;
            int32_t radial_active_state = 0;
            int32_t radial_is_active = -1;
            bool has_presentation = false;
            uint32_t presentation_flags = 0;
            bool has_binding_filter = false;
            uint32_t binding_categories = CRIMSON_BIND_ALL;
            std::vector<uint32_t> binding_allow;
            std::vector<uint32_t> binding_deny;
            bool has_icon = false;
            uint32_t icon_width = 0;
            uint32_t icon_height = 0;
            std::vector<uint8_t> icon_pixels;
            std::vector<CrimsonTableCellStyle> cell_styles;
            bool has_chart = false;
            uint32_t chart_kind = 0;
            uint32_t chart_flags = 0;
            uint32_t chart_height_rows = 3;
            float chart_y_min = 0.0f;
            float chart_y_max = 100.0f;
            std::string chart_format;
            std::vector<ItemData::ChartSeriesOwned> chart_series;
        };
        struct PostTabActions {
            std::string tab;
            std::vector<TabActionData> actions;
        };
        std::vector<std::pair<std::string, bool>> managed_tabs;
        std::vector<PostTabActions> tab_actions;
        std::vector<PostItem> post_items;
        std::vector<std::shared_ptr<HotkeyToken>> hotkeys;
        bool has_enabled_cb = false;
        uint32_t enabled_flags = CRIMSON_MOD_ENABLE_DEFAULT;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            for (const auto& tab : tabs_) {
                if (tab.managed) managed_tabs.emplace_back(tab.key, true);
                if (!tab.actions.empty()) tab_actions.push_back(PostTabActions{tab.key, tab.actions});
                for (const auto& sec : tab.sections) {
                    for (const auto& item : sec.items) {
                        const std::string& tip = PickLocalized(item.localized_tooltips, locale, item.tooltip);
                        if (!tip.empty() || item.has_radial || item.has_radial_toggle || item.has_radial_multi ||
                            item.has_presentation || item.has_binding_filter || item.has_icon ||
                            !item.cell_styles.empty() || item.has_chart) {
                            PostItem pi{};
                            pi.tab = tab.key;
                            pi.key = item.key;
                            pi.tooltip = tip;
                            pi.has_radial = item.has_radial;
                            pi.radial_flags = item.radial_flags;
                            pi.has_radial_toggle = item.has_radial_toggle;
                            pi.active = ReadBoolLocked(item);
                            pi.off_label = item.radial_off_label;
                            pi.on_label = item.radial_on_label;
                            pi.has_radial_multi = item.has_radial_multi;
                            pi.radial_states = item.radial_states;
                            pi.radial_active_state = item.radial_active_state;
                            pi.radial_is_active = item.radial_is_active;
                            pi.has_presentation = item.has_presentation;
                            pi.presentation_flags = item.presentation_flags;
                            pi.has_binding_filter = item.has_binding_filter;
                            pi.binding_categories = item.binding_categories;
                            pi.binding_allow = item.binding_allow;
                            pi.binding_deny = item.binding_deny;
                            pi.has_icon = item.has_icon;
                            pi.icon_width = item.icon_width;
                            pi.icon_height = item.icon_height;
                            pi.icon_pixels = item.icon_pixels;
                            pi.cell_styles = item.cell_styles;
                            pi.has_chart = item.has_chart;
                            pi.chart_kind = item.chart_kind;
                            pi.chart_flags = item.chart_flags;
                            pi.chart_height_rows = item.chart_height_rows;
                            pi.chart_y_min = item.chart_y_min;
                            pi.chart_y_max = item.chart_y_max;
                            pi.chart_format = item.chart_format;
                            pi.chart_series = item.chart_series;
                            post_items.push_back(std::move(pi));
                        }
                    }
                }
            }
            for (const auto& kv : hotkey_tokens_) if (kv.second.current) hotkeys.push_back(kv.second.current);
            has_enabled_cb = static_cast<bool>(on_enabled_changed_);
            enabled_flags = enabled_listener_flags_;
        }

        for (const auto& mt : managed_tabs) mod_.SetTabManaged(mt.first.c_str(), mt.second);
        for (const auto& ta : tab_actions) {
            std::vector<CrimsonTabAction> native_actions;
            native_actions.reserve(ta.actions.size());
            for (const auto& a : ta.actions) {
                CrimsonTabAction ca{};
                ca.key = a.key.c_str();
                ca.label = a.label.c_str();
                ca.keyboard_vk = a.keyboard_vk;
                ca.gamepad_button = a.gamepad_button;
                ca.enabled = a.enabled ? 1 : 0;
                native_actions.push_back(ca);
            }
            mod_.SetTabActions(ta.tab.c_str(), native_actions.data(), static_cast<uint32_t>(native_actions.size()));
        }
        for (const auto& pi : post_items) {
            if (!pi.tooltip.empty()) mod_.SetItemTooltip(pi.tab.c_str(), pi.key.c_str(), pi.tooltip.c_str());
            if (pi.has_radial_multi && !pi.radial_states.empty()) {
                std::vector<const char*> ptrs;
                ptrs.reserve(pi.radial_states.size());
                for (const auto& s : pi.radial_states) ptrs.push_back(s.c_str());
                mod_.SetItemRadialMultiState(pi.tab.c_str(), pi.key.c_str(), ptrs.data(),
                                             static_cast<uint32_t>(ptrs.size()),
                                             pi.radial_active_state, pi.radial_flags, pi.radial_is_active);
            } else if (pi.has_radial_toggle) {
                mod_.SetItemRadialToggle(pi.tab.c_str(), pi.key.c_str(), pi.active, pi.radial_flags,
                                         pi.off_label.empty() ? nullptr : pi.off_label.c_str(),
                                         pi.on_label.empty() ? nullptr : pi.on_label.c_str());
            } else if (pi.has_radial) {
                mod_.SetItemRadial(pi.tab.c_str(), pi.key.c_str(), pi.radial_flags);
            }
            if (pi.has_presentation) mod_.SetItemPresentation(pi.tab.c_str(), pi.key.c_str(), pi.presentation_flags);
            if (pi.has_binding_filter) {
                CrimsonBindingFilter filter{};
                filter.struct_size = sizeof(filter);
                filter.categories = pi.binding_categories;
                filter.allow_codes = pi.binding_allow.empty() ? nullptr : pi.binding_allow.data();
                filter.allow_count = static_cast<uint32_t>(pi.binding_allow.size());
                filter.deny_codes = pi.binding_deny.empty() ? nullptr : pi.binding_deny.data();
                filter.deny_count = static_cast<uint32_t>(pi.binding_deny.size());
                mod_.SetBindingFilter(pi.tab.c_str(), pi.key.c_str(), &filter);
            }
            if (pi.has_icon && !pi.icon_pixels.empty()) {
                CrimsonItemIcon icon{};
                icon.struct_size = sizeof(icon);
                icon.width = pi.icon_width;
                icon.height = pi.icon_height;
                icon.stride_bytes = pi.icon_width * 4u;
                icon.pixels_rgba8 = pi.icon_pixels.data();
                icon.byte_count = pi.icon_pixels.size();
                mod_.SetItemIcon(pi.tab.c_str(), pi.key.c_str(), &icon);
            }
            if (!pi.cell_styles.empty()) {
                mod_.SetTableCellStyles(pi.tab.c_str(), pi.key.c_str(), pi.cell_styles.data(),
                                        static_cast<uint32_t>(pi.cell_styles.size()));
            }
            if (pi.has_chart && !pi.chart_series.empty()) {
                std::vector<CrimsonChartSeries> series;
                series.reserve(pi.chart_series.size());
                for (const auto& s : pi.chart_series) {
                    CrimsonChartSeries cs{};
                    cs.label = s.label.c_str();
                    cs.values = s.values.empty() ? nullptr : s.values.data();
                    cs.value_count = static_cast<uint32_t>(s.values.size());
                    cs.capacity = s.capacity;
                    cs.color = s.color;
                    series.push_back(cs);
                }
                CrimsonChart chart{};
                chart.struct_size = sizeof(chart);
                chart.kind = pi.chart_kind;
                chart.flags = pi.chart_flags;
                chart.height_rows = pi.chart_height_rows;
                chart.y_min = pi.chart_y_min;
                chart.y_max = pi.chart_y_max;
                chart.value_format = pi.chart_format.empty() ? nullptr : pi.chart_format.c_str();
                chart.series = series.data();
                chart.series_count = static_cast<uint32_t>(series.size());
                mod_.SetItemChart(pi.tab.c_str(), pi.key.c_str(), &chart);
            }
        }
        for (auto& hk : hotkeys) InstallHotkey(std::move(hk), true);
        if (has_enabled_cb) {
            mod_.SetEnabledListener(&App::CallbackEnabledChanged, this, enabled_flags);
        }
    }

    static int CallbackGetModInfo(const char* lang_code, CrimsonModInfo* out_info, void* user_data) noexcept {
        if (!out_info || !user_data) return 0;
        auto* self = static_cast<App*>(user_data);
        CallbackScope scope(self);
        if (!scope) return 0;
        try {
            static thread_local std::string s_name;
            static thread_local std::string s_desc;
            std::lock_guard<std::mutex> lock(self->mutex_);
            const Locale locale(lang_code);
            s_name = PickLocalized(self->localized_info_name_, locale, self->fallback_name_);
            s_desc = PickLocalized(self->localized_info_description_, locale, self->description_);
            out_info->mod_name = s_name.c_str();
            out_info->mod_description = s_desc.empty() ? nullptr : s_desc.c_str();
            return 1;
        } catch (const std::exception& e) {
            self->RecordCallbackError(e.what());
            return 0;
        } catch (...) {
            self->RecordCallbackError("unknown exception in get_mod_info");
            return 0;
        }
    }

    static int CallbackGetHomepage(const char* lang_code, CrimsonModHomepage* out_hp, void* user_data) noexcept {
        if (!out_hp || !user_data) return 0;
        auto* self = static_cast<App*>(user_data);
        CallbackScope scope(self);
        if (!scope) return 0;
        try {
            static thread_local std::string s_title;
            static thread_local std::string s_summary;
            static thread_local std::string s_url;
            std::lock_guard<std::mutex> lock(self->mutex_);
            const Locale locale(lang_code);
            s_title = PickLocalized(self->localized_homepage_title_, locale, self->homepage_title_);
            s_summary = PickLocalized(self->localized_homepage_summary_, locale, self->homepage_summary_);
            s_url = self->homepage_url_;
            out_hp->title = s_title.empty() ? nullptr : s_title.c_str();
            out_hp->summary = s_summary.empty() ? nullptr : s_summary.c_str();
            out_hp->url = s_url.empty() ? nullptr : s_url.c_str();
            return 1;
        } catch (const std::exception& e) {
            self->RecordCallbackError(e.what());
            return 0;
        } catch (...) {
            self->RecordCallbackError("unknown exception in get_homepage");
            return 0;
        }
    }

    static int CallbackGetTabs(const char* lang_code, CrimsonModTabList* out_tabs, void* user_data) noexcept {
        if (!out_tabs || !user_data) return 0;
        auto* self = static_cast<App*>(user_data);
        CallbackScope scope(self);
        if (!scope) return 0;
        try {
            static thread_local std::deque<std::string> s_strings;
            static thread_local std::vector<CrimsonModTabDescriptor> s_tabs;
            s_strings.clear();
            s_tabs.clear();
            const Locale locale(lang_code);
            std::lock_guard<std::mutex> lock(self->mutex_);
            for (const auto& tab : self->tabs_) {
                const char* key_ptr = s_strings.emplace_back(tab.key).c_str();
                const char* title_ptr = s_strings.emplace_back(PickLocalized(tab.localized_titles, locale, tab.title)).c_str();
                s_tabs.push_back(CrimsonModTabDescriptor{key_ptr, title_ptr});
            }
            out_tabs->tabs = s_tabs.empty() ? nullptr : s_tabs.data();
            out_tabs->tab_count = static_cast<uint32_t>(s_tabs.size());
            return 1;
        } catch (const std::exception& e) {
            self->RecordCallbackError(e.what());
            return 0;
        } catch (...) {
            self->RecordCallbackError("unknown exception in get_tabs");
            return 0;
        }
    }

    static int CallbackGetTabContent(const char* tab_key, const char* lang_code,
                                     CrimsonModTabContent* out_content, void* user_data) noexcept {
        if (!tab_key || !out_content || !user_data) return 0;
        auto* self = static_cast<App*>(user_data);
        CallbackScope scope(self);
        if (!scope) return 0;
        try {
            static thread_local std::deque<std::string> s_strings;
            static thread_local std::deque<std::vector<const char*>> s_option_lists;
            static thread_local std::deque<std::vector<CrimsonModSettingItem>> s_section_items;
            static thread_local std::vector<CrimsonModSection> s_sections;
            s_strings.clear();
            s_option_lists.clear();
            s_section_items.clear();
            s_sections.clear();

            auto store_str = [&](const std::string& str) -> const char* {
                return s_strings.emplace_back(str).c_str();
            };

            const Locale locale(lang_code);
            std::vector<std::pair<std::string, std::string>> tooltips;
            std::unique_lock<std::mutex> lock(self->mutex_);
            TabData* target_tab = nullptr;
            for (auto& tab : self->tabs_) {
                if (tab.key == tab_key) { target_tab = &tab; break; }
            }
            if (!target_tab) return 0;

            for (const auto& sec : target_tab->sections) {
                auto& built_items = s_section_items.emplace_back();
                built_items.reserve(sec.items.size());
                for (const auto& item : sec.items) {
                    // 描述一律从自有存储重建：raw 模板已在记录时深拷贝进 ItemData，这里不再引用调用方内存。
                    // The descriptor is always rebuilt from owned storage: a raw template was deep-copied into
                    // ItemData when recorded, so this never references caller memory.
                    CrimsonModSettingItem desc{};
                    desc.key = store_str(item.key);
                    if (!item.localized_tooltips.empty())
                        tooltips.emplace_back(item.key, PickLocalized(item.localized_tooltips, locale, item.tooltip));
                    desc.title = store_str(PickLocalized(item.localized_titles, locale, item.title));
                    const std::string& resolved_desc = PickLocalized(item.localized_descriptions, locale, item.description);
                    desc.description = resolved_desc.empty() ? nullptr : store_str(resolved_desc);
                    desc.control_type = item.control_type;
                    desc.read_only = item.read_only ? 1u : 0u;
                    desc.requires_restart = item.requires_restart ? 1u : 0u;
                    desc.hidden = item.hidden ? 1u : 0u;

                    // 约束同样一律从自有字段重建，raw 模板记录时已深拷贝进这些字段。
                    // Constraints are likewise always rebuilt from the owned fields, which a raw template was
                    // deep-copied into when recorded.
                    {
                        desc.constraints.min_value = item.min_value;
                        desc.constraints.max_value = item.max_value;
                        desc.constraints.step = item.step;
                        desc.constraints.is_integer = item.is_integer ? 1 : 0;
                        desc.constraints.value_format = item.value_format.empty() ? nullptr : store_str(item.value_format);
                        desc.constraints.placeholder = item.placeholder.empty() ? nullptr : store_str(item.placeholder);
                        desc.constraints.button_text = item.button_text.empty() ? nullptr : store_str(item.button_text);
                        desc.constraints.max_length = item.max_length;
                        desc.constraints.custom_height = item.custom_height;
                        desc.constraints.order_index = item.order_index;
                        desc.constraints.order_total = item.order_total;
                        desc.constraints.confirm_title = item.confirm_title.empty() ? nullptr : store_str(item.confirm_title);
                        desc.constraints.confirm_message = item.confirm_message.empty() ? nullptr : store_str(item.confirm_message);
                        desc.constraints.confirm_yes_text = item.confirm_yes_text.empty() ? nullptr : store_str(item.confirm_yes_text);
                        desc.constraints.confirm_no_text = item.confirm_no_text.empty() ? nullptr : store_str(item.confirm_no_text);
                        desc.constraints.status_tone = item.status_tone;
                        desc.constraints.overlay_text = item.overlay_text.empty() ? nullptr : store_str(item.overlay_text);
                        desc.constraints.file_dialog_mode = item.file_dialog_mode;
                        desc.constraints.confirm_overwrite = item.confirm_overwrite;
                        desc.constraints.file_filter = item.file_filter.empty() ? nullptr : store_str(item.file_filter);
                        desc.constraints.initial_directory = item.initial_directory.empty() ? nullptr : store_str(item.initial_directory);
                        if (!item.options.empty()) {
                            auto& opts = s_option_lists.emplace_back();
                            const auto& labels = PickLocalized(item.localized_options, locale, item.options);
                            opts.reserve(labels.size());
                            for (const auto& opt : labels) opts.push_back(store_str(opt));
                            desc.constraints.options = opts.data();
                            desc.constraints.option_count = static_cast<uint32_t>(opts.size());
                        }
                        if (!item.table_headers.empty()) {
                            auto& hdrs = s_option_lists.emplace_back();
                            hdrs.reserve(item.table_headers.size());
                            for (const auto& h : item.table_headers) hdrs.push_back(store_str(h));
                            desc.constraints.table_headers = hdrs.data();
                            desc.constraints.table_column_count = static_cast<uint32_t>(hdrs.size());
                            if (!item.table_rows.empty()) {
                                auto& cells = s_option_lists.emplace_back();
                                const size_t cols = item.table_headers.size();
                                cells.reserve(item.table_rows.size() * cols);
                                for (const auto& row : item.table_rows) {
                                    for (size_t c = 0; c < cols; ++c) {
                                        cells.push_back(c < row.size() ? store_str(row[c]) : store_str(""));
                                    }
                                }
                                desc.constraints.table_cells = cells.data();
                                desc.constraints.table_row_count = static_cast<uint32_t>(item.table_rows.size());
                            }
                        }
                    }

                    switch (item.value_type) {
                        case CRIMSON_VALUE_BOOL:
                            desc.default_value = Value(item.bool_default);
                            desc.current_value = Value(ReadBoolLocked(item));
                            break;
                        case CRIMSON_VALUE_INT:
                            desc.default_value = Value(item.int_default);
                            desc.current_value = Value(ReadIntLocked(item));
                            break;
                        case CRIMSON_VALUE_FLOAT:
                            desc.default_value = Value(item.float_default);
                            desc.current_value = Value(ReadFloatLocked(item));
                            break;
                        case CRIMSON_VALUE_STRING:
                            desc.default_value = Value(store_str(item.str_default));
                            desc.current_value = Value(store_str(ReadStringLocked(item)));
                            break;
                        case CRIMSON_VALUE_COLOR:
                            desc.default_value = Value(item.color_default);
                            desc.current_value = Value(ReadColorLocked(item));
                            break;
                        default:
                            break;
                    }
                    built_items.push_back(desc);
                }

                CrimsonModSection sec_desc{};
                sec_desc.key = store_str(sec.key);
                sec_desc.title = store_str(PickLocalized(sec.localized_titles, locale, sec.title));
                sec_desc.items = built_items.empty() ? nullptr : built_items.data();
                sec_desc.item_count = static_cast<uint32_t>(built_items.size());
                s_sections.push_back(sec_desc);
            }

            target_tab->content_language = locale;
            lock.unlock();
            // 提示通过独立 API 更新，调用宿主时不能持有 SDK 锁。
            // Tooltips use a separate API. Never call the host while holding the SDK mutex.
            for (const auto& tip : tooltips)
                self->mod_.SetItemTooltip(tab_key, tip.first.c_str(), tip.second.c_str());

            out_content->sections = s_sections.empty() ? nullptr : s_sections.data();
            out_content->section_count = static_cast<uint32_t>(s_sections.size());
            return 1;
        } catch (const std::exception& e) {
            self->RecordCallbackError(e.what());
            return 0;
        } catch (...) {
            self->RecordCallbackError("unknown exception in get_tab_content");
            return 0;
        }
    }

    static void CallbackOnSettingChanged(const char* tab_key, const char* item_key,
                                         const CrimsonSettingValue* new_value, void* user_data) noexcept {
        if (!tab_key || !item_key || !new_value || !user_data) return;
        auto* self = static_cast<App*>(user_data);
        CallbackScope scope(self);
        if (!scope) return;
        try {
            std::function<void(const CrimsonSettingValue&)> cb;
            CrimsonSettingValue sanitized{};
            std::string str_copy;
            {
                std::lock_guard<std::mutex> lock(self->mutex_);
                if (auto* item = self->FindItemLocked(tab_key, item_key)) {
                    WriteValueLocked(*item, *new_value);
                    sanitized = CurrentValueForCallbackLocked(*item, str_copy);
                    cb = item->on_change;
                }
            }
            if (sanitized.type == CRIMSON_VALUE_STRING) sanitized.str_val = str_copy.c_str();
            if (cb) cb(sanitized);
        } catch (const std::exception& e) {
            self->RecordCallbackError(e.what());
        } catch (...) {
            self->RecordCallbackError("unknown exception in on_setting_changed");
        }
    }

    static void CallbackOnButtonClicked(const char* tab_key, const char* item_key, void* user_data) noexcept {
        if (!tab_key || !item_key || !user_data) return;
        auto* self = static_cast<App*>(user_data);
        CallbackScope scope(self);
        if (!scope) return;
        try {
            std::function<void()> cb;
            {
                std::lock_guard<std::mutex> lock(self->mutex_);
                if (auto* item = self->FindItemLocked(tab_key, item_key)) {
                    cb = item->on_click;
                } else {
                    for (const auto& tab : self->tabs_) {
                        if (tab.key != tab_key) continue;
                        for (const auto& act : tab.actions) {
                            if (act.key == item_key) { cb = act.on_click; break; }
                        }
                    }
                }
            }
            if (cb) cb();
        } catch (const std::exception& e) {
            self->RecordCallbackError(e.what());
        } catch (...) {
            self->RecordCallbackError("unknown exception in on_button_clicked");
        }
    }

    static void CallbackOnItemActivated(const char* tab_key, const char* item_key, void* user_data) noexcept {
        if (!tab_key || !item_key || !user_data) return;
        auto* self = static_cast<App*>(user_data);
        CallbackScope scope(self);
        if (!scope) return;
        try {
            std::function<void()> cb;
            {
                std::lock_guard<std::mutex> lock(self->mutex_);
                if (auto* item = self->FindItemLocked(tab_key, item_key)) {
                    // 仅对 EMPTY_ROW 触发，避免 BUTTON / ENUM_BUTTON 与 on_button_clicked 重复触发。
                    // Only fire for EMPTY_ROW so BUTTON and ENUM_BUTTON do not double-fire with on_button_clicked.
                    if (item->control_type == CRIMSON_CONTROL_EMPTY_ROW) cb = item->on_click;
                }
            }
            if (cb) cb();
        } catch (const std::exception& e) {
            self->RecordCallbackError(e.what());
        } catch (...) {
            self->RecordCallbackError("unknown exception in on_item_activated");
        }
    }

    static void CallbackResetDefaults(const char* tab_key, void* user_data) noexcept {
        if (!user_data) return;
        auto* self = static_cast<App*>(user_data);
        CallbackScope scope(self);
        if (!scope) return;
        try {
            struct PendingNotify {
                std::function<void(const CrimsonSettingValue&)> cb;
                CrimsonSettingValue val{};
                std::string str_storage;
            };
            std::vector<PendingNotify> notifies;
            std::function<void(const char*)> on_reset;
            {
                std::lock_guard<std::mutex> lock(self->mutex_);
                on_reset = self->on_reset_;
                for (auto& tab : self->tabs_) {
                    if (tab_key && *tab_key && tab.key != tab_key) continue;
                    for (auto& sec : tab.sections) {
                        for (auto& item : sec.items) {
                            ResetItemLocked(item);
                            if (item.on_change && item.value_type != CRIMSON_VALUE_NONE) {
                                PendingNotify n{};
                                n.cb = item.on_change;
                                n.val = CurrentValueForCallbackLocked(item, n.str_storage);
                                notifies.push_back(std::move(n));
                            }
                        }
                    }
                }
            }
            for (auto& n : notifies) {
                if (n.val.type == CRIMSON_VALUE_STRING) n.val.str_val = n.str_storage.c_str();
                n.cb(n.val);
            }
            if (on_reset) on_reset(tab_key);
        } catch (const std::exception& e) {
            self->RecordCallbackError(e.what());
        } catch (...) {
            self->RecordCallbackError("unknown exception in reset_defaults");
        }
    }

    static void CallbackOnSaveConfig(const CrimsonModConfigEntry* entries, uint32_t count, void* user_data) noexcept {
        if (!user_data) return;
        auto* self = static_cast<App*>(user_data);
        CallbackScope scope(self);
        if (!scope) return;
        try {
            std::function<void()> on_save;
            std::function<void(const std::vector<OwnedConfigEntry>&)> on_save_entries;
            std::vector<OwnedConfigEntry> owned_entries;
            {
                std::lock_guard<std::mutex> lock(self->mutex_);
                if (self->on_save_entries_ && entries && count > 0) {
                    owned_entries.reserve(count);
                    for (uint32_t i = 0; i < count; ++i) owned_entries.push_back(OwnedConfigEntry::FromC(entries[i]));
                }
                for (uint32_t i = 0; entries && i < count; ++i) {
                    if (auto* item = self->FindItemLocked(entries[i].tab_key, entries[i].item_key)) {
                        WriteValueLocked(*item, entries[i].value);
                    }
                }
                on_save = self->on_save_;
                on_save_entries = self->on_save_entries_;
            }
            if (on_save_entries) on_save_entries(owned_entries);
            if (on_save) on_save();

            // 仅确认提交的快照，因为回调可以产生新的编辑。
            // Commit the submitted snapshot only because a callback can start a new edit.
            std::lock_guard<std::mutex> lock(self->mutex_);
            for (uint32_t i = 0; entries && i < count; ++i) {
                auto* item = self->FindItemLocked(entries[i].tab_key, entries[i].item_key);
                const auto& value = entries[i].value;
                if (!item || item->value_type != value.type) continue;
                switch (value.type) {
                case CRIMSON_VALUE_BOOL: item->bool_saved = value.bool_val != 0; break;
                case CRIMSON_VALUE_INT: item->int_saved = value.int_val; break;
                case CRIMSON_VALUE_FLOAT: item->float_saved = value.float_val; break;
                case CRIMSON_VALUE_STRING: item->str_saved = value.str_val ? value.str_val : ""; break;
                case CRIMSON_VALUE_COLOR: item->color_saved = value.color_val; break;
                default: break;
                }
            }
        } catch (const std::exception& e) {
            const auto& api = self->client_.Api();
            if (CRIMSON_API_HAS(api, report_save_failure)) api.report_save_failure(self);
            self->RecordCallbackError(e.what());
        } catch (...) {
            const auto& api = self->client_.Api();
            if (CRIMSON_API_HAS(api, report_save_failure)) api.report_save_failure(self);
            self->RecordCallbackError("unknown exception in on_save_config");
        }
    }

    static int CallbackDiscard(const char* const* tab_keys, uint32_t tab_count, void* user_data) noexcept {
        if (!user_data) return 0;
        auto* self = static_cast<App*>(user_data);
        CallbackScope scope(self);
        if (!scope) return 0;
        try {
            struct PendingNotify {
                std::function<void(const CrimsonSettingValue&)> cb;
                CrimsonSettingValue val{};
                std::string str_storage;
            };
            std::vector<PendingNotify> notifies;
            {
                std::lock_guard<std::mutex> lock(self->mutex_);
                auto matches_tab = [&](const std::string& key) {
                    if (!tab_keys || tab_count == 0) return true;
                    for (uint32_t i = 0; i < tab_count; ++i) {
                        if (tab_keys[i] && key == tab_keys[i]) return true;
                    }
                    return false;
                };
                for (auto& tab : self->tabs_) {
                    if (!matches_tab(tab.key)) continue;
                    for (auto& sec : tab.sections) {
                        for (auto& item : sec.items) {
                            RestoreItemSavedLocked(item);
                            if (item.on_change && item.value_type != CRIMSON_VALUE_NONE) {
                                PendingNotify n{};
                                n.cb = item.on_change;
                                n.val = CurrentValueForCallbackLocked(item, n.str_storage);
                                notifies.push_back(std::move(n));
                            }
                        }
                    }
                }
            }
            for (auto& n : notifies) {
                if (n.val.type == CRIMSON_VALUE_STRING) n.val.str_val = n.str_storage.c_str();
                n.cb(n.val);
            }
            return 1;
        } catch (const std::exception& e) {
            self->RecordCallbackError(e.what());
            return 0;
        } catch (...) {
            self->RecordCallbackError("unknown exception in discard");
            return 0;
        }
    }

    static void CallbackEnabledChanged(void* user_data, int enabled) noexcept {
        if (!user_data) return;
        auto* self = static_cast<App*>(user_data);
        CallbackScope scope(self);
        if (!scope) return;
        try {
            std::function<void(bool)> cb;
            {
                std::lock_guard<std::mutex> lock(self->mutex_);
                cb = self->on_enabled_changed_;
            }
            if (cb) cb(enabled != 0);
        } catch (const std::exception& e) {
            self->RecordCallbackError(e.what());
        } catch (...) {
            self->RecordCallbackError("unknown exception in on_enabled_changed");
        }
    }

    static void CallbackDialogResult(CrimsonDialogHandle, CrimsonDialogResult result, void* user_data) noexcept {
        if (!user_data) return;
        auto* raw = static_cast<DialogToken*>(user_data);
        auto* self = raw->app;
        CallbackScope scope(self);
        if (!scope) return;
        try {
            std::unique_ptr<DialogToken> owned;
            {
                std::lock_guard<std::mutex> lock(self->mutex_);
                auto it = self->dialog_tokens_.find(raw);
                if (it == self->dialog_tokens_.end()) return;
                owned = std::move(it->second);
                self->dialog_tokens_.erase(it);
            }
            if (owned && owned->callback) owned->callback(result);
        } catch (const std::exception& e) {
            self->RecordCallbackError(e.what());
        } catch (...) {
            self->RecordCallbackError("unknown exception in dialog callback");
        }
    }

    static void CallbackInputDialogResult(CrimsonDialogHandle, CrimsonDialogResult result,
                                          const char* text, void* user_data) noexcept {
        if (!user_data) return;
        auto* raw = static_cast<InputDialogToken*>(user_data);
        auto* self = raw->app;
        CallbackScope scope(self);
        if (!scope) return;
        try {
            std::unique_ptr<InputDialogToken> owned;
            {
                std::lock_guard<std::mutex> lock(self->mutex_);
                auto it = self->input_dialog_tokens_.find(raw);
                if (it == self->input_dialog_tokens_.end()) return;
                owned = std::move(it->second);
                self->input_dialog_tokens_.erase(it);
            }
            if (owned && owned->callback) owned->callback(result, text ? std::string(text) : std::string{});
        } catch (const std::exception& e) {
            self->RecordCallbackError(e.what());
        } catch (...) {
            self->RecordCallbackError("unknown exception in input dialog callback");
        }
    }

    static void CallbackHotkey(const CrimsonHotkeyEvent* event, void* user_data) noexcept {
        if (!event || !user_data) return;
        auto* token = static_cast<HotkeyToken*>(user_data);
        auto* self = token->app;
        CallbackScope scope(self);
        if (!scope) return;
        try {
            // 回调执行时可以替换自己的注册项。
            // The callback may replace its own registration while executing.
            auto hold = token->shared_from_this();
            if (hold->callback) hold->callback(*event);
        } catch (const std::exception& e) {
            if (self) self->RecordCallbackError(e.what());
        } catch (...) {
            if (self) self->RecordCallbackError("unknown exception in hotkey callback");
        }
    }

    static void CallbackCustomRowEnter(const char* tab_key, const char* item_key, void* user_data) noexcept {
        if (!tab_key || !item_key || !user_data) return;
        auto* self = static_cast<App*>(user_data);
        CallbackScope scope(self);
        if (!scope) return;
        try {
            std::function<void()> cb;
            {
                std::lock_guard<std::mutex> lock(self->mutex_);
                if (auto* item = self->FindItemLocked(tab_key, item_key)) cb = item->on_enter;
            }
            if (cb) cb();
        } catch (const std::exception& e) {
            self->RecordCallbackError(e.what());
        } catch (...) {
            self->RecordCallbackError("unknown exception in on_custom_row_enter");
        }
    }
    static void CallbackCustomRowExit(const char* tab_key, const char* item_key, void* user_data) noexcept {
        if (!tab_key || !item_key || !user_data) return;
        auto* self = static_cast<App*>(user_data);
        CallbackScope scope(self);
        if (!scope) return;
        try {
            std::function<void()> cb;
            {
                std::lock_guard<std::mutex> lock(self->mutex_);
                if (auto* item = self->FindItemLocked(tab_key, item_key)) cb = item->on_exit;
            }
            if (cb) cb();
        } catch (const std::exception& e) {
            self->RecordCallbackError(e.what());
        } catch (...) {
            self->RecordCallbackError("unknown exception in on_custom_row_exit");
        }
    }
    static void CallbackCustomRowRender(const char* tab_key, const char* item_key,
                                        const CrimsonCustomRenderContext* ctx, void* user_data) noexcept {
        if (!tab_key || !item_key || !ctx || !user_data) return;
        auto* self = static_cast<App*>(user_data);
        CallbackScope scope(self);
        if (!scope) return;
        try {
            std::function<void(const CrimsonCustomRenderContext&)> cb;
            {
                std::lock_guard<std::mutex> lock(self->mutex_);
                if (auto* item = self->FindItemLocked(tab_key, item_key)) cb = item->on_render;
            }
            if (cb) cb(*ctx);
        } catch (const std::exception& e) {
            self->RecordCallbackError(e.what());
        } catch (...) {
            self->RecordCallbackError("unknown exception in on_custom_row_render");
        }
    }
    static int CallbackCustomRowInput(const char* tab_key, const char* item_key,
                                      const CrimsonCustomInputEvent* ev, void* user_data) noexcept {
        if (!tab_key || !item_key || !ev || !user_data) return 0;
        auto* self = static_cast<App*>(user_data);
        CallbackScope scope(self);
        if (!scope) return 0;
        try {
            std::function<bool(const CrimsonCustomInputEvent&)> cb;
            {
                std::lock_guard<std::mutex> lock(self->mutex_);
                if (auto* item = self->FindItemLocked(tab_key, item_key)) cb = item->on_input;
            }
            return (cb && cb(*ev)) ? 1 : 0;
        } catch (const std::exception& e) {
            self->RecordCallbackError(e.what());
            return 0;
        } catch (...) {
            self->RecordCallbackError("unknown exception in on_custom_row_input");
            return 0;
        }
    }
    // 令牌持有 gate，宿主句柄失效后回调直接退出，不再访问已停止的 App。
    // The token holds the gate, so callbacks exit immediately after the host clears it instead of touching a stopped App.
    static void CallbackPageEnter(const char*, void* user_data) noexcept {
        if (!user_data) return;
        auto* token = static_cast<CustomPageToken*>(user_data);
        CallbackScope scope(token->gate);
        if (!scope) return;
        try {
            if (token->on_enter) token->on_enter();
        } catch (const std::exception& e) {
            scope.app->RecordCallbackError(e.what());
        } catch (...) {
            scope.app->RecordCallbackError("unknown exception in custom_page.on_enter");
        }
    }
    static void CallbackPageRender(const char*, const CrimsonCustomRenderContext* ctx, void* user_data) noexcept {
        if (!ctx || !user_data) return;
        auto* token = static_cast<CustomPageToken*>(user_data);
        CallbackScope scope(token->gate);
        if (!scope) return;
        try {
            if (token->on_render) token->on_render(*ctx);
        } catch (const std::exception& e) {
            scope.app->RecordCallbackError(e.what());
        } catch (...) {
            scope.app->RecordCallbackError("unknown exception in custom_page.on_render");
        }
    }
    static int CallbackPageInput(const char*, const CrimsonCustomInputEvent* ev, void* user_data) noexcept {
        if (!ev || !user_data) return 0;
        auto* token = static_cast<CustomPageToken*>(user_data);
        CallbackScope scope(token->gate);
        if (!scope) return 0;
        try {
            return (token->on_input && token->on_input(*ev)) ? 1 : 0;
        } catch (const std::exception& e) {
            scope.app->RecordCallbackError(e.what());
            return 0;
        } catch (...) {
            scope.app->RecordCallbackError("unknown exception in custom_page.on_input");
            return 0;
        }
    }
    static void CallbackPageExit(const char*, void* user_data) noexcept {
        if (!user_data) return;
        auto* token = static_cast<CustomPageToken*>(user_data);
        CallbackScope scope(token->gate);
        if (!scope) return;
        try {
            if (token->on_exit) token->on_exit();
        } catch (const std::exception& e) {
            scope.app->RecordCallbackError(e.what());
        } catch (...) {
            scope.app->RecordCallbackError("unknown exception in custom_page.on_exit");
        }
    }
    static void CallbackOverlayRender(const char*, const CrimsonOverlayRenderContext* ctx, void* user_data) noexcept {
        if (!ctx || !user_data) return;
        auto* token = static_cast<OverlayToken*>(user_data);
        CallbackScope scope(token->gate);
        if (!scope) return;
        try {
            if (token->on_render) token->on_render(*ctx);
        } catch (const std::exception& e) {
            scope.app->RecordCallbackError(e.what());
        } catch (...) {
            scope.app->RecordCallbackError("unknown exception in overlay.on_render");
        }
    }

    crimson::v1::Client client_;
    crimson::v1::Mod mod_;
    std::string id_;
    std::string fallback_name_;
    std::string version_;
    std::string author_;
    std::string description_;
    std::unordered_map<std::string, std::string> localized_info_name_;
    std::unordered_map<std::string, std::string> localized_info_description_;

    bool has_homepage_ = false;
    bool has_homepage_callback_ = false;
    std::string homepage_url_;
    std::string homepage_title_;
    std::string homepage_summary_;
    std::unordered_map<std::string, std::string> localized_homepage_title_;
    std::unordered_map<std::string, std::string> localized_homepage_summary_;

    bool auto_logging_ = false;
    uint32_t log_max_files_ = 5;
    CrimsonLogLevel log_min_level_ = CRIMSON_LOG_INFO;
    uint32_t log_flags_ = CRIMSON_MOD_LOG_DEFAULT;
    bool auto_persistence_ = false;
    uint32_t persistence_flags_ = CRIMSON_HOST_PERSISTENCE_DEFAULT;

    mutable std::mutex mutex_;
    bool started_ = false;
    std::atomic<bool> stopping_{false};
    std::atomic<uint32_t> active_callbacks_{0};
    std::mutex drain_mutex_;
    std::condition_variable drain_cv_;
    std::atomic<bool> callback_error_{false};
    mutable std::mutex error_mutex_;
    std::string last_callback_error_;
    std::deque<TabData> tabs_;
    std::function<void()> on_save_;
    std::function<void(const std::vector<OwnedConfigEntry>&)> on_save_entries_;
    std::function<void(const char*)> on_reset_;
    std::function<void(bool)> on_enabled_changed_;
    uint32_t enabled_listener_flags_ = CRIMSON_MOD_ENABLE_DEFAULT;
    std::unordered_map<DialogToken*, std::unique_ptr<DialogToken>> dialog_tokens_;
    std::unordered_map<InputDialogToken*, std::unique_ptr<InputDialogToken>> input_dialog_tokens_;
    std::unordered_map<std::string, HotkeySlot> hotkey_tokens_;
    // 注册句柄为零时走旧版无主注册路径。
    // A zero registration handle means the legacy ownerless path.
    uint64_t owner_ = 0;
    // 串行化启动与停止，重复调用直接失败而不阻塞调用线程。
    // Serialize start and stop; a concurrent call fails instead of blocking the caller.
    std::mutex lifecycle_mutex_;
    // 回调数据与在途回调共用同一门闸，停止后回调立即退出。
    // Callback data and in-flight callbacks share one gate, so callbacks exit once it is cleared.
    std::shared_ptr<CallbackGate> callback_gate_;
    // 旧宿主只接受裸指针，令牌因此由模组保留到停止为止。
    // Hosts without callback lifetimes take a raw pointer, so the mod keeps the token until stop.
    std::vector<std::shared_ptr<RetainedToken>> legacy_tokens_;
    // 回调内停止时换出的待回收令牌：其他线程仍在执行的回调可能还引用着它们，因此延迟到最后一个在途回调退出后回收。
    // Tokens swapped out by a stop from inside a callback: callbacks still executing on other threads may keep
    // referencing them, so reclamation is deferred until the last in-flight callback exits.
    std::unordered_map<DialogToken*, std::unique_ptr<DialogToken>> retired_dialog_tokens_;
    std::unordered_map<InputDialogToken*, std::unique_ptr<InputDialogToken>> retired_input_dialog_tokens_;
    std::vector<std::shared_ptr<RetainedToken>> retired_legacy_tokens_;
    std::atomic<bool> retire_pending_{false};
};

inline App::TabBuilder App::Tab(std::string key, std::string title) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& existing : tabs_) {
        if (existing.key == key) return TabBuilder(*this, existing);
    }
    tabs_.emplace_back();
    auto& tab = tabs_.back();
    tab.key = std::move(key);
    tab.title = std::move(title);
    return TabBuilder(*this, tab);
}

#pragma pop_macro("max")
#pragma pop_macro("min")

} // namespace crimson::v1

namespace crimson {
using v1::App;
using v1::Client;
using v1::Mod;
using v1::TextEditor;
using v1::KeyHint;
using v1::Setting;
using v1::OwnedConfigEntry;
using v1::OwnedFont;
using v1::ManagedFile;
using v1::IniDocument;
using v1::ScopedHook;
using v1::ModRunner;
using v1::GuardQuery;
using v1::GuardEvent;
using v1::LoadApi;
using v1::EnableHostPersistence;
using v1::GetStoredValue;
using v1::IsHostLoaded;
using v1::IsInstalled;
using v1::WaitForHost;
using v1::DetectSystemLanguage;
using v1::RequireHost;
}

#if defined(_MSC_VER)
#pragma warning(pop)
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

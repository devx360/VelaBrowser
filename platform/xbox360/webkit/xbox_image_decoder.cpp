#include "config.h"

#include "ScalableImageDecoder.h"
#include "ScalableImageDecoderFrame.h"
#include "SharedBuffer.h"
#include <wtf/TZoneMallocInlines.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#define STBI_NO_SIMD
#define STBI_NO_THREAD_LOCALS
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_GIF
#define STBI_ONLY_BMP
#include "../../../out/graphics-src/stb/stb_image.h"
#include "../../../out/graphics-src/libwebp-1.4.0/src/webp/decode.h"

namespace WebCore {

WTF_MAKE_TZONE_ALLOCATED_IMPL(ScalableImageDecoder);

bool ScalableImageDecoder::frameIsCompleteAtIndex(size_t index) const
{
    Locker locker { m_lock };
    if (index >= m_frameBufferCache.size())
        return false;
    return m_frameBufferCache[index].isComplete();
}

bool ScalableImageDecoder::frameHasAlphaAtIndex(size_t index) const
{
    Locker locker { m_lock };
    if (m_frameBufferCache.size() <= index)
        return true;
    auto& frame = m_frameBufferCache[index];
    return !frame.isComplete() || frame.hasAlpha();
}

Seconds ScalableImageDecoder::frameDurationAtIndex(size_t index) const
{
    Locker locker { m_lock };
    if (index >= m_frameBufferCache.size())
        return 0_s;
    auto& frame = m_frameBufferCache[index];
    if (!frame.isComplete())
        return 0_s;
    Seconds duration = frame.duration();
    return duration < 11_ms ? 100_ms : duration;
}

PlatformImagePtr ScalableImageDecoder::createFrameImageAtIndex(size_t index, SubsamplingLevel, const DecodingOptions&)
{
    Locker locker { m_lock };
    if (size().isEmpty())
        return nullptr;
    auto* buffer = frameBufferAtIndex(index);
    if (!buffer || buffer->isInvalid() || !buffer->hasBackingStore())
        return nullptr;
    return buffer->backingStore()->image();
}

size_t ScalableImageDecoder::frameCount() const
{
    Locker locker { m_lock };
    return decodeIfNeededAndGetFrameCount();
}

void ScalableImageDecoder::clearFrameBufferCache(size_t index)
{
    Locker locker { m_lock };
    clearDecodedPixelDataIfNeeded(index);
}

static constexpr int kXboxMaxDecodedImageDim = 1280;

static void computeClampedImageSize(int srcW, int srcH, int& dstW, int& dstH)
{
    if (srcW <= kXboxMaxDecodedImageDim && srcH <= kXboxMaxDecodedImageDim) {
        dstW = srcW;
        dstH = srcH;
        return;
    }
    if (srcW >= srcH) {
        dstW = kXboxMaxDecodedImageDim;
        dstH = std::max(1, static_cast<int>((static_cast<int64_t>(srcH) * kXboxMaxDecodedImageDim) / srcW));
    } else {
        dstH = kXboxMaxDecodedImageDim;
        dstW = std::max(1, static_cast<int>((static_cast<int64_t>(srcW) * kXboxMaxDecodedImageDim) / srcH));
    }
}

extern "C" int xc_image_decoder_verify_downscale(void)
{
    int w1 = 0, h1 = 0, w2 = 0, h2 = 0;
    computeClampedImageSize(4000, 3000, w1, h1);
    computeClampedImageSize(32, 32, w2, h2);
    return (w1 == 1280 && h1 == 960 && w2 == 32 && h2 == 32) ? 1 : 0;
}

class XboxStbImageDecoder final : public ScalableImageDecoder {
public:
    static Ref<XboxStbImageDecoder> create(ASCIILiteral ext, AlphaOption alphaOption, GammaAndColorProfileOption gammaAndColorProfileOption)
    {
        return adoptRef(*new XboxStbImageDecoder(ext, alphaOption, gammaAndColorProfileOption));
    }

    String filenameExtension() const override
    {
        return m_extension;
    }

private:
    XboxStbImageDecoder(ASCIILiteral ext, AlphaOption alphaOption, GammaAndColorProfileOption gammaAndColorProfileOption)
        : ScalableImageDecoder(alphaOption, gammaAndColorProfileOption)
        , m_extension(ext)
    {
    }

    void tryDecodeSize(bool) override
    {
        if (!m_data || m_data->isEmpty())
            return;
        auto bytes = m_data->span();
        int w = 0, h = 0, comp = 0;
        if (stbi_info_from_memory(bytes.data(), static_cast<int>(bytes.size()), &w, &h, &comp) && w > 0 && h > 0) {
            int dw = w, dh = h;
            computeClampedImageSize(w, h, dw, dh);
            setSize(IntSize(dw, dh));
        }
    }

    ScalableImageDecoderFrame* frameBufferAtIndex(size_t index) override
    {
        if (index != 0)
            return nullptr;

        if (m_frameBufferCache.isEmpty())
            m_frameBufferCache.grow(1);

        auto& buffer = m_frameBufferCache[0];
        if (buffer.isComplete())
            return &buffer;

        if (!m_data || m_data->isEmpty() || !isAllDataReceived())
            return &buffer;

        auto bytes = m_data->span();
        int iw = 0, ih = 0, icomp = 0;
        if (!stbi_info_from_memory(bytes.data(), static_cast<int>(bytes.size()), &iw, &ih, &icomp) ||
            iw <= 0 || ih <= 0 ||
            static_cast<uint64_t>(iw) * static_cast<uint64_t>(ih) > 4096ull * 4096ull) {
            setFailed();
            return &buffer;
        }
        int w = 0, h = 0, comp = 0;
        unsigned char* rgba = stbi_load_from_memory(bytes.data(), static_cast<int>(bytes.size()), &w, &h, &comp, 4);
        if (!rgba || w <= 0 || h <= 0) {
            if (rgba)
                stbi_image_free(rgba);
            setFailed();
            return &buffer;
        }

        int dw = w, dh = h;
        computeClampedImageSize(w, h, dw, dh);
        if (!isSizeAvailable() && !setSize(IntSize(dw, dh))) {
            stbi_image_free(rgba);
            return &buffer;
        }

        if (!buffer.initialize(size(), m_premultiplyAlpha)) {
            stbi_image_free(rgba);
            setFailed();
            return &buffer;
        }

        auto* store = buffer.backingStore();
        int outW = size().width();
        int outH = size().height();
        bool hasAlpha = false;
        const uint32_t xStep = (outW == w || outW <= 0) ? 0u : ((static_cast<uint32_t>(w) << 16) / static_cast<uint32_t>(outW));
        const uint32_t yStep = (outH == h || outH <= 0) ? 0u : ((static_cast<uint32_t>(h) << 16) / static_cast<uint32_t>(outH));
        uint32_t yAcc = 0;
        for (int y = 0; y < outH; ++y) {
            int sy = (outH == h) ? y : static_cast<int>(yAcc >> 16);
            if (sy >= h) sy = h - 1;
            yAcc += yStep;
            const unsigned char* srcRow = rgba + static_cast<size_t>(sy) * static_cast<size_t>(w) * 4u;
            uint32_t xAcc = 0;
            for (int x = 0; x < outW; ++x) {
                int sx = (outW == w) ? x : static_cast<int>(xAcc >> 16);
                if (sx >= w) sx = w - 1;
                xAcc += xStep;
                const unsigned char* px = srcRow + static_cast<size_t>(sx) * 4u;
                uint8_t r = px[0];
                uint8_t g = px[1];
                uint8_t b = px[2];
                uint8_t a = px[3];
                if (a < 255)
                    hasAlpha = true;
                store->setPixel(x, y, r, g, b, a);
            }
        }

        stbi_image_free(rgba);
        buffer.setHasAlpha(hasAlpha);
        buffer.setDecodingStatus(DecodingStatus::Complete);
        return &buffer;
    }

    ASCIILiteral m_extension;
};

class XboxWebPImageDecoder final : public ScalableImageDecoder {
public:
    static Ref<XboxWebPImageDecoder> create(AlphaOption alphaOption, GammaAndColorProfileOption gammaAndColorProfileOption)
    {
        return adoptRef(*new XboxWebPImageDecoder(alphaOption, gammaAndColorProfileOption));
    }

    String filenameExtension() const override
    {
        return "webp"_s;
    }

private:
    XboxWebPImageDecoder(AlphaOption alphaOption, GammaAndColorProfileOption gammaAndColorProfileOption)
        : ScalableImageDecoder(alphaOption, gammaAndColorProfileOption)
    {
    }

    void tryDecodeSize(bool) override
    {
        if (!m_data || m_data->isEmpty())
            return;
        auto bytes = m_data->span();
        int w = 0, h = 0;
        if (WebPGetInfo(bytes.data(), bytes.size(), &w, &h) && w > 0 && h > 0) {
            int dw = w, dh = h;
            computeClampedImageSize(w, h, dw, dh);
            setSize(IntSize(dw, dh));
        }
    }

    ScalableImageDecoderFrame* frameBufferAtIndex(size_t index) override
    {
        if (index != 0)
            return nullptr;
        if (m_frameBufferCache.isEmpty())
            m_frameBufferCache.grow(1);
        auto& buffer = m_frameBufferCache[0];
        if (buffer.isComplete())
            return &buffer;
        if (!m_data || m_data->isEmpty() || !isAllDataReceived())
            return &buffer;

        auto bytes = m_data->span();
        int w = 0, h = 0;
        if (!WebPGetInfo(bytes.data(), bytes.size(), &w, &h) || w <= 0 || h <= 0) {
            setFailed();
            return &buffer;
        }
        int dw = w, dh = h;
        computeClampedImageSize(w, h, dw, dh);
        WebPDecoderConfig cfg;
        if (!WebPInitDecoderConfig(&cfg)) {
            setFailed();
            return &buffer;
        }
        cfg.output.colorspace = MODE_RGBA;
        if (dw != w || dh != h) {
            cfg.options.use_scaling = 1;
            cfg.options.scaled_width = dw;
            cfg.options.scaled_height = dh;
        }
        if (WebPDecode(bytes.data(), bytes.size(), &cfg) != VP8_STATUS_OK || !cfg.output.u.RGBA.rgba) {
            WebPFreeDecBuffer(&cfg.output);
            setFailed();
            return &buffer;
        }
        if (!isSizeAvailable() && !setSize(IntSize(dw, dh))) {
            WebPFreeDecBuffer(&cfg.output);
            return &buffer;
        }
        if (!buffer.initialize(size(), m_premultiplyAlpha)) {
            WebPFreeDecBuffer(&cfg.output);
            setFailed();
            return &buffer;
        }
        auto* store = buffer.backingStore();
        int outW = size().width();
        int outH = size().height();
        const uint8_t* rgba = cfg.output.u.RGBA.rgba;
        int stride = cfg.output.u.RGBA.stride;
        bool hasAlpha = false;
        for (int y = 0; y < outH; ++y) {
            const uint8_t* srcRow = rgba + static_cast<size_t>(y) * static_cast<size_t>(stride);
            for (int x = 0; x < outW; ++x) {
                uint8_t r = srcRow[x * 4 + 0];
                uint8_t g = srcRow[x * 4 + 1];
                uint8_t b = srcRow[x * 4 + 2];
                uint8_t a = srcRow[x * 4 + 3];
                if (a < 255)
                    hasAlpha = true;
                store->setPixel(x, y, r, g, b, a);
            }
        }
        WebPFreeDecBuffer(&cfg.output);
        buffer.setHasAlpha(hasAlpha);
        buffer.setDecodingStatus(DecodingStatus::Complete);
        return &buffer;
    }
};

RefPtr<ScalableImageDecoder> ScalableImageDecoder::create(FragmentedSharedBuffer& data, AlphaOption alphaOption, GammaAndColorProfileOption gammaAndColorProfileOption)
{
    if (data.size() < 4)
        return nullptr;

    uint8_t sig[12] = { 0 };
    size_t copied = 0;
    data.forEachSegment([&](auto segment) {
        if (copied >= sizeof(sig))
            return;
        size_t take = std::min(sizeof(sig) - copied, segment.size());
        std::memcpy(sig + copied, segment.data(), take);
        copied += take;
    });

    if (copied >= 12 && sig[0] == 'R' && sig[1] == 'I' && sig[2] == 'F' && sig[3] == 'F'
        && sig[8] == 'W' && sig[9] == 'E' && sig[10] == 'B' && sig[11] == 'P')
        return XboxWebPImageDecoder::create(alphaOption, gammaAndColorProfileOption);
    if (copied >= 4 && sig[0] == 0x89 && sig[1] == 'P' && sig[2] == 'N' && sig[3] == 'G')
        return XboxStbImageDecoder::create("png"_s, alphaOption, gammaAndColorProfileOption);
    if (copied >= 3 && sig[0] == 0xFF && sig[1] == 0xD8 && sig[2] == 0xFF)
        return XboxStbImageDecoder::create("jpg"_s, alphaOption, gammaAndColorProfileOption);
    if (copied >= 6 && sig[0] == 'G' && sig[1] == 'I' && sig[2] == 'F' && sig[3] == '8')
        return XboxStbImageDecoder::create("gif"_s, alphaOption, gammaAndColorProfileOption);
    if (copied >= 2 && sig[0] == 'B' && sig[1] == 'M')
        return XboxStbImageDecoder::create("bmp"_s, alphaOption, gammaAndColorProfileOption);

    return nullptr;
}

} // namespace WebCore

/*
 * dk_astc.cpp -- the ASTC textures of the OpenGL ES 3.2 path, libdk_platform.so's part (dk_astc.h): the encoder and
 * the caches. Called from the renderer's thread; the encoder's worker threads and the cache's writer thread have their
 * own locks.
 */
#ifdef DK_ASTC

#include "dk_astc.h"

#include <SDL3/SDL.h>
#include <android/log.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_set>
#include <vector>

#include "AstcTextures.h"
#include "dk_astc_cache.h"

#define DK_ASTC_LOG(...) __android_log_print(ANDROID_LOG_INFO, "Daikatana", __VA_ARGS__)

namespace {

// Bump when what an upload makes of the same texels changes in a way the encoder's revision does not tell: the
// footprints chosen, the alpha check, the renderer's mipmap filter. Part of every texture's hash.
const uint32_t DK_ASTC_VERSION = 1;

// The largest alpha error a texture with transparency may come out with (of 255): level 0, and the mip levels
// (GL_MipMap32's, their alpha soft at every edge). Whatever they allow, a fully transparent texel decodes below
// ALPHA_FLOOR: the
// renderer's "drawn where not transparent" test is GL_GREATER 16.5 / 255 with ASTC textures (gl_astc.cpp), so a
// transparent texel stays out.
const int MAX_ALPHA_ERROR = 16;
const int MIP_ALPHA_ERROR = 32;
const int ALPHA_FLOOR = 17;

// The disk cache's limit: the game's textures come to some tens of MB of ASTC per block size and brightness (the
// brightness is in the texels)
const uint64_t DISK_CACHE_BYTES = 512ULL * 1024 * 1024;

const int MAX_LEVELS = 16;

std::atomic<bool> s_active{false};

// The launcher's setTextureCacheState (JNA, before the start): the cache is started at its first use, in SDL's cache
// folder
std::atomic<bool> s_cacheEnabled{false};

// the hashes of the textures whose alpha did not survive in this run: not compressed again
std::unordered_set<uint64_t> s_keptUncompressed;

// the renderer thread's buffers
std::vector<uint8_t> s_astc;
std::vector<uint8_t> s_level;

struct Stats {
    unsigned fromCache = 0, compressed = 0, retried = 0, uncompressed = 0;
} s_stats;

bool CacheOn() {
    if (!s_cacheEnabled.load(std::memory_order_acquire)) {
        return false;
    }
    static std::once_flag started;
    std::call_once(started, []() {
        const char *cacheRoot = SDL_GetAndroidCachePath();
        if (cacheRoot == nullptr || *cacheRoot == 0) {
            DK_ASTC_LOG("ASTC texture cache: off, SDL_GetAndroidCachePath: %s", SDL_GetError());
            return;
        }
        const std::string dir = std::string(cacheRoot) + "/daikatana_astc_texture_cache";
        AstcTextureCache::Instance().Init(dir.c_str(), DISK_CACHE_BYTES);
    });
    return AstcTextureCache::Instance().Initialized();
}

uint64_t FnvMix(uint64_t hash, const void *data, size_t size) {
    const uint8_t *bytes = static_cast<const uint8_t *>(data);
    for (size_t i = 0; i < size; i++) {
        hash ^= bytes[i];
        hash *= 1099511628211ULL;
    }
    return hash;
}

// The texture from the RAM cache, else from the disk (and into RAM then), into s_astc
bool GetCached(uint64_t hash, int width, int height, uint32_t glFormat, int levels, size_t size) {
    size_t got = 0;
    AstcTextureCache &cache = AstcTextureCache::Instance();
    if (cache.TryGetFromRamCache(hash, s_astc, &got) && got == size) {
        return true;
    }
    if (cache.TryGetCached(hash, width, height, static_cast<int>(glFormat), levels, s_astc, &got) && got == size) {
        cache.SaveToRamCache(hash, s_astc.data(), size, width, height, glFormat);
        return true;
    }
    return false;
}

}  // namespace

extern "C" {

// JNA (the launcher, before the start): the ASTC texture cache on or off ('boolean' arrives as a 32 bit int)
DK_PLATFORM_API void setTextureCacheState(const int enableTextureCache) {
    s_cacheEnabled.store(enableTextureCache != 0, std::memory_order_release);
}

DK_PLATFORM_API int DK_Astc_Init(const int esMajor, const int esMinor, const char *extensions) {
    const bool decodes = astctex::ContextDecodesASTC(esMajor, esMinor, true, extensions);
    s_active.store(decodes, std::memory_order_relaxed);
    if (decodes) {
        DK_ASTC_LOG("%s; textures with transparency 4x4, alpha error at most %d (mip levels %d), alpha 0 decodes below %d",
                    astctex::Describe(), MAX_ALPHA_ERROR, MIP_ALPHA_ERROR, ALPHA_FLOOR);
    }
    return decodes ? 1 : 0;
}

DK_PLATFORM_API unsigned DK_Astc_Texture(const unsigned char *rgba, const int width, const int height, const int levels,
                                         const int kind, dk_astc_mipmap_fn mipmap, const unsigned char **blocks,
                                         size_t *levelSizes) {
    if (!s_active.load(std::memory_order_relaxed) || rgba == nullptr || width <= 0 || height <= 0 || levels < 1 ||
        levels > MAX_LEVELS || (levels > 1 && mipmap == nullptr) || blocks == nullptr || levelSizes == nullptr) {
        return 0;
    }
    const size_t texels = static_cast<size_t>(width) * static_cast<size_t>(height);
    bool transparent = false;
    for (size_t i = 0; i < texels && !transparent; i++) {
        transparent = rgba[i * 4 + 3] != 255;
    }
    // the pics 1:1 and whatever is transparent at 4x4, the rest at the launcher's block size (one footprint for every
    // level: GL takes one format for the whole texture)
    const astctex::Footprint footprint =
            kind == DK_ASTC_INTERFACE || transparent ? astctex::DetailFootprint() : astctex::WorldFootprint();
    const uint32_t glFormat = astctex::GLFormat(footprint, false);
    int levelWidth[MAX_LEVELS];
    int levelHeight[MAX_LEVELS];
    size_t total = 0;
    for (int i = 0; i < levels; i++) {
        levelWidth[i] = i == 0 ? width : (levelWidth[i - 1] > 1 ? levelWidth[i - 1] >> 1 : 1);
        levelHeight[i] = i == 0 ? height : (levelHeight[i - 1] > 1 ? levelHeight[i - 1] >> 1 : 1);
        levelSizes[i] = astctex::LevelSize(levelWidth[i], levelHeight[i], footprint);
        total += levelSizes[i];
    }

    // (the levels follow from level 0 through the renderer's filter: level 0 is the texture)
    uint64_t hash = FnvMix(14695981039346656037ULL, rgba, texels * 4);
    const uint32_t parts[] = {DK_ASTC_VERSION, astctex::EncoderRevision(), glFormat, static_cast<uint32_t>(width),
                              static_cast<uint32_t>(height), static_cast<uint32_t>(levels)};
    hash = FnvMix(hash, parts, sizeof(parts));
    if (s_keptUncompressed.count(hash) != 0) {
        return 0;
    }

    const bool cached = CacheOn();
    if (cached && GetCached(hash, width, height, glFormat, levels, total)) {
        s_stats.fromCache++;
        *blocks = s_astc.data();
        return glFormat;
    }

    s_level.assign(rgba, rgba + texels * 4);
    s_astc.resize(total);
    size_t offset = 0;
    for (int i = 0; i < levels; i++) {
        if (i > 0) {
            // the renderer's own filter (alpha weighted), as its RGBA upload makes the level
            mipmap(s_level.data(), levelWidth[i - 1], levelHeight[i - 1]);
        }
        bool ok;
        if (transparent) {
            bool retried = false;
            ok = astctex::EncodeCheckedAlpha(s_level.data(), levelWidth[i], levelHeight[i], 0, astctex::Order::RGBA,
                                             footprint, i == 0 ? MAX_ALPHA_ERROR : MIP_ALPHA_ERROR,
                                             s_astc.data() + offset, nullptr, &retried, ALPHA_FLOOR);
            s_stats.retried += retried ? 1 : 0;
        } else {
            ok = astctex::Encode(s_level.data(), levelWidth[i], levelHeight[i], 0, astctex::Order::RGBA, footprint,
                                 astctex::Content::Color, true, s_astc.data() + offset);
        }
        if (!ok) {
            // its transparency would not survive (or an error): uncompressed, and not tried again in this run
            s_keptUncompressed.insert(hash);
            s_stats.uncompressed++;
            return 0;
        }
        offset += levelSizes[i];
    }
    s_stats.compressed++;
    if (cached) {
        AstcTextureCache::Instance().SaveToRamCache(hash, s_astc.data(), total, width, height, glFormat);
        AstcTextureCache::Instance().SaveToCacheAsync(hash, width, height, static_cast<int>(glFormat), levels,
                                                      s_astc.data(), total);
    }
    *blocks = s_astc.data();
    return glFormat;
}

DK_PLATFORM_API void DK_Astc_Disable(void) {
    s_active.store(false, std::memory_order_relaxed);
}

DK_PLATFORM_API void DK_Astc_LevelLoaded(void) {
    if (!s_active.load(std::memory_order_relaxed)) {
        return;
    }
    const Stats stats = s_stats;
    s_stats = Stats();
    const astctex::Stats encoder = astctex::TakeStats();
    if (stats.fromCache + stats.compressed + stats.uncompressed > 0) {
        DK_ASTC_LOG("ASTC textures: %u from the cache, %u compressed (%u levels again at medium for their alpha), %u "
                    "kept uncompressed; the encoder: %u images, %.2f Mtexels, %.0f ms; RAM cache %zu KB",
                    stats.fromCache, stats.compressed, stats.retried, stats.uncompressed, encoder.images,
                    encoder.texels / 1e6, encoder.ms, AstcTextureCache::Instance().GetRamCacheSize() / 1024);
    }
    // the level is loaded: the encoder's codec contexts (~10 MB each) go back, and the buffers here
    astctex::ReleaseMemory();
    std::vector<uint8_t>().swap(s_level);
    if (s_astc.capacity() > 1024 * 1024) {
        std::vector<uint8_t>().swap(s_astc);
    }
}

}  // extern "C"

#endif  // DK_ASTC

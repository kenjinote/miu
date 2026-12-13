#include <android_native_app_glue.h>
#include <android/log.h>
#include <android/configuration.h>
#include <android/asset_manager.h>
#include <jni.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <thread>
#include <mutex>
#include <atomic>
#include <vector>
#include <string>
#include <algorithm>
#include <memory>
#include <unordered_map>
#include <fstream>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <regex>
#include <numeric>
#include <random>
#include <climits>
#include <cstring>
#include <cerrno>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <hb.h>
#include <hb-ft.h>
#define VK_USE_PLATFORM_ANDROID_KHR
#include <vulkan/vulkan.h>
#include "compact_enc_det/compact_enc_det.h"
#include "util/encodings/encodings.h"
#include "MiuCore.h"
#include "MiuPaletteEditing.h"
#include "MiuSyntax.h"
#include "MiuEmmet.h"
#include "MiuPreview.h"
#define LOGI(...) ((void)__android_log_print(ANDROID_LOG_INFO, "miu", __VA_ARGS__))
#define LOGE(...) ((void)__android_log_print(ANDROID_LOG_ERROR, "miu", __VA_ARGS__))
struct JniEnvScope {
    JavaVM* vm = nullptr;
    JNIEnv* env = nullptr;
    bool attached = false;
    explicit JniEnvScope(JavaVM* v) : vm(v) {
        if (!vm) return;
        jint st = vm->GetEnv((void**)&env, JNI_VERSION_1_6);
        if (st == JNI_EDETACHED) {
            if (vm->AttachCurrentThread(&env, nullptr) == 0) {
                attached = true;
            } else {
                env = nullptr;
            }
        } else if (st != JNI_OK) {
            env = nullptr;
        }
    }
    ~JniEnvScope() {
        if (env && env->ExceptionCheck()) {
            env->ExceptionClear();
        }
        if (attached && vm) {
            vm->DetachCurrentThread();
        }
    }
};
static std::string generateRandomHexNonce() {
    std::random_device rd;
    uint64_t a = ((uint64_t)rd() << 32) ^ (uint64_t)rd() ^ (uint64_t)std::chrono::high_resolution_clock::now().time_since_epoch().count();
    uint64_t b = ((uint64_t)rd() << 32) ^ (uint64_t)rd() ^ 0x9E3779B97F4A7C15ULL;
    a ^= a >> 30; a *= 0xBF58476D1CE4E5B9ULL; a ^= a >> 27; a *= 0x94D049BB133111EBULL; a ^= a >> 31;
    b ^= b >> 30; b *= 0xBF58476D1CE4E5B9ULL; b ^= b >> 27; b *= 0x94D049BB133111EBULL; b ^= b >> 31;
    char hex[36] = {};
    std::snprintf(hex, sizeof(hex), "%08X%08X%08X%08X", (uint32_t)(a >> 32), (uint32_t)a, (uint32_t)(b >> 32), (uint32_t)b);
    return std::string(hex);
}
void setEngineColorFromInt(float* target, int argb) {
    target[3] = ((argb >> 24) & 0xFF) / 255.0f;
    target[0] = ((argb >> 16) & 0xFF) / 255.0f;
    target[1] = ((argb >> 8) & 0xFF) / 255.0f;
    target[2] = (argb & 0xFF) / 255.0f;
}
struct GlyphInfo {
    float u0, v0, u1, v1;
    float width, height;
    float bearingX, bearingY;
    float advance;
    bool isColor;
};
struct MappedFile {
    int fd = -1;
    size_t size = 0;
    char* ptr = nullptr;
    bool open(const char* path) {
        close();
        if (!path) return false;
        int newFd = ::open(path, O_RDONLY | O_CLOEXEC);
        if (newFd == -1) return false;
        struct stat sb;
        if (fstat(newFd, &sb) == -1 || !S_ISREG(sb.st_mode) || sb.st_size < 0 ||
            (uint64_t)sb.st_size > (uint64_t)SIZE_MAX) {
            ::close(newFd);
            this->fd = -1;
            this->ptr = nullptr;
            this->size = 0;
            return false;
        }
        if (sb.st_size == 0) {
            ::close(newFd);
            this->fd = -1;
            this->ptr = nullptr;
            this->size = 0;
            return true;
        }
        size_t mapSize = (size_t)sb.st_size;
        void* mapped = mmap(NULL, mapSize, PROT_READ, MAP_PRIVATE, newFd, 0);
        if (mapped == MAP_FAILED) {
            ::close(newFd);
            this->fd = -1;
            this->ptr = nullptr;
            this->size = 0;
            return false;
        }
        this->fd = newFd;
        this->ptr = (char*)mapped;
        this->size = mapSize;
        return true;
    }
    void close() {
        if (ptr && ptr != MAP_FAILED && size > 0) munmap(ptr, size);
        ptr = nullptr;
        size = 0;
        if (fd != -1) {
            ::close(fd);
            fd = -1;
        }
    }
    ~MappedFile() { close(); }
};
struct Engine;
struct TextAtlas {
    int width = 4096;
    int height = 4096;
    std::vector<uint8_t> pixels;
    std::unordered_map<uint64_t, GlyphInfo> glyphs;
    int currentX = 0;
    int currentY = 0;
    int maxRowHeight = 0;
    bool isDirty = false;
    int dirtyMinX = 0, dirtyMinY = 0, dirtyMaxX = 0, dirtyMaxY = 0;
    void init() {
        glyphs.clear();
        pixels.assign(width * height * 4, 0);
        for (int y = 0; y < 2; ++y) {
            for (int x = 0; x < 2; ++x) {
                int idx = (y * width + x) * 4;
                pixels[idx + 0] = 255; pixels[idx + 1] = 255; pixels[idx + 2] = 255; pixels[idx + 3] = 255;
            }
        }
        int nlX = 3; int nlY = 0;
        int nlW = 48; int nlH = 48;
        float thickness = 4.5f;
        auto distToSeg = [](float px, float py, float ax, float ay, float bx, float by) {
            float l2 = (bx - ax)*(bx - ax) + (by - ay)*(by - ay);
            if (l2 == 0.0f) return std::sqrt((px - ax)*(px - ax) + (py - ay)*(py - ay));
            float t = std::max(0.0f, std::min(1.0f, ((px - ax)*(bx - ax) + (py - ay)*(by - ay)) / l2));
            float projx = ax + t * (bx - ax);
            float projy = ay + t * (by - ay);
            return std::sqrt((px - projx)*(px - projx) + (py - projy)*(py - projy));
        };
        int crlfX = nlX;             int crlfY = nlY;
        int crX   = crlfX + nlW + 1; int crY   = nlY;
        int lfX   = crX + nlW + 1;   int lfY   = nlY;
        float cy = nlH * 0.5f;
        float cx = nlW * 0.5f;
        float halfSz = nlH * 0.4f;
        float arrowSize = halfSz * 0.35f;
        float hLineRight = cx + halfSz * 0.6f;
        float hLineLeft = cx - halfSz * 0.6f;
        float vLineTop = cy - halfSz;
        float vLineBottom = cy + halfSz * 0.3f;
        float stemTop = cy - halfSz * 0.8f;
        float stemBottom = cy + halfSz * 0.8f;
        for (int y = 0; y < nlH; ++y) {
            for (int x = 0; x < nlW; ++x) {
                float px = (float)x; float py = (float)y;
                float d1_crlf = distToSeg(px, py, hLineRight, vLineTop, hLineRight, vLineBottom);
                float d2_crlf = distToSeg(px, py, hLineRight, vLineBottom, hLineLeft, vLineBottom);
                float d3_crlf = distToSeg(px, py, hLineLeft, vLineBottom, hLineLeft + arrowSize, vLineBottom - arrowSize);
                float d4_crlf = distToSeg(px, py, hLineLeft, vLineBottom, hLineLeft + arrowSize, vLineBottom + arrowSize);
                float d_crlf = std::min({d1_crlf, d2_crlf, d3_crlf, d4_crlf});
                float alpha_crlf = std::max(0.0f, std::min(1.0f, (thickness / 2.0f) - d_crlf + 0.5f));
                uint8_t val_crlf = (uint8_t)(alpha_crlf * 255.0f);
                int idx_crlf = ((crlfY + y) * width + (crlfX + x)) * 4;
                pixels[idx_crlf + 0] = val_crlf; pixels[idx_crlf + 1] = val_crlf; pixels[idx_crlf + 2] = val_crlf; pixels[idx_crlf + 3] = val_crlf;
                float d1_cr = distToSeg(px, py, hLineRight, cy, hLineLeft, cy);
                float d2_cr = distToSeg(px, py, hLineLeft, cy, hLineLeft + arrowSize, cy - arrowSize);
                float d3_cr = distToSeg(px, py, hLineLeft, cy, hLineLeft + arrowSize, cy + arrowSize);
                float d_cr = std::min({d1_cr, d2_cr, d3_cr});
                float alpha_cr = std::max(0.0f, std::min(1.0f, (thickness / 2.0f) - d_cr + 0.5f));
                uint8_t val_cr = (uint8_t)(alpha_cr * 255.0f);
                int idx_cr = ((crY + y) * width + (crX + x)) * 4;
                pixels[idx_cr + 0] = val_cr; pixels[idx_cr + 1] = val_cr; pixels[idx_cr + 2] = val_cr; pixels[idx_cr + 3] = val_cr;
                float d1_lf = distToSeg(px, py, cx, stemTop, cx, stemBottom);
                float d2_lf = distToSeg(px, py, cx, stemBottom, cx - arrowSize, stemBottom - arrowSize);
                float d3_lf = distToSeg(px, py, cx, stemBottom, cx + arrowSize, stemBottom - arrowSize);
                float d_lf = std::min({d1_lf, d2_lf, d3_lf});
                float alpha_lf = std::max(0.0f, std::min(1.0f, (thickness / 2.0f) - d_lf + 0.5f));
                uint8_t val_lf = (uint8_t)(alpha_lf * 255.0f);
                int idx_lf = ((lfY + y) * width + (lfX + x)) * 4;
                pixels[idx_lf + 0] = val_lf; pixels[idx_lf + 1] = val_lf; pixels[idx_lf + 2] = val_lf; pixels[idx_lf + 3] = val_lf;
            }
        }
        auto createGlyphInfo = [&](int gx, int gy) {
            GlyphInfo info;
            info.width = (float)nlW;
            info.height = (float)nlH;
            info.bearingX = 0.0f;
            info.bearingY = 24.0f;
            info.advance = 32.0f;
            info.u0 = (float)gx / width; info.v0 = (float)gy / height;
            info.u1 = (float)(gx + nlW) / width; info.v1 = (float)(gy + nlH) / height;
            info.isColor = false;
            return info;
        };
        glyphs[0xFFFFFFFFFFFFFFFF] = createGlyphInfo(crlfX, crlfY);
        glyphs[0xFFFFFFFFFFFFFFFE] = createGlyphInfo(crX, crY);
        glyphs[0xFFFFFFFFFFFFFFFD] = createGlyphInfo(lfX, lfY);
        currentX = lfX + nlW + 1;
        currentY = 0;
        maxRowHeight = nlH;
        isDirty = true;
        dirtyMinX = 0; dirtyMinY = 0;
        dirtyMaxX = currentX; dirtyMaxY = maxRowHeight;
    }
    bool loadGlyph(Engine* engine, int fontIndex, uint32_t glyphIndex);
};
uint32_t decodeUtf8(const char** ptr, const char* end) {
    if (*ptr >= end) return 0;
    auto decodeSingle = [](const char** p, const char* e) -> uint32_t {
        if (*p >= e) return 0;
        unsigned char c = **p;
        (*p)++;
        if (c < 0x80) return c;
        if ((c & 0xE0) == 0xC0) {
            if (*p >= e) return 0;
            uint32_t cp = (c & 0x1F) << 6;
            cp |= (**p & 0x3F); (*p)++;
            return cp;
        }
        if ((c & 0xF0) == 0xE0) {
            if (*p + 1 >= e) { *p = e; return 0; }
            uint32_t cp = (c & 0x0F) << 12;
            cp |= (**p & 0x3F) << 6; (*p)++;
            cp |= (**p & 0x3F);      (*p)++;
            return cp;
        }
        if ((c & 0xF8) == 0xF0) {
            if (*p + 2 >= e) { *p = e; return 0; }
            uint32_t cp = (c & 0x07) << 18;
            cp |= (**p & 0x3F) << 12; (*p)++;
            cp |= (**p & 0x3F) << 6;  (*p)++;
            cp |= (**p & 0x3F);       (*p)++;
            return cp;
        }
        return '?';
    };
    uint32_t cp = decodeSingle(ptr, end);
    if (cp >= 0xD800 && cp <= 0xDBFF) {
        const char* nextPtr = *ptr;
        uint32_t nextCp = decodeSingle(&nextPtr, end);
        if (nextCp >= 0xDC00 && nextCp <= 0xDFFF) {
            cp = 0x10000 + ((cp - 0xD800) << 10) + (nextCp - 0xDC00);
            *ptr = nextPtr;
        }
    }
    return cp;
}
using MiuCore::Piece;
using MiuCore::PieceTable;
struct Cursor {
    size_t head; size_t anchor; float desiredX;
    size_t start() const { return std::min(head, anchor); }
    size_t end() const { return std::max(head, anchor); }
    bool hasSelection() const { return head != anchor; }
};
using MiuCore::EditOp;
using EditBatch = MiuCore::EditBatchT<Cursor>;
using UndoManager = MiuCore::UndoManagerT<Cursor>;
int64_t getCurrentTimeMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
}
using MiuCore::isWordChar;
struct Vertex {
    float pos[2];
    float uv[2];
    float isColor;
    float color[4];
};
struct PushConstants {
    float screenWidth;
    float screenHeight;
    float padding[2];
    float color[4];
};
struct BlurPushConstants {
    float topMargin;
    float screenHeight;
};
struct ShapedGlyph {
    int fontIndex;
    uint32_t glyphIndex;
    float xAdvance, yAdvance, xOffset, yOffset;
    size_t cluster;
    bool isIME;
};
struct WrapSegment {
    size_t glyphStart = 0;
    size_t glyphEnd = 0;
    size_t byteStart = 0;
    size_t byteEnd = 0;
};
struct LineCache {
    std::vector<ShapedGlyph> glyphs;
    std::vector<WrapSegment> wrapSegments;
    std::vector<SyntaxColor> syntaxColors;
    uint64_t syntaxEditEpoch = 0;
    uint64_t syntaxDefEpoch = 0;
    int syntaxInBlock = -1;
    bool isShaped = false;
    bool isWrapped = false;
    float wrappedWidth = -1.0f;
    float wrappedScale = -1.0f;
};
struct ActiveEmmetSession {
    bool active = false;
    size_t baseOffset = 0;
    int currentGroupIndex = -1;
    std::vector<Emmet::TabstopGroup> groups;
    void clear() { active = false; baseOffset = 0; currentGroupIndex = -1; groups.clear(); }
};
enum MiuEncoding {
    ENC_UTF8_NOBOM = 0,
    ENC_UTF8_BOM,
    ENC_UTF16LE,
    ENC_UTF16BE,
    ENC_LOCAL
};
struct DetectResult {
    MiuEncoding type;
    std::string charsetName;
};
struct Engine {
    struct android_app* app;
    bool isWindowReady = false;
    PieceTable pt;
    UndoManager undo;
    MappedFile fileMap;
    std::string convertedFileBuffer;
    std::vector<Cursor> cursors;
    std::vector<size_t> lineStarts;
    std::mutex asyncParseMutex;
    std::vector<std::vector<size_t>> pendingLineChunks;
    std::atomic<bool> cancelParse{false};
    std::atomic<bool> isAsyncParsing{false};
    std::thread asyncParseThread;
    std::string imeComp;
    std::string currentFilePath;
    std::string displayFileName;
    bool isDirty = false;
    size_t savedUndoIndex = 0;
    bool savedUndoUnreachable = false;
    bool lastSaveWasEncodingError = false;
    std::string searchQuery;
    std::string replaceQuery;
    bool searchMatchCase = false;
    bool searchWholeWord = false;
    bool searchRegex = false;
    bool isReplaceMode = false;
    std::regex cachedSearchRegex;
    MiuCore::RegexPreprocessInfo cachedRegexInfo;
    std::string cachedSearchRegexQuery;
    bool cachedSearchRegexMatchCase = false;
    bool cachedSearchRegexValid = false;
    std::string newlineStr = "\n";
    float scrollX = 0.0f;
    float scrollY = 0.0f;
    float maxLineWidth = 0.0f;
    float bottomInset = 0.0f;
    float topMargin = 100.0f;
    float leftMargin = 0.0f;
    float rightMargin = 0.0f;
    float editorWidthOverride = 0.0f;
    float editorHeightOverride = 0.0f;
    bool wordWrapEnabled = false;
    bool lastPreviewWasMdOrMermaid = false;
    SyntaxDef currentSyntax;
    std::string currentFileExt;
    std::vector<int> commentStateCache;
    uint64_t editEpoch = 1;
    uint64_t syntaxEpoch = 1;
    std::vector<std::pair<size_t, size_t>> cachedSearchMatches;
    uint64_t cachedSearchMatchesEpoch = 0;
    std::string cachedSearchMatchesQuery;
    bool cachedSearchMatchesCase = false;
    bool cachedSearchMatchesWholeWord = false;
    bool cachedSearchMatchesRegex = false;
    ActiveEmmetSession activeEmmetSession;
    std::string previewNonce;
    bool isSelectingGutter = false;
    int gutterAnchorLine = 0;
    bool isDraggingSelection = false;
    size_t dragDropTargetPos = std::string::npos;
    bool isRectSelecting = false;
    size_t rectAnchorPos = 0;
    float rectAnchorX = 0.0f;
    int64_t lastClickTime = 0;
    int clickCount = 0;
    float lastClickX = 0.0f;
    float lastClickY = 0.0f;
    float lastTouchX = 0.0f;
    float lastTouchY = 0.0f;
    bool isDragging = false;
    bool isFlinging = false;
    float velocityX = 0.0f;
    float velocityY = 0.0f;
    int64_t lastMoveTime = 0;
    bool isPinching = false;
    bool isSelecting = false;
    float lastPinchDistance = 0.0f;
    bool isKeyboardShowing = false;
    float unconsumedDownSwipe = 0.0f;
    bool didDismissKeyboardInPan = false;
    bool isHelpShowing = false;
    bool ignoreTouchUntilUp = false;
    int vScrollPos = 0;
    int hScrollPos = 0;
    float lineHeight = 60.0f;
    float charWidth = 24.0f;
    float gutterWidth = 100.0f;
    float currentFontSize = 48.0f;
    bool isDarkMode = false;
    bool isOverwriteMode = false;
    int forceTheme = 0; // 0 = System, 1 = Light, 2 = Dark
    bool manualLanguageOverride = false;
    float bgColor[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    float textColor[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    float gutterBgColor[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    float gutterTextColor[4] = {0.66f, 0.66f, 0.66f, 1.0f};
    float selColor[4] = {0.7f, 0.8f, 1.0f, 0.5f};
    float caretColor[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    float autoHlColor[4] = {0.85f, 0.85f, 0.85f, 0.5f};
    VkInstance instance;
    VkSurfaceKHR surface;
    VkPhysicalDevice physicalDevice;
    VkDevice device;
    VkQueue graphicsQueue;
    uint32_t queueFamilyIndex;
    FT_Library ftLibrary;
    std::vector<std::vector<uint8_t>> fallbackFontData;
    std::vector<FT_Face> fallbackFaces;
    std::vector<hb_font_t*> fallbackHbFonts;
    std::vector<float> fallbackFontScales;
    hb_buffer_t* persistentHbBuf = nullptr;
    std::vector<LineCache> lineCaches;
    TextAtlas atlas;
    VkSwapchainKHR swapchain;
    std::vector<VkImage> swapchainImages;
    std::vector<VkImageView> swapchainImageViews;
    VkFormat swapchainFormat;
    VkExtent2D swapchainExtent;
    VkRenderPass renderPass;
    std::vector<VkFramebuffer> framebuffers;
    VkCommandPool commandPool;
    std::vector<VkCommandBuffer> commandBuffers;
    VkSemaphore imageAvailableSemaphore;
    VkSemaphore renderFinishedSemaphore;
    VkFence inFlightFence;
    VkImage fontImage = VK_NULL_HANDLE;
    VkDeviceMemory fontImageMemory = VK_NULL_HANDLE;
    VkImageView fontImageView = VK_NULL_HANDLE;
    VkSampler fontSampler = VK_NULL_HANDLE;
    VkDescriptorSetLayout descriptorSetLayout = VK_NULL_HANDLE;
    VkDescriptorPool descriptorPool = VK_NULL_HANDLE;
    VkDescriptorSet descriptorSet = VK_NULL_HANDLE;
    VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
    VkPipeline graphicsPipeline = VK_NULL_HANDLE;
    VkBuffer vertexBuffer = VK_NULL_HANDLE;
    VkDeviceMemory vertexBufferMemory = VK_NULL_HANDLE;
    uint32_t vertexCount = 0;
    VkBuffer atlasStagingBuffer = VK_NULL_HANDLE;
    VkDeviceMemory atlasStagingMemory = VK_NULL_HANDLE;
    VkImage offscreenImage = VK_NULL_HANDLE;
    VkDeviceMemory offscreenImageMemory = VK_NULL_HANDLE;
    VkImageView offscreenImageView = VK_NULL_HANDLE;
    VkRenderPass offscreenRenderPass = VK_NULL_HANDLE;
    VkFramebuffer offscreenFramebuffer = VK_NULL_HANDLE;
    VkSampler offscreenSampler = VK_NULL_HANDLE;
    VkDescriptorSetLayout blurDescriptorSetLayout = VK_NULL_HANDLE;
    VkDescriptorPool blurDescriptorPool = VK_NULL_HANDLE;
    VkDescriptorSet blurDescriptorSet = VK_NULL_HANDLE;
    VkPipelineLayout blurPipelineLayout = VK_NULL_HANDLE;
    VkPipeline blurPipeline = VK_NULL_HANDLE;
    MiuEncoding currentEncoding = ENC_UTF8_NOBOM;
    std::string currentCharset = "UTF-8";
    std::string lastTitleStr = "<UNINITIALIZED>";
    std::string cachedUntitled;
};
bool TextAtlas::loadGlyph(Engine* engine, int fontIndex, uint32_t glyphIndex) {
    uint64_t key = ((uint64_t)fontIndex << 32) | glyphIndex;
    if (glyphs.count(key) > 0) return true;
    if (fontIndex < 0 || fontIndex >= engine->fallbackFaces.size()) return false;
    FT_Face targetFace = engine->fallbackFaces[fontIndex];
    if (FT_Load_Glyph(targetFace, glyphIndex, FT_LOAD_RENDER | FT_LOAD_COLOR) != 0) {
        return false;
    }
    FT_Bitmap* bmp = &targetFace->glyph->bitmap;
    if ((bmp->width > 0 && bmp->rows > 0) && bmp->buffer == nullptr) return false;
    bool isColorGlyph = (bmp->pixel_mode == FT_PIXEL_MODE_BGRA);
    if (currentX + bmp->width + 1 >= width) {
        currentX = 0; currentY += maxRowHeight + 1; maxRowHeight = 0;
    }
    if (currentY + bmp->rows + 1 >= height) { LOGE("アトラスオーバー"); return false; }
    const size_t absPitch = (size_t)(bmp->pitch < 0 ? -bmp->pitch : bmp->pitch);
    for (unsigned int row = 0; row < bmp->rows; ++row) {
        const uint8_t* rowPtr = (bmp->pitch >= 0)
            ? (bmp->buffer + (size_t)row * absPitch)
            : (bmp->buffer + (size_t)(bmp->rows - 1 - row) * absPitch);
        for (unsigned int col = 0; col < bmp->width; ++col) {
            size_t dstIdx = ((currentY + row) * width + (currentX + col)) * 4;
            if (isColorGlyph) {
                if ((size_t)col * 4 + 3 < absPitch) {
                    const uint8_t* bgr = rowPtr + (size_t)col * 4;
                    pixels[dstIdx + 0] = bgr[2];
                    pixels[dstIdx + 1] = bgr[1];
                    pixels[dstIdx + 2] = bgr[0];
                    pixels[dstIdx + 3] = bgr[3];
                }
            } else if (bmp->pixel_mode == FT_PIXEL_MODE_MONO) {
                size_t byteIdx = (size_t)(col >> 3);
                uint8_t gray = (byteIdx < absPitch && (rowPtr[byteIdx] & (0x80u >> (col & 7u)))) ? 255 : 0;
                pixels[dstIdx + 0] = gray; pixels[dstIdx + 1] = gray; pixels[dstIdx + 2] = gray; pixels[dstIdx + 3] = gray;
            } else if (bmp->pixel_mode == FT_PIXEL_MODE_GRAY2) {
                size_t byteIdx = (size_t)(col >> 2);
                uint8_t v2 = (byteIdx < absPitch) ? (uint8_t)((rowPtr[byteIdx] >> (6 - ((col & 3u) << 1))) & 0x03u) : 0;
                uint8_t gray = (uint8_t)(v2 * 85u);
                pixels[dstIdx + 0] = gray; pixels[dstIdx + 1] = gray; pixels[dstIdx + 2] = gray; pixels[dstIdx + 3] = gray;
            } else if (bmp->pixel_mode == FT_PIXEL_MODE_GRAY4) {
                size_t byteIdx = (size_t)(col >> 1);
                uint8_t v4 = (byteIdx < absPitch) ? (uint8_t)((rowPtr[byteIdx] >> ((col & 1u) ? 0 : 4)) & 0x0Fu) : 0;
                uint8_t gray = (uint8_t)(v4 * 17u);
                pixels[dstIdx + 0] = gray; pixels[dstIdx + 1] = gray; pixels[dstIdx + 2] = gray; pixels[dstIdx + 3] = gray;
            } else {
                uint8_t gray = ((size_t)col < absPitch) ? rowPtr[col] : 0;
                pixels[dstIdx + 0] = gray; pixels[dstIdx + 1] = gray; pixels[dstIdx + 2] = gray; pixels[dstIdx + 3] = gray;
            }
        }
    }
    if (!isDirty) {
        dirtyMinX = currentX; dirtyMaxX = currentX + bmp->width;
        dirtyMinY = currentY; dirtyMaxY = currentY + bmp->rows;
        isDirty = true;
    } else {
        if (currentX < dirtyMinX) dirtyMinX = currentX;
        if (currentX + (int)bmp->width > dirtyMaxX) dirtyMaxX = currentX + (int)bmp->width;
        if (currentY < dirtyMinY) dirtyMinY = currentY;
        if (currentY + (int)bmp->rows > dirtyMaxY) dirtyMaxY = currentY + (int)bmp->rows;
    }
    float scale = 1.0f;
    if (isColorGlyph && bmp->rows > 0) {
        scale = 48.0f / (float)bmp->rows;
    }
    GlyphInfo info;
    info.width = (float)bmp->width * scale;
    info.height = (float)bmp->rows * scale;
    info.bearingX = (float)targetFace->glyph->bitmap_left * scale;
    info.bearingY = (float)targetFace->glyph->bitmap_top * scale;
    info.advance = (float)(targetFace->glyph->advance.x >> 6) * scale;
    info.u0 = (float)currentX / (float)width; info.v0 = (float)currentY / (float)height;
    info.u1 = (float)(currentX + bmp->width) / (float)width; info.v1 = (float)(currentY + bmp->rows) / (float)height;
    info.isColor = isColorGlyph;
    glyphs[key] = info;
    currentX += bmp->width + 1;
    if (bmp->rows > maxRowHeight) maxRowHeight = bmp->rows;
    return true;
}
int getFontIndexForChar(Engine* engine, uint32_t cp, int prevFontIndex) {
    if (engine->fallbackFaces.empty()) return -1;
    if (cp == 0x200D || (cp >= 0xFE00 && cp <= 0xFE0F)) return prevFontIndex;
    for (int i = 0; i < engine->fallbackFaces.size(); ++i) {
        if (FT_Get_Char_Index(engine->fallbackFaces[i], cp) != 0) return i;
    }
    return 0;
}
void ensureLineShaped(Engine* engine, int lineIdx);
void ensureLineWrapped(Engine* engine, int lineIdx);
void rebuildLineStarts(Engine* engine);
void ensureCaretVisible(Engine* engine);
float getXFromPos(Engine* engine, size_t pos);
void updateTitleBarIfNeeded(Engine* engine);
void stopAsyncParsing(Engine* engine);
void startAsyncLineParsing(Engine* engine, const char* buffer, size_t size);
void pollAsyncParsing(Engine* engine);

float getEditorWinW(Engine* engine) {
    if (engine->editorWidthOverride > 0.0f) return engine->editorWidthOverride;
    if (engine->app && engine->app->window != nullptr) {
        return std::max(100.0f, (float)ANativeWindow_getWidth(engine->app->window) - engine->rightMargin);
    }
    return std::max(100.0f, 1080.0f - engine->rightMargin);
}

float getEditorVisibleH(Engine* engine) {
    float winH = 2000.0f;
    if (engine->app && engine->app->window != nullptr) {
        winH = (float)ANativeWindow_getHeight(engine->app->window);
    }
    if (engine->editorHeightOverride > 0.0f) {
        return std::min(winH - engine->bottomInset, engine->editorHeightOverride);
    }
    float visibleH = winH - engine->bottomInset;
    if (visibleH < winH * 0.3f) visibleH = winH * 0.5f;
    return visibleH;
}

void loadSyntaxForEngine(Engine* engine, const std::string& pathOrName) {
    if (!engine) return;
    if (!engine->manualLanguageOverride) {
        engine->currentFileExt = extractSyntaxExtensionFromPath(pathOrName);
    }
    loadSyntaxDefForExtension(engine->currentFileExt, engine->isDarkMode, engine->currentSyntax);
    engine->commentStateCache.clear();
    engine->syntaxEpoch++;
}

int checkInBlockComment(Engine* engine, int targetLine) {
    if (!engine || !engine->currentSyntax.active ||
        (engine->currentSyntax.blockCommentStart.empty() && engine->currentSyntax.commentBlockStart.empty()) ||
        (engine->currentSyntax.blockCommentEnd.empty() && engine->currentSyntax.commentBlockEnd.empty()) ||
        targetLine <= 0) {
        return 0;
    }
    if ((int)engine->commentStateCache.size() <= targetLine) {
        int startLine = (int)engine->commentStateCache.size();
        if (startLine == 0) {
            engine->commentStateCache.push_back(0);
            startLine = 1;
        }
        int state = engine->commentStateCache[startLine - 1];
        std::string lineStr;
        for (int li = startLine; li <= targetLine && li <= (int)engine->lineStarts.size(); ++li) {
            int prevLi = li - 1;
            size_t s = engine->lineStarts[prevLi];
            size_t e = (prevLi + 1 < (int)engine->lineStarts.size()) ? engine->lineStarts[prevLi + 1] : engine->pt.length();
            engine->pt.getRange(s, e - s, lineStr);
            state = scanBlockCommentState(lineStr, engine->currentSyntax, state);
            engine->commentStateCache.push_back(state);
        }
    }
    if (targetLine >= (int)engine->commentStateCache.size()) return 0;
    return engine->commentStateCache[targetLine];
}

void notifyPreviewUpdateIfNeeded(Engine* engine) {
    if (!engine || !engine->app || !engine->app->activity || !engine->app->activity->vm) return;
    JniEnvScope scope(engine->app->activity->vm);
    JNIEnv* env = scope.env;
    if (!env) return;
    jclass clazz = env->GetObjectClass(engine->app->activity->clazz);
    if (!clazz) return;
    jmethodID mid = env->GetMethodID(clazz, "onNativeTextChanged", "()V");
    if (mid) {
        env->CallVoidMethod(engine->app->activity->clazz, mid);
    }
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }
    env->DeleteLocalRef(clazz);
}

void applyBatchToEmmetTabstops(Engine* engine, const EditBatch& batch) {
    if (!engine || !engine->activeEmmetSession.active) return;
    for (const auto& op : batch.ops) {
        if (op.pos < engine->activeEmmetSession.baseOffset) {
            engine->activeEmmetSession.active = false;
            return;
        }
        size_t relPos = op.pos - engine->activeEmmetSession.baseOffset;
        ptrdiff_t delta = (op.type == EditOp::Insert) ? (ptrdiff_t)op.text.size() : -(ptrdiff_t)op.text.size();
        for (auto& g : engine->activeEmmetSession.groups) {
            for (auto& r : g.ranges) {
                if (op.type == EditOp::Insert) {
                    if (relPos < r.first) {
                        r.first += delta;
                        r.second += delta;
                    } else if (relPos >= r.first && relPos <= r.second) {
                        r.second += delta;
                    }
                } else {
                    size_t eraseEnd = relPos + op.text.size();
                    if (eraseEnd <= r.first) {
                        r.first += delta;
                        r.second += delta;
                    } else if (relPos >= r.first && eraseEnd <= r.second) {
                        r.second += delta;
                    }
                }
            }
        }
    }
}

static inline size_t getUndoCurrentIndex(const Engine* engine) {
    return engine ? engine->undo.undoStack.size() : 0;
}
void updateDirtyFlag(Engine* engine) {
    if (!engine) return;
    bool wasDirty = engine->isDirty;
    engine->isDirty = (engine->savedUndoUnreachable || getUndoCurrentIndex(engine) != engine->savedUndoIndex);
    if (wasDirty != engine->isDirty) {
        updateTitleBarIfNeeded(engine);
    }
}
void pushUndoBatch(Engine* engine, const EditBatch& batch) {
    if (!engine) return;
    if (getUndoCurrentIndex(engine) < engine->savedUndoIndex) {
        engine->savedUndoUnreachable = true;
    }
    engine->undo.push(batch);
    updateDirtyFlag(engine);
}
void performNewDocument(Engine* engine) {
    if (!engine) return;
    stopAsyncParsing(engine);
    engine->fileMap.close();
    engine->convertedFileBuffer.clear();
    engine->pt.initEmpty();
    engine->currentFilePath.clear();
    engine->displayFileName.clear();
    engine->undo.undoStack.clear();
    engine->undo.redoStack.clear();
    engine->savedUndoIndex = 0;
    engine->savedUndoUnreachable = false;
    engine->lastSaveWasEncodingError = false;
    engine->isDirty = false;
    engine->cursors.clear();
    engine->cursors.push_back({0, 0, 0.0f});
    engine->vScrollPos = 0;
    engine->hScrollPos = 0;
    engine->scrollX = 0.0f;
    engine->scrollY = 0.0f;
    engine->lineCaches.clear();
    engine->commentStateCache.clear();
    engine->activeEmmetSession.clear();
    engine->isRectSelecting = false;
    engine->isFlinging = false;
    engine->velocityX = 0.0f;
    engine->velocityY = 0.0f;
    engine->isDragging = false;
    engine->isSelecting = false;
    engine->isSelectingGutter = false;
    engine->isDraggingSelection = false;
    engine->imeComp.clear();
    engine->newlineStr = "\n";
    engine->currentEncoding = ENC_UTF8_NOBOM;
    engine->currentCharset = "UTF-8";
    engine->editEpoch++;
    engine->previewNonce = generateRandomHexNonce();
    engine->manualLanguageOverride = false;
    loadSyntaxForEngine(engine, "");
    updateTitleBarIfNeeded(engine);
    notifyPreviewUpdateIfNeeded(engine);
}
using MiuCore::unescapeReplaceString;
using MiuCore::preprocessRegexQuery;
using MiuCore::adjustCaretGroupReferences;
inline std::string UnescapeString(const std::string& s, const std::string& newline) {
    return MiuCore::unescapeReplaceString(s, newline);
}
const std::regex* getCompiledSearchRegex(Engine* engine, const std::string& rawQuery, bool matchCase) {
    if (!engine || rawQuery.empty()) return nullptr;
    if (engine->cachedSearchRegexQuery == rawQuery && engine->cachedSearchRegexMatchCase == matchCase) {
        return engine->cachedSearchRegexValid ? &engine->cachedSearchRegex : nullptr;
    }
    engine->cachedSearchRegexQuery = rawQuery;
    engine->cachedSearchRegexMatchCase = matchCase;
    engine->cachedSearchRegexValid = false;
    engine->cachedRegexInfo = MiuCore::RegexPreprocessInfo{};
    if (!MiuCore::isSafeUserRegex(rawQuery)) return nullptr;
    MiuCore::RegexPreprocessInfo info = MiuCore::preprocessRegexEx(rawQuery);
    if (info.pattern.size() > 32768) return nullptr;
    try {
        std::regex_constants::syntax_option_type flags = std::regex_constants::ECMAScript;
        if (!matchCase) flags |= std::regex_constants::icase;
        engine->cachedSearchRegex = std::regex(info.pattern, flags);
        engine->cachedRegexInfo = std::move(info);
        engine->cachedSearchRegexValid = true;
        return &engine->cachedSearchRegex;
    } catch (...) {
        return nullptr;
    }
}
size_t findText(Engine* engine, size_t startPos, const std::string& query, bool forward, bool matchCase, bool wholeWord, bool isRegex, size_t* outLen) {
    if (query.empty()) return std::string::npos;
    size_t len = engine->pt.length();
    if (len == 0 && !isRegex) return std::string::npos;
    if (isRegex) {
        const std::regex* rePtr = getCompiledSearchRegex(engine, query, matchCase);
        if (!rePtr) return std::string::npos;
        const std::regex& re = *rePtr;
        const auto& reInfo = engine->cachedRegexInfo;
        std::string fullText = engine->pt.getRange(0, len);
        try {
            std::smatch m;
            size_t foundPos = std::string::npos;
            size_t foundLen = 0;
            bool endsWithDollar = reInfo.endsWithDollar;
            auto validateRegexCandidate = [&](size_t mPos, size_t mLen, size_t aLen, bool matchedBolGrp, size_t& outCPos, size_t& outCLen) noexcept -> bool {
                if (matchedBolGrp && aLen == 1 && mPos < fullText.size() && fullText[mPos] == '\r' &&
                    mPos + 1 < fullText.size() && fullText[mPos + 1] == '\n') {
                    return false;
                }
                outCPos = mPos + aLen;
                outCLen = mLen - aLen;
                if (!MiuCore::isUtf8CharBoundary(fullText, mPos) || !MiuCore::isUtf8CharBoundary(fullText, outCPos)) {
                    return false;
                }
                if (endsWithDollar) {
                    bool isAtLineEnd = false;
                    size_t checkPos = outCPos + outCLen;
                    if (checkPos >= fullText.size()) {
                        isAtLineEnd = true;
                    } else {
                        char c = fullText[checkPos];
                        if (c == '\r' || c == '\n') {
                            isAtLineEnd = true;
                            if (outCLen == 0 && c == '\n' && checkPos > 0 && fullText[checkPos - 1] == '\r') {
                                isAtLineEnd = false;
                            }
                        }
                    }
                    if (!isAtLineEnd) return false;
                    if (outCPos > 0 && outCPos < fullText.size() &&
                        fullText[outCPos] == '\n' && fullText[outCPos - 1] == '\r') {
                        return false;
                    }
                }
                if (matchedBolGrp && endsWithDollar && outCLen == 0 && outCPos == fullText.size() && !fullText.empty()) {
                    char prev = fullText[outCPos - 1];
                    if (prev != '\r' && prev != '\n') return false;
                }
                return true;
            };
            auto advanceRegexSearch = [&](std::string::const_iterator& it, size_t& curIdx, std::regex_constants::match_flag_type& fl,
                                          size_t mRelPos, size_t mPos, size_t mLen, bool matchedBolGrp) noexcept -> bool {
                size_t step = mLen;
                if (step == 0) {
                    bool isBolCaret = (matchedBolGrp && !(fl & std::regex_constants::match_not_bol));
                    if (isBolCaret) step = 0;
                    else step = MiuCore::utf8CharLenAt(fullText, mPos);
                }
                if (step == 0 && (fl & std::regex_constants::match_not_bol)) {
                    step = MiuCore::utf8CharLenAt(fullText, mPos);
                }
                size_t dist = (size_t)std::distance(it, fullText.cend());
                size_t advance = mRelPos + step;
                if (advance > dist) return false;
                if (advance == 0) {
                    fl |= std::regex_constants::match_not_bol;
                } else {
                    std::advance(it, advance);
                    curIdx += advance;
                    if (curIdx > 0) fl |= std::regex_constants::match_prev_avail;
                    bool atBol = (curIdx == 0) ||
                                 (fullText[curIdx - 1] == '\n') ||
                                 (fullText[curIdx - 1] == '\r' && (curIdx >= fullText.size() || fullText[curIdx] != '\n'));
                    if (!atBol) fl |= std::regex_constants::match_not_bol;
                    else fl &= ~std::regex_constants::match_not_bol;
                }
                return true;
            };
            if (forward) {
                if (startPos > fullText.size()) startPos = 0;
                auto searchForwardFrom = [&](size_t minContentPos, size_t initIdx, std::regex_constants::match_flag_type initFlags) -> bool {
                    size_t searchStartIdx = initIdx;
                    std::regex_constants::match_flag_type searchFlags = initFlags;
                    std::string::const_iterator searchStartIter = fullText.cbegin() + searchStartIdx;
                    while (std::regex_search(searchStartIter, fullText.cend(), m, re, searchFlags)) {
                        size_t currentMatchPos = searchStartIdx + (size_t)m.position();
                        size_t currentMatchLen = (size_t)m.length();
                        bool matchedBolGrp = false;
                        size_t anchorLen = MiuCore::computeMatchAnchorLen(m, reInfo, &matchedBolGrp);
                        size_t contentPos = 0, contentLen = 0;
                        if (validateRegexCandidate(currentMatchPos, currentMatchLen, anchorLen, matchedBolGrp, contentPos, contentLen) &&
                            contentPos >= minContentPos) {
                            foundPos = contentPos;
                            foundLen = contentLen;
                            return true;
                        }
                        if (!advanceRegexSearch(searchStartIter, searchStartIdx, searchFlags, (size_t)m.position(), currentMatchPos, currentMatchLen, matchedBolGrp)) {
                            break;
                        }
                    }
                    return false;
                };
                size_t initIdx = startPos;
                std::regex_constants::match_flag_type initFlags = std::regex_constants::match_default;
                if (initIdx > 0) {
                    initFlags |= std::regex_constants::match_not_bol;
                    char prevChar = fullText[initIdx - 1];
                    if (prevChar == '\n') {
                        initIdx--;
                        if (initIdx > 0 && fullText[initIdx - 1] == '\r') {
                            initIdx--;
                        }
                    } else if (prevChar == '\r') {
                        initIdx--;
                    }
                    if (initIdx > 0) {
                        initFlags |= std::regex_constants::match_prev_avail;
                    }
                }
                if (!searchForwardFrom(startPos, initIdx, initFlags) && startPos > 0) {
                    searchForwardFrom(0, 0, std::regex_constants::match_default);
                }
            } else {
                size_t bestPos = std::string::npos;
                size_t bestLen = 0;
                size_t limit = (startPos == 0) ? (len + 1) : startPos;
                size_t searchStartIdx = 0;
                std::regex_constants::match_flag_type searchFlags = std::regex_constants::match_default;
                std::string::const_iterator searchStartIter = fullText.cbegin();
                while (std::regex_search(searchStartIter, fullText.cend(), m, re, searchFlags)) {
                    size_t mPos = searchStartIdx + (size_t)m.position();
                    size_t mLen = (size_t)m.length();
                    bool matchedBolGrp = false;
                    size_t aLen = MiuCore::computeMatchAnchorLen(m, reInfo, &matchedBolGrp);
                    size_t contentStart = 0, contentLen = 0;
                    if (validateRegexCandidate(mPos, mLen, aLen, matchedBolGrp, contentStart, contentLen) &&
                        contentStart < limit) {
                        bestPos = contentStart;
                        bestLen = contentLen;
                    }
                    if (!advanceRegexSearch(searchStartIter, searchStartIdx, searchFlags, (size_t)m.position(), mPos, mLen, matchedBolGrp)) {
                        break;
                    }
                }
                foundPos = bestPos;
                foundLen = bestLen;
            }
            if (foundPos != std::string::npos) {
                if (outLen) *outLen = foundLen;
                return foundPos;
            }
        } catch (...) { return std::string::npos; }
        return std::string::npos;
    }
    if (outLen) *outLen = query.length();
    return MiuCore::findSubstringFast(engine->pt, startPos, query, forward, matchCase, wholeWord, outLen);
}
void findNextCommand(Engine* engine, bool forward) {
    if (!engine || engine->searchQuery.empty()) return;
    size_t currentCursorPos = forward ? (engine->cursors.empty() ? 0 : engine->cursors.back().end()) : (engine->cursors.empty() ? 0 : engine->cursors.back().start());
    size_t searchStart = currentCursorPos;
    bool hasWrapped = false;
    size_t docLen = engine->pt.length();
    while (true) {
        size_t matchLen = 0;
        size_t pos = findText(engine, searchStart, engine->searchQuery, forward, engine->searchMatchCase, engine->searchWholeWord, engine->searchRegex, &matchLen);
        if (pos == std::string::npos) {
            if (!forward && !hasWrapped && searchStart > 0) {
                searchStart = 0;
                hasWrapped = true;
                continue;
            }
            return;
        }
        size_t matchEnd = pos + matchLen;
        if (forward && !hasWrapped && docLen > 0 && pos >= searchStart && matchEnd <= currentCursorPos) {
            if (searchStart >= docLen) {
                searchStart = 0;
                hasWrapped = true;
                continue;
            }
            size_t nextStart = searchStart + MiuCore::utf8CharLenAt(engine->pt, searchStart);
            if (searchStart + 1 < docLen && engine->pt.charAt(searchStart) == '\r' && engine->pt.charAt(searchStart + 1) == '\n') {
                nextStart = searchStart + 2;
            }
            if (nextStart > docLen) {
                searchStart = 0;
                hasWrapped = true;
            } else {
                searchStart = nextStart;
            }
            continue;
        }
        engine->cursors.clear();
        engine->cursors.push_back({ matchEnd, pos, getXFromPos(engine, matchEnd) });
        ensureCaretVisible(engine);
        return;
    }
}
void replaceNextCommand(Engine* engine) {
    if (!engine || engine->cursors.empty() || engine->searchQuery.empty()) return;
    Cursor& c = engine->cursors.back();
    size_t docLen = engine->pt.length();
    size_t start = std::min(c.start(), docLen);
    size_t end = std::min(c.end(), docLen);
    size_t len = end - start;
    if (len == 0 && !engine->searchRegex) {
        findNextCommand(engine, true);
        return;
    }
    std::string selText = (len > 0) ? engine->pt.getRange(start, len) : std::string();
    bool match = false;
    std::string replacement = UnescapeString(engine->replaceQuery, engine->newlineStr);
    if (engine->searchRegex) {
        const std::regex* rePtr = getCompiledSearchRegex(engine, engine->searchQuery, engine->searchMatchCase);
        if (!rePtr) return;
        const std::regex& re = *rePtr;
        const auto& reInfo = engine->cachedRegexInfo;
        std::string fullText = engine->pt.getRange(0, docLen);
        try {
            std::smatch m;
            bool atBol = (start == 0) ||
                         (fullText[start - 1] == '\n') ||
                         (fullText[start - 1] == '\r' && (start >= fullText.size() || fullText[start] != '\n'));
            std::regex_constants::match_flag_type flags = std::regex_constants::match_continuous;
            if (start > 0) flags |= std::regex_constants::match_prev_avail;
            if (!atBol) flags |= std::regex_constants::match_not_bol;
            if (MiuCore::isUtf8CharBoundary(fullText, start) &&
                std::regex_search(fullText.cbegin() + start, fullText.cend(), m, re, flags)) {
                bool matchedBolGrp = false;
                size_t anchorLen = MiuCore::computeMatchAnchorLen(m, reInfo, &matchedBolGrp);
                size_t contentPos = start + anchorLen;
                size_t contentLen = (size_t)m.length() - anchorLen;
                bool isValid = (anchorLen == 0 && contentPos == start && contentLen == len);
                if (isValid && reInfo.endsWithDollar) {
                    bool isAtLineEnd = false;
                    size_t checkPos = contentPos + contentLen;
                    if (checkPos >= fullText.size()) {
                        isAtLineEnd = true;
                    } else {
                        char ch = fullText[checkPos];
                        if (ch == '\r' || ch == '\n') {
                            isAtLineEnd = true;
                            if (contentLen == 0 && ch == '\n' && checkPos > 0 && fullText[checkPos - 1] == '\r') {
                                isAtLineEnd = false;
                            }
                        }
                    }
                    if (!isAtLineEnd) isValid = false;
                    if (isValid && contentPos > 0 && contentPos < fullText.size() &&
                        fullText[contentPos] == '\n' && fullText[contentPos - 1] == '\r') {
                        isValid = false;
                    }
                }
                if (isValid && matchedBolGrp && reInfo.endsWithDollar && contentLen == 0 &&
                    contentPos == fullText.size() && !fullText.empty()) {
                    char prev = fullText[contentPos - 1];
                    if (prev != '\r' && prev != '\n') isValid = false;
                }
                if (isValid) {
                    match = true;
                    replacement = MiuCore::formatRegexReplacement(m, fullText, contentPos, contentLen, replacement, reInfo);
                }
            }
        } catch (...) {}
    } else {
        if (len == engine->searchQuery.size()) {
            match = true;
            for (size_t i = 0; i < len; ++i) {
                char c1 = selText[i];
                char c2 = engine->searchQuery[i];
                if (!engine->searchMatchCase) {
                    if (c1 >= 'A' && c1 <= 'Z') c1 = (char)(c1 + ('a' - 'A'));
                    if (c2 >= 'A' && c2 <= 'Z') c2 = (char)(c2 + ('a' - 'A'));
                }
                if (c1 != c2) { match = false; break; }
            }
            if (match && engine->searchWholeWord) {
                if (!MiuCore::isWordBoundaryBefore(engine->pt, start) ||
                    !MiuCore::isWordBoundaryAfter(engine->pt, start + len)) {
                    match = false;
                }
            }
        }
    }
    if (!match) {
        findNextCommand(engine, true);
        return;
    }
    if (len > 0 || !replacement.empty()) {
        EditBatch batch;
        batch.beforeCursors = engine->cursors;
        if (len > 0) {
            engine->pt.erase(start, len);
            batch.ops.push_back({ EditOp::Erase, start, selText });
        }
        if (!replacement.empty()) {
            engine->pt.insert(start, replacement);
            batch.ops.push_back({ EditOp::Insert, start, replacement });
        }
        rebuildLineStarts(engine);
        engine->cursors.clear();
        size_t newEnd = start + replacement.size();
        engine->cursors.push_back({ newEnd, start, getXFromPos(engine, newEnd) });
        batch.afterCursors = engine->cursors;
        applyBatchToEmmetTabstops(engine, batch);
        ensureCaretVisible(engine);
        pushUndoBatch(engine, batch);
        notifyPreviewUpdateIfNeeded(engine);
    }
    findNextCommand(engine, true);
}
int replaceAllCommand(Engine* engine) {
    if (engine->searchQuery.empty()) return 0;
    struct Match { size_t start; size_t len; std::string replacementText; };
    std::vector<Match> matches;
    size_t docLen = engine->pt.length();
    std::string fullText = engine->pt.getRange(0, docLen);
    if (engine->searchRegex) {
        const std::regex* rePtr = getCompiledSearchRegex(engine, engine->searchQuery, engine->searchMatchCase);
        if (!rePtr) return 0;
        const std::regex& re = *rePtr;
        const auto& reInfo = engine->cachedRegexInfo;
        try {
            bool endsWithDollar = reInfo.endsWithDollar;
            std::string rawFmt = UnescapeString(engine->replaceQuery, engine->newlineStr);
            auto searchStart = fullText.cbegin();
            std::smatch m;
            size_t currentOffset = 0;
            std::regex_constants::match_flag_type flags = std::regex_constants::match_default;
            while (std::regex_search(searchStart, fullText.cend(), m, re, flags)) {
                size_t matchPos = currentOffset + (size_t)m.position();
                size_t matchLen = (size_t)m.length();
                bool matchedBolGrp = false;
                size_t anchorLen = MiuCore::computeMatchAnchorLen(m, reInfo, &matchedBolGrp);
                size_t contentPos = matchPos + anchorLen;
                size_t contentLen = matchLen - anchorLen;
                bool shouldHighlight = true;
                if (matchedBolGrp && anchorLen == 1 && matchPos < fullText.size() && fullText[matchPos] == '\r' &&
                    matchPos + 1 < fullText.size() && fullText[matchPos + 1] == '\n') {
                    shouldHighlight = false;
                }
                if (shouldHighlight && (!MiuCore::isUtf8CharBoundary(fullText, matchPos) || !MiuCore::isUtf8CharBoundary(fullText, contentPos))) {
                    shouldHighlight = false;
                }
                if (shouldHighlight && endsWithDollar) {
                    bool isAtLineEnd = false;
                    if (contentPos + contentLen >= fullText.size()) {
                        isAtLineEnd = true;
                    } else {
                        char c = fullText[contentPos + contentLen];
                        if (c == '\r' || c == '\n') {
                            isAtLineEnd = true;
                            if (contentLen == 0 && c == '\n' && contentPos + contentLen > 0 && fullText[contentPos + contentLen - 1] == '\r') {
                                isAtLineEnd = false;
                            }
                        }
                    }
                    if (!isAtLineEnd) shouldHighlight = false;
                    if (shouldHighlight && contentPos > 0 && contentPos < fullText.size()) {
                        if (fullText[contentPos] == '\n' && fullText[contentPos - 1] == '\r') {
                            shouldHighlight = false;
                        }
                    }
                }
                if (shouldHighlight && matchedBolGrp && endsWithDollar && contentLen == 0) {
                    if (contentPos == fullText.size() && !fullText.empty()) {
                        char prev = fullText[contentPos - 1];
                        if (prev != '\r' && prev != '\n') shouldHighlight = false;
                    }
                }
                if (shouldHighlight && !matches.empty()) {
                    const auto& last = matches.back();
                    if (contentPos < last.start + last.len ||
                        (last.start == contentPos && last.len == 0 && contentLen == 0)) {
                        shouldHighlight = false;
                    }
                }
                if (shouldHighlight) {
                    std::string rText = MiuCore::formatRegexReplacement(m, fullText, contentPos, contentLen, rawFmt, reInfo);
                    matches.push_back({ contentPos, contentLen, std::move(rText) });
                }
                size_t step = matchLen;
                if (step == 0) {
                    bool isBolCaret = (matchedBolGrp && !(flags & std::regex_constants::match_not_bol));
                    if (isBolCaret) step = 0;
                    else step = MiuCore::utf8CharLenAt(fullText, matchPos);
                }
                if (step == 0 && (flags & std::regex_constants::match_not_bol)) step = MiuCore::utf8CharLenAt(fullText, matchPos);
                size_t relativeAdvance = (size_t)m.position() + step;
                size_t remaining = (size_t)std::distance(searchStart, fullText.cend());
                if (relativeAdvance > remaining) break;
                if (relativeAdvance == 0) {
                    flags |= std::regex_constants::match_not_bol;
                } else {
                    std::advance(searchStart, relativeAdvance);
                    currentOffset += relativeAdvance;
                    if (currentOffset > 0) flags |= std::regex_constants::match_prev_avail;
                    bool atBol = (currentOffset == 0) ||
                                 (fullText[currentOffset - 1] == '\n') ||
                                 (fullText[currentOffset - 1] == '\r' && (currentOffset >= fullText.size() || fullText[currentOffset] != '\n'));
                    if (!atBol) flags |= std::regex_constants::match_not_bol;
                    else flags &= ~std::regex_constants::match_not_bol;
                }
            }
        } catch (...) { return 0; }
    } else {
        std::string rText = UnescapeString(engine->replaceQuery, engine->newlineStr);
        size_t qLen = engine->searchQuery.size();
        if (qLen > 0 && qLen <= docLen) {
            auto toLower = [](unsigned char c) -> unsigned char { return (c >= 'A' && c <= 'Z') ? (c + ('a' - 'A')) : c; };
            std::string qLower = engine->searchQuery;
            if (!engine->searchMatchCase) {
                for (char& ch : qLower) ch = (char)toLower((unsigned char)ch);
            }
            const char* textData = fullText.data();
            const char* qData = engine->searchMatchCase ? engine->searchQuery.data() : qLower.data();
            unsigned char qFirst = (unsigned char)qData[0];
            size_t maxStart = docLen - qLen;
            size_t pos = 0;
            while (pos <= maxStart) {
                bool match = false;
                if (engine->searchMatchCase) {
                    const void* found = std::memchr(textData + pos, qFirst, maxStart - pos + 1);
                    if (!found) break;
                    pos = (size_t)((const char*)found - textData);
                    match = (qLen == 1) || (std::memcmp(textData + pos + 1, qData + 1, qLen - 1) == 0);
                } else {
                    if (toLower((unsigned char)textData[pos]) == qFirst) {
                        match = true;
                        for (size_t i = 1; i < qLen; ++i) {
                            if (toLower((unsigned char)textData[pos + i]) != (unsigned char)qData[i]) {
                                match = false;
                                break;
                            }
                        }
                    }
                }
                if (match && engine->searchWholeWord) {
                    if (!MiuCore::isWordBoundaryBefore(fullText, pos) ||
                        !MiuCore::isWordBoundaryAfter(fullText, pos + qLen)) {
                        match = false;
                    }
                }
                if (match) {
                    matches.push_back({ pos, qLen, rText });
                    pos += qLen;
                } else {
                    pos++;
                }
            }
        }
    }
    if (matches.empty()) return 0;
    std::string newContent;
    newContent.reserve(fullText.size());
    size_t lastCopied = 0;
    size_t lastReplaceStart = 0;
    size_t lastReplaceEnd = 0;
    for (const auto& m : matches) {
        if (m.start > lastCopied) {
            newContent.append(fullText, lastCopied, m.start - lastCopied);
        }
        lastReplaceStart = newContent.size();
        newContent.append(m.replacementText);
        lastReplaceEnd = newContent.size();
        lastCopied = m.start + m.len;
    }
    if (lastCopied < fullText.size()) {
        newContent.append(fullText, lastCopied, fullText.size() - lastCopied);
    }
    EditBatch batch;
    batch.beforeCursors = engine->cursors;
    if (docLen > 0) {
        engine->pt.erase(0, docLen);
        batch.ops.push_back({ EditOp::Erase, 0, fullText });
    }
    if (!newContent.empty()) {
        engine->pt.insert(0, newContent);
        batch.ops.push_back({ EditOp::Insert, 0, newContent });
    }
    engine->cursors.clear();
    engine->cursors.push_back({ lastReplaceEnd, lastReplaceStart, getXFromPos(engine, lastReplaceEnd) });
    batch.afterCursors = engine->cursors;
    engine->activeEmmetSession.clear();
    rebuildLineStarts(engine);
    ensureCaretVisible(engine);
    pushUndoBatch(engine, batch);
    notifyPreviewUpdateIfNeeded(engine);
    return (int)matches.size();
}
static std::string MapCedEncodingToCharset(Encoding enc) {
    switch (enc) {
        case JAPANESE_SHIFT_JIS:
        case JAPANESE_CP932:
        case KDDI_SHIFT_JIS:
        case DOCOMO_SHIFT_JIS:
        case SOFTBANK_SHIFT_JIS:   return "Shift_JIS";
        case JAPANESE_EUC_JP:      return "EUC-JP";
        case JAPANESE_JIS:
        case KDDI_ISO_2022_JP:
        case SOFTBANK_ISO_2022_JP: return "ISO-2022-JP";
        case CHINESE_GB:
        case GBK:
        case CHINESE_EUC_CN:
        case HZ_GB_2312:
        case ISO_2022_CN:          return "GBK";
        case GB18030:              return "GB18030";
        case CHINESE_BIG5:
        case CHINESE_BIG5_CP950:
        case BIG5_HKSCS:           return "Big5";
        case CHINESE_EUC_DEC:
        case CHINESE_CNS:          return "x-EUC-TW";
        case KOREAN_EUC_KR:        return "EUC-KR";
        case ISO_2022_KR:          return "ISO-2022-KR";
        case RUSSIAN_CP1251:       return "windows-1251";
        case RUSSIAN_KOI8_R:       return "KOI8-R";
        case RUSSIAN_KOI8_RU:      return "KOI8-U";
        case ISO_8859_5:           return "ISO-8859-5";
        case RUSSIAN_CP866:        return "IBM866";
        case MSFT_CP1250:          return "windows-1250";
        case ISO_8859_2:           return "ISO-8859-2";
        case CZECH_CP852:          return "IBM852";
        case MSFT_CP1252:          return "windows-1252";
        case ISO_8859_1:           return "ISO-8859-1";
        case ISO_8859_15:          return "ISO-8859-15";
        case MACINTOSH_ROMAN:      return "x-MacRoman";
        case MSFT_CP1253:          return "windows-1253";
        case ISO_8859_7:           return "ISO-8859-7";
        case MSFT_CP1254:          return "windows-1254";
        case ISO_8859_9:           return "ISO-8859-9";
        case MSFT_CP1255:          return "windows-1255";
        case ISO_8859_8:
        case ISO_8859_8_I:
        case HEBREW_VISUAL:        return "ISO-8859-8";
        case MSFT_CP1256:          return "windows-1256";
        case ISO_8859_6:           return "ISO-8859-6";
        case MSFT_CP1257:          return "windows-1257";
        case ISO_8859_4:           return "ISO-8859-4";
        case ISO_8859_13:          return "ISO-8859-13";
        case MSFT_CP874:
        case ISO_8859_11:          return "x-windows-874";
        case ASCII_7BIT:
        default:                   return "UTF-8";
    }
}
using MiuCore::SanitizeUtf8;
static std::string DecodeUtf16BytesToUtf8(const char* data, size_t len, bool bigEndian) {
    return MiuCore::Utf16ToUtf8(data, len, bigEndian);
}
static std::string jstringToUtf8(JNIEnv* env, jstring jstr, bool* outOk = nullptr) {
    if (outOk) *outOk = true;
    if (!env || !jstr) {
        if (outOk && !env) *outOk = false;
        return "";
    }
    jsize len = env->GetStringLength(jstr);
    if (len <= 0) return "";
    std::string out;
    out.reserve((size_t)len);
    constexpr jsize kChunkSize = 4096;
    jchar buf[kChunkSize];
    uint16_t pendingHigh = 0;
    for (jsize offset = 0; offset < len; offset += kChunkSize) {
        jsize chunkLen = std::min(kChunkSize, len - offset);
        env->GetStringRegion(jstr, offset, chunkLen, buf);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            if (outOk) *outOk = false;
            return "";
        }
        for (jsize i = 0; i < chunkLen; ++i) {
            uint16_t u = (uint16_t)buf[i];
            uint32_t cp = 0;
            if (pendingHigh != 0) {
                if (u >= 0xDC00u && u <= 0xDFFFu) {
                    cp = 0x10000u + (((uint32_t)(pendingHigh - 0xD800u) << 10) | (uint32_t)(u - 0xDC00u));
                    pendingHigh = 0;
                } else {
                    out.append("\xEF\xBF\xBD", 3);
                    pendingHigh = 0;
                    if (u >= 0xD800u && u <= 0xDBFFu) {
                        pendingHigh = u;
                        continue;
                    } else if (u >= 0xDC00u && u <= 0xDFFFu) {
                        cp = 0xFFFDu;
                    } else {
                        cp = u;
                    }
                }
            } else if (u >= 0xD800u && u <= 0xDBFFu) {
                pendingHigh = u;
                continue;
            } else if (u >= 0xDC00u && u <= 0xDFFFu) {
                cp = 0xFFFDu;
            } else {
                cp = u;
            }
            if (cp == 0) {
                out.push_back(' ');
            } else if (cp <= 0x7Fu) {
                out.push_back((char)cp);
            } else if (cp <= 0x7FFu) {
                out.push_back((char)(0xC0u | ((cp >> 6) & 0x1Fu)));
                out.push_back((char)(0x80u | (cp & 0x3Fu)));
            } else if (cp <= 0xFFFFu) {
                out.push_back((char)(0xE0u | ((cp >> 12) & 0x0Fu)));
                out.push_back((char)(0x80u | ((cp >> 6) & 0x3Fu)));
                out.push_back((char)(0x80u | (cp & 0x3Fu)));
            } else {
                out.push_back((char)(0xF0u | ((cp >> 18) & 0x07u)));
                out.push_back((char)(0x80u | ((cp >> 12) & 0x3Fu)));
                out.push_back((char)(0x80u | ((cp >> 6) & 0x3Fu)));
                out.push_back((char)(0x80u | (cp & 0x3Fu)));
            }
        }
    }
    if (pendingHigh != 0) {
        out.append("\xEF\xBF\xBD", 3);
    }
    return out;
}
using MiuCore::IsValidUtf8;
static DetectResult DetectEncodingEx(const char* buf, size_t len) {
    DetectResult res = { ENC_UTF8_NOBOM, "UTF-8" };
    if (len >= 3 && (unsigned char)buf[0] == 0xEF && (unsigned char)buf[1] == 0xBB && (unsigned char)buf[2] == 0xBF) {
        res.type = ENC_UTF8_BOM; return res;
    }
    if (len >= 2) {
        if ((unsigned char)buf[0] == 0xFF && (unsigned char)buf[1] == 0xFE) { res.type = ENC_UTF16LE; res.charsetName = "UTF-16LE"; return res; }
        if ((unsigned char)buf[0] == 0xFE && (unsigned char)buf[1] == 0xFF) { res.type = ENC_UTF16BE; res.charsetName = "UTF-16BE"; return res; }
    }
    if (IsValidUtf8(buf, len)) {
        res.type = ENC_UTF8_NOBOM; return res;
    }
    int bomless16 = MiuCore::DetectBomlessUtf16(buf, len);
    if (bomless16 == 1) { res.type = ENC_UTF16LE; res.charsetName = "UTF-16LE"; return res; }
    if (bomless16 == 2) { res.type = ENC_UTF16BE; res.charsetName = "UTF-16BE"; return res; }
    const char* sampleBuf = buf;
    size_t ced_len = len;
    MiuCore::SelectCedSampleWindow(buf, len, sampleBuf, ced_len);
    int bytes_consumed = 0;
    bool is_reliable = false;
    Encoding ced_enc = CompactEncDet::DetectEncoding(
            sampleBuf, static_cast<int>(ced_len),
            nullptr, nullptr, nullptr,
            UNKNOWN_ENCODING,
            UNKNOWN_LANGUAGE,
            CompactEncDet::WEB_CORPUS,
            false,
            &bytes_consumed,
            &is_reliable
    );
    if (ced_enc == UTF16LE) { res.type = ENC_UTF16LE; res.charsetName = "UTF-16LE"; return res; }
    if (ced_enc == UTF16BE) { res.type = ENC_UTF16BE; res.charsetName = "UTF-16BE"; return res; }
    res.type = ENC_LOCAL;
    res.charsetName = MapCedEncodingToCharset(ced_enc);
    return res;
}
static std::string ConvertToUtf8(JNIEnv* env, const char* data, size_t len, const std::string& charsetName, bool* outOk = nullptr) {
    if (outOk) *outOk = true;
    if (len == 0 || !data) return "";
    if (!env || len > (size_t)INT_MAX) {
        if (outOk) *outOk = false;
        return "";
    }
    jbyteArray bytes = env->NewByteArray((jsize)len);
    if (!bytes || env->ExceptionCheck()) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        if (outOk) *outOk = false;
        return "";
    }
    env->SetByteArrayRegion(bytes, 0, (jsize)len, (const jbyte*)data);
    jstring charset = env->NewStringUTF(charsetName.c_str());
    jclass stringClass = env->FindClass("java/lang/String");
    if (!charset || !stringClass || env->ExceptionCheck()) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        if (bytes) env->DeleteLocalRef(bytes);
        if (charset) env->DeleteLocalRef(charset);
        if (stringClass) env->DeleteLocalRef(stringClass);
        if (outOk) *outOk = false;
        return "";
    }
    jmethodID ctor = env->GetMethodID(stringClass, "<init>", "([BLjava/lang/String;)V");
    if (!ctor || env->ExceptionCheck()) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteLocalRef(bytes);
        env->DeleteLocalRef(charset);
        env->DeleteLocalRef(stringClass);
        if (outOk) *outOk = false;
        return "";
    }
    jstring jstr = (jstring)env->NewObject(stringClass, ctor, bytes, charset);
    if (!jstr || env->ExceptionCheck()) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteLocalRef(bytes);
        env->DeleteLocalRef(charset);
        env->DeleteLocalRef(stringClass);
        if (outOk) *outOk = false;
        return "";
    }
    bool utf8Ok = true;
    std::string result = jstringToUtf8(env, jstr, &utf8Ok);
    env->DeleteLocalRef(bytes);
    env->DeleteLocalRef(charset);
    env->DeleteLocalRef(jstr);
    env->DeleteLocalRef(stringClass);
    if (!utf8Ok) {
        if (outOk) *outOk = false;
        return "";
    }
    return SanitizeUtf8(result);
}
bool openDocumentFromFile(Engine* engine, const std::string& path, JNIEnv* env) {
    if (!engine) return false;
    MappedFile newMap;
    if (!newMap.open(path.c_str())) return false;
    const char* ptr = newMap.ptr;
    size_t size = newMap.size;
    MiuEncoding newEncoding = ENC_UTF8_NOBOM;
    std::string newCharset = "UTF-8";
    std::string contentUtf8;
    bool useMappedDirectly = false;
    if (size > 0) {
        DetectResult encRes = DetectEncodingEx(ptr, size);
        newEncoding = encRes.type;
        newCharset = encRes.charsetName;
        if (newEncoding == ENC_UTF8_NOBOM) {
            if (size <= 16 * 1024 * 1024) {
                contentUtf8.assign(ptr, size);
                newMap.close();
            } else {
                useMappedDirectly = true;
            }
        } else {
            switch (newEncoding) {
                case ENC_UTF8_BOM:
                    contentUtf8 = SanitizeUtf8(std::string(ptr + 3, size - 3));
                    break;
                case ENC_UTF16LE:
                    contentUtf8 = DecodeUtf16BytesToUtf8(ptr, size, false);
                    break;
                case ENC_UTF16BE:
                    contentUtf8 = DecodeUtf16BytesToUtf8(ptr, size, true);
                    break;
                case ENC_LOCAL: {
                    bool convOk = true;
                    contentUtf8 = ConvertToUtf8(env, ptr, size, newCharset, &convOk);
                    if (!convOk) {
                        newMap.close();
                        return false;
                    }
                    break;
                }
                default:
                    contentUtf8 = SanitizeUtf8(std::string(ptr, size));
                    break;
            }
            newMap.close();
        }
    } else {
        newMap.close();
    }
    stopAsyncParsing(engine);
    engine->fileMap.close();
    engine->convertedFileBuffer.clear();
    engine->pt.initEmpty();
    engine->currentEncoding = newEncoding;
    engine->currentCharset = std::move(newCharset);
    if (size == 0) {
        engine->newlineStr = "\n";
    } else if (useMappedDirectly) {
        engine->fileMap.fd = newMap.fd;
        engine->fileMap.ptr = newMap.ptr;
        engine->fileMap.size = newMap.size;
        newMap.fd = -1;
        newMap.ptr = nullptr;
        newMap.size = 0;
        engine->pt.initFromFile(engine->fileMap.ptr, engine->fileMap.size);
        engine->newlineStr = MiuCore::DetectLineEnding(engine->pt.origPtr, engine->pt.origSize, "\n");
    } else {
        engine->convertedFileBuffer = std::move(contentUtf8);
        engine->pt.initFromFile(engine->convertedFileBuffer.data(), engine->convertedFileBuffer.size());
        engine->newlineStr = MiuCore::DetectLineEnding(engine->pt.origPtr, engine->pt.origSize, "\n");
    }
    engine->currentFilePath = path;
    engine->displayFileName.clear();
    engine->undo.undoStack.clear();
    engine->undo.redoStack.clear();
    engine->savedUndoIndex = 0;
    engine->savedUndoUnreachable = false;
    engine->lastSaveWasEncodingError = false;
    engine->isDirty = false;
    engine->cursors.clear();
    engine->cursors.push_back({0, 0, 0.0f});
    engine->vScrollPos = 0;
    engine->hScrollPos = 0;
    engine->scrollX = 0.0f;
    engine->scrollY = 0.0f;
    engine->lineCaches.clear();
    engine->commentStateCache.clear();
    engine->activeEmmetSession.clear();
    engine->isRectSelecting = false;
    engine->isFlinging = false;
    engine->velocityX = 0.0f;
    engine->velocityY = 0.0f;
    engine->isDragging = false;
    engine->isSelecting = false;
    engine->isSelectingGutter = false;
    engine->isDraggingSelection = false;
    engine->imeComp.clear();
    engine->editEpoch++;
    engine->previewNonce = generateRandomHexNonce();
    engine->manualLanguageOverride = false;
    loadSyntaxForEngine(engine, engine->displayFileName.empty() ? path : engine->displayFileName);
    updateTitleBarIfNeeded(engine);
    if (engine->pt.origPtr && engine->pt.origSize > 0) {
        startAsyncLineParsing(engine, engine->pt.origPtr, engine->pt.origSize);
    } else {
        rebuildLineStarts(engine);
    }
    notifyPreviewUpdateIfNeeded(engine);
    return true;
}
void updateThemeColors(Engine* engine) {
    if (!engine || !engine->app || !engine->app->activity || !engine->app->activity->vm) return;
    JniEnvScope scope(engine->app->activity->vm);
    JNIEnv* env = scope.env;
    if (!env) return;
    int32_t uiMode = AConfiguration_getUiModeNight(engine->app->config);
    if (engine->forceTheme == 1) engine->isDarkMode = false;
    else if (engine->forceTheme == 2) engine->isDarkMode = true;
    else engine->isDarkMode = (uiMode == ACONFIGURATION_UI_MODE_NIGHT_YES);
    int isDarkInt = engine->isDarkMode ? 1 : 0;
    jclass activityClass = env->GetObjectClass(engine->app->activity->clazz);
    jmethodID getThemeColorMid = activityClass ? env->GetMethodID(activityClass, "getThemeColor", "(II)I") : nullptr;
    if (env->ExceptionCheck()) env->ExceptionClear();
    auto setEngineColor = [](float* target, int argb, float alphaOverride = -1.0f) {
        target[0] = ((argb >> 16) & 0xFF) / 255.0f;
        target[1] = ((argb >> 8) & 0xFF) / 255.0f;
        target[2] = (argb & 0xFF) / 255.0f;
        target[3] = (alphaOverride >= 0.0f) ? alphaOverride : (((argb >> 24) & 0xFF) / 255.0f);
    };
    if (getThemeColorMid) {
        int bgArgb         = env->CallIntMethod(engine->app->activity->clazz, getThemeColorMid, 0, isDarkInt);
        int textArgb       = env->CallIntMethod(engine->app->activity->clazz, getThemeColorMid, 1, isDarkInt);
        int gutterBgArgb   = env->CallIntMethod(engine->app->activity->clazz, getThemeColorMid, 2, isDarkInt);
        int gutterTextArgb = env->CallIntMethod(engine->app->activity->clazz, getThemeColorMid, 3, isDarkInt);
        int accentArgb     = env->CallIntMethod(engine->app->activity->clazz, getThemeColorMid, 4, isDarkInt);
        if (env->ExceptionCheck()) env->ExceptionClear();
        setEngineColor(engine->bgColor, bgArgb);
        setEngineColor(engine->textColor, textArgb);
        setEngineColor(engine->gutterBgColor, gutterBgArgb);
        setEngineColor(engine->gutterTextColor, gutterTextArgb);
        setEngineColor(engine->selColor, accentArgb, 0.45f);
        setEngineColor(engine->caretColor, accentArgb, 1.0f);
        setEngineColor(engine->autoHlColor, accentArgb, 0.20f);
    } else {
        if (engine->isDarkMode) {
            engine->bgColor[0] = 0.0f; engine->bgColor[1] = 0.0f; engine->bgColor[2] = 0.0f; engine->bgColor[3] = 1.0f;
            engine->textColor[0] = 0.95f; engine->textColor[1] = 0.95f; engine->textColor[2] = 0.95f; engine->textColor[3] = 1.0f;
            engine->gutterBgColor[0] = 0.0f; engine->gutterBgColor[1] = 0.0f; engine->gutterBgColor[2] = 0.0f; engine->gutterBgColor[3] = 1.0f;
            engine->gutterTextColor[0] = 0.45f; engine->gutterTextColor[1] = 0.45f; engine->gutterTextColor[2] = 0.45f; engine->gutterTextColor[3] = 1.0f;
            engine->selColor[0] = 0.15f; engine->selColor[1] = 0.35f; engine->selColor[2] = 0.60f; engine->selColor[3] = 0.6f;
            engine->caretColor[0] = 1.0f; engine->caretColor[1] = 1.0f; engine->caretColor[2] = 1.0f; engine->caretColor[3] = 1.0f;
            engine->autoHlColor[0] = 0.35f; engine->autoHlColor[1] = 0.35f; engine->autoHlColor[2] = 0.35f; engine->autoHlColor[3] = 0.5f;
        } else {
            engine->bgColor[0] = 1.0f; engine->bgColor[1] = 1.0f; engine->bgColor[2] = 1.0f; engine->bgColor[3] = 1.0f;
            engine->textColor[0] = 0.12f; engine->textColor[1] = 0.12f; engine->textColor[2] = 0.12f; engine->textColor[3] = 1.0f;
            engine->gutterBgColor[0] = 0.97f; engine->gutterBgColor[1] = 0.97f; engine->gutterBgColor[2] = 0.97f; engine->gutterBgColor[3] = 1.0f;
            engine->gutterTextColor[0] = 0.60f; engine->gutterTextColor[1] = 0.60f; engine->gutterTextColor[2] = 0.60f; engine->gutterTextColor[3] = 1.0f;
            engine->selColor[0] = 0.73f; engine->selColor[1] = 0.82f; engine->selColor[2] = 0.94f; engine->selColor[3] = 0.7f;
            engine->caretColor[0] = 0.0f; engine->caretColor[1] = 0.0f; engine->caretColor[2] = 0.0f; engine->caretColor[3] = 1.0f;
            engine->autoHlColor[0] = 0.85f; engine->autoHlColor[1] = 0.85f; engine->autoHlColor[2] = 0.85f; engine->autoHlColor[3] = 0.5f;
        }
    }
    loadSyntaxForEngine(engine, engine->displayFileName.empty() ? engine->currentFilePath : engine->displayFileName);
    if (activityClass) env->DeleteLocalRef(activityClass);
}
struct ImeEvent {
    enum Type { Commit, Composing, Delete, DeleteForward, DeleteSurroundingUtf16, FinishComposing } type;
    std::string text;
    int beforeLen = 0;
    int afterLen = 0;
};
using ImeAction = ImeEvent;
std::mutex g_imeMutex;
std::mutex g_engineMutex;
std::condition_variable g_engineReadyCv;
std::deque<ImeEvent> g_imeQueue;
std::atomic<bool> g_engineActive{false};
std::atomic<ALooper*> g_nativeLooper{nullptr};
std::atomic<int> g_pendingFrames{3};
Engine* g_engine = nullptr;

static inline void requestNativeRedraw(int frames = 2) {
    int prev = g_pendingFrames.load(std::memory_order_relaxed);
    while (prev < frames &&
           !g_pendingFrames.compare_exchange_weak(prev, frames, std::memory_order_release, std::memory_order_relaxed)) {
    }
    ALooper* lp = g_nativeLooper.load(std::memory_order_acquire);
    if (lp) {
        ALooper_wake(lp);
    }
}

static bool hasPendingImeEvents() {
    std::lock_guard<std::mutex> imeLock(g_imeMutex);
    return !g_imeQueue.empty();
}

static void enqueueImeEvent(ImeEvent&& ev) {
    {
        std::lock_guard<std::mutex> imeLock(g_imeMutex);
        g_imeQueue.push_back(std::move(ev));
    }
    requestNativeRedraw(2);
}

static void clearImeQueue() {
    std::lock_guard<std::mutex> imeLock(g_imeMutex);
    g_imeQueue.clear();
}

static Engine* waitEngineReady(std::unique_lock<std::mutex>& lock, JNIEnv* env = nullptr, jobject thiz = nullptr, int timeoutMs = 2000) {
    auto isReadyForCaller = [&]() -> bool {
        if (!g_engine || !g_engine->app || g_engine->app->destroyRequested != 0) return false;
        if (env && thiz && g_engine->app->activity && g_engine->app->activity->clazz) {
            return env->IsSameObject(g_engine->app->activity->clazz, thiz) == JNI_TRUE;
        }
        return true;
    };
    if (!isReadyForCaller()) {
        g_engineReadyCv.wait_for(lock, std::chrono::milliseconds(timeoutMs), isReadyForCaller);
    }
    Engine* ready = isReadyForCaller() ? g_engine : nullptr;
    if (ready) {
        requestNativeRedraw(2);
    }
    return ready;
}
void updateGutterWidth(Engine* engine) {
    int totalLines = (int)engine->lineStarts.size();
    if (totalLines == 0) totalLines = 1;
    if (engine->fallbackFaces.empty()) {
        engine->gutterWidth = engine->leftMargin + 100.0f;
        return;
    }
    std::string maxLineStr = std::to_string(totalLines);
    float width = 0.0f;
    float scale = engine->currentFontSize / 48.0f;
    for (char c : maxLineStr) {
        uint32_t cp = c;
        int fontIdx = getFontIndexForChar(engine, cp, 0);
        uint32_t glyphIdx = FT_Get_Char_Index(engine->fallbackFaces[fontIdx], cp);
        uint64_t key = ((uint64_t)fontIdx << 32) | glyphIdx;
        if (engine->atlas.glyphs.count(key) == 0 && !engine->fallbackFaces.empty()) {
            engine->atlas.loadGlyph(engine, fontIdx, glyphIdx);
        }
        if (engine->atlas.glyphs.count(key) > 0) {
            width += engine->atlas.glyphs[key].advance * scale;
        } else {
            width += engine->charWidth;
        }
    }
    engine->gutterWidth = engine->leftMargin + width + engine->charWidth * 1.0f;
}
void stopAsyncParsing(Engine* engine) {
    if (engine->isAsyncParsing || engine->asyncParseThread.joinable()) {
        engine->cancelParse = true;
        if (engine->asyncParseThread.joinable()) {
            engine->asyncParseThread.join();
        }
        engine->isAsyncParsing = false;
    }
    std::lock_guard<std::mutex> lock(engine->asyncParseMutex);
    engine->pendingLineChunks.clear();
}
void asyncParseWorker(Engine* engine, const char* buffer, size_t size, size_t startOffset, size_t startPos) {
    engine->isAsyncParsing = true;
    size_t currentPos = startPos;
    std::vector<size_t> localChunk;
    localChunk.reserve(10000);
    const char* ptr = buffer + startOffset;
    const char* end = buffer + size;
    while (ptr < end && !engine->cancelParse.load(std::memory_order_relaxed)) {
        char c = *ptr;
        if (c == '\n') {
            localChunk.push_back(currentPos + 1);
            ptr++; currentPos++;
        } else if (c == '\r') {
            size_t step = 1;
            if (ptr + 1 < end && *(ptr + 1) == '\n') step = 2;
            localChunk.push_back(currentPos + step);
            ptr += step; currentPos += step;
        } else {
            ptr++; currentPos++;
        }
        if (localChunk.size() >= 10000) {
            {
                std::lock_guard<std::mutex> lock(engine->asyncParseMutex);
                engine->pendingLineChunks.push_back(std::move(localChunk));
            }
            requestNativeRedraw(2);
            localChunk = std::vector<size_t>();
            localChunk.reserve(10000);
        }
    }
    if (!localChunk.empty() && !engine->cancelParse.load(std::memory_order_relaxed)) {
        std::lock_guard<std::mutex> lock(engine->asyncParseMutex);
        engine->pendingLineChunks.push_back(std::move(localChunk));
    }
    engine->isAsyncParsing = false;
    requestNativeRedraw(2);
}
void startAsyncLineParsing(Engine* engine, const char* buffer, size_t size) {
    stopAsyncParsing(engine);
    engine->lineStarts.clear();
    engine->lineStarts.push_back(0);
    size_t syncLimit = std::min(size, (size_t)(512 * 1024));
    size_t currentPos = 0;
    const char* ptr = buffer;
    const char* end = buffer + syncLimit;
    while (ptr < end) {
        char c = *ptr;
        if (c == '\n') {
            engine->lineStarts.push_back(currentPos + 1);
            ptr++; currentPos++;
        } else if (c == '\r') {
            size_t step = 1;
            if (ptr + 1 < (buffer + size) && *(ptr + 1) == '\n') step = 2;
            engine->lineStarts.push_back(currentPos + step);
            ptr += step; currentPos += step;
        } else {
            ptr++; currentPos++;
        }
    }
    updateGutterWidth(engine);
    engine->lineCaches.resize(engine->lineStarts.size());
    size_t actualOffset = ptr - buffer;
    if (actualOffset < size) {
        engine->cancelParse = false;
        engine->isAsyncParsing = true;
        engine->asyncParseThread = std::thread(asyncParseWorker, engine, buffer, size, actualOffset, currentPos);
    }
}
void pollAsyncParsing(Engine* engine) {
    std::lock_guard<std::mutex> lock(engine->asyncParseMutex);
    if (!engine->pendingLineChunks.empty()) {
        for (auto& chunk : engine->pendingLineChunks) {
            engine->lineStarts.insert(engine->lineStarts.end(),
                                      std::make_move_iterator(chunk.begin()),
                                      std::make_move_iterator(chunk.end()));
        }
        engine->pendingLineChunks.clear();
        updateGutterWidth(engine);
        engine->lineCaches.resize(engine->lineStarts.size());
    }
}
void rebuildLineStarts(Engine* engine) {
    stopAsyncParsing(engine);
    MiuCore::scanPieceTableLineStartsSIMD(engine->pt, engine->lineStarts);
    updateGutterWidth(engine);
    engine->lineCaches.clear();
    engine->lineCaches.resize(engine->lineStarts.size());
    engine->commentStateCache.clear();
    engine->editEpoch++;
}
static bool hasAnyNewlineChar(const std::string& s) {
    for (char c : s) {
        if (c == '\n' || c == '\r') return true;
    }
    return false;
}
void adjustLineStartsAndCachesSingleLine(Engine* engine, int editedLine, ptrdiff_t delta) {
    if (!engine || delta == 0 || editedLine < 0 || editedLine >= (int)engine->lineStarts.size() ||
        engine->lineCaches.size() != engine->lineStarts.size()) {
        rebuildLineStarts(engine);
        return;
    }
    engine->editEpoch++;
    for (size_t i = (size_t)editedLine + 1; i < engine->lineStarts.size(); ++i) {
        engine->lineStarts[i] = (size_t)((ptrdiff_t)engine->lineStarts[i] + delta);
    }
    LineCache& editedCache = engine->lineCaches[editedLine];
    editedCache.isShaped = false;
    editedCache.isWrapped = false;
    editedCache.glyphs.clear();
    editedCache.wrapSegments.clear();
    editedCache.syntaxEditEpoch = 0;
    editedCache.syntaxColors.clear();
    for (size_t i = (size_t)editedLine + 1; i < engine->lineCaches.size(); ++i) {
        LineCache& lc = engine->lineCaches[i];
        if (lc.isShaped) {
            for (auto& sg : lc.glyphs) {
                sg.cluster = (size_t)((ptrdiff_t)sg.cluster + delta);
            }
        }
        if (lc.isWrapped) {
            for (auto& seg : lc.wrapSegments) {
                seg.byteStart = (size_t)((ptrdiff_t)seg.byteStart + delta);
                seg.byteEnd = (size_t)((ptrdiff_t)seg.byteEnd + delta);
            }
        }
    }
    if ((int)engine->commentStateCache.size() > editedLine + 1) {
        engine->commentStateCache.resize(editedLine + 1);
    }
}
int getLineIdx(Engine* engine, size_t pos) {
    if (engine->lineStarts.empty()) return 0;
    auto it = std::upper_bound(engine->lineStarts.begin(), engine->lineStarts.end(), pos);
    int idx = (int)std::distance(engine->lineStarts.begin(), it) - 1;
    return std::max(0, std::min(idx, (int)engine->lineStarts.size() - 1));
}
void ensureLineShaped(Engine* engine, int lineIdx) {
    if (lineIdx < 0 || lineIdx >= engine->lineCaches.size()) return;
    LineCache& cache = engine->lineCaches[lineIdx];
    if (cache.isShaped) return;
    size_t start = engine->lineStarts[lineIdx];
    size_t end = (lineIdx + 1 < engine->lineStarts.size()) ? engine->lineStarts[lineIdx + 1] : engine->pt.length();
    size_t textEnd = end;
    if (textEnd > start && engine->pt.charAt(textEnd - 1) == '\n') textEnd--;
    if (textEnd > start && engine->pt.charAt(textEnd - 1) == '\r') textEnd--;
    std::string text = engine->pt.getRange(start, textEnd - start);
    if (!engine->isWindowReady || engine->fallbackHbFonts.empty() || engine->fallbackFaces.empty()) {
        cache.glyphs.clear();
        cache.wrapSegments.clear();
        cache.isWrapped = false;
        cache.isShaped = true;
        float current_line_x = 0.0f;
        const char* ptr = text.data();
        const char* end_ptr = ptr + text.size();
        while (ptr < end_ptr) {
            size_t rawCluster = (size_t)(ptr - text.data());
            uint32_t cp = decodeUtf8(&ptr, end_ptr);
            ShapedGlyph sg = {};
            sg.cluster = start + rawCluster;
            if (cp == '\t') {
                float tabWidthUnscaled = 24.0f * 4.0f;
                float nextStop = std::floor(current_line_x / tabWidthUnscaled + 1.0f) * tabWidthUnscaled;
                sg.xAdvance = nextStop - current_line_x;
                if (sg.xAdvance < 1.0f) sg.xAdvance += tabWidthUnscaled;
            } else if (cp >= 0x80) {
                sg.xAdvance = 48.0f;
            } else {
                sg.xAdvance = 24.0f;
            }
            current_line_x += sg.xAdvance;
            cache.glyphs.push_back(sg);
        }
        return;
    }
    cache.glyphs.clear();
    cache.wrapSegments.clear();
    cache.isWrapped = false;
    cache.isShaped = true;
    bool hasIME = !engine->imeComp.empty() && !engine->cursors.empty();
    size_t imeInsertPos = 0;
    if (hasIME) {
        size_t mainCaret = engine->cursors.back().head;
        if (mainCaret >= start && mainCaret <= textEnd) {
            imeInsertPos = mainCaret - start;
            text.insert(imeInsertPos, engine->imeComp);
        } else { hasIME = false; }
    }
    if (text.empty()) return;
    struct Run {
        int fontIdx;
        std::vector<uint32_t> codepoints;
        std::vector<size_t> byteOffsets;
    };
    std::vector<Run> runs;
    const char* ptr = text.data();
    const char* end_ptr = ptr + text.size();
    int currentFont = -1;
    while (ptr < end_ptr) {
        size_t prevOffset = ptr - text.data();
        uint32_t cp = decodeUtf8(&ptr, end_ptr);
        int fIdx = getFontIndexForChar(engine, cp, currentFont == -1 ? 0 : currentFont);
        if (fIdx != currentFont) {
            runs.push_back({fIdx, {}, {}});
            currentFont = fIdx;
        }
        runs.back().codepoints.push_back(cp);
        runs.back().byteOffsets.push_back(prevOffset);
    }
    if (!engine->persistentHbBuf) {
        engine->persistentHbBuf = hb_buffer_create();
    }
    hb_buffer_t* hb_buf = engine->persistentHbBuf;
    float current_line_x = 0.0f;

    for (const auto& run : runs) {
        hb_buffer_clear_contents(hb_buf);
        hb_buffer_add_codepoints(hb_buf, run.codepoints.data(), run.codepoints.size(), 0, run.codepoints.size());
        hb_buffer_set_direction(hb_buf, HB_DIRECTION_LTR);
        hb_buffer_set_script(hb_buf, HB_SCRIPT_COMMON);
        hb_buffer_guess_segment_properties(hb_buf);
        hb_shape(engine->fallbackHbFonts[run.fontIdx], hb_buf, nullptr, 0);
        unsigned int count;
        hb_glyph_info_t* info = hb_buffer_get_glyph_infos(hb_buf, &count);
        hb_glyph_position_t* pos = hb_buffer_get_glyph_positions(hb_buf, &count);
        float fontScale = engine->fallbackFontScales[run.fontIdx];
        for (unsigned int i = 0; i < count; i++) {
            ShapedGlyph sg;
            sg.fontIndex = run.fontIdx;
            sg.glyphIndex = info[i].codepoint;
            sg.xAdvance = (pos[i].x_advance / 64.0f) * fontScale;
            sg.yAdvance = (pos[i].y_advance / 64.0f) * fontScale;
            sg.xOffset  = (pos[i].x_offset / 64.0f) * fontScale;
            sg.yOffset  = (pos[i].y_offset / 64.0f) * fontScale;
            size_t charIdx = info[i].cluster;
            size_t rawCluster = run.byteOffsets[charIdx];

            if (text[rawCluster] == '\t') {
                float tabWidthUnscaled = 24.0f * 4.0f;
                float nextStop = std::floor(current_line_x / tabWidthUnscaled + 1.0f) * tabWidthUnscaled;
                sg.xAdvance = nextStop - current_line_x;
                if (sg.xAdvance < 1.0f) sg.xAdvance += tabWidthUnscaled;
            }
            current_line_x += sg.xAdvance;

            if (hasIME) {
                if (rawCluster >= imeInsertPos && rawCluster < imeInsertPos + engine->imeComp.size()) {
                    sg.isIME = true;
                    sg.cluster = start + imeInsertPos;
                } else if (rawCluster >= imeInsertPos + engine->imeComp.size()) {
                    sg.isIME = false;
                    sg.cluster = start + rawCluster - engine->imeComp.size();
                } else {
                    sg.isIME = false;
                    sg.cluster = start + rawCluster;
                }
            } else {
                sg.isIME = false;
                sg.cluster = start + rawCluster;
            }
            cache.glyphs.push_back(sg);
        }
    }
}
void ensureLineWrapped(Engine* engine, int lineIdx) {
    if (lineIdx < 0 || lineIdx >= (int)engine->lineCaches.size()) return;
    ensureLineShaped(engine, lineIdx);
    LineCache& cache = engine->lineCaches[lineIdx];
    float scale = engine->currentFontSize / 48.0f;
    float winW = getEditorWinW(engine);
    float availW = engine->wordWrapEnabled ? std::max(engine->charWidth * 4.0f, winW - engine->gutterWidth - engine->charWidth * 1.5f) : 1e9f;
    if (cache.isWrapped && std::abs(cache.wrappedWidth - availW) < 0.5f && std::abs(cache.wrappedScale - scale) < 0.001f && !cache.wrapSegments.empty()) {
        return;
    }
    cache.wrapSegments.clear();
    cache.isWrapped = true;
    cache.wrappedWidth = availW;
    cache.wrappedScale = scale;

    size_t lineStart = engine->lineStarts[lineIdx];
    size_t lineEnd = (lineIdx + 1 < (int)engine->lineStarts.size()) ? engine->lineStarts[lineIdx + 1] : engine->pt.length();
    size_t textEnd = lineEnd;
    if (textEnd > lineStart && engine->pt.charAt(textEnd - 1) == '\n') textEnd--;
    if (textEnd > lineStart && engine->pt.charAt(textEnd - 1) == '\r') textEnd--;

    if (!engine->wordWrapEnabled || cache.glyphs.empty()) {
        cache.wrapSegments.push_back({ 0, cache.glyphs.size(), lineStart, textEnd });
        return;
    }

    size_t segGlyphStart = 0;
    size_t segByteStart = lineStart;
    float curW = 0.0f;
    size_t i = 0;
    const auto& glyphs = cache.glyphs;
    while (i < glyphs.size()) {
        size_t cluster = glyphs[i].cluster;
        bool isIME = glyphs[i].isIME;
        float clusterW = 0.0f;
        size_t next_i = i;
        while (next_i < glyphs.size() && glyphs[next_i].cluster == cluster && glyphs[next_i].isIME == isIME) {
            clusterW += glyphs[next_i].xAdvance * scale;
            next_i++;
        }
        if (curW + clusterW > availW && i > segGlyphStart) {
            cache.wrapSegments.push_back({ segGlyphStart, i, segByteStart, cluster });
            segGlyphStart = i;
            segByteStart = cluster;
            curW = 0.0f;
        }
        curW += clusterW;
        i = next_i;
    }
    cache.wrapSegments.push_back({ segGlyphStart, glyphs.size(), segByteStart, textEnd });
}
int getVisualRowCountForLine(Engine* engine, int lineIdx) {
    if (!engine->wordWrapEnabled || lineIdx < 0 || lineIdx >= (int)engine->lineCaches.size()) return 1;
    if (lineIdx < 5000 || engine->lineCaches[lineIdx].isShaped) {
        ensureLineWrapped(engine, lineIdx);
        return std::max(1, (int)engine->lineCaches[lineIdx].wrapSegments.size());
    }
    return 1;
}
int getTotalVisualRows(Engine* engine) {
    int totalLines = (int)engine->lineStarts.size();
    if (!engine->wordWrapEnabled) return std::max(1, totalLines);
    int sum = 0;
    for (int i = 0; i < totalLines; ++i) {
        sum += getVisualRowCountForLine(engine, i);
    }
    return std::max(1, sum);
}
void getVisualPosForDocPos(Engine* engine, size_t pos, int& outLineIdx, int& outSubIdx, int& outGlobalVisRow, float& outX) {
    outLineIdx = getLineIdx(engine, pos);
    outSubIdx = 0;
    outGlobalVisRow = outLineIdx;
    outX = engine->gutterWidth;
    if (outLineIdx < 0 || outLineIdx >= (int)engine->lineStarts.size()) return;
    ensureLineWrapped(engine, outLineIdx);
    const auto& cache = engine->lineCaches[outLineIdx];
    const auto& segs = cache.wrapSegments;
    for (size_t s = 0; s < segs.size(); ++s) {
        if (pos < segs[s].byteEnd || s + 1 == segs.size()) {
            outSubIdx = (int)s;
            break;
        }
    }
    if (engine->wordWrapEnabled) {
        int visRow = 0;
        for (int i = 0; i < outLineIdx; ++i) {
            visRow += getVisualRowCountForLine(engine, i);
        }
        outGlobalVisRow = visRow + outSubIdx;
    }
    float scale = engine->currentFontSize / 48.0f;
    bool hasIME = !engine->imeComp.empty() && !engine->cursors.empty();
    size_t mainCaret = engine->cursors.empty() ? 0 : engine->cursors.back().head;
    if (!segs.empty()) {
        const auto& seg = segs[outSubIdx];
        for (size_t k = seg.glyphStart; k < seg.glyphEnd && k < cache.glyphs.size(); ++k) {
            const auto& sg = cache.glyphs[k];
            if (hasIME && pos == mainCaret) {
                if (!sg.isIME && sg.cluster >= pos) break;
            } else {
                if (sg.cluster >= pos) break;
            }
            outX += sg.xAdvance * scale;
        }
    }
}
float getXFromPos(Engine* engine, size_t pos) {
    int lineIdx = 0, subIdx = 0, visRow = 0;
    float x = engine->gutterWidth;
    getVisualPosForDocPos(engine, pos, lineIdx, subIdx, visRow, x);
    return x;
}
float getYFromPos(Engine* engine, size_t pos) {
    int lineIdx = 0, subIdx = 0, visRow = 0;
    float x = 0.0f;
    getVisualPosForDocPos(engine, pos, lineIdx, subIdx, visRow, x);
    return engine->topMargin + visRow * engine->lineHeight;
}
size_t getDocPosFromPoint(Engine* engine, float touchX, float touchY) {
    float virtualY = touchY + engine->scrollY - engine->topMargin;
    if (virtualY < 0.0f) virtualY = 0.0f;
    int targetVisRow = (int)(virtualY / engine->lineHeight);
    if (targetVisRow < 0) return 0;

    int lineIdx = targetVisRow;
    int subIdx = 0;
    if (engine->wordWrapEnabled) {
        int acc = 0;
        int totalLines = (int)engine->lineStarts.size();
        bool found = false;
        for (int i = 0; i < totalLines; ++i) {
            int cnt = getVisualRowCountForLine(engine, i);
            if (targetVisRow < acc + cnt) {
                lineIdx = i;
                subIdx = targetVisRow - acc;
                found = true;
                break;
            }
            acc += cnt;
        }
        if (!found) return engine->pt.length();
    } else {
        if (lineIdx >= (int)engine->lineStarts.size()) return engine->pt.length();
    }

    ensureLineWrapped(engine, lineIdx);
    const auto& cache = engine->lineCaches[lineIdx];
    if (cache.wrapSegments.empty()) return engine->lineStarts[lineIdx];
    if (subIdx >= (int)cache.wrapSegments.size()) subIdx = (int)cache.wrapSegments.size() - 1;
    const auto& seg = cache.wrapSegments[subIdx];

    float currentX = engine->gutterWidth - (engine->wordWrapEnabled ? 0.0f : engine->scrollX);
    float scale = engine->currentFontSize / 48.0f;
    const auto& glyphs = cache.glyphs;
    size_t i = seg.glyphStart;
    while (i < seg.glyphEnd && i < glyphs.size()) {
        size_t cluster = glyphs[i].cluster;
        bool isIME = glyphs[i].isIME;
        float clusterAdvance = 0.0f;
        size_t next_i = i;
        while (next_i < seg.glyphEnd && next_i < glyphs.size() && glyphs[next_i].cluster == cluster && glyphs[next_i].isIME == isIME) {
            clusterAdvance += glyphs[next_i].xAdvance * scale;
            next_i++;
        }
        if (touchX < currentX + (clusterAdvance / 2.0f)) {
            return isIME ? engine->cursors.back().head : cluster;
        }
        currentX += clusterAdvance;
        i = next_i;
    }
    return seg.byteEnd;
}
size_t getPosFromLineAndX(Engine* engine, int lineIdx, float targetX) {
    if (lineIdx < 0 || lineIdx >= (int)engine->lineStarts.size()) return engine->pt.length();
    ensureLineShaped(engine, lineIdx);
    size_t start = engine->lineStarts[lineIdx];
    float currentX = engine->gutterWidth;
    float scale = engine->currentFontSize / 48.0f;
    const auto& glyphs = engine->lineCaches[lineIdx].glyphs;
    size_t i = 0;
    while (i < glyphs.size()) {
        size_t cluster = glyphs[i].cluster;
        bool isIME = glyphs[i].isIME;
        float clusterAdvance = 0.0f;
        size_t next_i = i;
        while (next_i < glyphs.size() && glyphs[next_i].cluster == cluster && glyphs[next_i].isIME == isIME) {
            clusterAdvance += glyphs[next_i].xAdvance * scale;
            next_i++;
        }
        if (targetX < currentX + (clusterAdvance / 2.0f)) {
            return isIME ? engine->cursors.back().head : cluster;
        }
        currentX += clusterAdvance;
        i = next_i;
    }
    size_t end = (lineIdx + 1 < (int)engine->lineStarts.size()) ? engine->lineStarts[lineIdx + 1] : engine->pt.length();
    if (end > start && engine->pt.charAt(end - 1) == '\n') end--;
    if (end > start && engine->pt.charAt(end - 1) == '\r') end--;
    return end;
}
void mergeCursors(Engine* engine) {
    if (engine->cursors.size() <= 1) return;
    std::vector<Cursor> sorted = engine->cursors;
    std::sort(sorted.begin(), sorted.end(), [](const Cursor& a, const Cursor& b) {
        if (a.start() != b.start()) return a.start() < b.start();
        return a.end() < b.end();
    });
    std::vector<Cursor> merged;
    merged.push_back(sorted[0]);
    for (size_t i = 1; i < sorted.size(); ++i) {
        Cursor& prev = merged.back();
        const Cursor& c = sorted[i];
        bool overlap = false;
        if (!prev.hasSelection() && !c.hasSelection()) {
            overlap = (prev.head == c.head);
        } else if (prev.hasSelection() && c.hasSelection()) {
            overlap = (c.start() < prev.end());
        } else {
            overlap = (c.start() >= prev.start() && c.end() <= prev.end());
        }
        if (overlap) {
            size_t newStart = std::min(prev.start(), c.start());
            size_t newEnd = std::max(prev.end(), c.end());
            if (c.head >= c.anchor) {
                prev.anchor = newStart;
                prev.head = newEnd;
            } else {
                prev.anchor = newEnd;
                prev.head = newStart;
            }
            prev.desiredX = getXFromPos(engine, prev.head);
        } else {
            merged.push_back(c);
        }
    }
    engine->cursors = std::move(merged);
}
void selectWordAt(Engine* engine, size_t pos) {
    engine->isRectSelecting = false;
    if (pos >= engine->pt.length()) {
        engine->cursors.clear();
        engine->cursors.push_back({ pos, pos, getXFromPos(engine, pos) });
        return;
    }
    char c = engine->pt.charAt(pos);
    if (c == '\n' || c == '\r') {
        engine->cursors.clear();
        engine->cursors.push_back({ pos, pos, getXFromPos(engine, pos) });
        return;
    }
    bool targetType = isWordChar(c);
    size_t start = pos;
    while (start > 0) {
        char p = engine->pt.charAt(start - 1);
        if (isWordChar(p) != targetType || p == '\n' || p == '\r') break;
        start--;
    }
    size_t end = pos;
    size_t len = engine->pt.length();
    while (end < len) {
        char p = engine->pt.charAt(end);
        if (isWordChar(p) != targetType || p == '\n' || p == '\r') break;
        end++;
    }
    engine->cursors.clear();
    engine->cursors.push_back({ end, start, getXFromPos(engine, end) });
}
void selectLineAt(Engine* engine, size_t pos) {
    engine->isRectSelecting = false;
    int lineIdx = getLineIdx(engine, pos);
    size_t start = engine->lineStarts[lineIdx];
    size_t end = (lineIdx + 1 < (int)engine->lineStarts.size()) ? engine->lineStarts[lineIdx + 1] : engine->pt.length();
    if (end > start && engine->pt.charAt(end - 1) == '\n') end--;
    if (end > start && engine->pt.charAt(end - 1) == '\r') end--;
    engine->cursors.clear();
    engine->cursors.push_back({ end, start, getXFromPos(engine, end) });
}
void selectLinesRange(Engine* engine, int anchorLine, int headLine) {
    engine->isRectSelecting = false;
    int total = (int)engine->lineStarts.size();
    if (total == 0) return;
    anchorLine = std::clamp(anchorLine, 0, total - 1);
    headLine = std::clamp(headLine, 0, total - 1);
    size_t s, e;
    if (headLine >= anchorLine) {
        s = engine->lineStarts[anchorLine];
        e = (headLine + 1 < total) ? engine->lineStarts[headLine + 1] : engine->pt.length();
    } else {
        s = (anchorLine + 1 < total) ? engine->lineStarts[anchorLine + 1] : engine->pt.length();
        e = engine->lineStarts[headLine];
    }
    engine->cursors.clear();
    engine->cursors.push_back({ e, s, getXFromPos(engine, e) });
    ensureCaretVisible(engine);
}
bool isPointInSelection(Engine* engine, size_t pos) {
    for (const auto& c : engine->cursors) {
        if (c.hasSelection() && pos >= c.start() && pos < c.end()) return true;
    }
    return false;
}
void performDragMove(Engine* engine, size_t targetPos) {
    if (engine->cursors.empty() || isPointInSelection(engine, targetPos)) return;
    engine->isRectSelecting = false;
    auto sorted = engine->cursors;
    std::sort(sorted.begin(), sorted.end(), [](const Cursor& a, const Cursor& b) { return a.start() < b.start(); });
    std::string combined;
    for (const auto& sc : sorted) {
        if (sc.hasSelection()) {
            combined += engine->pt.getRange(sc.start(), sc.end() - sc.start());
        }
    }
    if (combined.empty()) return;
    EditBatch batch;
    batch.beforeCursors = engine->cursors;
    size_t adjustedTarget = targetPos;
    for (auto it = sorted.rbegin(); it != sorted.rend(); ++it) {
        if (!it->hasSelection()) continue;
        size_t st = it->start();
        size_t len = it->end() - st;
        std::string del = engine->pt.getRange(st, len);
        engine->pt.erase(st, len);
        batch.ops.push_back({ EditOp::Erase, st, del });
        if (adjustedTarget > st) {
            adjustedTarget -= std::min(adjustedTarget - st, len);
        }
    }
    engine->pt.insert(adjustedTarget, combined);
    batch.ops.push_back({ EditOp::Insert, adjustedTarget, combined });
    size_t newEnd = adjustedTarget + combined.size();
    rebuildLineStarts(engine);
    engine->cursors.clear();
    engine->cursors.push_back({ newEnd, adjustedTarget, getXFromPos(engine, newEnd) });
    batch.afterCursors = engine->cursors;
    pushUndoBatch(engine, batch);
    applyBatchToEmmetTabstops(engine, batch);
    ensureCaretVisible(engine);
    notifyPreviewUpdateIfNeeded(engine);
}
void ensureCaretVisible(Engine* engine) {
    if (engine->cursors.empty()) return;
    size_t pos = engine->cursors.back().head;
    float caretY = getYFromPos(engine, pos);
    float caretX = getXFromPos(engine, pos);
    float winW = getEditorWinW(engine);
    float visibleH = getEditorVisibleH(engine);
    if (caretY < engine->scrollY + engine->topMargin) {
        engine->scrollY = caretY - engine->topMargin;
    } else if (caretY + engine->lineHeight > engine->scrollY + visibleH) {
        engine->scrollY = caretY + engine->lineHeight - visibleH;
    }
    if (engine->wordWrapEnabled) {
        engine->scrollX = 0.0f;
    } else {
        if (caretX < engine->scrollX + engine->gutterWidth) {
            engine->scrollX = caretX - engine->gutterWidth;
        } else if (caretX + engine->charWidth * 2.0f > engine->scrollX + winW) {
            engine->scrollX = caretX + engine->charWidth * 2.0f - winW;
        }
    }
    if (engine->scrollX < 0.0f) engine->scrollX = 0.0f;
    if (engine->scrollY < 0.0f) engine->scrollY = 0.0f;
}
void insertAtCursors(Engine* engine, const std::string& text) {
    if (engine->cursors.empty()) return;
    engine->isRectSelecting = false;
    EditBatch batch;
    batch.beforeCursors = engine->cursors;

    bool canFastSingleLine = (engine->cursors.size() == 1 &&
                              !engine->isAsyncParsing &&
                              engine->pendingLineChunks.empty() &&
                              !engine->lineStarts.empty() &&
                              engine->lineCaches.size() == engine->lineStarts.size() &&
                              !hasAnyNewlineChar(text));
    int fastEditedLine = -1;
    ptrdiff_t fastDelta = 0;

    std::vector<size_t> indices(engine->cursors.size());
    std::iota(indices.begin(), indices.end(), 0);
    std::sort(indices.begin(), indices.end(), [&](size_t a, size_t b) {
        return engine->cursors[a].start() > engine->cursors[b].start();
    });

    for (size_t idx : indices) {
        Cursor& c = engine->cursors[idx];
        size_t st = c.start();
        size_t l = c.end() - st;

        if (l == 0 && engine->isOverwriteMode && !text.empty() && !hasAnyNewlineChar(text) && st < engine->pt.length()) {
            char chAt = engine->pt.charAt(st);
            if (chAt != '\r' && chAt != '\n') {
                unsigned char u0 = static_cast<unsigned char>(chAt);
                size_t ov = (u0 < 0x80) ? 1 : ((u0 & 0xE0) == 0xC0 ? 2 : ((u0 & 0xF0) == 0xE0 ? 3 : ((u0 & 0xF8) == 0xF0 ? 4 : 1)));
                l = std::min(ov, engine->pt.length() - st);
            }
        }

        if (l > 0) {
            if (text.empty()) {
                if (st > 0 && st + l < engine->pt.length() && engine->pt.charAt(st - 1) == '\r' && engine->pt.charAt(st + l) == '\n') {
                    l++;
                }
            } else {
                if (st > 0 && engine->pt.charAt(st - 1) == '\r' && engine->pt.charAt(st) == '\n') {
                    st--; l++;
                }
                if (st + l < engine->pt.length() && l > 0 && engine->pt.charAt(st + l - 1) == '\r' && engine->pt.charAt(st + l) == '\n') {
                    l++;
                }
            }
            std::string d = engine->pt.getRange(st, l);
            if (canFastSingleLine && (hasAnyNewlineChar(d) || (st > 0 && engine->pt.charAt(st - 1) == '\r'))) {
                canFastSingleLine = false;
            }
            engine->pt.erase(st, l);
            batch.ops.push_back({ EditOp::Erase, st, d });
            for (auto& o : engine->cursors) {
                if (o.head > st) o.head -= std::min(o.head - st, l);
                if (o.anchor > st) o.anchor -= std::min(o.anchor - st, l);
            }
            c.head = st; c.anchor = st;
        }

        if (!text.empty()) {
            if (st > 0 && st < engine->pt.length() && engine->pt.charAt(st - 1) == '\r' && engine->pt.charAt(st) == '\n') {
                st--;
                c.head = st; c.anchor = st;
            }
            if (canFastSingleLine && st > 0 && engine->pt.charAt(st - 1) == '\r') {
                canFastSingleLine = false;
            }
            engine->pt.insert(st, text);
            batch.ops.push_back({ EditOp::Insert, st, text });
            for (auto& o : engine->cursors) {
                if (o.head >= st) o.head += text.size();
                if (o.anchor >= st) o.anchor += text.size();
            }
        }
        if (canFastSingleLine) {
            fastEditedLine = getLineIdx(engine, st);
            fastDelta = (ptrdiff_t)text.size() - (ptrdiff_t)l;
            size_t afterPos = st + text.size();
            if (afterPos > 0 && afterPos < engine->pt.length() &&
                engine->pt.charAt(afterPos - 1) == '\r' && engine->pt.charAt(afterPos) == '\n') {
                canFastSingleLine = false;
            }
        }
    }

    if (canFastSingleLine && fastEditedLine >= 0) {
        adjustLineStartsAndCachesSingleLine(engine, fastEditedLine, fastDelta);
    } else {
        rebuildLineStarts(engine);
    }
    for (auto& c : engine->cursors) {
        c.desiredX = getXFromPos(engine, c.head);
    }

    batch.afterCursors = engine->cursors;
    pushUndoBatch(engine, batch);
    applyBatchToEmmetTabstops(engine, batch);
    ensureCaretVisible(engine);
    notifyPreviewUpdateIfNeeded(engine);
}
void insertNewlineWithAutoIndent(Engine* engine) {
    if (engine->cursors.empty()) return;
    engine->isRectSelecting = false;
    EditBatch batch;
    batch.beforeCursors = engine->cursors;

    std::vector<size_t> indices(engine->cursors.size());
    std::iota(indices.begin(), indices.end(), 0);
    std::sort(indices.begin(), indices.end(), [&](size_t a, size_t b) {
        return engine->cursors[a].start() > engine->cursors[b].start();
    });

    for (size_t idx : indices) {
        Cursor& c = engine->cursors[idx];
        size_t start = c.start();

        if (c.hasSelection()) {
            size_t len = c.end() - start;
            std::string deleted = engine->pt.getRange(start, len);
            engine->pt.erase(start, len);
            batch.ops.push_back({ EditOp::Erase, start, deleted });
            for (auto& o : engine->cursors) {
                if (o.head > start) o.head -= std::min(o.head - start, len);
                if (o.anchor > start) o.anchor -= std::min(o.anchor - start, len);
            }
            c.head = start; c.anchor = start;
        }

        int lineIdx = getLineIdx(engine, start);
        size_t lineStart = engine->lineStarts[lineIdx];
        std::string indentStr = "";
        size_t p = lineStart;
        size_t maxLen = engine->pt.length();

        while (p < maxLen && p < start) {
            char ch = engine->pt.charAt(p);
            if (ch == ' ' || ch == '\t') {
                indentStr += ch;
            } else {
                break;
            }
            p++;
        }

        char prevCh = (start > lineStart) ? engine->pt.charAt(start - 1) : '\0';
        char nextCh = (start < engine->pt.length()) ? engine->pt.charAt(start) : '\0';
        bool isBracketPair = ((prevCh == '{' && nextCh == '}') ||
                              (prevCh == '(' && nextCh == ')') ||
                              (prevCh == '[' && nextCh == ']'));
        bool isTagPair = false;
        if (!isBracketPair && prevCh == '>' && nextCh == '<' && start + 2 < engine->pt.length() && engine->pt.charAt(start + 1) == '/') {
            if (start < 2 || engine->pt.charAt(start - 2) != '/') {
                isTagPair = true;
            }
        }

        if (isBracketPair || isTagPair) {
            std::string innerIndent = indentStr + "    ";
            std::string textToInsert = engine->newlineStr + innerIndent + engine->newlineStr + indentStr;
            size_t caretOffsetInInsert = engine->newlineStr.size() + innerIndent.size();
            engine->pt.insert(start, textToInsert);
            batch.ops.push_back({ EditOp::Insert, start, textToInsert });
            size_t insLen = textToInsert.size();
            for (auto& o : engine->cursors) {
                if (&o == &c) {
                    o.head = start + caretOffsetInInsert;
                    o.anchor = o.head;
                } else {
                    if (o.head >= start) o.head += insLen;
                    if (o.anchor >= start) o.anchor += insLen;
                }
            }
        } else {
            std::string extraIndent = "";
            if (prevCh == '{' || prevCh == '(' || prevCh == '[' || prevCh == ':') {
                extraIndent = "    ";
            }
            std::string textToInsert = engine->newlineStr + indentStr + extraIndent;
            engine->pt.insert(start, textToInsert);
            batch.ops.push_back({ EditOp::Insert, start, textToInsert });
            size_t insLen = textToInsert.size();
            for (auto& o : engine->cursors) {
                if (o.head >= start) o.head += insLen;
                if (o.anchor >= start) o.anchor += insLen;
            }
        }
    }

    rebuildLineStarts(engine);
    for (auto& c : engine->cursors) {
        c.desiredX = getXFromPos(engine, c.head);
    }

    batch.afterCursors = engine->cursors;
    pushUndoBatch(engine, batch);
    applyBatchToEmmetTabstops(engine, batch);
    ensureCaretVisible(engine);
    notifyPreviewUpdateIfNeeded(engine);
}
void performUndo(Engine* engine) {
    if (engine->undo.undoStack.empty()) return;
    engine->isRectSelecting = false;
    engine->imeComp.clear();
    EditBatch b = engine->undo.undoStack.back();
    engine->undo.undoStack.pop_back();
    engine->undo.redoStack.push_back(b);
    for (int i = (int)b.ops.size() - 1; i >= 0; --i) {
        const auto& o = b.ops[i];
        if (o.type == EditOp::Insert) engine->pt.erase(o.pos, o.text.size());
        else engine->pt.insert(o.pos, o.text);
    }
    engine->cursors = b.beforeCursors;
    rebuildLineStarts(engine);
    ensureCaretVisible(engine);
    updateDirtyFlag(engine);
    notifyPreviewUpdateIfNeeded(engine);
}
void performRedo(Engine* engine) {
    if (engine->undo.redoStack.empty()) return;
    engine->isRectSelecting = false;
    engine->imeComp.clear();
    EditBatch b = engine->undo.redoStack.back();
    engine->undo.redoStack.pop_back();
    engine->undo.undoStack.push_back(b);
    for (const auto& o : b.ops) {
        if (o.type == EditOp::Insert) engine->pt.insert(o.pos, o.text);
        else engine->pt.erase(o.pos, o.text.size());
    }
    engine->cursors = b.afterCursors;
    rebuildLineStarts(engine);
    ensureCaretVisible(engine);
    updateDirtyFlag(engine);
    notifyPreviewUpdateIfNeeded(engine);
}
void backspaceAtCursors(Engine* engine) {
    if (engine->cursors.empty()) return;
    engine->isRectSelecting = false;
    EditBatch batch;
    batch.beforeCursors = engine->cursors;

    std::vector<size_t> indices(engine->cursors.size());
    std::iota(indices.begin(), indices.end(), 0);
    std::sort(indices.begin(), indices.end(), [&](size_t a, size_t b) {
        return engine->cursors[a].head > engine->cursors[b].head;
    });

    bool changed = false;
    bool canFastSingleLine = (engine->cursors.size() == 1 &&
                              !engine->isAsyncParsing &&
                              engine->pendingLineChunks.empty() &&
                              !engine->lineStarts.empty() &&
                              engine->lineCaches.size() == engine->lineStarts.size());
    int fastEditedLine = -1;
    ptrdiff_t fastDelta = 0;

    for (size_t idx : indices) {
        Cursor& c = engine->cursors[idx];
        if (c.hasSelection()) {
            size_t st = c.start();
            size_t len = c.end() - st;
            std::string d = engine->pt.getRange(st, len);
            if (canFastSingleLine && (hasAnyNewlineChar(d) || (st > 0 && engine->pt.charAt(st - 1) == '\r'))) {
                canFastSingleLine = false;
            }
            if (canFastSingleLine) {
                fastEditedLine = getLineIdx(engine, st);
                fastDelta = -(ptrdiff_t)len;
            }
            engine->pt.erase(st, len);
            batch.ops.push_back({ EditOp::Erase, st, d });
            changed = true;
            for (auto& o : engine->cursors) {
                if (o.head > st) o.head -= std::min(o.head - st, len);
                if (o.anchor > st) o.anchor -= std::min(o.anchor - st, len);
            }
            c.head = st; c.anchor = st;
            continue;
        }

        if (c.head > 0) {
            size_t eraseStart = c.head - 1;
            bool foundBoundary = false;
            int lineIdx = getLineIdx(engine, c.head);
            if (lineIdx >= 0 && lineIdx < engine->lineStarts.size()) {
                ensureLineShaped(engine, lineIdx);
                const auto& cache = engine->lineCaches[lineIdx];
                size_t bestStart = 0;
                for (const auto& sg : cache.glyphs) {
                    if (!sg.isIME && sg.cluster < c.head) {
                        if (!foundBoundary || sg.cluster > bestStart) {
                            bestStart = sg.cluster;
                            foundBoundary = true;
                        }
                    }
                }
                if (foundBoundary) {
                    eraseStart = bestStart;
                }
            }
            if (!foundBoundary) {
                char ch = engine->pt.charAt(c.head - 1);
                if (ch == '\n' || ch == '\r') {
                    eraseStart = c.head - 1;
                    if (ch == '\n' && c.head >= 2 && engine->pt.charAt(c.head - 2) == '\r') eraseStart = c.head - 2;
                } else {
                    eraseStart = c.head - 1;
                    while (eraseStart > 0 && ((unsigned char)engine->pt.charAt(eraseStart) & 0xC0) == 0x80) eraseStart--;
                    if (c.head - eraseStart == 3 && eraseStart >= 3) {
                        std::string bytes = engine->pt.getRange(eraseStart, 3);
                        if ((unsigned char)bytes[0] == 0xED && (unsigned char)bytes[1] >= 0xB0 && (unsigned char)bytes[1] <= 0xBF) {
                            size_t highStart = eraseStart - 1;
                            while (highStart > 0 && ((unsigned char)engine->pt.charAt(highStart) & 0xC0) == 0x80) highStart--;
                            if (eraseStart - highStart == 3) {
                                std::string hBytes = engine->pt.getRange(highStart, 3);
                                if ((unsigned char)hBytes[0] == 0xED && (unsigned char)hBytes[1] >= 0xA0 && (unsigned char)hBytes[1] <= 0xAF) eraseStart = highStart;
                            }
                        }
                    }
                }
            }

            if (eraseStart > 0 && eraseStart < engine->pt.length() && engine->pt.charAt(eraseStart - 1) == '\r' && engine->pt.charAt(eraseStart) == '\n') {
                eraseStart--;
            }
            size_t eraseLen = c.head - eraseStart;
            if (eraseStart > 0 && c.head < engine->pt.length() && engine->pt.charAt(eraseStart - 1) == '\r' && engine->pt.charAt(c.head) == '\n') {
                eraseLen++;
            }
            std::string d = engine->pt.getRange(eraseStart, eraseLen);
            if (canFastSingleLine && (hasAnyNewlineChar(d) || (eraseStart > 0 && engine->pt.charAt(eraseStart - 1) == '\r'))) {
                canFastSingleLine = false;
            }
            if (canFastSingleLine) {
                fastEditedLine = getLineIdx(engine, eraseStart);
                fastDelta = -(ptrdiff_t)eraseLen;
            }
            engine->pt.erase(eraseStart, eraseLen);
            batch.ops.push_back({ EditOp::Erase, eraseStart, d });
            changed = true;

            for (auto& o : engine->cursors) {
                if (&o == &c) continue;
                if (o.head > eraseStart) o.head -= std::min(o.head - eraseStart, eraseLen);
                if (o.anchor > eraseStart) o.anchor -= std::min(o.anchor - eraseStart, eraseLen);
            }
            c.head = eraseStart; c.anchor = eraseStart;
        }
    }

    if (changed) {
        if (canFastSingleLine && fastEditedLine >= 0) {
            adjustLineStartsAndCachesSingleLine(engine, fastEditedLine, fastDelta);
        } else {
            rebuildLineStarts(engine);
        }
        for (auto& c : engine->cursors) c.desiredX = getXFromPos(engine, c.head);
        batch.afterCursors = engine->cursors;
        pushUndoBatch(engine, batch);
        applyBatchToEmmetTabstops(engine, batch);
        notifyPreviewUpdateIfNeeded(engine);
    }
    ensureCaretVisible(engine);
}
void deleteForwardAtCursors(Engine* engine) {
    if (engine->cursors.empty()) return;
    engine->isRectSelecting = false;
    EditBatch batch;
    batch.beforeCursors = engine->cursors;

    std::vector<size_t> indices(engine->cursors.size());
    std::iota(indices.begin(), indices.end(), 0);
    std::sort(indices.begin(), indices.end(), [&](size_t a, size_t b) {
        return engine->cursors[a].start() > engine->cursors[b].start();
    });

    bool changed = false;
    bool canFastSingleLine = (engine->cursors.size() == 1 &&
                              !engine->isAsyncParsing &&
                              engine->pendingLineChunks.empty() &&
                              !engine->lineStarts.empty() &&
                              engine->lineCaches.size() == engine->lineStarts.size());
    int fastEditedLine = -1;
    ptrdiff_t fastDelta = 0;

    for (size_t idx : indices) {
        Cursor& c = engine->cursors[idx];
        if (c.hasSelection()) {
            size_t st = c.start();
            size_t len = c.end() - st;
            std::string d = engine->pt.getRange(st, len);
            if (canFastSingleLine && (hasAnyNewlineChar(d) || (st > 0 && engine->pt.charAt(st - 1) == '\r'))) {
                canFastSingleLine = false;
            }
            if (canFastSingleLine) {
                fastEditedLine = getLineIdx(engine, st);
                fastDelta = -(ptrdiff_t)len;
            }
            engine->pt.erase(st, len);
            batch.ops.push_back({ EditOp::Erase, st, d });
            changed = true;
            for (auto& o : engine->cursors) {
                if (o.head > st) o.head -= std::min(o.head - st, len);
                if (o.anchor > st) o.anchor -= std::min(o.anchor - st, len);
            }
            c.head = st; c.anchor = st;
            continue;
        }

        size_t len = engine->pt.length();
        if (c.head >= len) continue;

        size_t eraseStart = c.head;
        size_t eraseEnd = c.head + 1;
        int lineIdx = getLineIdx(engine, c.head);
        if (lineIdx >= 0 && lineIdx < engine->lineStarts.size()) {
            ensureLineShaped(engine, lineIdx);
            const auto& cache = engine->lineCaches[lineIdx];
            bool found = false;
            for (const auto& sg : cache.glyphs) {
                if (!sg.isIME && sg.cluster > c.head) {
                    eraseEnd = sg.cluster; found = true; break;
                }
            }
            if (!found) {
                size_t p = c.head;
                if (p < len) {
                    if (engine->pt.charAt(p) == '\r' && p + 1 < len && engine->pt.charAt(p + 1) == '\n') {
                        eraseEnd = p + 2;
                    } else {
                        p++;
                        while (p < len && ((unsigned char)engine->pt.charAt(p) & 0xC0) == 0x80) p++;
                        eraseEnd = p;
                    }
                }
            }
            if (eraseEnd > 0 && eraseEnd < len && engine->pt.charAt(eraseEnd - 1) == '\r' && engine->pt.charAt(eraseEnd) == '\n') {
                eraseEnd++;
            }
            if (eraseStart > 0 && eraseEnd < len && engine->pt.charAt(eraseStart - 1) == '\r' && engine->pt.charAt(eraseEnd) == '\n') {
                eraseEnd++;
            }
        }

        size_t eraseLen = eraseEnd - eraseStart;
        std::string d = engine->pt.getRange(eraseStart, eraseLen);
        if (canFastSingleLine && (hasAnyNewlineChar(d) || (eraseStart > 0 && engine->pt.charAt(eraseStart - 1) == '\r'))) {
            canFastSingleLine = false;
        }
        if (canFastSingleLine) {
            fastEditedLine = getLineIdx(engine, eraseStart);
            fastDelta = -(ptrdiff_t)eraseLen;
        }
        engine->pt.erase(eraseStart, eraseLen);
        batch.ops.push_back({ EditOp::Erase, eraseStart, d });
        changed = true;

        for (auto& o : engine->cursors) {
            if (&o == &c) continue;
            if (o.head > eraseStart) o.head -= std::min(o.head - eraseStart, eraseLen);
            if (o.anchor > eraseStart) o.anchor -= std::min(o.anchor - eraseStart, eraseLen);
        }
    }

    if (changed) {
        if (canFastSingleLine && fastEditedLine >= 0) {
            adjustLineStartsAndCachesSingleLine(engine, fastEditedLine, fastDelta);
        } else {
            rebuildLineStarts(engine);
        }
        for (auto& c : engine->cursors) c.desiredX = getXFromPos(engine, c.head);
        batch.afterCursors = engine->cursors;
        pushUndoBatch(engine, batch);
        applyBatchToEmmetTabstops(engine, batch);
        notifyPreviewUpdateIfNeeded(engine);
    }
    ensureCaretVisible(engine);
}
void deleteSurroundingUtf16AtCursors(Engine* engine, int beforeU16, int afterU16) {
    if (!engine || engine->cursors.empty()) return;
    if (beforeU16 <= 0 && afterU16 <= 0) return;
    if (!engine->imeComp.empty()) {
        std::string comp = engine->imeComp;
        engine->imeComp.clear();
        insertAtCursors(engine, comp);
    }
    bool anySelection = false;
    for (const auto& c : engine->cursors) {
        if (c.hasSelection()) { anySelection = true; break; }
    }
    if (anySelection && beforeU16 == 1 && afterU16 <= 0) {
        backspaceAtCursors(engine);
        return;
    }
    if (anySelection && beforeU16 <= 0 && afterU16 == 1) {
        deleteForwardAtCursors(engine);
        return;
    }
    engine->isRectSelecting = false;
    EditBatch batch;
    batch.beforeCursors = engine->cursors;

    std::vector<size_t> indices(engine->cursors.size());
    std::iota(indices.begin(), indices.end(), 0);
    std::sort(indices.begin(), indices.end(), [&](size_t a, size_t b) {
        return engine->cursors[a].start() > engine->cursors[b].start();
    });

    bool changed = false;
    for (size_t idx : indices) {
        Cursor& c = engine->cursors[idx];
        size_t selStart = c.start();
        size_t selEnd = c.end();
        size_t docLen = engine->pt.length();
        if (selStart > docLen) selStart = docLen;
        if (selEnd > docLen) selEnd = docLen;

        size_t eraseAfterEnd = selEnd;
        int remAfter = afterU16;
        while (eraseAfterEnd < docLen && remAfter > 0) {
            unsigned char b0 = (unsigned char)engine->pt.charAt(eraseAfterEnd);
            if (b0 == '\r' && eraseAfterEnd + 1 < docLen && engine->pt.charAt(eraseAfterEnd + 1) == '\n') {
                eraseAfterEnd += 2;
                remAfter = (remAfter > 2) ? (remAfter - 2) : 0;
            } else {
                size_t step = MiuCore::utf8CharLenAt(engine->pt, eraseAfterEnd);
                int units = (step == 4) ? 2 : 1;
                eraseAfterEnd = std::min(docLen, eraseAfterEnd + step);
                remAfter = (remAfter > units) ? (remAfter - units) : 0;
            }
        }
        if (eraseAfterEnd > selEnd) {
            size_t afterByteLen = eraseAfterEnd - selEnd;
            std::string delAfter = engine->pt.getRange(selEnd, afterByteLen);
            engine->pt.erase(selEnd, afterByteLen);
            batch.ops.push_back({ EditOp::Erase, selEnd, delAfter });
            changed = true;
            for (auto& o : engine->cursors) {
                if (o.head > selEnd) o.head -= std::min(o.head - selEnd, afterByteLen);
                if (o.anchor > selEnd) o.anchor -= std::min(o.anchor - selEnd, afterByteLen);
            }
            docLen = engine->pt.length();
        }

        size_t eraseBeforeStart = selStart;
        int remBefore = beforeU16;
        while (eraseBeforeStart > 0 && remBefore > 0) {
            size_t p = eraseBeforeStart - 1;
            if (engine->pt.charAt(p) == '\n' && p > 0 && engine->pt.charAt(p - 1) == '\r') {
                p--;
                remBefore = (remBefore > 2) ? (remBefore - 2) : 0;
            } else {
                while (p > 0 && ((unsigned char)engine->pt.charAt(p) & 0xC0) == 0x80) p--;
                size_t cpBytes = eraseBeforeStart - p;
                int units = (cpBytes == 4 && ((unsigned char)engine->pt.charAt(p) & 0xF8) == 0xF0) ? 2 : 1;
                if (cpBytes == 3 && p >= 3) {
                    std::string bytes = engine->pt.getRange(p, 3);
                    if ((unsigned char)bytes[0] == 0xED && (unsigned char)bytes[1] >= 0xB0 && (unsigned char)bytes[1] <= 0xBF) {
                        size_t highStart = p - 1;
                        while (highStart > 0 && ((unsigned char)engine->pt.charAt(highStart) & 0xC0) == 0x80) highStart--;
                        if (p - highStart == 3) {
                            std::string hBytes = engine->pt.getRange(highStart, 3);
                            if ((unsigned char)hBytes[0] == 0xED && (unsigned char)hBytes[1] >= 0xA0 && (unsigned char)hBytes[1] <= 0xAF) {
                                p = highStart;
                                units = 2;
                            }
                        }
                    }
                }
                remBefore = (remBefore > units) ? (remBefore - units) : 0;
            }
            eraseBeforeStart = p;
        }
        if (selStart > eraseBeforeStart) {
            size_t beforeByteLen = selStart - eraseBeforeStart;
            std::string delBefore = engine->pt.getRange(eraseBeforeStart, beforeByteLen);
            engine->pt.erase(eraseBeforeStart, beforeByteLen);
            batch.ops.push_back({ EditOp::Erase, eraseBeforeStart, delBefore });
            changed = true;
            for (auto& o : engine->cursors) {
                if (o.head > eraseBeforeStart) o.head -= std::min(o.head - eraseBeforeStart, beforeByteLen);
                if (o.anchor > eraseBeforeStart) o.anchor -= std::min(o.anchor - eraseBeforeStart, beforeByteLen);
            }
        }
    }

    if (changed) {
        rebuildLineStarts(engine);
        for (auto& c : engine->cursors) c.desiredX = getXFromPos(engine, c.head);
        mergeCursors(engine);
        batch.afterCursors = engine->cursors;
        pushUndoBatch(engine, batch);
        applyBatchToEmmetTabstops(engine, batch);
        notifyPreviewUpdateIfNeeded(engine);
    }
    ensureCaretVisible(engine);
}
std::string internalCopy(Engine* engine) {
    bool hasSelection = false;
    for (const auto& c : engine->cursors) { if (c.hasSelection()) { hasSelection = true; break; } }
    std::string t;
    if (hasSelection) {
        std::vector<Cursor> s = engine->cursors;
        std::sort(s.begin(), s.end(), [](const Cursor& a, const Cursor& b) { return a.start() < b.start(); });
        for (size_t i = 0; i < s.size(); ++i) {
            if (s[i].hasSelection()) {
                std::string part = engine->pt.getRange(s[i].start(), s[i].end() - s[i].start());
                t += part;
                if (i < s.size() - 1 && !part.empty() && part.back() != '\n' && part.back() != '\r') {
                    t += engine->newlineStr;
                }
            }
        }
    } else {
        std::vector<int> processedLines;
        std::vector<Cursor> s = engine->cursors;
        std::sort(s.begin(), s.end(), [](const Cursor& a, const Cursor& b) { return a.head < b.head; });
        for (const auto& c : s) {
            int lineIdx = getLineIdx(engine, c.head);
            bool dup = false;
            for (int p : processedLines) if (p == lineIdx) dup = true;
            if (dup) continue;
            processedLines.push_back(lineIdx);
            size_t start = engine->lineStarts[lineIdx];
            size_t end = (lineIdx + 1 < (int)engine->lineStarts.size()) ? engine->lineStarts[lineIdx + 1] : engine->pt.length();
            std::string lineText = engine->pt.getRange(start, end - start);
            t += lineText;
            if (lineIdx == (int)engine->lineStarts.size() - 1) {
                if (lineText.empty() || (lineText.back() != '\n' && lineText.back() != '\r')) t += engine->newlineStr;
            }
        }
    }
    return t;
}
void getWordBoundaries(Engine* engine, size_t pos, size_t& start, size_t& end) {
    size_t len = engine->pt.length();
    if (len == 0 || pos >= len) { start = end = pos; return; }
    char c = engine->pt.charAt(pos);
    if (c == '\r') {
        if (pos + 1 < len && engine->pt.charAt(pos + 1) == '\n') {
            start = pos; end = pos + 2; return;
        }
        start = pos; end = pos + 1; return;
    }
    bool targetType = isWordChar(c);
    if (c == '\n') { start = pos; end = pos + 1; return; }
    start = pos;
    while (start > 0) {
        char p = engine->pt.charAt(start - 1);
        if (isWordChar(p) != targetType || p == '\n' || p == '\r') break;
        start--;
    }
    end = pos;
    while (end < len) {
        char p = engine->pt.charAt(end);
        if (isWordChar(p) != targetType || p == '\n' || p == '\r') break;
        end++;
    }
}
#include <utility>
std::pair<std::string, bool> getHighlightTarget(Engine* engine) {
    if (engine->cursors.size() > 1) return { "", false };
    if (engine->cursors.empty()) return { "", false };
    const Cursor& c = engine->cursors.back();
    if (c.hasSelection()) {
        size_t len = c.end() - c.start();
        if (len == 0 || len > 200) return { "", false };
        std::string s = engine->pt.getRange(c.start(), len);
        if (s.empty() || s.find('\n') != std::string::npos || s.find('\r') != std::string::npos) return { "", false };
        return { s, false };
    }
    size_t pos = c.head;
    size_t len = engine->pt.length();
    if (pos > len) pos = len;
    bool charRight = (pos < len && isWordChar(engine->pt.charAt(pos)));
    bool charLeft = (pos > 0 && isWordChar(engine->pt.charAt(pos - 1)));
    if (!charRight && !charLeft) return { "", true };
    size_t start = pos;
    size_t end = pos;
    if (!charRight && charLeft) start--;
    while (start > 0 && isWordChar(engine->pt.charAt(start - 1))) start--;
    while (end < len && isWordChar(engine->pt.charAt(end))) end++;
    if (end > start) return { engine->pt.getRange(start, end - start), true };
    return { "", true };
}
std::vector<int> getUniqueLineIndices(Engine* engine) {
    std::vector<int> lines;
    for (const auto& c : engine->cursors) {
        if (!c.hasSelection()) {
            lines.push_back(getLineIdx(engine, c.head));
        } else {
            size_t start = c.start(), end = c.end();
            int lStart = getLineIdx(engine, start), lEnd = getLineIdx(engine, end);
            if (lEnd > lStart) {
                size_t lineStartPos = engine->lineStarts[lEnd];
                if (end == lineStartPos) lEnd--;
            }
            for (int i = lStart; i <= lEnd; ++i) lines.push_back(i);
        }
    }
    std::sort(lines.begin(), lines.end());
    lines.erase(std::unique(lines.begin(), lines.end()), lines.end());
    return lines;
}
void deleteLineCommand(Engine* engine) {
    if (!engine || engine->cursors.empty()) return;
    engine->isRectSelecting = false;
    std::vector<int> lines = getUniqueLineIndices(engine);
    if (lines.empty()) return;
    EditBatch batch;
    batch.beforeCursors = engine->cursors;
    std::vector<std::pair<int, int>> groups;
    int gStart0 = lines[0], prev0 = lines[0];
    for (size_t i = 1; i < lines.size(); ++i) {
        if (lines[i] != prev0 + 1) {
            groups.push_back({ gStart0, prev0 });
            gStart0 = lines[i];
        }
        prev0 = lines[i];
    }
    groups.push_back({ gStart0, prev0 });

    for (int i = (int)groups.size() - 1; i >= 0; --i) {
        int gStart = groups[i].first, gEnd = groups[i].second;
        size_t start = engine->lineStarts[gStart];
        size_t end = (gEnd + 1 < (int)engine->lineStarts.size()) ? engine->lineStarts[gEnd + 1] : engine->pt.length();
        if (end == engine->pt.length() && start > 0) {
            char prev = engine->pt.charAt(start - 1);
            if (prev == '\n') {
                start--;
                if (start > 0 && engine->pt.charAt(start - 1) == '\r') start--;
            } else if (prev == '\r') {
                start--;
            }
        }
        size_t len = end - start;
        if (len > 0) {
            batch.ops.push_back({ EditOp::Erase, start, engine->pt.getRange(start, len) });
            engine->pt.erase(start, len);
            for (auto& c : engine->cursors) {
                if (c.head > start) c.head = (c.head >= start + len) ? c.head - len : start;
                if (c.anchor > start) c.anchor = (c.anchor >= start + len) ? c.anchor - len : start;
            }
        }
    }
    rebuildLineStarts(engine);
    for (auto& c : engine->cursors) {
        c.anchor = c.head;
        c.desiredX = getXFromPos(engine, c.head);
    }
    mergeCursors(engine);
    batch.afterCursors = engine->cursors;
    pushUndoBatch(engine, batch);
    applyBatchToEmmetTabstops(engine, batch);
    ensureCaretVisible(engine);
    notifyPreviewUpdateIfNeeded(engine);
}
void moveLinesCommand(Engine* engine, bool up) {
    if (!engine || engine->cursors.empty()) return;
    engine->isRectSelecting = false;
    std::vector<int> lines = getUniqueLineIndices(engine);
    if (lines.empty()) return;
    if (up && lines.front() == 0) return;
    if (!up && lines.back() >= (int)engine->lineStarts.size() - 1) return;
    EditBatch batch;
    batch.beforeCursors = engine->cursors;
    std::vector<std::pair<int, int>> groups;
    int start = lines[0], prev = lines[0];
    for (size_t i = 1; i < lines.size(); ++i) {
        if (lines[i] != prev + 1) { groups.push_back({ start, prev }); start = lines[i]; }
        prev = lines[i];
    }
    groups.push_back({ start, prev });
    if (up) {
        for (const auto& g : groups) {
            int gStart = g.first, gEnd = g.second, targetLine = gStart - 1;
            size_t posTarget = engine->lineStarts[targetLine], posStart = engine->lineStarts[gStart];
            size_t posEnd = (gEnd + 1 < (int)engine->lineStarts.size()) ? engine->lineStarts[gEnd + 1] : engine->pt.length();
            bool isEOF = (posEnd == engine->pt.length());
            std::string movingText = engine->pt.getRange(posStart, posEnd - posStart);
            size_t moveLen = movingText.length();
            size_t prevLineLen = posStart - posTarget;
            bool movingIsLastNoNewline = (isEOF && (moveLen == 0 || (movingText.back() != '\n' && movingText.back() != '\r')));
            engine->pt.erase(posStart, moveLen);
            batch.ops.push_back({ EditOp::Erase, posStart, movingText });
            if (movingIsLastNoNewline) {
                size_t nlLen = 0;
                if (posStart > 0 && engine->pt.charAt(posStart - 1) == '\n') {
                    nlLen = 1;
                    if (posStart > 1 && engine->pt.charAt(posStart - 2) == '\r') nlLen = 2;
                } else if (posStart > 0 && engine->pt.charAt(posStart - 1) == '\r') {
                    nlLen = 1;
                }
                if (nlLen > 0) {
                    std::string nlStr = engine->pt.getRange(posStart - nlLen, nlLen);
                    engine->pt.erase(posStart - nlLen, nlLen);
                    batch.ops.push_back({ EditOp::Erase, posStart - nlLen, nlStr });
                    movingText += nlStr;
                    moveLen += nlLen;
                }
            }
            engine->pt.insert(posTarget, movingText);
            batch.ops.push_back({ EditOp::Insert, posTarget, movingText });
            for (auto& c : engine->cursors) {
                bool headInA = (c.head >= posStart && c.head < posEnd);
                if (c.head == posEnd && c.hasSelection() && c.end() == c.head) headInA = true;
                if (isEOF && c.head == posEnd) headInA = true;
                bool anchorInA = (c.anchor >= posStart && c.anchor < posEnd);
                if (c.anchor == posEnd && c.hasSelection() && c.end() == c.anchor) anchorInA = true;
                if (isEOF && c.anchor == posEnd) anchorInA = true;
                if (headInA) {
                    if (c.head >= prevLineLen) c.head -= prevLineLen; else c.head = 0;
                } else if (c.head >= posTarget && c.head < posStart) {
                    c.head += moveLen;
                }
                if (anchorInA) {
                    if (c.anchor >= prevLineLen) c.anchor -= prevLineLen; else c.anchor = 0;
                } else if (c.anchor >= posTarget && c.anchor < posStart) {
                    c.anchor += moveLen;
                }
            }
            rebuildLineStarts(engine);
        }
    } else {
        for (int i = (int)groups.size() - 1; i >= 0; --i) {
            int gStart = groups[i].first, gEnd = groups[i].second, swapLine = gEnd + 1;
            size_t posStart = engine->lineStarts[gStart], posEnd = (gEnd + 1 < (int)engine->lineStarts.size()) ? engine->lineStarts[gEnd + 1] : engine->pt.length();
            size_t posSwapEnd = (swapLine + 1 < (int)engine->lineStarts.size()) ? engine->lineStarts[swapLine + 1] : engine->pt.length();
            bool isPosEndEOF = (posEnd == engine->pt.length());
            bool isSwapEndEOF = (posSwapEnd == engine->pt.length());
            std::string movingText = engine->pt.getRange(posStart, posEnd - posStart);
            size_t moveLen = movingText.length();
            size_t swapLineLen = posSwapEnd - posEnd;
            bool movingHasNewline = (moveLen > 0 && (movingText.back() == '\n' || movingText.back() == '\r'));
            engine->pt.erase(posStart, moveLen);
            batch.ops.push_back({ EditOp::Erase, posStart, movingText });
            size_t insertPos = posStart + swapLineLen;
            if (isSwapEndEOF && movingHasNewline) {
                bool precedingCharIsNewline = (insertPos > 0 && (engine->pt.charAt(insertPos - 1) == '\n' || engine->pt.charAt(insertPos - 1) == '\r'));
                if ((insertPos > 0 && !precedingCharIsNewline) || swapLineLen == 0) {
                    std::string nlStr = "\n";
                    if (moveLen >= 2 && movingText[moveLen - 2] == '\r' && movingText[moveLen - 1] == '\n') {
                        nlStr = "\r\n";
                    } else if (movingText.back() == '\r') {
                        nlStr = "\r";
                    }
                    engine->pt.insert(insertPos, nlStr);
                    batch.ops.push_back({ EditOp::Insert, insertPos, nlStr });
                    insertPos += nlStr.size();
                    swapLineLen += nlStr.size();
                    movingText.erase(movingText.size() - nlStr.size());
                    moveLen -= nlStr.size();
                }
            }
            engine->pt.insert(insertPos, movingText);
            batch.ops.push_back({ EditOp::Insert, insertPos, movingText });
            for (auto& c : engine->cursors) {
                bool headInA = (c.head >= posStart && c.head < posEnd);
                if (c.head == posEnd && c.hasSelection() && c.end() == c.head) headInA = true;
                if (isPosEndEOF && c.head == posEnd) headInA = true;
                bool anchorInA = (c.anchor >= posStart && c.anchor < posEnd);
                if (c.anchor == posEnd && c.hasSelection() && c.end() == c.anchor) anchorInA = true;
                if (isPosEndEOF && c.anchor == posEnd) anchorInA = true;
                if (headInA) { c.head += swapLineLen; } else if (c.head >= posEnd && c.head < posSwapEnd) { c.head -= moveLen; }
                if (anchorInA) { c.anchor += swapLineLen; } else if (c.anchor >= posEnd && c.anchor < posSwapEnd) { c.anchor -= moveLen; }
            }
            rebuildLineStarts(engine);
        }
    }
    for (auto& c : engine->cursors) {
        c.desiredX = getXFromPos(engine, c.head);
    }
    batch.afterCursors = engine->cursors;
    pushUndoBatch(engine, batch);
    applyBatchToEmmetTabstops(engine, batch);
    ensureCaretVisible(engine);
    notifyPreviewUpdateIfNeeded(engine);
}
void duplicateLinesCommand(Engine* engine, bool up) {
    if (!engine || engine->cursors.empty()) return;
    engine->isRectSelecting = false;
    std::vector<int> lines = getUniqueLineIndices(engine);
    if (lines.empty()) return;
    EditBatch batch;
    batch.beforeCursors = engine->cursors;
    std::vector<std::pair<int, int>> groups;
    int start = lines[0], prev = lines[0];
    for (size_t i = 1; i < lines.size(); ++i) {
        if (lines[i] != prev + 1) { groups.push_back({ start, prev }); start = lines[i]; }
        prev = lines[i];
    }
    groups.push_back({ start, prev });

    for (int i = (int)groups.size() - 1; i >= 0; --i) {
        int gStart = groups[i].first, gEnd = groups[i].second;
        size_t posStart = engine->lineStarts[gStart];
        size_t posEnd = (gEnd + 1 < (int)engine->lineStarts.size()) ? engine->lineStarts[gEnd + 1] : engine->pt.length();
        std::string blockText = engine->pt.getRange(posStart, posEnd - posStart);
        bool endsWithNewline = (!blockText.empty() && (blockText.back() == '\n' || blockText.back() == '\r'));

        if (!endsWithNewline) {
            std::string toInsert = engine->newlineStr + blockText;
            size_t insLen = toInsert.size();
            engine->pt.insert(posEnd, toInsert);
            batch.ops.push_back({ EditOp::Insert, posEnd, toInsert });
            for (auto& c : engine->cursors) {
                if (!up) {
                    if (c.head >= posStart && c.head <= posEnd) c.head += insLen;
                    else if (c.head > posEnd) c.head += insLen;
                    if (c.anchor >= posStart && c.anchor <= posEnd) c.anchor += insLen;
                    else if (c.anchor > posEnd) c.anchor += insLen;
                } else {
                    if (c.head > posEnd) c.head += insLen;
                    if (c.anchor > posEnd) c.anchor += insLen;
                }
            }
        } else {
            if (up) {
                engine->pt.insert(posStart, blockText);
                batch.ops.push_back({ EditOp::Insert, posStart, blockText });
                size_t insLen = blockText.size();
                for (auto& c : engine->cursors) {
                    if (c.head >= posStart) c.head += insLen;
                    if (c.anchor >= posStart) c.anchor += insLen;
                    if (c.head >= posStart + insLen && c.head < posEnd + insLen) c.head -= insLen;
                    if (c.anchor >= posStart + insLen && c.anchor < posEnd + insLen) c.anchor -= insLen;
                }
            } else {
                engine->pt.insert(posEnd, blockText);
                batch.ops.push_back({ EditOp::Insert, posEnd, blockText });
                size_t insLen = blockText.size();
                for (auto& c : engine->cursors) {
                    if (c.head >= posEnd) c.head += insLen;
                    if (c.anchor >= posEnd) c.anchor += insLen;
                    if (c.head >= posStart && c.head < posEnd) c.head += insLen;
                    if (c.anchor >= posStart && c.anchor < posEnd) c.anchor += insLen;
                }
            }
        }
        rebuildLineStarts(engine);
    }
    for (auto& c : engine->cursors) {
        c.desiredX = getXFromPos(engine, c.head);
    }
    batch.afterCursors = engine->cursors;
    pushUndoBatch(engine, batch);
    applyBatchToEmmetTabstops(engine, batch);
    ensureCaretVisible(engine);
    notifyPreviewUpdateIfNeeded(engine);
}
void toggleCommentCommand(Engine* engine) {
    if (!engine || engine->cursors.empty()) return;
    if (engine->currentSyntax.lineComment.empty() &&
        (engine->currentSyntax.blockCommentStart.empty() || engine->currentSyntax.blockCommentEnd.empty())) {
        return;
    }
    engine->isRectSelecting = false;
    std::vector<int> lines = getUniqueLineIndices(engine);
    if (lines.empty()) return;
    EditBatch batch;
    batch.beforeCursors = engine->cursors;

    struct LineCommentInfo {
        int lineIdx;
        size_t lineStart;
        std::string text;
        size_t firstNonWs;
        size_t lastNonWs;
        bool isBlank;
        bool isCommented;
        size_t openRemLen;
        size_t closeRemLen;
    };
    std::vector<LineCommentInfo> infos;
    infos.reserve(lines.size());

    bool useLineComment = !engine->currentSyntax.lineComment.empty();
    const std::string& lineTok = engine->currentSyntax.lineComment;
    const std::string& blkOpen = engine->currentSyntax.blockCommentStart;
    const std::string& blkClose = engine->currentSyntax.blockCommentEnd;
    bool isBat = useLineComment && (Emmet::toLowerStr(lineTok) == "rem");

    bool hasNonBlank = false;
    bool allCommented = true;
    size_t minIndent = std::string::npos;

    for (int lineIdx : lines) {
        if (lineIdx < 0 || lineIdx >= (int)engine->lineStarts.size()) continue;
        size_t start = engine->lineStarts[lineIdx];
        size_t end = (lineIdx + 1 < (int)engine->lineStarts.size()) ? engine->lineStarts[lineIdx + 1] : engine->pt.length();
        std::string s = engine->pt.getRange(start, end - start);
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
        size_t f = 0;
        while (f < s.size() && (s[f] == ' ' || s[f] == '\t')) f++;
        size_t l = s.size();
        while (l > f && (s[l - 1] == ' ' || s[l - 1] == '\t')) l--;
        bool blank = (f >= s.size());
        bool commented = false;
        size_t openRem = 0;
        size_t closeRem = 0;

        if (!blank) {
            hasNonBlank = true;
            if (minIndent == std::string::npos || f < minIndent) minIndent = f;
            if (useLineComment) {
                if (isBat) {
                    if (f + 2 <= s.size() && s.compare(f, 2, "::") == 0) {
                        commented = true;
                        openRem = (f + 2 < s.size() && s[f + 2] == ' ') ? 3 : 2;
                    } else if (f + 3 <= s.size() && Emmet::toLowerStr(s.substr(f, 3)) == "rem" && (f + 3 == s.size() || s[f + 3] == ' ' || s[f + 3] == '\t')) {
                        commented = true;
                        openRem = (f + 3 < s.size() && s[f + 3] == ' ') ? 4 : 3;
                    }
                } else if (f + lineTok.size() <= s.size() && s.compare(f, lineTok.size(), lineTok) == 0) {
                    commented = true;
                    openRem = (f + lineTok.size() < s.size() && s[f + lineTok.size()] == ' ') ? (lineTok.size() + 1) : lineTok.size();
                }
            } else {
                if (l - f >= blkOpen.size() + blkClose.size() &&
                    s.compare(f, blkOpen.size(), blkOpen) == 0 &&
                    s.compare(l - blkClose.size(), blkClose.size(), blkClose) == 0) {
                    commented = true;
                    openRem = (f + blkOpen.size() < l - blkClose.size() && s[f + blkOpen.size()] == ' ') ? (blkOpen.size() + 1) : blkOpen.size();
                    size_t closePos = l - blkClose.size();
                    closeRem = (closePos > f + openRem && s[closePos - 1] == ' ') ? (blkClose.size() + 1) : blkClose.size();
                }
            }
            if (!commented) allCommented = false;
        }
        infos.push_back({ lineIdx, start, std::move(s), f, l, blank, commented, openRem, closeRem });
    }

    if (!hasNonBlank) allCommented = false;

    auto applyInsert = [&](size_t pos, const std::string& ins, bool advanceCaretAtPos) {
        engine->pt.insert(pos, ins);
        batch.ops.push_back({ EditOp::Insert, pos, ins });
        size_t len = ins.size();
        for (auto& c : engine->cursors) {
            if (c.hasSelection()) {
                if (c.head > pos) c.head += len;
                if (c.anchor > pos) c.anchor += len;
            } else {
                if (advanceCaretAtPos ? (c.head >= pos) : (c.head > pos)) {
                    c.head += len;
                    c.anchor = c.head;
                }
            }
        }
    };

    auto applyErase = [&](size_t pos, size_t rem) {
        if (rem == 0) return;
        std::string deleted = engine->pt.getRange(pos, rem);
        engine->pt.erase(pos, rem);
        batch.ops.push_back({ EditOp::Erase, pos, deleted });
        for (auto& c : engine->cursors) {
            if (c.head > pos) c.head = (c.head >= pos + rem) ? (c.head - rem) : pos;
            if (c.anchor > pos) c.anchor = (c.anchor >= pos + rem) ? (c.anchor - rem) : pos;
        }
    };

    for (auto it = infos.rbegin(); it != infos.rend(); ++it) {
        const auto& info = *it;
        if (allCommented) {
            if (info.isBlank || !info.isCommented) continue;
            if (useLineComment) {
                applyErase(info.lineStart + info.firstNonWs, info.openRemLen);
            } else {
                size_t closeErasePos = info.lineStart + info.lastNonWs - info.closeRemLen;
                applyErase(closeErasePos, info.closeRemLen);
                applyErase(info.lineStart + info.firstNonWs, info.openRemLen);
            }
        } else {
            if (hasNonBlank && info.isBlank) continue;
            if (useLineComment) {
                size_t indentOffset = hasNonBlank ? std::min(info.firstNonWs, minIndent) : info.text.size();
                std::string ins = lineTok + " ";
                applyInsert(info.lineStart + indentOffset, ins, true);
            } else {
                if (!info.isBlank) {
                    std::string closeIns = " " + blkClose;
                    applyInsert(info.lineStart + info.lastNonWs, closeIns, false);
                    size_t indentOffset = std::min(info.firstNonWs, minIndent);
                    std::string openIns = blkOpen + " ";
                    applyInsert(info.lineStart + indentOffset, openIns, true);
                } else {
                    size_t pos = info.lineStart + info.text.size();
                    std::string closeIns = " " + blkClose;
                    applyInsert(pos, closeIns, false);
                    std::string openIns = blkOpen + " ";
                    applyInsert(pos, openIns, true);
                }
            }
        }
    }

    if (!batch.ops.empty()) {
        rebuildLineStarts(engine);
        for (auto& c : engine->cursors) {
            c.desiredX = getXFromPos(engine, c.head);
        }
        batch.afterCursors = engine->cursors;
        pushUndoBatch(engine, batch);
        applyBatchToEmmetTabstops(engine, batch);
        ensureCaretVisible(engine);
        notifyPreviewUpdateIfNeeded(engine);
    }
}
bool tryExpandEmmet(Engine* engine) {
    if (!engine || engine->cursors.empty() || engine->isRectSelecting) return false;
    for (const auto& c : engine->cursors) {
        if (c.hasSelection()) return false;
    }
    if (engine->cursors.size() == 1 && engine->activeEmmetSession.active &&
        engine->activeEmmetSession.currentGroupIndex >= 0 &&
        engine->activeEmmetSession.currentGroupIndex < (int)engine->activeEmmetSession.groups.size() &&
        !engine->activeEmmetSession.groups[engine->activeEmmetSession.currentGroupIndex].ranges.empty()) {
        const auto& r = engine->activeEmmetSession.groups[engine->activeEmmetSession.currentGroupIndex].ranges[0];
        size_t curStart = engine->activeEmmetSession.baseOffset + r.first;
        size_t curEnd = engine->activeEmmetSession.baseOffset + r.second;
        if (engine->cursors[0].head < curStart || engine->cursors[0].head > curEnd) {
            engine->activeEmmetSession.clear();
        } else if (curStart == curEnd) {
            return false;
        }
    }

    auto getEmmetModeAndContext = [&](size_t cursorPos, size_t lineStartPos, bool& outInsideCssBlock) -> Emmet::Mode {
        outInsideCssBlock = false;
        std::string ext = engine->currentFileExt;
        if (!ext.empty() && ext[0] == '.') ext = ext.substr(1);
        ext = Emmet::toLowerStr(ext);

        if (ext == "css" || ext == "scss" || ext == "sass" || ext == "less" || ext == "styl" ||
            ext == "stylus" || ext == "pcss" || ext == "postcss" || ext == "wxss") {
            outInsideCssBlock = true;
            return Emmet::Mode::Css;
        }
        if (ext == "jsx" || ext == "tsx") return Emmet::Mode::Jsx;
        if (ext == "xml" || ext == "svg" || ext == "xhtml" || ext == "xht" || ext == "xsl" ||
            ext == "xslt" || ext == "xsd" || ext == "rss" || ext == "atom" || ext == "mathml" ||
            ext == "xaml" || ext == "plist" || ext == "wsdl" || ext == "csproj" || ext == "vcxproj" ||
            ext == "props" || ext == "targets") {
            return Emmet::Mode::Xml;
        }
        Emmet::Mode mode = Emmet::Mode::Auto;
        if (ext == "html" || ext == "htm" || ext == "shtml" || ext == "vue" || ext == "svelte" ||
            ext == "astro" || ext == "php" || ext == "phtml" || ext == "erb" || ext == "ejs" ||
            ext == "hbs" || ext == "handlebars" || ext == "mustache" || ext == "twig" || ext == "njk" ||
            ext == "liquid" || ext == "latte" || ext == "ftl" || ext == "vm" || ext == "jinja" ||
            ext == "jinja2" || ext == "j2" || ext == "cfm" || ext == "cfml" || ext == "cshtml" ||
            ext == "razor" || ext == "jsp" || ext == "asp" || ext == "aspx" || ext == "mdx") {
            mode = Emmet::Mode::Html;
        } else if (ext == "tsv" || ext == "csv" || ext == "c" || ext == "cpp" || ext == "cc" ||
                   ext == "cxx" || ext == "h" || ext == "hpp" || ext == "hxx" || ext == "py" ||
                   ext == "rb" || ext == "go" || ext == "rs" || ext == "java" || ext == "cs" ||
                   ext == "swift" || ext == "kt" || ext == "scala" || ext == "lua" || ext == "pl" ||
                   ext == "sh" || ext == "bash" || ext == "zsh" || ext == "bat" || ext == "cmd" ||
                   ext == "ps1" || ext == "sql" || ext == "json" || ext == "yaml" || ext == "yml" ||
                   ext == "toml" || ext == "ini" || ext == "cfg" || ext == "conf" || ext == "log") {
            mode = Emmet::Mode::CodeStrict;
        }
        size_t searchLen = std::min(cursorPos, (size_t)32768);
        if (searchLen > 0) {
            std::string pre = engine->pt.getRange(cursorPos - searchLen, searchLen);
            std::string preLower = Emmet::toLowerStr(pre);
            size_t lastStyleOpen = preLower.rfind("<style");
            size_t lastStyleClose = preLower.rfind("</style");
            if (lastStyleOpen != std::string::npos && (lastStyleClose == std::string::npos || lastStyleOpen > lastStyleClose)) {
                size_t gt = preLower.find('>', lastStyleOpen);
                if (gt != std::string::npos) outInsideCssBlock = true;
            }
        }
        return mode;
    };

    struct CursorExpansion {
        int cursorIdx;
        size_t erasePos;
        size_t eraseLen;
        Emmet::ExpandResult result;
    };
    std::vector<CursorExpansion> expansions;
    expansions.reserve(engine->cursors.size());

    for (size_t i = 0; i < engine->cursors.size(); ++i) {
        const Cursor& c = engine->cursors[i];
        int lineIdx = getLineIdx(engine, c.head);
        if (lineIdx < 0 || lineIdx >= (int)engine->lineStarts.size()) return false;
        size_t lineStart = engine->lineStarts[lineIdx];
        size_t lineEnd = (lineIdx + 1 < (int)engine->lineStarts.size()) ? engine->lineStarts[lineIdx + 1] : engine->pt.length();
        if (c.head < lineStart || c.head > lineEnd) return false;
        std::string lineText = engine->pt.getRange(lineStart, lineEnd - lineStart);
        while (!lineText.empty() && (lineText.back() == '\n' || lineText.back() == '\r')) lineText.pop_back();
        size_t caretCol = c.head - lineStart;
        if (caretCol == 0 || caretCol > lineText.size()) return false;

        bool insideCssBlock = false;
        Emmet::Mode mode = getEmmetModeAndContext(c.head, lineStart, insideCssBlock);
        Emmet::ExpandResult res = Emmet::expandOnLine(lineText, caretCol, mode, insideCssBlock, engine->newlineStr);
        if (!res.matched) return false;

        size_t erasePos = lineStart + res.abbrStartCol;
        expansions.push_back({ (int)i, erasePos, res.abbrLen, std::move(res) });
    }

    EditBatch batch;
    batch.beforeCursors = engine->cursors;
    std::sort(expansions.begin(), expansions.end(), [](const CursorExpansion& a, const CursorExpansion& b) {
        return a.erasePos > b.erasePos;
    });
    for (size_t k = 0; k < expansions.size(); ++k) {
        if (k > 0 && expansions[k].erasePos + expansions[k].eraseLen > expansions[k - 1].erasePos) return false;
    }

    for (const auto& exp : expansions) {
        std::string deleted = engine->pt.getRange(exp.erasePos, exp.eraseLen);
        engine->pt.erase(exp.erasePos, exp.eraseLen);
        batch.ops.push_back({ EditOp::Erase, exp.erasePos, deleted });
        engine->pt.insert(exp.erasePos, exp.result.expanded);
        batch.ops.push_back({ EditOp::Insert, exp.erasePos, exp.result.expanded });

        long long delta = (long long)exp.result.expanded.size() - (long long)exp.eraseLen;
        for (size_t ci = 0; ci < engine->cursors.size(); ++ci) {
            if ((int)ci == exp.cursorIdx) continue;
            Cursor& other = engine->cursors[ci];
            if (other.head >= exp.erasePos + exp.eraseLen) other.head = (size_t)((long long)other.head + delta);
            if (other.anchor >= exp.erasePos + exp.eraseLen) other.anchor = (size_t)((long long)other.anchor + delta);
        }

        Cursor& cur = engine->cursors[exp.cursorIdx];
        if (!exp.result.tabstops.empty()) {
            cur.anchor = exp.erasePos + exp.result.tabstops[0].startOffset;
            cur.head = exp.erasePos + exp.result.tabstops[0].endOffset;
        } else {
            cur.anchor = cur.head = exp.erasePos + exp.result.expanded.size();
        }
    }

    rebuildLineStarts(engine);
    for (auto& c : engine->cursors) {
        c.desiredX = getXFromPos(engine, c.head);
    }

    engine->activeEmmetSession.clear();
    if (expansions.size() == 1 && expansions[0].result.tabstops.size() > 1) {
        engine->activeEmmetSession.baseOffset = expansions[0].erasePos;
        for (size_t i = 0; i < expansions[0].result.tabstops.size(); ++i) {
            Emmet::TabstopGroup g;
            g.id = (int)(i + 1);
            g.ranges.push_back({ expansions[0].result.tabstops[i].startOffset, expansions[0].result.tabstops[i].endOffset });
            engine->activeEmmetSession.groups.push_back(std::move(g));
        }
        engine->activeEmmetSession.currentGroupIndex = 0;
        engine->activeEmmetSession.active = true;
    }

    batch.afterCursors = engine->cursors;
    pushUndoBatch(engine, batch);
    ensureCaretVisible(engine);
    notifyPreviewUpdateIfNeeded(engine);
    return true;
}
bool jumpEmmetTabstop(Engine* engine, bool forward) {
    if (!engine || !engine->activeEmmetSession.active || engine->activeEmmetSession.groups.empty()) return false;
    int nextIdx = engine->activeEmmetSession.currentGroupIndex + (forward ? 1 : -1);
    if (nextIdx < 0 || nextIdx >= (int)engine->activeEmmetSession.groups.size()) {
        if (forward) engine->activeEmmetSession.active = false;
        return false;
    }
    engine->activeEmmetSession.currentGroupIndex = nextIdx;
    const auto& grp = engine->activeEmmetSession.groups[nextIdx];
    engine->cursors.clear();
    for (const auto& r : grp.ranges) {
        size_t s = std::min(engine->pt.length(), engine->activeEmmetSession.baseOffset + r.first);
        size_t e = std::min(engine->pt.length(), engine->activeEmmetSession.baseOffset + r.second);
        engine->cursors.push_back({ e, s, getXFromPos(engine, e) });
    }
    if (grp.id == 0 && nextIdx == (int)engine->activeEmmetSession.groups.size() - 1) {
        engine->activeEmmetSession.active = false;
    }
    ensureCaretVisible(engine);
    return true;
}
char getMatchingBracketChar(char c) {
    switch (c) {
        case '(': return ')';
        case ')': return '(';
        case '{': return '}';
        case '}': return '{';
        case '[': return ']';
        case ']': return '[';
        default: return 0;
    }
}
bool isForwardBracket(char c) {
    return c == '(' || c == '{' || c == '[';
}
size_t findMatchingBracketFromIter(Engine* engine, size_t pos, char openB, char closeB, bool forward) {
    const size_t MAX_SCAN = 200000;
    size_t len = engine->pt.length();
    int depth = 1;
    size_t scanned = 0;
    if (forward) {
        size_t cur = pos + 1;
        while (cur < len && scanned < MAX_SCAN) {
            char ch = engine->pt.charAt(cur);
            if (ch == openB) depth++;
            else if (ch == closeB) {
                depth--;
                if (depth == 0) return cur;
            }
            cur++;
            scanned++;
        }
    } else {
        if (pos == 0) return std::string::npos;
        size_t cur = pos - 1;
        while (scanned < MAX_SCAN) {
            char ch = engine->pt.charAt(cur);
            if (ch == closeB) depth++;
            else if (ch == openB) {
                depth--;
                if (depth == 0) return cur;
            }
            if (cur == 0) break;
            cur--;
            scanned++;
        }
    }
    return std::string::npos;
}
bool getAdjacentBrackets(Engine* engine, size_t caret, size_t& b1, size_t& b2) {
    size_t len = engine->pt.length();
    if (len == 0) return false;
    if (caret < len) {
        char ch = engine->pt.charAt(caret);
        char match = getMatchingBracketChar(ch);
        if (match != 0) {
            bool fwd = isForwardBracket(ch);
            size_t mPos = findMatchingBracketFromIter(engine, caret, fwd ? ch : match, fwd ? match : ch, fwd);
            if (mPos != std::string::npos) {
                b1 = caret;
                b2 = mPos;
                return true;
            }
        }
    }
    if (caret > 0 && caret - 1 < len) {
        char ch = engine->pt.charAt(caret - 1);
        char match = getMatchingBracketChar(ch);
        if (match != 0) {
            bool fwd = isForwardBracket(ch);
            size_t mPos = findMatchingBracketFromIter(engine, caret - 1, fwd ? ch : match, fwd ? match : ch, fwd);
            if (mPos != std::string::npos) {
                b1 = caret - 1;
                b2 = mPos;
                return true;
            }
        }
    }
    return false;
}
void jumpToMatchingBracketCommand(Engine* engine, bool select) {
    if (!engine || engine->cursors.empty()) return;
    Cursor& c = engine->cursors.back();
    size_t b1 = 0, b2 = 0;
    if (getAdjacentBrackets(engine, c.head, b1, b2)) {
        size_t target = b2;
        if (!select) c.anchor = target;
        c.head = target;
        c.desiredX = getXFromPos(engine, c.head);
        ensureCaretVisible(engine);
    }
}
void convertSelectedTextCommand(Engine* engine, bool toUpper) {
    if (!engine || engine->cursors.empty()) return;
    bool hasSel = false;
    for (const auto& c : engine->cursors) if (c.hasSelection()) { hasSel = true; break; }
    if (!hasSel) return;
    EditBatch batch;
    batch.beforeCursors = engine->cursors;
    std::vector<size_t> indices(engine->cursors.size());
    std::iota(indices.begin(), indices.end(), 0);
    std::sort(indices.begin(), indices.end(), [&](size_t a, size_t b) {
        return engine->cursors[a].start() > engine->cursors[b].start();
    });
    for (size_t idx : indices) {
        Cursor& c = engine->cursors[idx];
        if (!c.hasSelection()) continue;
        size_t st = c.start(), len = c.end() - st;
        std::string orig = engine->pt.getRange(st, len);
        std::string conv;
        conv.reserve(orig.size());
        const char* p = orig.data();
        const char* end = p + orig.size();
        while (p < end) {
            const char* charStart = p;
            uint32_t cp = decodeUtf8(&p, end);
            if (toUpper) {
                if (cp >= 'a' && cp <= 'z') conv.push_back((char)(cp - 32));
                else if (cp >= 0xFF41 && cp <= 0xFF5A) {
                    uint32_t u = cp - 32;
                    conv.push_back((char)(0xE0 | (u >> 12)));
                    conv.push_back((char)(0x80 | ((u >> 6) & 0x3F)));
                    conv.push_back((char)(0x80 | (u & 0x3F)));
                } else conv.append(charStart, p - charStart);
            } else {
                if (cp >= 'A' && cp <= 'Z') conv.push_back((char)(cp + 32));
                else if (cp >= 0xFF21 && cp <= 0xFF3A) {
                    uint32_t u = cp + 32;
                    conv.push_back((char)(0xE0 | (u >> 12)));
                    conv.push_back((char)(0x80 | ((u >> 6) & 0x3F)));
                    conv.push_back((char)(0x80 | (u & 0x3F)));
                } else conv.append(charStart, p - charStart);
            }
        }
        engine->pt.erase(st, len);
        batch.ops.push_back({ EditOp::Erase, st, orig });
        engine->pt.insert(st, conv);
        batch.ops.push_back({ EditOp::Insert, st, conv });
    }
    rebuildLineStarts(engine);
    for (auto& c : engine->cursors) c.desiredX = getXFromPos(engine, c.head);
    batch.afterCursors = engine->cursors;
    pushUndoBatch(engine, batch);
    applyBatchToEmmetTabstops(engine, batch);
    notifyPreviewUpdateIfNeeded(engine);
}
void addCursorCommand(Engine* engine, bool up) {
    if (!engine || engine->cursors.empty()) return;
    engine->isRectSelecting = false;
    Cursor ref = up ? engine->cursors.front() : engine->cursors.back();
    for (const auto& c : engine->cursors) {
        if (up && c.head < ref.head) ref = c;
        if (!up && c.head > ref.head) ref = c;
    }
    int lineIdx = getLineIdx(engine, ref.head);
    int targetLine = up ? (lineIdx - 1) : (lineIdx + 1);
    if (targetLine < 0 || targetLine >= (int)engine->lineStarts.size()) return;
    size_t newPos = getPosFromLineAndX(engine, targetLine, ref.desiredX);
    engine->cursors.push_back({ newPos, newPos, ref.desiredX });
    mergeCursors(engine);
    ensureCaretVisible(engine);
}
void moveRectSelectionCommand(Engine* engine, int dLine, int dCol) {
    if (!engine || engine->cursors.empty() || engine->lineStarts.empty()) return;
    if (!engine->isRectSelecting) {
        engine->isRectSelecting = true;
        engine->rectAnchorPos = engine->cursors.front().anchor;
        engine->rectAnchorX = getXFromPos(engine, engine->rectAnchorPos);
    }
    Cursor last = engine->cursors.back();
    int headLine = getLineIdx(engine, last.head);
    float headX = last.desiredX;
    if (dLine != 0) {
        headLine = std::clamp(headLine + dLine, 0, (int)engine->lineStarts.size() - 1);
    }
    if (dCol != 0) {
        headX = std::max(engine->gutterWidth, headX + dCol * engine->charWidth);
    }
    int anchorLine = getLineIdx(engine, engine->rectAnchorPos);
    int minLine = std::min(anchorLine, headLine);
    int maxLine = std::max(anchorLine, headLine);
    engine->cursors.clear();
    auto pushLineCursor = [&](int li) {
        size_t aPos = getPosFromLineAndX(engine, li, engine->rectAnchorX);
        size_t hPos = getPosFromLineAndX(engine, li, headX);
        engine->cursors.push_back({ hPos, aPos, headX });
    };
    if (headLine >= anchorLine) {
        for (int li = minLine; li <= maxLine; ++li) pushLineCursor(li);
    } else {
        for (int li = maxLine; li >= minLine; --li) pushLineCursor(li);
    }
    ensureCaretVisible(engine);
}
bool handlePreviewTaskToggleCommand(Engine* engine, int targetLineIdx) {
    if (!engine || targetLineIdx < 0 || targetLineIdx >= (int)engine->lineStarts.size()) return false;
    size_t s = engine->lineStarts[targetLineIdx];
    size_t e = (targetLineIdx + 1 < (int)engine->lineStarts.size()) ? engine->lineStarts[targetLineIdx + 1] : engine->pt.length();
    std::string lineStr = engine->pt.getRange(s, e - s);
    size_t stateOffset = 0;
    if (!MiuPreview::findTaskCheckboxOffsetInLine(lineStr, stateOffset)) return false;
    char curState = lineStr[stateOffset];
    std::string newChar = (curState == ' ') ? "x" : " ";
    size_t docPos = s + stateOffset;
    EditBatch batch;
    batch.beforeCursors = engine->cursors;
    std::string oldChar(1, curState);
    engine->pt.erase(docPos, 1);
    batch.ops.push_back({ EditOp::Erase, docPos, oldChar });
    engine->pt.insert(docPos, newChar);
    batch.ops.push_back({ EditOp::Insert, docPos, newChar });
    batch.afterCursors = engine->cursors;
    applyBatchToEmmetTabstops(engine, batch);
    engine->editEpoch++;
    if (targetLineIdx < (int)engine->lineCaches.size()) {
        auto& lc = engine->lineCaches[targetLineIdx];
        lc.isShaped = false;
        lc.isWrapped = false;
        lc.glyphs.clear();
        lc.wrapSegments.clear();
        lc.syntaxEditEpoch = 0;
        lc.syntaxColors.clear();
    }
    if ((int)engine->commentStateCache.size() > targetLineIdx + 1) {
        engine->commentStateCache.resize(targetLineIdx + 1);
    }
    pushUndoBatch(engine, batch);
    notifyPreviewUpdateIfNeeded(engine);
    return true;
}
static std::string NormalizeNewlines(const std::string& input, const std::string& targetNewline) {
    return MiuCore::NormalizeLineEndings(input, targetNewline.empty() ? std::string_view("\n") : std::string_view(targetNewline));
}
// Caller MUST hold g_engineMutex; g_imeMutex MUST NOT be held on entry (so g_imeMutex is never held across Java upcalls).
static void drainImeQueueLocked(Engine* engine, bool fromRenderLoop = false) {
    if (!fromRenderLoop) {
        requestNativeRedraw(2);
    }
    if (!engine) return;
    std::vector<ImeAction> actions;
    {
        std::lock_guard<std::mutex> imeLock(g_imeMutex);
        if (g_imeQueue.empty()) return;
        actions.reserve(g_imeQueue.size());
        while (!g_imeQueue.empty()) {
            actions.push_back(std::move(g_imeQueue.front()));
            g_imeQueue.pop_front();
        }
    }
    if (fromRenderLoop && !actions.empty()) {
        requestNativeRedraw(2);
    }
    for (const auto& ev : actions) {
        if (ev.type == ImeEvent::Commit) {
            engine->imeComp.clear();
            if (ev.text == "\n" || ev.text == "\r" || ev.text == "\r\n") {
                insertNewlineWithAutoIndent(engine);
            } else {
                insertAtCursors(engine, NormalizeNewlines(ev.text, engine->newlineStr));
            }
        } else if (ev.type == ImeEvent::Composing) {
            engine->imeComp = ev.text;
            if (!engine->cursors.empty()) {
                int lineIdx = getLineIdx(engine, engine->cursors.back().head);
                if (lineIdx >= 0 && lineIdx < (int)engine->lineCaches.size()) {
                    engine->lineCaches[lineIdx].isShaped = false;
                }
                if (!engine->imeComp.empty()) {
                    ensureCaretVisible(engine);
                }
            }
        } else if (ev.type == ImeEvent::FinishComposing) {
            if (!engine->imeComp.empty()) {
                std::string textToCommit = NormalizeNewlines(engine->imeComp, engine->newlineStr);
                engine->imeComp.clear();
                insertAtCursors(engine, textToCommit);
            }
        } else if (ev.type == ImeEvent::Delete) {
            backspaceAtCursors(engine);
        } else if (ev.type == ImeEvent::DeleteForward) {
            deleteForwardAtCursors(engine);
        } else if (ev.type == ImeEvent::DeleteSurroundingUtf16) {
            deleteSurroundingUtf16AtCursors(engine, ev.beforeLen, ev.afterLen);
        }
    }
}
extern "C" {
static void utf8ToU16Vec(const std::string& utf8, std::vector<jchar>& u16) {
    u16.clear();
    if (utf8.empty()) return;
    u16.reserve(std::min(utf8.size(), (size_t)16 * 1024 * 1024));
    size_t i = 0, n = utf8.size();
    while (i < n) {
        if (u16.size() + 2 > (size_t)INT_MAX) break;
        unsigned char c = (unsigned char)utf8[i];
        uint32_t cp = 0xFFFD;
        if (c < 0x80) {
            cp = c;
            i += 1;
        } else if ((c & 0xE0) == 0xC0 && i + 1 < n && ((unsigned char)utf8[i + 1] & 0xC0) == 0x80) {
            cp = ((c & 0x1F) << 6) | ((unsigned char)utf8[i + 1] & 0x3F);
            if (cp < 0x80) cp = 0xFFFD;
            i += 2;
        } else if ((c & 0xF0) == 0xE0 && i + 2 < n &&
                   ((unsigned char)utf8[i + 1] & 0xC0) == 0x80 &&
                   ((unsigned char)utf8[i + 2] & 0xC0) == 0x80) {
            cp = ((c & 0x0F) << 12) | (((unsigned char)utf8[i + 1] & 0x3F) << 6) | ((unsigned char)utf8[i + 2] & 0x3F);
            if (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF)) cp = 0xFFFD;
            i += 3;
        } else if ((c & 0xF8) == 0xF0 && i + 3 < n &&
                   ((unsigned char)utf8[i + 1] & 0xC0) == 0x80 &&
                   ((unsigned char)utf8[i + 2] & 0xC0) == 0x80 &&
                   ((unsigned char)utf8[i + 3] & 0xC0) == 0x80) {
            cp = ((c & 0x07) << 18) | (((unsigned char)utf8[i + 1] & 0x3F) << 12) |
                 (((unsigned char)utf8[i + 2] & 0x3F) << 6) | ((unsigned char)utf8[i + 3] & 0x3F);
            if (cp < 0x10000 || cp > 0x10FFFF) cp = 0xFFFD;
            i += 4;
        } else {
            i += 1;
        }
        if (cp <= 0xFFFF) {
            u16.push_back((jchar)cp);
        } else {
            cp -= 0x10000;
            u16.push_back((jchar)(0xD800 + (cp >> 10)));
            u16.push_back((jchar)(0xDC00 + (cp & 0x3FF)));
        }
    }
}
static jstring utf8ToJString(JNIEnv* env, const std::string& utf8) {
    if (!env) return nullptr;
    if (utf8.empty()) {
        jstring emptyStr = env->NewStringUTF("");
        if (!emptyStr || env->ExceptionCheck()) {
            env->ExceptionClear();
            return nullptr;
        }
        return emptyStr;
    }
    std::vector<jchar> u16;
    utf8ToU16Vec(utf8, u16);
    jstring res = env->NewString(u16.data(), (jsize)u16.size());
    if (!res || env->ExceptionCheck()) {
        env->ExceptionClear();
        return nullptr;
    }
    return res;
}
static jbyteArray ConvertFromUtf8(JNIEnv* env, const std::string& utf8Text, MiuEncoding enc, const std::string& charset, bool* outEncodingError = nullptr) {
    if (outEncodingError) *outEncodingError = false;
    if (!env) return nullptr;
    if (enc == ENC_UTF8_NOBOM || enc == ENC_UTF8_BOM) {
        size_t bomSize = (enc == ENC_UTF8_BOM) ? 3 : 0;
        if (utf8Text.size() > (size_t)INT_MAX - bomSize) return nullptr;
        jbyteArray finalArray = env->NewByteArray((jsize)(bomSize + utf8Text.size()));
        if (!finalArray || env->ExceptionCheck()) {
            env->ExceptionClear();
            return nullptr;
        }
        if (bomSize == 3) {
            const uint8_t bom[3] = { 0xEF, 0xBB, 0xBF };
            env->SetByteArrayRegion(finalArray, 0, 3, (const jbyte*)bom);
        }
        if (!utf8Text.empty()) {
            env->SetByteArrayRegion(finalArray, (jsize)bomSize, (jsize)utf8Text.size(), (const jbyte*)utf8Text.data());
        }
        return finalArray;
    }
    if (enc == ENC_UTF16LE || enc == ENC_UTF16BE) {
        bool be = (enc == ENC_UTF16BE);
        std::string out = MiuCore::Utf8ToUtf16Bytes(utf8Text.data(), utf8Text.size(), be, true);
        if (out.size() > (size_t)INT_MAX) return nullptr;
        jbyteArray finalArray = env->NewByteArray((jsize)out.size());
        if (!finalArray || env->ExceptionCheck()) {
            env->ExceptionClear();
            return nullptr;
        }
        if (!out.empty()) {
            env->SetByteArrayRegion(finalArray, 0, (jsize)out.size(), (const jbyte*)out.data());
        }
        return finalArray;
    }
    // ENC_LOCAL: strict lossless conversion via CharsetEncoder with CodingErrorAction.REPORT (NO silent '?' replacement or UTF-8 fallback)
    jstring javaStr = utf8ToJString(env, utf8Text);
    if (!javaStr) return nullptr;
    jstring targetCharsetStr = utf8ToJString(env, charset.empty() ? "UTF-8" : charset);
    if (!targetCharsetStr) {
        env->DeleteLocalRef(javaStr);
        return nullptr;
    }
    jclass charsetCls = env->FindClass("java/nio/charset/Charset");
    jclass encoderCls = env->FindClass("java/nio/charset/CharsetEncoder");
    jclass actionCls = env->FindClass("java/nio/charset/CodingErrorAction");
    jclass charBufCls = env->FindClass("java/nio/CharBuffer");
    jclass byteBufCls = env->FindClass("java/nio/ByteBuffer");
    jclass charCodingExCls = env->FindClass("java/nio/charset/CharacterCodingException");
    jclass illegalArgExCls = env->FindClass("java/lang/IllegalArgumentException");
    if (!charsetCls || !encoderCls || !actionCls || !charBufCls || !byteBufCls || env->ExceptionCheck()) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        if (charsetCls) env->DeleteLocalRef(charsetCls);
        if (encoderCls) env->DeleteLocalRef(encoderCls);
        if (actionCls) env->DeleteLocalRef(actionCls);
        if (charBufCls) env->DeleteLocalRef(charBufCls);
        if (byteBufCls) env->DeleteLocalRef(byteBufCls);
        if (charCodingExCls) env->DeleteLocalRef(charCodingExCls);
        if (illegalArgExCls) env->DeleteLocalRef(illegalArgExCls);
        env->DeleteLocalRef(targetCharsetStr);
        env->DeleteLocalRef(javaStr);
        return nullptr;
    }
    auto cleanupClasses = [&]() {
        env->DeleteLocalRef(charsetCls);
        env->DeleteLocalRef(encoderCls);
        env->DeleteLocalRef(actionCls);
        env->DeleteLocalRef(charBufCls);
        env->DeleteLocalRef(byteBufCls);
        if (charCodingExCls) env->DeleteLocalRef(charCodingExCls);
        if (illegalArgExCls) env->DeleteLocalRef(illegalArgExCls);
        env->DeleteLocalRef(targetCharsetStr);
        env->DeleteLocalRef(javaStr);
    };
    jmethodID forNameMid = env->GetStaticMethodID(charsetCls, "forName", "(Ljava/lang/String;)Ljava/nio/charset/Charset;");
    jmethodID newEncoderMid = env->GetMethodID(charsetCls, "newEncoder", "()Ljava/nio/charset/CharsetEncoder;");
    jfieldID reportFid = env->GetStaticFieldID(actionCls, "REPORT", "Ljava/nio/charset/CodingErrorAction;");
    jmethodID onMalformedMid = env->GetMethodID(encoderCls, "onMalformedInput", "(Ljava/nio/charset/CodingErrorAction;)Ljava/nio/charset/CharsetEncoder;");
    jmethodID onUnmappableMid = env->GetMethodID(encoderCls, "onUnmappableCharacter", "(Ljava/nio/charset/CodingErrorAction;)Ljava/nio/charset/CharsetEncoder;");
    jmethodID encodeMid = env->GetMethodID(encoderCls, "encode", "(Ljava/nio/CharBuffer;)Ljava/nio/ByteBuffer;");
    jmethodID wrapMid = env->GetStaticMethodID(charBufCls, "wrap", "(Ljava/lang/CharSequence;)Ljava/nio/CharBuffer;");
    jmethodID remainingMid = env->GetMethodID(byteBufCls, "remaining", "()I");
    jmethodID getMid = env->GetMethodID(byteBufCls, "get", "([B)Ljava/nio/ByteBuffer;");
    if (!forNameMid || !newEncoderMid || !reportFid || !onMalformedMid || !onUnmappableMid ||
        !encodeMid || !wrapMid || !remainingMid || !getMid || env->ExceptionCheck()) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        cleanupClasses();
        return nullptr;
    }
    jobject csObj = env->CallStaticObjectMethod(charsetCls, forNameMid, targetCharsetStr);
    if (env->ExceptionCheck() || !csObj) {
        jthrowable ex = env->ExceptionOccurred();
        if (ex) {
            env->ExceptionClear();
            if (outEncodingError && illegalArgExCls && env->IsInstanceOf(ex, illegalArgExCls)) {
                *outEncodingError = true;
            }
            env->DeleteLocalRef(ex);
        }
        if (csObj) env->DeleteLocalRef(csObj);
        cleanupClasses();
        return nullptr;
    }
    jobject encoderObj = env->CallObjectMethod(csObj, newEncoderMid);
    jobject reportObj = env->GetStaticObjectField(actionCls, reportFid);
    if (env->ExceptionCheck() || !encoderObj || !reportObj) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        if (reportObj) env->DeleteLocalRef(reportObj);
        if (encoderObj) env->DeleteLocalRef(encoderObj);
        env->DeleteLocalRef(csObj);
        cleanupClasses();
        return nullptr;
    }
    jobject encRet1 = env->CallObjectMethod(encoderObj, onMalformedMid, reportObj);
    if (encRet1) env->DeleteLocalRef(encRet1);
    jobject encRet2 = env->CallObjectMethod(encoderObj, onUnmappableMid, reportObj);
    if (encRet2) env->DeleteLocalRef(encRet2);
    jobject charBufObj = env->CallStaticObjectMethod(charBufCls, wrapMid, javaStr);
    if (env->ExceptionCheck() || !charBufObj) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        if (charBufObj) env->DeleteLocalRef(charBufObj);
        env->DeleteLocalRef(reportObj);
        env->DeleteLocalRef(encoderObj);
        env->DeleteLocalRef(csObj);
        cleanupClasses();
        return nullptr;
    }
    jobject byteBufObj = env->CallObjectMethod(encoderObj, encodeMid, charBufObj);
    if (env->ExceptionCheck() || !byteBufObj) {
        jthrowable ex = env->ExceptionOccurred();
        if (ex) {
            env->ExceptionClear();
            if (outEncodingError &&
                ((charCodingExCls && env->IsInstanceOf(ex, charCodingExCls)) ||
                 (illegalArgExCls && env->IsInstanceOf(ex, illegalArgExCls)))) {
                *outEncodingError = true;
            }
            env->DeleteLocalRef(ex);
        }
        if (byteBufObj) env->DeleteLocalRef(byteBufObj);
        env->DeleteLocalRef(charBufObj);
        env->DeleteLocalRef(reportObj);
        env->DeleteLocalRef(encoderObj);
        env->DeleteLocalRef(csObj);
        cleanupClasses();
        return nullptr;
    }
    jint rem = env->CallIntMethod(byteBufObj, remainingMid);
    jbyteArray resultArray = nullptr;
    if (!env->ExceptionCheck() && rem >= 0) {
        resultArray = env->NewByteArray(rem);
        if (resultArray && !env->ExceptionCheck() && rem > 0) {
            jobject getRet = env->CallObjectMethod(byteBufObj, getMid, resultArray);
            if (getRet) env->DeleteLocalRef(getRet);
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                env->DeleteLocalRef(resultArray);
                resultArray = nullptr;
            }
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
            if (resultArray) env->DeleteLocalRef(resultArray);
            resultArray = nullptr;
        }
    } else if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }
    env->DeleteLocalRef(byteBufObj);
    env->DeleteLocalRef(charBufObj);
    env->DeleteLocalRef(reportObj);
    env->DeleteLocalRef(encoderObj);
    env->DeleteLocalRef(csObj);
    cleanupClasses();
    return resultArray;
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_commitText(JNIEnv* env, jobject thiz, jstring text) {
    if (!text || !g_engineActive.load(std::memory_order_acquire)) return;
    std::string raw = jstringToUtf8(env, text);
    enqueueImeEvent({ ImeEvent::Commit, std::move(raw) });
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_setComposingText(JNIEnv* env, jobject thiz, jstring text) {
    if (!text || !g_engineActive.load(std::memory_order_acquire)) return;
    std::string raw = jstringToUtf8(env, text);
    enqueueImeEvent({ ImeEvent::Composing, std::move(raw) });
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_deleteSurroundingText(JNIEnv* env, jobject thiz) {
    if (!g_engineActive.load(std::memory_order_acquire)) return;
    enqueueImeEvent({ ImeEvent::Delete, "" });
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_deleteSurroundingTextUtf16(JNIEnv* env, jobject thiz, jint beforeLength, jint afterLength) {
    if (!g_engineActive.load(std::memory_order_acquire)) return;
    int b = std::clamp((int)beforeLength, 0, 65536);
    int a = std::clamp((int)afterLength, 0, 65536);
    enqueueImeEvent({ ImeEvent::DeleteSurroundingUtf16, "", b, a });
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_updateVisibleHeight(JNIEnv* env, jobject thiz, jint bottomInset) {
    std::unique_lock<std::mutex> lock(g_engineMutex);
    Engine* eng = waitEngineReady(lock, env, thiz);
    if (!eng) return;
    float oldInset = eng->bottomInset;
    eng->bottomInset = (float)bottomInset;
    eng->isKeyboardShowing = (bottomInset > 0);
    if (eng->bottomInset > oldInset) {
        ensureCaretVisible(eng);
    }
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_updateTopMargin(JNIEnv* env, jobject thiz, jint topMargin) {
    std::unique_lock<std::mutex> lock(g_engineMutex);
    Engine* eng = waitEngineReady(lock, env, thiz);
    if (!eng) return;
    float newTop = (float)std::max(0, (int)topMargin);
    if (std::abs(eng->topMargin - newTop) <= 0.5f) return;
    eng->topMargin = newTop;
    if (eng->isWindowReady && eng->app && eng->app->window != nullptr && !eng->isAsyncParsing.load(std::memory_order_acquire)) {
        int totalVisRows = getTotalVisualRows(eng);
        float visibleH = getEditorVisibleH(eng);
        float contentH = totalVisRows * eng->lineHeight + eng->topMargin + eng->lineHeight;
        float maxScrollY = std::max(0.0f, contentH - visibleH);
        eng->scrollY = std::clamp(eng->scrollY, 0.0f, maxScrollY);
    } else if (eng->scrollY < 0.0f) {
        eng->scrollY = 0.0f;
    }
    if (eng->isKeyboardShowing) {
        ensureCaretVisible(eng);
    }
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_updateHorizontalMargins(JNIEnv* env, jobject thiz, jint leftInset, jint rightInset) {
    std::unique_lock<std::mutex> lock(g_engineMutex);
    Engine* eng = waitEngineReady(lock, env, thiz);
    if (!eng) return;
    float newL = (float)std::max(0, (int)leftInset);
    float newR = (float)std::max(0, (int)rightInset);
    if (std::abs(eng->leftMargin - newL) <= 0.5f && std::abs(eng->rightMargin - newR) <= 0.5f) return;
    eng->leftMargin = newL;
    eng->rightMargin = newR;
    updateGutterWidth(eng);
    for (auto& lc : eng->lineCaches) lc.isWrapped = false;
    if (eng->isWindowReady && eng->app && eng->app->window != nullptr && !eng->isAsyncParsing.load(std::memory_order_acquire)) {
        int totalVisRows = getTotalVisualRows(eng);
        float visibleH = getEditorVisibleH(eng);
        float contentH = totalVisRows * eng->lineHeight + eng->topMargin + eng->lineHeight;
        float maxScrollY = std::max(0.0f, contentH - visibleH);
        eng->scrollY = std::clamp(eng->scrollY, 0.0f, maxScrollY);
    } else if (eng->scrollY < 0.0f) {
        eng->scrollY = 0.0f;
    }
    if (eng->isKeyboardShowing) {
        ensureCaretVisible(eng);
    }
}
#include "palette_jni.inl"
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_cmdNewDocument(JNIEnv* env, jobject thiz) {
    std::unique_lock<std::mutex> lock(g_engineMutex);
    Engine* eng = waitEngineReady(lock, env, thiz);
    if (!eng) return;
    clearImeQueue();
    performNewDocument(eng);
    rebuildLineStarts(eng);
    ensureCaretVisible(eng);
}
JNIEXPORT jboolean JNICALL Java_jp_hack_miu_MainActivity_cmdOpenDocument(JNIEnv* env, jobject thiz, jstring path) {
    if (!path) return JNI_FALSE;
    std::string strPath = jstringToUtf8(env, path);
    bool success = false;
    if (!strPath.empty()) {
        std::unique_lock<std::mutex> lock(g_engineMutex);
        Engine* eng = waitEngineReady(lock, env, thiz);
        if (!eng) return JNI_FALSE;
        success = openDocumentFromFile(eng, strPath, env);
        if (success) {
            clearImeQueue();
            ensureCaretVisible(eng);
        }
    }
    return success ? JNI_TRUE : JNI_FALSE;
}
JNIEXPORT jstring JNICALL Java_jp_hack_miu_MainActivity_cmdGetCharset(JNIEnv* env, jobject thiz) {
    std::string cs = "UTF-8";
    {
        std::lock_guard<std::mutex> lock(g_engineMutex);
        if (g_engine && !g_engine->currentCharset.empty()) {
            cs = g_engine->currentCharset;
        }
    }
    return utf8ToJString(env, cs);
}
JNIEXPORT jboolean JNICALL Java_jp_hack_miu_MainActivity_cmdIsDirty(JNIEnv* env, jobject thiz) {
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if (!g_engine) return JNI_FALSE;
    drainImeQueueLocked(g_engine);
    return g_engine->isDirty ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jstring JNICALL Java_jp_hack_miu_MainActivity_cmdGetTextContent(JNIEnv* env, jobject thiz) {
    std::string text;
    {
        std::lock_guard<std::mutex> lock(g_engineMutex);
        if (!g_engine) return utf8ToJString(env, "");
        drainImeQueueLocked(g_engine);
        text = g_engine->pt.getRange(0, g_engine->pt.length());
    }
    return utf8ToJString(env, text);
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_cmdMarkSaved(JNIEnv* env, jobject thiz) {
    std::unique_lock<std::mutex> lock(g_engineMutex);
    Engine* eng = waitEngineReady(lock, env, thiz);
    if (!eng) return;
    eng->savedUndoIndex = getUndoCurrentIndex(eng);
    eng->savedUndoUnreachable = false;
    bool wasDirty = eng->isDirty;
    eng->isDirty = false;
    if (wasDirty) {
        updateTitleBarIfNeeded(eng);
    }
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_cmdSetSearchOptions(JNIEnv* env, jobject thiz, jstring query, jstring replace, jboolean matchCase, jboolean wholeWord, jboolean regex) {
    std::string qStr = query ? jstringToUtf8(env, query) : "";
    std::string rStr = replace ? jstringToUtf8(env, replace) : "";
    std::unique_lock<std::mutex> lock(g_engineMutex);
    Engine* eng = waitEngineReady(lock, env, thiz);
    if (!eng) return;
    drainImeQueueLocked(eng);
    eng->searchQuery = std::move(qStr);
    eng->replaceQuery = std::move(rStr);
    eng->searchMatchCase = matchCase;
    eng->searchWholeWord = wholeWord;
    eng->searchRegex = regex;
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_cmdFindNext(JNIEnv* env, jobject thiz, jboolean forward) {
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if (!g_engine) return;
    drainImeQueueLocked(g_engine);
    findNextCommand(g_engine, forward);
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_cmdReplaceNext(JNIEnv* env, jobject thiz) {
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if (!g_engine) return;
    drainImeQueueLocked(g_engine);
    replaceNextCommand(g_engine);
}
JNIEXPORT jint JNICALL Java_jp_hack_miu_MainActivity_cmdReplaceAll(JNIEnv* env, jobject thiz) {
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if (!g_engine) return 0;
    drainImeQueueLocked(g_engine);
    return replaceAllCommand(g_engine);
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_finishComposingTextNative(JNIEnv* env, jobject thiz) {
    if (!g_engineActive.load(std::memory_order_acquire)) return;
    enqueueImeEvent({ ImeEvent::FinishComposing, "" });
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_cmdSetDisplayFileName(JNIEnv* env, jobject thiz, jstring name) {
    if (!name) return;
    std::string strName = jstringToUtf8(env, name);
    std::unique_lock<std::mutex> lock(g_engineMutex);
    Engine* eng = waitEngineReady(lock, env, thiz);
    if (!eng) return;
    eng->displayFileName = std::move(strName);
    eng->manualLanguageOverride = false;
    loadSyntaxForEngine(eng, eng->displayFileName);
    updateTitleBarIfNeeded(eng);
    notifyPreviewUpdateIfNeeded(eng);
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_cmdTop(JNIEnv* env, jobject thiz) {
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if (!g_engine) return;
    drainImeQueueLocked(g_engine);
    g_engine->isRectSelecting = false;
    g_engine->scrollY = 0.0f;
    g_engine->isFlinging = false;
    g_engine->velocityY = 0.0f;
    g_engine->cursors.clear();
    g_engine->cursors.push_back({0, 0, getXFromPos(g_engine, 0)});
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_cmdBottom(JNIEnv* env, jobject thiz) {
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if (!g_engine) return;
    drainImeQueueLocked(g_engine);
    g_engine->isRectSelecting = false;
    size_t len = g_engine->pt.length();
    g_engine->cursors.clear();
    g_engine->cursors.push_back({len, len, getXFromPos(g_engine, len)});
    ensureCaretVisible(g_engine);
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_cmdGoToLine(JNIEnv* env, jobject thiz, jint line) {
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if (!g_engine) return;
    drainImeQueueLocked(g_engine);
    g_engine->isRectSelecting = false;
    int totalLines = (int)g_engine->lineStarts.size();
    if (totalLines == 0) return;
    int target = line;
    if (target < 1) target = 1;
    if (target > totalLines) target = totalLines;
    int lineIdx = target - 1;
    size_t newPos = g_engine->lineStarts[lineIdx];
    g_engine->cursors.clear();
    g_engine->cursors.push_back({newPos, newPos, getXFromPos(g_engine, newPos)});
    ensureCaretVisible(g_engine);
}
JNIEXPORT jint JNICALL Java_jp_hack_miu_MainActivity_cmdGetCurrentLine(JNIEnv* env, jobject thiz) {
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if (!g_engine) return 1;
    drainImeQueueLocked(g_engine);
    size_t pos = g_engine->cursors.empty() ? 0 : g_engine->cursors.back().head;
    return getLineIdx(g_engine, pos) + 1;
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_cmdUndo(JNIEnv* env, jobject thiz) {
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if (!g_engine) return;
    drainImeQueueLocked(g_engine);
    performUndo(g_engine);
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_cmdRedo(JNIEnv* env, jobject thiz) {
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if (!g_engine) return;
    drainImeQueueLocked(g_engine);
    performRedo(g_engine);
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_cmdSelectAll(JNIEnv* env, jobject thiz) {
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if (!g_engine) return;
    drainImeQueueLocked(g_engine);
    g_engine->isRectSelecting = false;
    g_engine->cursors.clear();
    g_engine->cursors.push_back({g_engine->pt.length(), 0, 0.0f});
    ensureCaretVisible(g_engine);
}
JNIEXPORT jstring JNICALL Java_jp_hack_miu_MainActivity_cmdCopy(JNIEnv* env, jobject thiz) {
    std::string t;
    {
        std::lock_guard<std::mutex> lock(g_engineMutex);
        if (!g_engine) return utf8ToJString(env, "");
        drainImeQueueLocked(g_engine);
        t = internalCopy(g_engine);
    }
    return utf8ToJString(env, t);
}
static void deleteSelectionOrCurrentLinesForCut(Engine* engine) {
    if (!engine || engine->cursors.empty()) return;
    bool hasSelection = false;
    for (const auto& c : engine->cursors) { if (c.hasSelection()) { hasSelection = true; break; } }
    if (hasSelection) {
        insertAtCursors(engine, "");
    } else {
        if (engine->pt.length() == 0 || engine->lineStarts.empty()) return;
        std::vector<Cursor> delRanges;
        for (const auto& c : engine->cursors) {
            int lineIdx = getLineIdx(engine, c.head);
            size_t start = engine->lineStarts[lineIdx];
            size_t end = (lineIdx + 1 < (int)engine->lineStarts.size()) ? engine->lineStarts[lineIdx + 1] : engine->pt.length();
            if (end == engine->pt.length() && start > 0) {
                char prev = engine->pt.charAt(start - 1);
                if (prev == '\n') {
                    start--;
                    if (start > 0 && engine->pt.charAt(start - 1) == '\r') start--;
                } else if (prev == '\r') start--;
            }
            delRanges.push_back({ end, start, 0.0f });
        }
        engine->cursors = delRanges;
        insertAtCursors(engine, "");
    }
}
JNIEXPORT jstring JNICALL Java_jp_hack_miu_MainActivity_cmdCut(JNIEnv* env, jobject thiz) {
    std::string t;
    {
        std::lock_guard<std::mutex> lock(g_engineMutex);
        if (!g_engine) return utf8ToJString(env, "");
        drainImeQueueLocked(g_engine);
        t = internalCopy(g_engine);
        deleteSelectionOrCurrentLinesForCut(g_engine);
    }
    return utf8ToJString(env, t);
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_cmdDeleteForCut(JNIEnv* env, jobject thiz) {
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if (!g_engine) return;
    drainImeQueueLocked(g_engine);
    deleteSelectionOrCurrentLinesForCut(g_engine);
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_cmdPaste(JNIEnv* env, jobject thiz, jstring text) {
    if (!text) return;
    std::string rawStr = jstringToUtf8(env, text);
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if (!g_engine) return;
    drainImeQueueLocked(g_engine);
    std::string normalizedStr = NormalizeNewlines(rawStr, g_engine->newlineStr);
    insertAtCursors(g_engine, normalizedStr);
}
JNIEXPORT jbyteArray JNICALL Java_jp_hack_miu_MainActivity_cmdGetSaveData(JNIEnv* env, jobject thiz) {
    if (!env) return nullptr;
    std::string utf8Text;
    MiuEncoding enc = ENC_UTF8_NOBOM;
    std::string charset = "UTF-8";
    {
        std::lock_guard<std::mutex> lock(g_engineMutex);
        if (!g_engine) return nullptr;
        drainImeQueueLocked(g_engine);
        g_engine->lastSaveWasEncodingError = false;
        utf8Text = g_engine->pt.getRange(0, g_engine->pt.length());
        enc = g_engine->currentEncoding;
        charset = g_engine->currentCharset;
    }
    bool encErr = false;
    jbyteArray out = ConvertFromUtf8(env, utf8Text, enc, charset, &encErr);
    if (!out && encErr) {
        std::lock_guard<std::mutex> lock(g_engineMutex);
        if (g_engine) g_engine->lastSaveWasEncodingError = true;
    }
    return out;
}
JNIEXPORT jboolean JNICALL Java_jp_hack_miu_MainActivity_cmdWasLastSaveEncodingError(JNIEnv* env, jobject thiz) {
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if (!g_engine) return JNI_FALSE;
    return g_engine->lastSaveWasEncodingError ? JNI_TRUE : JNI_FALSE;
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_cmdSetEncodingUtf8(JNIEnv* env, jobject thiz) {
    std::unique_lock<std::mutex> lock(g_engineMutex);
    Engine* eng = waitEngineReady(lock, env, thiz);
    if (!eng) return;
    eng->currentEncoding = ENC_UTF8_NOBOM;
    eng->currentCharset = "UTF-8";
    eng->lastSaveWasEncodingError = false;
}
JNIEXPORT jstring JNICALL Java_jp_hack_miu_MainActivity_cmdGetAutoSearchText(JNIEnv* env, jobject thiz) {
    std::string result;
    {
        std::lock_guard<std::mutex> lock(g_engineMutex);
        if (!g_engine) return utf8ToJString(env, "");
        drainImeQueueLocked(g_engine);
        std::pair<std::string, bool> target = getHighlightTarget(g_engine);
        std::string candidate = target.first;
        bool isWord = target.second;
        bool hasSelection = !g_engine->cursors.empty() && g_engine->cursors.back().hasSelection();
        result = g_engine->searchQuery;
        if (hasSelection) {
            if (!candidate.empty()) {
                result = candidate;
            }
        } else {
            if (g_engine->searchQuery.empty() && !candidate.empty() && isWord) {
                result = candidate;
            }
        }
        g_engine->searchQuery = result;
    }
    return utf8ToJString(env, result);
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_cmdMoveCursor(JNIEnv* env, jobject thiz, jint direction, jboolean isCtrl, jboolean keepAnchor) {
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if (!g_engine) return;
    drainImeQueueLocked(g_engine);
    g_engine->isRectSelecting = false;
    size_t len = g_engine->pt.length();
    int totalVisRows = getTotalVisualRows(g_engine);
    for (auto& c : g_engine->cursors) {
        if (direction == 0) {
            if (!keepAnchor && c.hasSelection()) {
                c.head = c.start(); c.anchor = c.head;
            } else if (c.head > 0) {
                if (isCtrl) {
                    size_t p = c.head;
                    p--;
                    while (p > 0 && ((unsigned char)g_engine->pt.charAt(p) & 0xC0) == 0x80) p--;
                    char ch = g_engine->pt.charAt(p);
                    if (ch == '\n') {
                        if (p > 0 && g_engine->pt.charAt(p - 1) == '\r') p--;
                    } else if (ch != '\r') {
                        bool isWord = isWordChar(ch);
                        while (p > 0) {
                            size_t prev = p - 1;
                            while (prev > 0 && ((unsigned char)g_engine->pt.charAt(prev) & 0xC0) == 0x80) prev--;
                            char prevCh = g_engine->pt.charAt(prev);
                            if (prevCh == '\r' || prevCh == '\n' || isWordChar(prevCh) != isWord) break;
                            p = prev;
                        }
                    }
                    c.head = p;
                } else {
                    int lineIdx = getLineIdx(g_engine, c.head);
                    size_t prevPos = 0;
                    bool found = false;
                    if (lineIdx >= 0 && lineIdx < (int)g_engine->lineStarts.size()) {
                        ensureLineShaped(g_engine, lineIdx);
                        const auto& cache = g_engine->lineCaches[lineIdx];
                        for (const auto& sg : cache.glyphs) {
                            if (!sg.isIME && sg.cluster < c.head) {
                                if (!found || sg.cluster > prevPos) {
                                    prevPos = sg.cluster;
                                    found = true;
                                }
                            }
                        }
                    }
                    if (found) {
                        c.head = prevPos;
                    } else {
                        size_t lineStart = (lineIdx >= 0 && lineIdx < (int)g_engine->lineStarts.size()) ? g_engine->lineStarts[lineIdx] : 0;
                        if (c.head > lineStart) {
                            c.head = lineStart;
                        } else {
                            size_t p = c.head - 1;
                            if (p > 0 && g_engine->pt.charAt(p - 1) == '\r' && g_engine->pt.charAt(p) == '\n') p--;
                            c.head = p;
                        }
                    }
                }
                if (!keepAnchor) c.anchor = c.head;
            }
            c.desiredX = getXFromPos(g_engine, c.head);
        } else if (direction == 1) {
            if (!keepAnchor && c.hasSelection()) {
                c.head = c.end(); c.anchor = c.head;
            } else if (c.head < len) {
                if (isCtrl) {
                    size_t p = c.head;
                    char ch = g_engine->pt.charAt(p);
                    if (ch == '\r' || ch == '\n') {
                        p++;
                        if (p < len && ch == '\r' && g_engine->pt.charAt(p) == '\n') p++;
                    } else {
                        bool isWord = isWordChar(ch);
                        while (p < len) {
                            size_t next = p + 1;
                            while (next < len && ((unsigned char)g_engine->pt.charAt(next) & 0xC0) == 0x80) next++;
                            if (next >= len) { p = len; break; }
                            char nextCh = g_engine->pt.charAt(next);
                            if (nextCh == '\r' || nextCh == '\n' || isWordChar(nextCh) != isWord) {
                                p = next; break;
                            }
                            p = next;
                        }
                    }
                    c.head = p;
                } else {
                    int lineIdx = getLineIdx(g_engine, c.head);
                    size_t nextPos = len;
                    bool found = false;
                    size_t textEnd = len;
                    if (lineIdx >= 0 && lineIdx < (int)g_engine->lineStarts.size()) {
                        ensureLineShaped(g_engine, lineIdx);
                        const auto& cache = g_engine->lineCaches[lineIdx];
                        for (const auto& sg : cache.glyphs) {
                            if (!sg.isIME && sg.cluster > c.head) {
                                if (!found || sg.cluster < nextPos) {
                                    nextPos = sg.cluster;
                                    found = true;
                                }
                            }
                        }
                        size_t end = (lineIdx + 1 < (int)g_engine->lineStarts.size()) ? g_engine->lineStarts[lineIdx + 1] : len;
                        textEnd = end;
                        if (textEnd > g_engine->lineStarts[lineIdx] && g_engine->pt.charAt(textEnd - 1) == '\n') textEnd--;
                        if (textEnd > g_engine->lineStarts[lineIdx] && g_engine->pt.charAt(textEnd - 1) == '\r') textEnd--;
                    }
                    if (found) {
                        c.head = nextPos;
                    } else {
                        if (c.head < textEnd) {
                            c.head = textEnd;
                        } else {
                            size_t p = c.head;
                            if (p + 1 < len && g_engine->pt.charAt(p) == '\r' && g_engine->pt.charAt(p + 1) == '\n') p += 2;
                            else p++;
                            c.head = p;
                        }
                    }
                }
                if (!keepAnchor) c.anchor = c.head;
            }
            c.desiredX = getXFromPos(g_engine, c.head);
        } else if (direction == 2 || direction == 3) {
            if (isCtrl) {
                if (direction == 2) {
                    c.head = 0;
                } else {
                    c.head = len;
                }
                if (!keepAnchor) c.anchor = c.head;
                c.desiredX = getXFromPos(g_engine, c.head);
            } else {
                int curLine = 0, curSub = 0, curVisRow = 0;
                float curX = 0.0f;
                getVisualPosForDocPos(g_engine, c.head, curLine, curSub, curVisRow, curX);
                int targetVisRow = (direction == 2) ? (curVisRow - 1) : (curVisRow + 1);
                if (targetVisRow >= 0 && targetVisRow < totalVisRows) {
                    float targetVirtualY = targetVisRow * g_engine->lineHeight + (g_engine->lineHeight * 0.5f);
                    float touchY = targetVirtualY - g_engine->scrollY + g_engine->topMargin;
                    float touchX = c.desiredX - (g_engine->wordWrapEnabled ? 0.0f : g_engine->scrollX);
                    size_t newPos = getDocPosFromPoint(g_engine, touchX, touchY);
                    c.head = newPos;
                    if (!keepAnchor) c.anchor = newPos;
                } else {
                    if (direction == 2) {
                        c.head = 0;
                        if (!keepAnchor) c.anchor = 0;
                        c.desiredX = getXFromPos(g_engine, 0);
                    } else {
                        c.head = len;
                        if (!keepAnchor) c.anchor = len;
                        c.desiredX = getXFromPos(g_engine, len);
                    }
                }
            }
        }
    }
    mergeCursors(g_engine);
    ensureCaretVisible(g_engine);
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_deleteForwardText(JNIEnv* env, jobject thiz) {
    if (!g_engineActive.load(std::memory_order_acquire)) return;
    enqueueImeEvent({ ImeEvent::DeleteForward, "" });
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_cmdMoveHomeEnd(JNIEnv* env, jobject thiz, jboolean isHome, jboolean isCtrl, jboolean keepAnchor) {
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if (!g_engine) return;
    drainImeQueueLocked(g_engine);
    g_engine->isRectSelecting = false;
    size_t len = g_engine->pt.length();
    for (auto& c : g_engine->cursors) {
        if (isHome) {
            if (isCtrl) {
                c.head = 0;
            } else if (g_engine->wordWrapEnabled) {
                int lineIdx = 0, subIdx = 0, visRow = 0;
                float x = 0.0f;
                getVisualPosForDocPos(g_engine, c.head, lineIdx, subIdx, visRow, x);
                if (lineIdx >= 0 && lineIdx < (int)g_engine->lineCaches.size() && subIdx < (int)g_engine->lineCaches[lineIdx].wrapSegments.size()) {
                    c.head = g_engine->lineCaches[lineIdx].wrapSegments[subIdx].byteStart;
                }
            } else {
                int lineIdx = getLineIdx(g_engine, c.head);
                if (lineIdx >= 0 && lineIdx < (int)g_engine->lineStarts.size()) {
                    c.head = g_engine->lineStarts[lineIdx];
                } else {
                    c.head = 0;
                }
            }
        } else {
            if (isCtrl) {
                c.head = len;
            } else if (g_engine->wordWrapEnabled) {
                int lineIdx = 0, subIdx = 0, visRow = 0;
                float x = 0.0f;
                getVisualPosForDocPos(g_engine, c.head, lineIdx, subIdx, visRow, x);
                if (lineIdx >= 0 && lineIdx < (int)g_engine->lineCaches.size() && subIdx < (int)g_engine->lineCaches[lineIdx].wrapSegments.size()) {
                    c.head = g_engine->lineCaches[lineIdx].wrapSegments[subIdx].byteEnd;
                }
            } else {
                int lineIdx = getLineIdx(g_engine, c.head);
                if (lineIdx >= 0 && lineIdx < (int)g_engine->lineStarts.size()) {
                    size_t lineEnd = (lineIdx + 1 < (int)g_engine->lineStarts.size()) ? g_engine->lineStarts[lineIdx + 1] : len;
                    if (lineEnd > g_engine->lineStarts[lineIdx] && g_engine->pt.charAt(lineEnd - 1) == '\n') lineEnd--;
                    if (lineEnd > g_engine->lineStarts[lineIdx] && g_engine->pt.charAt(lineEnd - 1) == '\r') lineEnd--;
                    c.head = lineEnd;
                } else {
                    c.head = len;
                }
            }
        }
        if (!keepAnchor) {
            c.anchor = c.head;
        }
        c.desiredX = getXFromPos(g_engine, c.head);
    }
    mergeCursors(g_engine);
    ensureCaretVisible(g_engine);
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_cmdSelectNextOccurrence(JNIEnv* env, jobject thiz) {
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if (!g_engine || g_engine->cursors.empty()) return;
    drainImeQueueLocked(g_engine);
    g_engine->isRectSelecting = false;

    Cursor c = g_engine->cursors.back();

    if (!c.hasSelection()) {
        size_t targetPos = c.head;
        if (targetPos > 0) {
            char currChar = targetPos < g_engine->pt.length() ? g_engine->pt.charAt(targetPos) : '\0';
            char prevChar = g_engine->pt.charAt(targetPos - 1);
            if (!isWordChar(currChar) && isWordChar(prevChar)) { targetPos--; }
        }
        size_t s, e;
        getWordBoundaries(g_engine, targetPos, s, e);
        if (s != e) {
            g_engine->cursors.clear();
            g_engine->cursors.push_back({e, s, getXFromPos(g_engine, e)});
        }
        ensureCaretVisible(g_engine);
        return;
    }

    size_t start = c.start();
    size_t len = c.end() - start;
    std::string query = g_engine->pt.getRange(start, len);

    size_t matchLen = 0;
    size_t nextPos = findText(g_engine, std::max(c.head, c.anchor), query, true, true, false, false, &matchLen);

    if (nextPos != std::string::npos) {
        for (const auto& cur : g_engine->cursors) {
            if (cur.start() == nextPos) return;
        }
        size_t newHead = nextPos + matchLen;
        g_engine->cursors.push_back({newHead, nextPos, getXFromPos(g_engine, newHead)});
        ensureCaretVisible(g_engine);
    }
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_cmdClearSelectionAndMultiCursor(JNIEnv* env, jobject thiz) {
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if (!g_engine || g_engine->cursors.empty()) return;
    drainImeQueueLocked(g_engine);
    g_engine->isRectSelecting = false;
    g_engine->activeEmmetSession.clear();
    Cursor lastCursor = g_engine->cursors.back();
    if (g_engine->cursors.size() > 1 || lastCursor.hasSelection()) {
        g_engine->cursors.clear();
        lastCursor.anchor = lastCursor.head;
        g_engine->cursors.push_back(lastCursor);
        ensureCaretVisible(g_engine);
    }
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_cmdPageMove(JNIEnv* env, jobject thiz, jboolean isUp, jboolean keepAnchor) {
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if (!g_engine) return;
    drainImeQueueLocked(g_engine);
    g_engine->isRectSelecting = false;
    float visibleH = getEditorVisibleH(g_engine) - g_engine->topMargin;
    if (visibleH < g_engine->lineHeight) visibleH = g_engine->lineHeight * 5.0f;
    int linesPerPage = (int)(visibleH / g_engine->lineHeight);
    if (linesPerPage > 1) linesPerPage -= 1;
    if (linesPerPage < 1) linesPerPage = 1;
    size_t len = g_engine->pt.length();
    int totalVisRows = getTotalVisualRows(g_engine);
    for (auto& c : g_engine->cursors) {
        int curLine = 0, curSub = 0, curVisRow = 0;
        float curX = 0.0f;
        getVisualPosForDocPos(g_engine, c.head, curLine, curSub, curVisRow, curX);
        int targetVisRow = isUp ? (curVisRow - linesPerPage) : (curVisRow + linesPerPage);
        if (targetVisRow >= 0 && targetVisRow < totalVisRows) {
            float targetVirtualY = targetVisRow * g_engine->lineHeight + (g_engine->lineHeight * 0.5f);
            float touchY = targetVirtualY - g_engine->scrollY + g_engine->topMargin;
            float touchX = c.desiredX - (g_engine->wordWrapEnabled ? 0.0f : g_engine->scrollX);
            size_t newPos = getDocPosFromPoint(g_engine, touchX, touchY);
            c.head = newPos;
            if (!keepAnchor) c.anchor = newPos;
        } else {
            if (isUp) {
                c.head = 0;
                if (!keepAnchor) c.anchor = 0;
                c.desiredX = getXFromPos(g_engine, 0);
            } else {
                c.head = len;
                if (!keepAnchor) c.anchor = len;
                c.desiredX = getXFromPos(g_engine, len);
            }
        }
    }
    mergeCursors(g_engine);
    ensureCaretVisible(g_engine);
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_cmdIndentLines(JNIEnv* env, jobject thiz, jboolean isUnindent) {
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if (!g_engine || g_engine->cursors.empty()) return;
    drainImeQueueLocked(g_engine);
    bool hasSelection = false;
    for (const auto& c : g_engine->cursors) {
        if (c.hasSelection()) { hasSelection = true; break; }
    }
    if (!isUnindent) {
        if (!hasSelection && g_engine->cursors.size() == 1) {
            if (tryExpandEmmet(g_engine)) return;
        }
        if (jumpEmmetTabstop(g_engine, true)) return;
        if (!hasSelection) {
            insertAtCursors(g_engine, "\t");
            return;
        }
    } else {
        if (jumpEmmetTabstop(g_engine, false)) return;
    }
    std::vector<int> lines = getUniqueLineIndices(g_engine);
    if (lines.empty()) return;
    EditBatch batch;
    batch.beforeCursors = g_engine->cursors;
    std::sort(lines.rbegin(), lines.rend());
    for (int lineIdx : lines) {
        size_t pos = g_engine->lineStarts[lineIdx];
        if (isUnindent) {
            if (pos >= g_engine->pt.length()) continue;
            char c = g_engine->pt.charAt(pos);
            size_t eraseLen = 0;
            if (c == '\t') {
                eraseLen = 1;
            } else if (c == ' ') {
                while (eraseLen < 4 && (pos + eraseLen) < g_engine->pt.length() && g_engine->pt.charAt(pos + eraseLen) == ' ') {
                    eraseLen++;
                }
            }
            if (eraseLen > 0) {
                std::string deleted = g_engine->pt.getRange(pos, eraseLen);
                g_engine->pt.erase(pos, eraseLen);
                batch.ops.push_back({ EditOp::Erase, pos, deleted });
                for (auto& cur : g_engine->cursors) {
                    if (cur.head > pos) cur.head -= std::min(cur.head - pos, eraseLen);
                    if (cur.anchor > pos) cur.anchor -= std::min(cur.anchor - pos, eraseLen);
                }
            }
        } else {
            std::string indentStr = "\t";
            g_engine->pt.insert(pos, indentStr);
            batch.ops.push_back({ EditOp::Insert, pos, indentStr });
            for (auto& c : g_engine->cursors) {
                if (!c.hasSelection()) {
                    if (c.head >= pos) c.head += indentStr.size();
                    if (c.anchor >= pos) c.anchor += indentStr.size();
                } else {
                    if (c.head < c.anchor) {
                        if (c.head > pos) c.head += indentStr.size();
                        if (c.anchor >= pos) c.anchor += indentStr.size();
                    } else {
                        if (c.anchor > pos) c.anchor += indentStr.size();
                        if (c.head >= pos) c.head += indentStr.size();
                    }
                }
            }
        }
    }
    if (!batch.ops.empty()) {
        rebuildLineStarts(g_engine);
        for (auto& c : g_engine->cursors) {
            c.desiredX = getXFromPos(g_engine, c.head);
        }
        batch.afterCursors = g_engine->cursors;
        pushUndoBatch(g_engine, batch);
        applyBatchToEmmetTabstops(g_engine, batch);
        ensureCaretVisible(g_engine);
        notifyPreviewUpdateIfNeeded(g_engine);
    }
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_cmdZoom(JNIEnv* env, jobject thiz, jint mode) {
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if (!g_engine) return;
    drainImeQueueLocked(g_engine);
    float newSize = g_engine->currentFontSize;
    if (mode == 0) {
        newSize = 48.0f;
    } else if (mode > 0) {
        newSize *= 1.2f;
    } else {
        newSize /= 1.2f;
    }
    if (newSize < 16.0f) newSize = 16.0f;
    if (newSize > 200.0f) newSize = 200.0f;
    if (newSize != g_engine->currentFontSize) {
        g_engine->currentFontSize = newSize;
        float scale = newSize / 48.0f;
        g_engine->lineHeight = 60.0f * scale;
        g_engine->charWidth = 24.0f * scale;
        for (auto& lc : g_engine->lineCaches) lc.isWrapped = false;
        updateGutterWidth(g_engine);
        for (auto& c : g_engine->cursors) {
            c.desiredX = getXFromPos(g_engine, c.head);
        }
        ensureCaretVisible(g_engine);
    }
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_cmdToggleComment(JNIEnv* env, jobject thiz) {
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if (!g_engine) return;
    drainImeQueueLocked(g_engine);
    toggleCommentCommand(g_engine);
}
JNIEXPORT jboolean JNICALL Java_jp_hack_miu_MainActivity_cmdToggleWordWrap(JNIEnv* env, jobject thiz) {
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if (!g_engine) return JNI_FALSE;
    drainImeQueueLocked(g_engine);
    g_engine->wordWrapEnabled = !g_engine->wordWrapEnabled;
    g_engine->scrollX = 0.0f;
    for (auto& lc : g_engine->lineCaches) lc.isWrapped = false;
    for (auto& c : g_engine->cursors) c.desiredX = getXFromPos(g_engine, c.head);
    ensureCaretVisible(g_engine);
    return g_engine->wordWrapEnabled ? JNI_TRUE : JNI_FALSE;
}
JNIEXPORT jboolean JNICALL Java_jp_hack_miu_MainActivity_cmdIsWordWrapEnabled(JNIEnv* env, jobject thiz) {
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if (!g_engine) return JNI_FALSE;
    return g_engine->wordWrapEnabled ? JNI_TRUE : JNI_FALSE;
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_cmdSetWordWrapEnabled(JNIEnv* env, jobject thiz, jboolean enabled) {
    std::unique_lock<std::mutex> lock(g_engineMutex);
    Engine* eng = waitEngineReady(lock, env, thiz);
    if (!eng) return;
    drainImeQueueLocked(eng);
    eng->wordWrapEnabled = (enabled == JNI_TRUE);
    if (eng->wordWrapEnabled) eng->scrollX = 0.0f;
    for (auto& lc : eng->lineCaches) lc.isWrapped = false;
    for (auto& c : eng->cursors) c.desiredX = getXFromPos(eng, c.head);
    ensureCaretVisible(eng);
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_cmdDeleteLine(JNIEnv* env, jobject thiz) {
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if (!g_engine) return;
    drainImeQueueLocked(g_engine);
    deleteLineCommand(g_engine);
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_cmdMoveLines(JNIEnv* env, jobject thiz, jboolean up) {
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if (!g_engine) return;
    drainImeQueueLocked(g_engine);
    moveLinesCommand(g_engine, up == JNI_TRUE);
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_cmdDuplicateLines(JNIEnv* env, jobject thiz, jboolean up) {
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if (!g_engine) return;
    drainImeQueueLocked(g_engine);
    duplicateLinesCommand(g_engine, up == JNI_TRUE);
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_cmdJumpToBracket(JNIEnv* env, jobject thiz, jboolean select) {
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if (!g_engine) return;
    drainImeQueueLocked(g_engine);
    jumpToMatchingBracketCommand(g_engine, select == JNI_TRUE);
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_cmdConvertCase(JNIEnv* env, jobject thiz, jboolean toUpper) {
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if (!g_engine) return;
    drainImeQueueLocked(g_engine);
    convertSelectedTextCommand(g_engine, toUpper == JNI_TRUE);
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_cmdAddCursor(JNIEnv* env, jobject thiz, jboolean up) {
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if (!g_engine) return;
    drainImeQueueLocked(g_engine);
    addCursorCommand(g_engine, up == JNI_TRUE);
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_cmdMoveRectSelection(JNIEnv* env, jobject thiz, jint dLine, jint dCol) {
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if (!g_engine) return;
    drainImeQueueLocked(g_engine);
    moveRectSelectionCommand(g_engine, (int)dLine, (int)dCol);
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_cmdSetEditorViewportSize(JNIEnv* env, jobject thiz, jint widthPx, jint heightPx) {
    std::unique_lock<std::mutex> lock(g_engineMutex);
    Engine* eng = waitEngineReady(lock, env, thiz);
    if (!eng) return;
    float newW = (float)widthPx;
    float newH = (float)heightPx;
    bool wChanged = std::abs(eng->editorWidthOverride - newW) > 0.5f;
    bool hChanged = std::abs(eng->editorHeightOverride - newH) > 0.5f;
    if (wChanged) {
        eng->editorWidthOverride = newW;
        for (auto& lc : eng->lineCaches) lc.isWrapped = false;
    }
    if (hChanged) {
        eng->editorHeightOverride = newH;
    }
    if (wChanged || hChanged) {
        ensureCaretVisible(eng);
    }
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_cmdSetHelpVisible(JNIEnv* env, jobject thiz, jboolean visible) {
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if (!g_engine) return;
    g_engine->isHelpShowing = (visible == JNI_TRUE);
    if (g_engine->isHelpShowing) {
        g_engine->isKeyboardShowing = false;
    }
    requestNativeRedraw(2);
}
JNIEXPORT jstring JNICALL Java_jp_hack_miu_MainActivity_cmdGetPreviewHtml(JNIEnv* env, jobject thiz, jboolean isDark) {
    std::string fullHtml;
    {
        std::lock_guard<std::mutex> lock(g_engineMutex);
        if (!g_engine) return utf8ToJString(env, "");
        drainImeQueueLocked(g_engine);
        if (g_engine->previewNonce.empty()) g_engine->previewNonce = generateRandomHexNonce();
        static constexpr size_t PREVIEW_MAX_BYTES = 524288;
        std::string text = g_engine->pt.getRange(0, std::min(g_engine->pt.length(), PREVIEW_MAX_BYTES + 1));
        MiuPreview::PreviewRenderResult res = MiuPreview::renderPreview(text, g_engine->currentFileExt, isDark == JNI_TRUE, g_engine->previewNonce, g_engine->currentFilePath.empty());
        g_engine->lastPreviewWasMdOrMermaid = res.isMdOrMermaidShell;
        fullHtml = std::move(res.fullHtml);
    }
    return utf8ToJString(env, fullHtml);
}
JNIEXPORT jboolean JNICALL Java_jp_hack_miu_MainActivity_cmdIsLastPreviewMdOrMermaid(JNIEnv* env, jobject thiz) {
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if (!g_engine) return JNI_FALSE;
    return g_engine->lastPreviewWasMdOrMermaid ? JNI_TRUE : JNI_FALSE;
}
JNIEXPORT jstring JNICALL Java_jp_hack_miu_MainActivity_cmdGetPreviewDomUpdateJs(JNIEnv* env, jobject thiz, jboolean isDark) {
    std::string js;
    {
        std::lock_guard<std::mutex> lock(g_engineMutex);
        if (!g_engine) return utf8ToJString(env, "");
        drainImeQueueLocked(g_engine);
        if (g_engine->previewNonce.empty()) g_engine->previewNonce = generateRandomHexNonce();
        static constexpr size_t PREVIEW_MAX_BYTES = 524288;
        std::string text = g_engine->pt.getRange(0, std::min(g_engine->pt.length(), PREVIEW_MAX_BYTES + 1));
        MiuPreview::PreviewRenderResult res = MiuPreview::renderPreview(text, g_engine->currentFileExt, isDark == JNI_TRUE, g_engine->previewNonce, g_engine->currentFilePath.empty());
        if (!res.isMdOrMermaidShell) return utf8ToJString(env, "");
        js = MiuPreview::buildDomUpdateJs(res.bodyContent, isDark == JNI_TRUE);
    }
    return utf8ToJString(env, js);
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_cmdHandlePreviewMessage(JNIEnv* env, jobject thiz, jstring msg) {
    if (!msg) return;
    std::string rawMsg = jstringToUtf8(env, msg);
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if (!g_engine || g_engine->previewNonce.empty()) return;
    drainImeQueueLocked(g_engine);
    static constexpr size_t PREVIEW_HEAD_BYTES = 4096;
    std::string head = g_engine->pt.getRange(0, std::min(g_engine->pt.length(), PREVIEW_HEAD_BYTES));
    int lineIdx = -1;
    if (MiuPreview::parseVerifiedTaskToggleMessage(rawMsg, g_engine->previewNonce, g_engine->currentFileExt, head, lineIdx, g_engine->currentFilePath.empty())) {
        handlePreviewTaskToggleCommand(g_engine, lineIdx);
    }
}
JNIEXPORT jdoubleArray JNICALL Java_jp_hack_miu_MainActivity_cmdGetViewState(JNIEnv* env, jobject thiz) {
    if (!env) return nullptr;
    jdoubleArray arr = env->NewDoubleArray(5);
    if (!arr || env->ExceptionCheck()) {
        env->ExceptionClear();
        return nullptr;
    }
    jdouble vals[5] = { 0.0, 0.0, 0.0, 0.0, 0.0 };
    bool hasEngine = false;
    {
        std::lock_guard<std::mutex> lock(g_engineMutex);
        if (g_engine) {
            drainImeQueueLocked(g_engine);
            hasEngine = true;
            size_t head = g_engine->cursors.empty() ? 0 : g_engine->cursors.back().head;
            size_t anchor = g_engine->cursors.empty() ? 0 : g_engine->cursors.back().anchor;
            vals[0] = (jdouble)g_engine->scrollX;
            vals[1] = (jdouble)g_engine->scrollY;
            vals[2] = (jdouble)head;
            vals[3] = (jdouble)anchor;
            vals[4] = g_engine->wordWrapEnabled ? 1.0 : 0.0;
        }
    }
    if (hasEngine) {
        env->SetDoubleArrayRegion(arr, 0, 5, vals);
    }
    return arr;
}
JNIEXPORT void JNICALL Java_jp_hack_miu_MainActivity_cmdSetViewState(JNIEnv* env, jobject thiz, jfloat scrollX, jfloat scrollY, jlong head, jlong anchor, jboolean wordWrap) {
    std::unique_lock<std::mutex> lock(g_engineMutex);
    Engine* eng = waitEngineReady(lock, env, thiz);
    if (!eng) return;
    eng->wordWrapEnabled = (wordWrap == JNI_TRUE);
    for (auto& lc : eng->lineCaches) lc.isWrapped = false;
    size_t len = eng->pt.length();
    size_t h = (head <= 0) ? 0 : (static_cast<uint64_t>(head) >= static_cast<uint64_t>(len) ? len : static_cast<size_t>(head));
    size_t a = (anchor <= 0) ? 0 : (static_cast<uint64_t>(anchor) >= static_cast<uint64_t>(len) ? len : static_cast<size_t>(anchor));
    while (h > 0 && h < len && (static_cast<unsigned char>(eng->pt.charAt(h)) & 0xC0) == 0x80) h--;
    while (a > 0 && a < len && (static_cast<unsigned char>(eng->pt.charAt(a)) & 0xC0) == 0x80) a--;
    eng->cursors.clear();
    eng->cursors.push_back({ h, a, getXFromPos(eng, h) });
    float visibleH = getEditorVisibleH(eng);
    int totalVisRows = getTotalVisualRows(eng);
    float contentH = totalVisRows * eng->lineHeight + eng->topMargin + eng->lineHeight;
    float maxScrollY = std::max(0.0f, contentH - visibleH);
    eng->scrollX = eng->wordWrapEnabled ? 0.0f : std::max(0.0f, (float)scrollX);
    eng->scrollY = std::clamp((float)scrollY, 0.0f, maxScrollY);
}
static bool writeAllBytes(int fd, const void* buf, size_t len) {
    const uint8_t* p = static_cast<const uint8_t*>(buf);
    while (len > 0) {
        ssize_t n = ::write(fd, p, len);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            return false;
        }
        p += (size_t)n;
        len -= (size_t)n;
    }
    return true;
}
static bool readAllBytes(int fd, void* buf, size_t len) {
    uint8_t* p = static_cast<uint8_t*>(buf);
    while (len > 0) {
        ssize_t n = ::read(fd, p, len);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            return false;
        }
        p += (size_t)n;
        len -= (size_t)n;
    }
    return true;
}
static bool writeDraftString(int fd, const std::string& s) {
    if (s.size() > 0x7FFFFFFFu) return false;
    uint32_t len = (uint32_t)s.size();
    if (!writeAllBytes(fd, &len, sizeof(len))) return false;
    return len == 0 || writeAllBytes(fd, s.data(), len);
}
static bool readDraftString(int fd, std::string& out, uint32_t maxLen) {
    uint32_t len = 0;
    if (!readAllBytes(fd, &len, sizeof(len))) return false;
    if (len > maxLen) return false;
    out.resize(len);
    return len == 0 || readAllBytes(fd, out.data(), len);
}
JNIEXPORT jboolean JNICALL Java_jp_hack_miu_MainActivity_cmdSaveInstanceDraft(JNIEnv* env, jobject thiz, jstring draftPath) {
    if (!draftPath) return JNI_FALSE;
    std::string path = jstringToUtf8(env, draftPath);
    if (path.empty()) return JNI_FALSE;
    uint8_t isDirty = 0;
    int32_t enc = (int32_t)ENC_UTF8_NOBOM;
    uint8_t wordWrap = 0;
    float scrollX = 0.0f, scrollY = 0.0f, fontSize = 48.0f;
    std::string charset, newline, filePath, displayName, imeComp, textBuf;
    std::vector<Cursor> cursors;
    {
        std::lock_guard<std::mutex> lock(g_engineMutex);
        if (!g_engine) return JNI_FALSE;
        drainImeQueueLocked(g_engine);
        size_t docLen = g_engine->pt.length();
        if (!g_engine->isDirty && docLen == 0 && g_engine->currentFilePath.empty() && g_engine->imeComp.empty()) {
            ::unlink(path.c_str());
            return JNI_FALSE;
        }
        isDirty = g_engine->isDirty ? 1 : 0;
        enc = (int32_t)g_engine->currentEncoding;
        wordWrap = g_engine->wordWrapEnabled ? 1 : 0;
        scrollX = g_engine->scrollX;
        scrollY = g_engine->scrollY;
        fontSize = g_engine->currentFontSize;
        charset = g_engine->currentCharset;
        newline = g_engine->newlineStr;
        filePath = g_engine->currentFilePath;
        displayName = g_engine->displayFileName;
        imeComp = g_engine->imeComp;
        cursors = g_engine->cursors;
        textBuf = g_engine->pt.getRange(0, docLen);
    }
    int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd == -1) return JNI_FALSE;
    const char magic[8] = { 'M', 'I', 'U', 'D', 'R', 'F', 'T', '1' };
    uint32_t curCount = (uint32_t)std::min(cursors.size(), (size_t)100000);
    uint64_t textLen = (uint64_t)textBuf.size();
    bool ok = writeAllBytes(fd, magic, sizeof(magic)) &&
              writeAllBytes(fd, &isDirty, sizeof(isDirty)) &&
              writeAllBytes(fd, &enc, sizeof(enc)) &&
              writeAllBytes(fd, &wordWrap, sizeof(wordWrap)) &&
              writeAllBytes(fd, &scrollX, sizeof(scrollX)) &&
              writeAllBytes(fd, &scrollY, sizeof(scrollY)) &&
              writeAllBytes(fd, &fontSize, sizeof(fontSize)) &&
              writeDraftString(fd, charset) &&
              writeDraftString(fd, newline) &&
              writeDraftString(fd, filePath) &&
              writeDraftString(fd, displayName) &&
              writeDraftString(fd, imeComp) &&
              writeAllBytes(fd, &curCount, sizeof(curCount));
    for (uint32_t i = 0; ok && i < curCount; ++i) {
        uint64_t h = (uint64_t)cursors[i].head;
        uint64_t a = (uint64_t)cursors[i].anchor;
        float dx = cursors[i].desiredX;
        ok = writeAllBytes(fd, &h, sizeof(h)) &&
             writeAllBytes(fd, &a, sizeof(a)) &&
             writeAllBytes(fd, &dx, sizeof(dx));
    }
    if (ok) {
        ok = writeAllBytes(fd, &textLen, sizeof(textLen)) &&
             (textLen == 0 || writeAllBytes(fd, textBuf.data(), (size_t)textLen));
    }
    ::close(fd);
    if (!ok) {
        ::unlink(path.c_str());
    }
    return ok ? JNI_TRUE : JNI_FALSE;
}
JNIEXPORT jboolean JNICALL Java_jp_hack_miu_MainActivity_cmdRestoreInstanceDraft(JNIEnv* env, jobject thiz, jstring draftPath) {
    if (!draftPath) return JNI_FALSE;
    std::string path = jstringToUtf8(env, draftPath);
    if (path.empty()) return JNI_FALSE;
    int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd == -1) return JNI_FALSE;
    struct stat sb;
    if (fstat(fd, &sb) == -1 || !S_ISREG(sb.st_mode) || sb.st_size < 8 ||
        (uint64_t)sb.st_size > (uint64_t)SIZE_MAX) {
        ::close(fd);
        return JNI_FALSE;
    }
    char magic[8] = {};
    uint8_t isDirty = 0, wordWrap = 0;
    int32_t enc = (int32_t)ENC_UTF8_NOBOM;
    float scrollX = 0.0f, scrollY = 0.0f, fontSize = 48.0f;
    std::string charset, newline, filePath, displayName, imeComp;
    uint32_t curCount = 0;
    bool ok = readAllBytes(fd, magic, sizeof(magic)) &&
              std::memcmp(magic, "MIUDRFT1", 8) == 0 &&
              readAllBytes(fd, &isDirty, sizeof(isDirty)) &&
              readAllBytes(fd, &enc, sizeof(enc)) &&
              readAllBytes(fd, &wordWrap, sizeof(wordWrap)) &&
              readAllBytes(fd, &scrollX, sizeof(scrollX)) &&
              readAllBytes(fd, &scrollY, sizeof(scrollY)) &&
              readAllBytes(fd, &fontSize, sizeof(fontSize)) &&
              readDraftString(fd, charset, 65536) &&
              readDraftString(fd, newline, 16) &&
              readDraftString(fd, filePath, 65536) &&
              readDraftString(fd, displayName, 65536) &&
              readDraftString(fd, imeComp, 1048576) &&
              readAllBytes(fd, &curCount, sizeof(curCount)) &&
              curCount <= 100000;
    std::vector<Cursor> cursors;
    if (ok) {
        cursors.reserve(curCount);
        for (uint32_t i = 0; i < curCount; ++i) {
            uint64_t h = 0, a = 0;
            float dx = 0.0f;
            if (!readAllBytes(fd, &h, sizeof(h)) ||
                !readAllBytes(fd, &a, sizeof(a)) ||
                !readAllBytes(fd, &dx, sizeof(dx))) {
                ok = false;
                break;
            }
            cursors.push_back({ (size_t)h, (size_t)a, dx });
        }
    }
    uint64_t textLen = 0;
    std::string textBuf;
    if (ok) {
        ok = readAllBytes(fd, &textLen, sizeof(textLen)) &&
             textLen <= (uint64_t)sb.st_size &&
             textLen <= (uint64_t)(256u * 1024u * 1024u);
    }
    if (ok && textLen > 0) {
        textBuf.resize((size_t)textLen);
        ok = readAllBytes(fd, textBuf.data(), (size_t)textLen);
    }
    ::close(fd);
    if (!ok) return JNI_FALSE;

    std::unique_lock<std::mutex> lock(g_engineMutex);
    Engine* eng = waitEngineReady(lock, env, thiz);
    if (!eng) return JNI_FALSE;
    clearImeQueue();
    stopAsyncParsing(eng);
    eng->fileMap.close();
    eng->convertedFileBuffer = std::move(textBuf);
    if (eng->convertedFileBuffer.empty()) {
        eng->pt.initEmpty();
    } else {
        eng->pt.initFromFile(eng->convertedFileBuffer.data(), eng->convertedFileBuffer.size());
    }
    if (enc >= (int32_t)ENC_UTF8_NOBOM && enc <= (int32_t)ENC_LOCAL) {
        eng->currentEncoding = (MiuEncoding)enc;
    } else {
        eng->currentEncoding = ENC_UTF8_NOBOM;
    }
    eng->currentCharset = charset.empty() ? "UTF-8" : std::move(charset);
    eng->newlineStr = (newline == "\r\n" || newline == "\r" || newline == "\n") ? std::move(newline) : "\n";
    eng->currentFilePath = std::move(filePath);
    eng->displayFileName = std::move(displayName);
    eng->imeComp = std::move(imeComp);
    eng->isDirty = (isDirty != 0);
    eng->wordWrapEnabled = (wordWrap != 0);
    if (std::isfinite(fontSize) && fontSize >= 16.0f && fontSize <= 200.0f) {
        eng->currentFontSize = fontSize;
        float scale = fontSize / 48.0f;
        eng->lineHeight = 60.0f * scale;
        eng->charWidth = 24.0f * scale;
    }
    eng->undo.undoStack.clear();
    eng->undo.redoStack.clear();
    eng->savedUndoIndex = 0;
    eng->savedUndoUnreachable = (isDirty != 0);
    eng->lastSaveWasEncodingError = false;
    eng->lineCaches.clear();
    eng->commentStateCache.clear();
    eng->activeEmmetSession.clear();
    eng->isRectSelecting = false;
    eng->isFlinging = false;
    eng->velocityX = 0.0f;
    eng->velocityY = 0.0f;
    eng->isDragging = false;
    eng->isSelecting = false;
    eng->isSelectingGutter = false;
    eng->isDraggingSelection = false;
    eng->editEpoch++;
    eng->previewNonce = generateRandomHexNonce();
    loadSyntaxForEngine(eng, eng->displayFileName.empty() ? eng->currentFilePath : eng->displayFileName);
    rebuildLineStarts(eng);
    size_t docLen = eng->pt.length();
    eng->cursors.clear();
    for (auto& c : cursors) {
        size_t h = std::min(c.head, docLen);
        size_t a = std::min(c.anchor, docLen);
        eng->cursors.push_back({ h, a, getXFromPos(eng, h) });
    }
    if (eng->cursors.empty()) {
        eng->cursors.push_back({ 0, 0, 0.0f });
    }
    eng->scrollX = eng->wordWrapEnabled ? 0.0f : (std::isfinite(scrollX) ? std::max(0.0f, scrollX) : 0.0f);
    eng->scrollY = std::isfinite(scrollY) ? std::max(0.0f, scrollY) : 0.0f;
    updateGutterWidth(eng);
    eng->lastTitleStr.clear();
    updateTitleBarIfNeeded(eng);
    notifyPreviewUpdateIfNeeded(eng);
    return JNI_TRUE;
}
JNIEXPORT jstring JNICALL Java_jp_hack_miu_MainActivity_cmdGetSelectedText(JNIEnv* env, jobject thiz) {
    if (!env) return nullptr;
    std::string selected;
    {
        std::lock_guard<std::mutex> lock(g_engineMutex);
        if (!g_engine || g_engine->cursors.empty()) return nullptr;
        drainImeQueueLocked(g_engine);
        const Cursor& c = g_engine->cursors.back();
        if (!c.hasSelection()) return nullptr;
        size_t docLen = g_engine->pt.length();
        size_t st = std::min(c.start(), docLen);
        size_t en = std::min(c.end(), docLen);
        if (en <= st || (en - st) > 65536) return nullptr;
        selected = g_engine->pt.getRange(st, en - st);
    }
    return utf8ToJString(env, selected);
}
JNIEXPORT jstring JNICALL Java_jp_hack_miu_MainActivity_cmdGetTextBeforeCursor(JNIEnv* env, jobject thiz, jint length) {
    if (!env) return nullptr;
    if (length <= 0) return utf8ToJString(env, "");
    int targetU16 = std::min((int)length, 65536);
    const size_t maxBytes = (size_t)targetU16 * 4 + 4;
    std::string text;
    {
        std::lock_guard<std::mutex> lock(g_engineMutex);
        if (!g_engine || g_engine->cursors.empty()) return utf8ToJString(env, "");
        drainImeQueueLocked(g_engine);
        const Cursor& c = g_engine->cursors.back();
        size_t docLen = g_engine->pt.length();
        size_t pos = std::min(c.start(), docLen);
        std::string compTail;
        int compU16 = 0;
        if (!c.hasSelection() && !g_engine->imeComp.empty()) {
            const std::string& comp = g_engine->imeComp;
            size_t cStart = comp.size();
            while (cStart > 0 && compU16 < targetU16 && (comp.size() - cStart) < maxBytes) {
                size_t prev = cStart - 1;
                int contSteps = 0;
                while (prev > 0 && contSteps < 3 && ((unsigned char)comp[prev] & 0xC0) == 0x80) {
                    prev--;
                    contSteps++;
                }
                size_t seqLen = MiuCore::utf8CharLenAt(comp, prev);
                if (prev + seqLen != cStart) {
                    prev = cStart - 1;
                    seqLen = 1;
                }
                compU16 += (seqLen == 4) ? 2 : 1;
                cStart = prev;
            }
            compTail = comp.substr(cStart);
        }
        int remU16 = targetU16 - compU16;
        if (remU16 > 0 && pos > 0) {
            size_t start = pos;
            int u16Units = 0;
            const size_t maxPtBytes = (size_t)remU16 * 4 + 4;
            while (start > 0 && u16Units < remU16 && (pos - start) < maxPtBytes) {
                size_t prev = start - 1;
                int contSteps = 0;
                while (prev > 0 && contSteps < 3 && ((unsigned char)g_engine->pt.charAt(prev) & 0xC0) == 0x80) {
                    prev--;
                    contSteps++;
                }
                size_t seqLen = MiuCore::utf8CharLenAt(g_engine->pt, prev);
                if (prev + seqLen != start) {
                    prev = start - 1;
                    seqLen = 1;
                }
                u16Units += (seqLen == 4) ? 2 : 1;
                start = prev;
            }
            text = g_engine->pt.getRange(start, pos - start);
        }
        if (!compTail.empty()) {
            text += compTail;
        }
    }
    if (text.empty()) return utf8ToJString(env, "");
    std::vector<jchar> u16;
    utf8ToU16Vec(text, u16);
    size_t startIdx = 0;
    if (u16.size() > (size_t)targetU16) {
        startIdx = u16.size() - (size_t)targetU16;
        if (startIdx < u16.size() && u16[startIdx] >= 0xDC00 && u16[startIdx] <= 0xDFFF) {
            startIdx++;
        }
    }
    jstring res = env->NewString(u16.data() + startIdx, (jsize)(u16.size() - startIdx));
    if (!res || env->ExceptionCheck()) {
        env->ExceptionClear();
        return nullptr;
    }
    return res;
}
JNIEXPORT jstring JNICALL Java_jp_hack_miu_MainActivity_cmdGetTextAfterCursor(JNIEnv* env, jobject thiz, jint length) {
    if (!env) return nullptr;
    if (length <= 0) return utf8ToJString(env, "");
    int targetU16 = std::min((int)length, 65536);
    const size_t maxBytes = (size_t)targetU16 * 4 + 4;
    std::string text;
    {
        std::lock_guard<std::mutex> lock(g_engineMutex);
        if (!g_engine || g_engine->cursors.empty()) return utf8ToJString(env, "");
        drainImeQueueLocked(g_engine);
        const Cursor& c = g_engine->cursors.back();
        size_t docLen = g_engine->pt.length();
        size_t pos = std::min(c.end(), docLen);
        size_t end = pos;
        int u16Units = 0;
        while (end < docLen && u16Units < targetU16 && (end - pos) < maxBytes) {
            size_t seqLen = MiuCore::utf8CharLenAt(g_engine->pt, end);
            if (seqLen == 0) seqLen = 1;
            u16Units += (seqLen == 4) ? 2 : 1;
            end += seqLen;
        }
        if (end > docLen) end = docLen;
        text = g_engine->pt.getRange(pos, end - pos);
    }
    if (text.empty()) return utf8ToJString(env, "");
    std::vector<jchar> u16;
    utf8ToU16Vec(text, u16);
    size_t count = std::min(u16.size(), (size_t)targetU16);
    if (count > 0 && count < u16.size() && u16[count - 1] >= 0xD800 && u16[count - 1] <= 0xDBFF) {
        count--;
    }
    jstring res = env->NewString(u16.data(), (jsize)count);
    if (!res || env->ExceptionCheck()) {
        env->ExceptionClear();
        return nullptr;
    }
    return res;
}
}
void cleanupVulkan(Engine* engine) {
    if (!engine) return;
    if (engine->device != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(engine->device);
        if (engine->blurPipeline != VK_NULL_HANDLE) { vkDestroyPipeline(engine->device, engine->blurPipeline, nullptr); engine->blurPipeline = VK_NULL_HANDLE; }
        if (engine->blurPipelineLayout != VK_NULL_HANDLE) { vkDestroyPipelineLayout(engine->device, engine->blurPipelineLayout, nullptr); engine->blurPipelineLayout = VK_NULL_HANDLE; }
        if (engine->blurDescriptorPool != VK_NULL_HANDLE) { vkDestroyDescriptorPool(engine->device, engine->blurDescriptorPool, nullptr); engine->blurDescriptorPool = VK_NULL_HANDLE; }
        if (engine->blurDescriptorSetLayout != VK_NULL_HANDLE) { vkDestroyDescriptorSetLayout(engine->device, engine->blurDescriptorSetLayout, nullptr); engine->blurDescriptorSetLayout = VK_NULL_HANDLE; }
        engine->blurDescriptorSet = VK_NULL_HANDLE;
        if (engine->offscreenFramebuffer != VK_NULL_HANDLE) { vkDestroyFramebuffer(engine->device, engine->offscreenFramebuffer, nullptr); engine->offscreenFramebuffer = VK_NULL_HANDLE; }
        if (engine->offscreenRenderPass != VK_NULL_HANDLE) { vkDestroyRenderPass(engine->device, engine->offscreenRenderPass, nullptr); engine->offscreenRenderPass = VK_NULL_HANDLE; }
        if (engine->offscreenSampler != VK_NULL_HANDLE) { vkDestroySampler(engine->device, engine->offscreenSampler, nullptr); engine->offscreenSampler = VK_NULL_HANDLE; }
        if (engine->offscreenImageView != VK_NULL_HANDLE) { vkDestroyImageView(engine->device, engine->offscreenImageView, nullptr); engine->offscreenImageView = VK_NULL_HANDLE; }
        if (engine->offscreenImage != VK_NULL_HANDLE) { vkDestroyImage(engine->device, engine->offscreenImage, nullptr); engine->offscreenImage = VK_NULL_HANDLE; }
        if (engine->offscreenImageMemory != VK_NULL_HANDLE) { vkFreeMemory(engine->device, engine->offscreenImageMemory, nullptr); engine->offscreenImageMemory = VK_NULL_HANDLE; }
        if (engine->graphicsPipeline != VK_NULL_HANDLE) { vkDestroyPipeline(engine->device, engine->graphicsPipeline, nullptr); engine->graphicsPipeline = VK_NULL_HANDLE; }
        if (engine->vertexBuffer != VK_NULL_HANDLE) { vkDestroyBuffer(engine->device, engine->vertexBuffer, nullptr); engine->vertexBuffer = VK_NULL_HANDLE; }
        if (engine->vertexBufferMemory != VK_NULL_HANDLE) { vkFreeMemory(engine->device, engine->vertexBufferMemory, nullptr); engine->vertexBufferMemory = VK_NULL_HANDLE; }
        if (engine->atlasStagingBuffer != VK_NULL_HANDLE) { vkDestroyBuffer(engine->device, engine->atlasStagingBuffer, nullptr); engine->atlasStagingBuffer = VK_NULL_HANDLE; }
        if (engine->atlasStagingMemory != VK_NULL_HANDLE) { vkFreeMemory(engine->device, engine->atlasStagingMemory, nullptr); engine->atlasStagingMemory = VK_NULL_HANDLE; }
        if (engine->pipelineLayout != VK_NULL_HANDLE) { vkDestroyPipelineLayout(engine->device, engine->pipelineLayout, nullptr); engine->pipelineLayout = VK_NULL_HANDLE; }
        if (engine->descriptorPool != VK_NULL_HANDLE) { vkDestroyDescriptorPool(engine->device, engine->descriptorPool, nullptr); engine->descriptorPool = VK_NULL_HANDLE; }
        if (engine->descriptorSetLayout != VK_NULL_HANDLE) { vkDestroyDescriptorSetLayout(engine->device, engine->descriptorSetLayout, nullptr); engine->descriptorSetLayout = VK_NULL_HANDLE; }
        engine->descriptorSet = VK_NULL_HANDLE;
        if (engine->fontSampler != VK_NULL_HANDLE) { vkDestroySampler(engine->device, engine->fontSampler, nullptr); engine->fontSampler = VK_NULL_HANDLE; }
        if (engine->fontImageView != VK_NULL_HANDLE) { vkDestroyImageView(engine->device, engine->fontImageView, nullptr); engine->fontImageView = VK_NULL_HANDLE; }
        if (engine->fontImage != VK_NULL_HANDLE) { vkDestroyImage(engine->device, engine->fontImage, nullptr); engine->fontImage = VK_NULL_HANDLE; }
        if (engine->fontImageMemory != VK_NULL_HANDLE) { vkFreeMemory(engine->device, engine->fontImageMemory, nullptr); engine->fontImageMemory = VK_NULL_HANDLE; }
        if (engine->imageAvailableSemaphore != VK_NULL_HANDLE) { vkDestroySemaphore(engine->device, engine->imageAvailableSemaphore, nullptr); engine->imageAvailableSemaphore = VK_NULL_HANDLE; }
        if (engine->renderFinishedSemaphore != VK_NULL_HANDLE) { vkDestroySemaphore(engine->device, engine->renderFinishedSemaphore, nullptr); engine->renderFinishedSemaphore = VK_NULL_HANDLE; }
        if (engine->inFlightFence != VK_NULL_HANDLE) { vkDestroyFence(engine->device, engine->inFlightFence, nullptr); engine->inFlightFence = VK_NULL_HANDLE; }
        engine->commandBuffers.clear();
        if (engine->commandPool != VK_NULL_HANDLE) { vkDestroyCommandPool(engine->device, engine->commandPool, nullptr); engine->commandPool = VK_NULL_HANDLE; }
        for (auto fb : engine->framebuffers) if (fb != VK_NULL_HANDLE) vkDestroyFramebuffer(engine->device, fb, nullptr);
        engine->framebuffers.clear();
        if (engine->renderPass != VK_NULL_HANDLE) { vkDestroyRenderPass(engine->device, engine->renderPass, nullptr); engine->renderPass = VK_NULL_HANDLE; }
        for (auto iv : engine->swapchainImageViews) if (iv != VK_NULL_HANDLE) vkDestroyImageView(engine->device, iv, nullptr);
        engine->swapchainImageViews.clear();
        engine->swapchainImages.clear();
        if (engine->swapchain != VK_NULL_HANDLE) { vkDestroySwapchainKHR(engine->device, engine->swapchain, nullptr); engine->swapchain = VK_NULL_HANDLE; }
        vkDestroyDevice(engine->device, nullptr);
        engine->device = VK_NULL_HANDLE;
    }
    for (hb_font_t* hb_font : engine->fallbackHbFonts) if (hb_font) hb_font_destroy(hb_font);
    engine->fallbackHbFonts.clear();
    if (engine->persistentHbBuf) { hb_buffer_destroy(engine->persistentHbBuf); engine->persistentHbBuf = nullptr; }
    for (auto& lc : engine->lineCaches) {
        lc.isShaped = false;
        lc.isWrapped = false;
        lc.glyphs.clear();
        lc.wrapSegments.clear();
    }
    for (FT_Face face : engine->fallbackFaces) if (face) FT_Done_Face(face);
    engine->fallbackFaces.clear();
    engine->fallbackFontScales.clear();
    engine->fallbackFontData.clear();
    if (engine->ftLibrary) { FT_Done_FreeType(engine->ftLibrary); engine->ftLibrary = nullptr; }
    if (engine->surface != VK_NULL_HANDLE && engine->instance != VK_NULL_HANDLE) {
        vkDestroySurfaceKHR(engine->instance, engine->surface, nullptr);
    }
    engine->surface = VK_NULL_HANDLE;
    if (engine->instance != VK_NULL_HANDLE) {
        vkDestroyInstance(engine->instance, nullptr);
        engine->instance = VK_NULL_HANDLE;
    }
}
uint32_t findMemoryType(VkPhysicalDevice physicalDevice, uint32_t typeFilter, VkMemoryPropertyFlags properties) {
    VkPhysicalDeviceMemoryProperties memProperties;
    vkGetPhysicalDeviceMemoryProperties(physicalDevice, &memProperties);
    for (uint32_t i = 0; i < memProperties.memoryTypeCount; i++) {
        if ((typeFilter & (1 << i)) && (memProperties.memoryTypes[i].propertyFlags & properties) == properties) return i;
    }
    return 0;
}
void createBuffer(Engine* engine, VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags properties, VkBuffer& buffer, VkDeviceMemory& bufferMemory) {
    VkBufferCreateInfo bufferInfo = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bufferInfo.size = size; bufferInfo.usage = usage; bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    vkCreateBuffer(engine->device, &bufferInfo, nullptr, &buffer);
    VkMemoryRequirements memRequirements;
    vkGetBufferMemoryRequirements(engine->device, buffer, &memRequirements);
    VkMemoryAllocateInfo allocInfo = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    allocInfo.allocationSize = memRequirements.size;
    allocInfo.memoryTypeIndex = findMemoryType(engine->physicalDevice, memRequirements.memoryTypeBits, properties);
    vkAllocateMemory(engine->device, &allocInfo, nullptr, &bufferMemory);
    vkBindBufferMemory(engine->device, buffer, bufferMemory, 0);
}
VkCommandBuffer beginSingleTimeCommands(Engine* engine) {
    VkCommandBufferAllocateInfo allocInfo = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; allocInfo.commandPool = engine->commandPool; allocInfo.commandBufferCount = 1;
    VkCommandBuffer commandBuffer;
    vkAllocateCommandBuffers(engine->device, &allocInfo, &commandBuffer);
    VkCommandBufferBeginInfo beginInfo = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(commandBuffer, &beginInfo);
    return commandBuffer;
}
void endSingleTimeCommands(Engine* engine, VkCommandBuffer commandBuffer) {
    vkEndCommandBuffer(commandBuffer);
    VkSubmitInfo submitInfo = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submitInfo.commandBufferCount = 1; submitInfo.pCommandBuffers = &commandBuffer;
    vkQueueSubmit(engine->graphicsQueue, 1, &submitInfo, VK_NULL_HANDLE);
    vkQueueWaitIdle(engine->graphicsQueue);
    vkFreeCommandBuffers(engine->device, engine->commandPool, 1, &commandBuffer);
}
void transitionImageLayout(Engine* engine, VkImage image, VkImageLayout oldLayout, VkImageLayout newLayout) {
    VkCommandBuffer commandBuffer = beginSingleTimeCommands(engine);
    VkImageMemoryBarrier barrier = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.oldLayout = oldLayout; barrier.newLayout = newLayout;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    barrier.subresourceRange.baseMipLevel = 0; barrier.subresourceRange.levelCount = 1;
    barrier.subresourceRange.baseArrayLayer = 0; barrier.subresourceRange.layerCount = 1;
    VkPipelineStageFlags sourceStage, destinationStage;
    if (oldLayout == VK_IMAGE_LAYOUT_UNDEFINED && newLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) {
        barrier.srcAccessMask = 0; barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        sourceStage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT; destinationStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    } else if (oldLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL && newLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        sourceStage = VK_PIPELINE_STAGE_TRANSFER_BIT; destinationStage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    } else return;
    vkCmdPipelineBarrier(commandBuffer, sourceStage, destinationStage, 0, 0, nullptr, 0, nullptr, 1, &barrier);
    endSingleTimeCommands(engine, commandBuffer);
}
void copyBufferToImage(Engine* engine, VkBuffer buffer, VkImage image, uint32_t width, uint32_t height) {
    VkCommandBuffer commandBuffer = beginSingleTimeCommands(engine);
    VkBufferImageCopy region = {};
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.layerCount = 1;
    region.imageExtent = {width, height, 1};
    vkCmdCopyBufferToImage(commandBuffer, buffer, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    endSingleTimeCommands(engine, commandBuffer);
}
bool createTextTexture(Engine* engine) {
    VkDeviceSize imageSize = (VkDeviceSize)engine->atlas.width * engine->atlas.height * 4;
    if (imageSize == 0 || engine->atlas.pixels.empty()) return false;
    VkBuffer stagingBuffer = VK_NULL_HANDLE; VkDeviceMemory stagingBufferMemory = VK_NULL_HANDLE;
    createBuffer(engine, imageSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, stagingBuffer, stagingBufferMemory);
    void* data = nullptr;
    if (stagingBuffer == VK_NULL_HANDLE || stagingBufferMemory == VK_NULL_HANDLE ||
        vkMapMemory(engine->device, stagingBufferMemory, 0, imageSize, 0, &data) != VK_SUCCESS || !data) {
        if (stagingBuffer != VK_NULL_HANDLE) vkDestroyBuffer(engine->device, stagingBuffer, nullptr);
        if (stagingBufferMemory != VK_NULL_HANDLE) vkFreeMemory(engine->device, stagingBufferMemory, nullptr);
        return false;
    }
    memcpy(data, engine->atlas.pixels.data(), static_cast<size_t>(imageSize));
    vkUnmapMemory(engine->device, stagingBufferMemory);
    VkImageCreateInfo imageInfo = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.extent.width = engine->atlas.width; imageInfo.extent.height = engine->atlas.height; imageInfo.extent.depth = 1;
    imageInfo.mipLevels = 1; imageInfo.arrayLayers = 1;
    imageInfo.format = VK_FORMAT_R8G8B8A8_UNORM;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    imageInfo.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT; imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vkCreateImage(engine->device, &imageInfo, nullptr, &engine->fontImage) != VK_SUCCESS) return false;
    VkMemoryRequirements memRequirements; vkGetImageMemoryRequirements(engine->device, engine->fontImage, &memRequirements);
    VkMemoryAllocateInfo allocInfo = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    allocInfo.allocationSize = memRequirements.size;
    allocInfo.memoryTypeIndex = findMemoryType(engine->physicalDevice, memRequirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    vkAllocateMemory(engine->device, &allocInfo, nullptr, &engine->fontImageMemory);
    vkBindImageMemory(engine->device, engine->fontImage, engine->fontImageMemory, 0);
    transitionImageLayout(engine, engine->fontImage, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    copyBufferToImage(engine, stagingBuffer, engine->fontImage, engine->atlas.width, engine->atlas.height);
    transitionImageLayout(engine, engine->fontImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    vkDestroyBuffer(engine->device, stagingBuffer, nullptr);
    vkFreeMemory(engine->device, stagingBufferMemory, nullptr);
    VkImageViewCreateInfo viewInfo = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    viewInfo.image = engine->fontImage; viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D; viewInfo.format = VK_FORMAT_R8G8B8A8_UNORM;
    viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; viewInfo.subresourceRange.levelCount = 1; viewInfo.subresourceRange.layerCount = 1;
    if (vkCreateImageView(engine->device, &viewInfo, nullptr, &engine->fontImageView) != VK_SUCCESS) return false;
    VkSamplerCreateInfo samplerInfo = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    samplerInfo.magFilter = VK_FILTER_LINEAR; samplerInfo.minFilter = VK_FILTER_LINEAR;
    samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE; samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE; samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    if (vkCreateSampler(engine->device, &samplerInfo, nullptr, &engine->fontSampler) != VK_SUCCESS) return false;
    return true;
}
bool createSwapchain(Engine* engine) {
    if (!engine || !engine->app || !engine->app->window || engine->surface == VK_NULL_HANDLE) return false;
    int32_t w = ANativeWindow_getWidth(engine->app->window);
    int32_t h = ANativeWindow_getHeight(engine->app->window);
    if (w <= 0 || h <= 0) return false;
    VkSurfaceCapabilitiesKHR capabilities = {};
    if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(engine->physicalDevice, engine->surface, &capabilities) != VK_SUCCESS) return false;
    engine->swapchainExtent.width = std::clamp((uint32_t)w, capabilities.minImageExtent.width, capabilities.maxImageExtent.width);
    engine->swapchainExtent.height = std::clamp((uint32_t)h, capabilities.minImageExtent.height, capabilities.maxImageExtent.height);
    if (engine->swapchainExtent.width == 0 || engine->swapchainExtent.height == 0) return false;
    uint32_t formatCount = 0;
    if (vkGetPhysicalDeviceSurfaceFormatsKHR(engine->physicalDevice, engine->surface, &formatCount, nullptr) != VK_SUCCESS || formatCount == 0) return false;
    std::vector<VkSurfaceFormatKHR> formats(formatCount);
    if (vkGetPhysicalDeviceSurfaceFormatsKHR(engine->physicalDevice, engine->surface, &formatCount, formats.data()) != VK_SUCCESS || formatCount == 0) return false;
    VkSurfaceFormatKHR selectedFormat = formats[0];
    for (const auto& f : formats) if (f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM) { selectedFormat = f; break; }
    engine->swapchainFormat = selectedFormat.format;
    uint32_t imageCount = capabilities.minImageCount + 1;
    if (capabilities.maxImageCount > 0 && imageCount > capabilities.maxImageCount) imageCount = capabilities.maxImageCount;
    VkSwapchainKHR oldSwapchain = engine->swapchain;
    VkSwapchainCreateInfoKHR createInfo = {VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    createInfo.surface = engine->surface;
    createInfo.minImageCount = imageCount;
    createInfo.imageFormat = engine->swapchainFormat;
    createInfo.imageColorSpace = selectedFormat.colorSpace;
    createInfo.imageExtent = engine->swapchainExtent;
    createInfo.imageArrayLayers = 1;
    createInfo.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    createInfo.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    createInfo.preTransform = (capabilities.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR) ? VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR : capabilities.currentTransform;
    createInfo.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    createInfo.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    createInfo.clipped = VK_TRUE;
    createInfo.oldSwapchain = oldSwapchain;
    VkSwapchainKHR newSwapchain = VK_NULL_HANDLE;
    if (vkCreateSwapchainKHR(engine->device, &createInfo, nullptr, &newSwapchain) != VK_SUCCESS || newSwapchain == VK_NULL_HANDLE) {
        if (oldSwapchain != VK_NULL_HANDLE) {
            vkDestroySwapchainKHR(engine->device, oldSwapchain, nullptr);
            engine->swapchain = VK_NULL_HANDLE;
        }
        return false;
    }
    if (oldSwapchain != VK_NULL_HANDLE) vkDestroySwapchainKHR(engine->device, oldSwapchain, nullptr);
    engine->swapchain = newSwapchain;
    imageCount = 0;
    if (vkGetSwapchainImagesKHR(engine->device, engine->swapchain, &imageCount, nullptr) != VK_SUCCESS || imageCount == 0) {
        vkDestroySwapchainKHR(engine->device, engine->swapchain, nullptr);
        engine->swapchain = VK_NULL_HANDLE;
        return false;
    }
    engine->swapchainImages.resize(imageCount);
    if (vkGetSwapchainImagesKHR(engine->device, engine->swapchain, &imageCount, engine->swapchainImages.data()) != VK_SUCCESS) {
        engine->swapchainImages.clear();
        vkDestroySwapchainKHR(engine->device, engine->swapchain, nullptr);
        engine->swapchain = VK_NULL_HANDLE;
        return false;
    }
    engine->swapchainImageViews.assign(imageCount, VK_NULL_HANDLE);
    for (size_t i = 0; i < imageCount; i++) {
        VkImageViewCreateInfo viewInfo = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        viewInfo.image = engine->swapchainImages[i]; viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D; viewInfo.format = engine->swapchainFormat;
        viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; viewInfo.subresourceRange.levelCount = 1; viewInfo.subresourceRange.layerCount = 1;
        if (vkCreateImageView(engine->device, &viewInfo, nullptr, &engine->swapchainImageViews[i]) != VK_SUCCESS) {
            for (auto iv : engine->swapchainImageViews) if (iv != VK_NULL_HANDLE) vkDestroyImageView(engine->device, iv, nullptr);
            engine->swapchainImageViews.clear();
            engine->swapchainImages.clear();
            vkDestroySwapchainKHR(engine->device, engine->swapchain, nullptr);
            engine->swapchain = VK_NULL_HANDLE;
            return false;
        }
    }
    return true;
}
bool createRenderPass(Engine* engine) {
    VkAttachmentDescription colorAttachment = {};
    colorAttachment.format = engine->swapchainFormat; colorAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
    colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    colorAttachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED; colorAttachment.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    VkAttachmentReference colorAttachmentRef = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass = {}; subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1; subpass.pColorAttachments = &colorAttachmentRef;
    VkRenderPassCreateInfo renderPassInfo = {VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    renderPassInfo.attachmentCount = 1; renderPassInfo.pAttachments = &colorAttachment;
    renderPassInfo.subpassCount = 1; renderPassInfo.pSubpasses = &subpass;
    return vkCreateRenderPass(engine->device, &renderPassInfo, nullptr, &engine->renderPass) == VK_SUCCESS;
}
bool createOffscreenRenderPass(Engine* engine) {
    VkAttachmentDescription attachment = {};
    attachment.format = engine->swapchainFormat; attachment.samples = VK_SAMPLE_COUNT_1_BIT;
    attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    attachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED; attachment.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkAttachmentReference colorRef = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass = {}; subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1; subpass.pColorAttachments = &colorRef;
    VkSubpassDependency dependency = {}; dependency.srcSubpass = VK_SUBPASS_EXTERNAL; dependency.dstSubpass = 0;
    dependency.srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT; dependency.srcAccessMask = 0;
    dependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT; dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    VkRenderPassCreateInfo rpInfo = {VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    rpInfo.attachmentCount = 1; rpInfo.pAttachments = &attachment; rpInfo.subpassCount = 1; rpInfo.pSubpasses = &subpass;
    rpInfo.dependencyCount = 1; rpInfo.pDependencies = &dependency;
    return vkCreateRenderPass(engine->device, &rpInfo, nullptr, &engine->offscreenRenderPass) == VK_SUCCESS;
}
bool createOffscreenResources(Engine* engine) {
    VkImageCreateInfo imageInfo = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    imageInfo.imageType = VK_IMAGE_TYPE_2D; imageInfo.extent.width = engine->swapchainExtent.width;
    imageInfo.extent.height = engine->swapchainExtent.height; imageInfo.extent.depth = 1;
    imageInfo.mipLevels = 1; imageInfo.arrayLayers = 1; imageInfo.format = engine->swapchainFormat;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL; imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    imageInfo.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE; imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    if (vkCreateImage(engine->device, &imageInfo, nullptr, &engine->offscreenImage) != VK_SUCCESS) return false;
    VkMemoryRequirements memReq; vkGetImageMemoryRequirements(engine->device, engine->offscreenImage, &memReq);
    VkMemoryAllocateInfo allocInfo = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    allocInfo.allocationSize = memReq.size; allocInfo.memoryTypeIndex = findMemoryType(engine->physicalDevice, memReq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (vkAllocateMemory(engine->device, &allocInfo, nullptr, &engine->offscreenImageMemory) != VK_SUCCESS) return false;
    vkBindImageMemory(engine->device, engine->offscreenImage, engine->offscreenImageMemory, 0);
    VkImageViewCreateInfo viewInfo = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    viewInfo.image = engine->offscreenImage; viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D; viewInfo.format = engine->swapchainFormat;
    viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; viewInfo.subresourceRange.levelCount = 1; viewInfo.subresourceRange.layerCount = 1;
    if (vkCreateImageView(engine->device, &viewInfo, nullptr, &engine->offscreenImageView) != VK_SUCCESS) return false;
    VkSamplerCreateInfo samplerInfo = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    samplerInfo.magFilter = VK_FILTER_LINEAR; samplerInfo.minFilter = VK_FILTER_LINEAR;
    samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE; samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE; samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (vkCreateSampler(engine->device, &samplerInfo, nullptr, &engine->offscreenSampler) != VK_SUCCESS) return false;
    VkFramebufferCreateInfo fbInfo = {VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    fbInfo.renderPass = engine->offscreenRenderPass; fbInfo.attachmentCount = 1; fbInfo.pAttachments = &engine->offscreenImageView;
    fbInfo.width = engine->swapchainExtent.width; fbInfo.height = engine->swapchainExtent.height; fbInfo.layers = 1;
    if (vkCreateFramebuffer(engine->device, &fbInfo, nullptr, &engine->offscreenFramebuffer) != VK_SUCCESS) return false;
    return true;
}
bool createFramebuffers(Engine* engine) {
    engine->framebuffers.resize(engine->swapchainImageViews.size());
    for (size_t i = 0; i < engine->swapchainImageViews.size(); i++) {
        VkImageView attachments[] = { engine->swapchainImageViews[i] };
        VkFramebufferCreateInfo fbInfo = {VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fbInfo.renderPass = engine->renderPass; fbInfo.attachmentCount = 1; fbInfo.pAttachments = attachments;
        fbInfo.width = engine->swapchainExtent.width; fbInfo.height = engine->swapchainExtent.height; fbInfo.layers = 1;
        if (vkCreateFramebuffer(engine->device, &fbInfo, nullptr, &engine->framebuffers[i]) != VK_SUCCESS) return false;
    }
    return true;
}
bool createCommandBuffers(Engine* engine) {
    VkCommandPoolCreateInfo poolInfo = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    poolInfo.queueFamilyIndex = engine->queueFamilyIndex; poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    if (vkCreateCommandPool(engine->device, &poolInfo, nullptr, &engine->commandPool) != VK_SUCCESS) return false;
    engine->commandBuffers.resize(engine->framebuffers.size());
    VkCommandBufferAllocateInfo allocInfo = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    allocInfo.commandPool = engine->commandPool; allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; allocInfo.commandBufferCount = (uint32_t)engine->commandBuffers.size();
    return vkAllocateCommandBuffers(engine->device, &allocInfo, engine->commandBuffers.data()) == VK_SUCCESS;
}
void updateBlurDescriptorSet(Engine* engine) {
    VkDescriptorImageInfo imageInfo = {};
    imageInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL; imageInfo.imageView = engine->offscreenImageView; imageInfo.sampler = engine->offscreenSampler;
    VkWriteDescriptorSet descriptorWrite = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    descriptorWrite.dstSet = engine->blurDescriptorSet; descriptorWrite.dstBinding = 0; descriptorWrite.dstArrayElement = 0;
    descriptorWrite.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; descriptorWrite.descriptorCount = 1; descriptorWrite.pImageInfo = &imageInfo;
    vkUpdateDescriptorSets(engine->device, 1, &descriptorWrite, 0, nullptr);
}
static void destroySwapchainDependents(Engine* engine, bool destroySwapchainHandle) {
    if (!engine || engine->device == VK_NULL_HANDLE) return;
    for (auto fb : engine->framebuffers) if (fb != VK_NULL_HANDLE) vkDestroyFramebuffer(engine->device, fb, nullptr);
    engine->framebuffers.clear();
    if (!engine->commandBuffers.empty() && engine->commandPool != VK_NULL_HANDLE) {
        vkFreeCommandBuffers(engine->device, engine->commandPool, static_cast<uint32_t>(engine->commandBuffers.size()), engine->commandBuffers.data());
    }
    engine->commandBuffers.clear();
    if (engine->commandPool != VK_NULL_HANDLE) {
        vkDestroyCommandPool(engine->device, engine->commandPool, nullptr);
        engine->commandPool = VK_NULL_HANDLE;
    }
    for (auto iv : engine->swapchainImageViews) if (iv != VK_NULL_HANDLE) vkDestroyImageView(engine->device, iv, nullptr);
    engine->swapchainImageViews.clear();
    if (destroySwapchainHandle) {
        engine->swapchainImages.clear();
        if (engine->swapchain != VK_NULL_HANDLE) {
            vkDestroySwapchainKHR(engine->device, engine->swapchain, nullptr);
            engine->swapchain = VK_NULL_HANDLE;
        }
    }
    if (engine->offscreenFramebuffer != VK_NULL_HANDLE) { vkDestroyFramebuffer(engine->device, engine->offscreenFramebuffer, nullptr); engine->offscreenFramebuffer = VK_NULL_HANDLE; }
    if (engine->offscreenSampler != VK_NULL_HANDLE) { vkDestroySampler(engine->device, engine->offscreenSampler, nullptr); engine->offscreenSampler = VK_NULL_HANDLE; }
    if (engine->offscreenImageView != VK_NULL_HANDLE) { vkDestroyImageView(engine->device, engine->offscreenImageView, nullptr); engine->offscreenImageView = VK_NULL_HANDLE; }
    if (engine->offscreenImage != VK_NULL_HANDLE) { vkDestroyImage(engine->device, engine->offscreenImage, nullptr); engine->offscreenImage = VK_NULL_HANDLE; }
    if (engine->offscreenImageMemory != VK_NULL_HANDLE) { vkFreeMemory(engine->device, engine->offscreenImageMemory, nullptr); engine->offscreenImageMemory = VK_NULL_HANDLE; }
}
void recreateSwapchain(Engine* engine) {
    if (!engine || engine->device == VK_NULL_HANDLE || !engine->app || engine->app->window == nullptr || engine->surface == VK_NULL_HANDLE) return;
    int32_t width = ANativeWindow_getWidth(engine->app->window);
    int32_t height = ANativeWindow_getHeight(engine->app->window);
    if (width <= 0 || height <= 0) return;
    vkDeviceWaitIdle(engine->device);
    destroySwapchainDependents(engine, false);
    if (!createSwapchain(engine) ||
        !createFramebuffers(engine) ||
        !createCommandBuffers(engine) ||
        !createOffscreenResources(engine)) {
        destroySwapchainDependents(engine, true);
        return;
    }
    updateBlurDescriptorSet(engine);
}
bool createSyncObjects(Engine* engine) {
    VkSemaphoreCreateInfo semInfo = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    VkFenceCreateInfo fenceInfo = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO}; fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    return vkCreateSemaphore(engine->device, &semInfo, nullptr, &engine->imageAvailableSemaphore) == VK_SUCCESS &&
           vkCreateSemaphore(engine->device, &semInfo, nullptr, &engine->renderFinishedSemaphore) == VK_SUCCESS &&
           vkCreateFence(engine->device, &fenceInfo, nullptr, &engine->inFlightFence) == VK_SUCCESS;
}
bool createDescriptors(Engine* engine) {
    VkDescriptorSetLayoutBinding samplerLayoutBinding = {};
    samplerLayoutBinding.binding = 0; samplerLayoutBinding.descriptorCount = 1; samplerLayoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; samplerLayoutBinding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo layoutInfo = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    layoutInfo.bindingCount = 1; layoutInfo.pBindings = &samplerLayoutBinding;
    if (vkCreateDescriptorSetLayout(engine->device, &layoutInfo, nullptr, &engine->descriptorSetLayout) != VK_SUCCESS) return false;
    VkDescriptorPoolSize poolSize = {};
    poolSize.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; poolSize.descriptorCount = 1;
    VkDescriptorPoolCreateInfo poolInfo = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    poolInfo.poolSizeCount = 1; poolInfo.pPoolSizes = &poolSize; poolInfo.maxSets = 1;
    if (vkCreateDescriptorPool(engine->device, &poolInfo, nullptr, &engine->descriptorPool) != VK_SUCCESS) return false;
    VkDescriptorSetAllocateInfo allocInfo = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    allocInfo.descriptorPool = engine->descriptorPool; allocInfo.descriptorSetCount = 1; allocInfo.pSetLayouts = &engine->descriptorSetLayout;
    if (vkAllocateDescriptorSets(engine->device, &allocInfo, &engine->descriptorSet) != VK_SUCCESS) return false;
    VkDescriptorImageInfo imageInfo = {};
    imageInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL; imageInfo.imageView = engine->fontImageView; imageInfo.sampler = engine->fontSampler;
    VkWriteDescriptorSet descriptorWrite = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    descriptorWrite.dstSet = engine->descriptorSet; descriptorWrite.dstBinding = 0; descriptorWrite.dstArrayElement = 0;
    descriptorWrite.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; descriptorWrite.descriptorCount = 1; descriptorWrite.pImageInfo = &imageInfo;
    vkUpdateDescriptorSets(engine->device, 1, &descriptorWrite, 0, nullptr);
    VkDescriptorSetLayoutBinding blurBinding = {};
    blurBinding.binding = 0; blurBinding.descriptorCount = 1; blurBinding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; blurBinding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo blurLayoutInfo = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    blurLayoutInfo.bindingCount = 1; blurLayoutInfo.pBindings = &blurBinding;
    if (vkCreateDescriptorSetLayout(engine->device, &blurLayoutInfo, nullptr, &engine->blurDescriptorSetLayout) != VK_SUCCESS) return false;
    VkDescriptorPoolSize blurPoolSize = {};
    blurPoolSize.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; blurPoolSize.descriptorCount = 1;
    VkDescriptorPoolCreateInfo blurPoolInfo = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    blurPoolInfo.poolSizeCount = 1; blurPoolInfo.pPoolSizes = &blurPoolSize; blurPoolInfo.maxSets = 1;
    if (vkCreateDescriptorPool(engine->device, &blurPoolInfo, nullptr, &engine->blurDescriptorPool) != VK_SUCCESS) return false;
    VkDescriptorSetAllocateInfo blurAllocInfo = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    blurAllocInfo.descriptorPool = engine->blurDescriptorPool; blurAllocInfo.descriptorSetCount = 1; blurAllocInfo.pSetLayouts = &engine->blurDescriptorSetLayout;
    if (vkAllocateDescriptorSets(engine->device, &blurAllocInfo, &engine->blurDescriptorSet) != VK_SUCCESS) return false;
    updateBlurDescriptorSet(engine);
    return true;
}
bool createPipelineLayout(Engine* engine) {
    VkPushConstantRange pushConstantRange = {};
    pushConstantRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT; pushConstantRange.offset = 0; pushConstantRange.size = sizeof(PushConstants);
    VkPipelineLayoutCreateInfo pipelineLayoutInfo = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pipelineLayoutInfo.setLayoutCount = 1; pipelineLayoutInfo.pSetLayouts = &engine->descriptorSetLayout; pipelineLayoutInfo.pushConstantRangeCount = 1; pipelineLayoutInfo.pPushConstantRanges = &pushConstantRange;
    if (vkCreatePipelineLayout(engine->device, &pipelineLayoutInfo, nullptr, &engine->pipelineLayout) != VK_SUCCESS) return false;
    VkPushConstantRange blurPushRange = {};
    blurPushRange.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT; blurPushRange.offset = 0; blurPushRange.size = sizeof(BlurPushConstants);
    VkPipelineLayoutCreateInfo blurLayoutInfo = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    blurLayoutInfo.setLayoutCount = 1; blurLayoutInfo.pSetLayouts = &engine->blurDescriptorSetLayout; blurLayoutInfo.pushConstantRangeCount = 1; blurLayoutInfo.pPushConstantRanges = &blurPushRange;
    if (vkCreatePipelineLayout(engine->device, &blurLayoutInfo, nullptr, &engine->blurPipelineLayout) != VK_SUCCESS) return false;
    return true;
}
std::vector<uint32_t> loadShaderAsset(Engine* engine, const char* filename) {
    AAsset* asset = AAssetManager_open(engine->app->activity->assetManager, filename, AASSET_MODE_BUFFER);
    if (!asset) return {};
    size_t size = AAsset_getLength(asset); std::vector<uint32_t> buffer(size / sizeof(uint32_t)); AAsset_read(asset, buffer.data(), size); AAsset_close(asset); return buffer;
}
VkShaderModule createShaderModule(Engine* engine, const std::vector<uint32_t>& code) {
    VkShaderModuleCreateInfo createInfo = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    createInfo.codeSize = code.size() * sizeof(uint32_t); createInfo.pCode = code.data(); VkShaderModule shaderModule; vkCreateShaderModule(engine->device, &createInfo, nullptr, &shaderModule); return shaderModule;
}
std::vector<uint8_t> loadAsset(Engine* engine, const char* filename) {
    AAsset* asset = AAssetManager_open(engine->app->activity->assetManager, filename, AASSET_MODE_BUFFER);
    if (!asset) return {};
    size_t size = AAsset_getLength(asset); std::vector<uint8_t> buffer(size); AAsset_read(asset, buffer.data(), size); AAsset_close(asset); return buffer;
}
bool createGraphicsPipeline(Engine* engine) {
    auto vertCode = loadShaderAsset(engine, "shaders/text.vert.spv");
    auto fragCode = loadShaderAsset(engine, "shaders/text.frag.spv");
    if (vertCode.empty() || fragCode.empty()) return false;
    VkShaderModule vertModule = createShaderModule(engine, vertCode); VkShaderModule fragModule = createShaderModule(engine, fragCode);
    VkPipelineShaderStageCreateInfo vertStageInfo = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    vertStageInfo.stage = VK_SHADER_STAGE_VERTEX_BIT; vertStageInfo.module = vertModule; vertStageInfo.pName = "main";
    VkPipelineShaderStageCreateInfo fragStageInfo = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    fragStageInfo.stage = VK_SHADER_STAGE_FRAGMENT_BIT; fragStageInfo.module = fragModule; fragStageInfo.pName = "main";
    VkPipelineShaderStageCreateInfo shaderStages[] = {vertStageInfo, fragStageInfo};
    VkVertexInputBindingDescription bindingDescription = {};
    bindingDescription.binding = 0; bindingDescription.stride = sizeof(Vertex); bindingDescription.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
    VkVertexInputAttributeDescription attributeDescriptions[4] = {};
    attributeDescriptions[0].binding = 0; attributeDescriptions[0].location = 0; attributeDescriptions[0].format = VK_FORMAT_R32G32_SFLOAT; attributeDescriptions[0].offset = offsetof(Vertex, pos);
    attributeDescriptions[1].binding = 0; attributeDescriptions[1].location = 1; attributeDescriptions[1].format = VK_FORMAT_R32G32_SFLOAT; attributeDescriptions[1].offset = offsetof(Vertex, uv);
    attributeDescriptions[2].binding = 0; attributeDescriptions[2].location = 2; attributeDescriptions[2].format = VK_FORMAT_R32_SFLOAT; attributeDescriptions[2].offset = offsetof(Vertex, isColor);
    attributeDescriptions[3].binding = 0; attributeDescriptions[3].location = 3; attributeDescriptions[3].format = VK_FORMAT_R32G32B32A32_SFLOAT; attributeDescriptions[3].offset = offsetof(Vertex, color);
    VkPipelineVertexInputStateCreateInfo vertexInputInfo = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vertexInputInfo.vertexBindingDescriptionCount = 1; vertexInputInfo.pVertexBindingDescriptions = &bindingDescription;
    vertexInputInfo.vertexAttributeDescriptionCount = 4; vertexInputInfo.pVertexAttributeDescriptions = attributeDescriptions;
    VkPipelineInputAssemblyStateCreateInfo inputAssembly = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST; inputAssembly.primitiveRestartEnable = VK_FALSE;
    VkPipelineViewportStateCreateInfo viewportState = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    viewportState.viewportCount = 1; viewportState.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rasterizer = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rasterizer.depthClampEnable = VK_FALSE; rasterizer.rasterizerDiscardEnable = VK_FALSE; rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
    rasterizer.lineWidth = 1.0f; rasterizer.cullMode = VK_CULL_MODE_NONE; rasterizer.frontFace = VK_FRONT_FACE_CLOCKWISE;
    VkPipelineMultisampleStateCreateInfo multisampling = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    multisampling.sampleShadingEnable = VK_FALSE; multisampling.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState colorBlendAttachment = {};
    colorBlendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    colorBlendAttachment.blendEnable = VK_TRUE; colorBlendAttachment.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    colorBlendAttachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA; colorBlendAttachment.colorBlendOp = VK_BLEND_OP_ADD;
    colorBlendAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE; colorBlendAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO; colorBlendAttachment.alphaBlendOp = VK_BLEND_OP_ADD;
    VkPipelineColorBlendStateCreateInfo colorBlending = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    colorBlending.logicOpEnable = VK_FALSE; colorBlending.attachmentCount = 1; colorBlending.pAttachments = &colorBlendAttachment;
    VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamicState = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamicState.dynamicStateCount = 2; dynamicState.pDynamicStates = dynamicStates;
    VkGraphicsPipelineCreateInfo pipelineInfo = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    pipelineInfo.stageCount = 2; pipelineInfo.pStages = shaderStages; pipelineInfo.pVertexInputState = &vertexInputInfo;
    pipelineInfo.pInputAssemblyState = &inputAssembly; pipelineInfo.pViewportState = &viewportState;
    pipelineInfo.pRasterizationState = &rasterizer; pipelineInfo.pMultisampleState = &multisampling;
    pipelineInfo.pColorBlendState = &colorBlending; pipelineInfo.pDynamicState = &dynamicState;
    pipelineInfo.layout = engine->pipelineLayout; pipelineInfo.renderPass = engine->offscreenRenderPass; pipelineInfo.subpass = 0;
    if (vkCreateGraphicsPipelines(engine->device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &engine->graphicsPipeline) != VK_SUCCESS) return false;
    vkDestroyShaderModule(engine->device, fragModule, nullptr); vkDestroyShaderModule(engine->device, vertModule, nullptr);
    auto blurVertCode = loadShaderAsset(engine, "shaders/blur.vert.spv");
    auto blurFragCode = loadShaderAsset(engine, "shaders/blur.frag.spv");
    if (blurVertCode.empty() || blurFragCode.empty()) return false;
    VkShaderModule blurVertModule = createShaderModule(engine, blurVertCode);
    VkShaderModule blurFragModule = createShaderModule(engine, blurFragCode);
    VkPipelineShaderStageCreateInfo blurStages[] = {
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, blurVertModule, "main", nullptr},
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, blurFragModule, "main", nullptr}
    };
    VkPipelineVertexInputStateCreateInfo emptyVertexInput = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkGraphicsPipelineCreateInfo blurPipelineInfo = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    blurPipelineInfo.stageCount = 2; blurPipelineInfo.pStages = blurStages; blurPipelineInfo.pVertexInputState = &emptyVertexInput;
    blurPipelineInfo.pInputAssemblyState = &inputAssembly; blurPipelineInfo.pViewportState = &viewportState;
    blurPipelineInfo.pRasterizationState = &rasterizer; blurPipelineInfo.pMultisampleState = &multisampling;
    VkPipelineColorBlendAttachmentState blurBlend = {};
    blurBlend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT; blurBlend.blendEnable = VK_FALSE;
    VkPipelineColorBlendStateCreateInfo blurColorBlending = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    blurColorBlending.attachmentCount = 1; blurColorBlending.pAttachments = &blurBlend;
    blurPipelineInfo.pColorBlendState = &blurColorBlending; blurPipelineInfo.pDynamicState = &dynamicState;
    blurPipelineInfo.layout = engine->blurPipelineLayout; blurPipelineInfo.renderPass = engine->renderPass; blurPipelineInfo.subpass = 0;
    if (vkCreateGraphicsPipelines(engine->device, VK_NULL_HANDLE, 1, &blurPipelineInfo, nullptr, &engine->blurPipeline) != VK_SUCCESS) return false;
    vkDestroyShaderModule(engine->device, blurFragModule, nullptr); vkDestroyShaderModule(engine->device, blurVertModule, nullptr);
    return true;
}
bool initVulkan(Engine* engine) {
    if (!engine || !engine->app || !engine->app->window) return false;
    auto failInit = [&]() {
        cleanupVulkan(engine);
        return false;
    };
    VkApplicationInfo appInfo = {VK_STRUCTURE_TYPE_APPLICATION_INFO}; appInfo.apiVersion = VK_API_VERSION_1_0;
    std::vector<const char*> instExt = {VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_ANDROID_SURFACE_EXTENSION_NAME};
    VkInstanceCreateInfo instInfo = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    instInfo.pApplicationInfo = &appInfo; instInfo.enabledExtensionCount = (uint32_t)instExt.size(); instInfo.ppEnabledExtensionNames = instExt.data();
    if (vkCreateInstance(&instInfo, nullptr, &engine->instance) != VK_SUCCESS) return failInit();
    VkAndroidSurfaceCreateInfoKHR surfInfo = {VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR}; surfInfo.window = engine->app->window;
    if (vkCreateAndroidSurfaceKHR(engine->instance, &surfInfo, nullptr, &engine->surface) != VK_SUCCESS) return failInit();
    uint32_t gpuCount = 0;
    if (vkEnumeratePhysicalDevices(engine->instance, &gpuCount, nullptr) != VK_SUCCESS || gpuCount == 0) return failInit();
    std::vector<VkPhysicalDevice> gpus(gpuCount);
    if (vkEnumeratePhysicalDevices(engine->instance, &gpuCount, gpus.data()) != VK_SUCCESS || gpuCount == 0) return failInit();
    engine->physicalDevice = gpus[0];
    uint32_t qfCount = 0; vkGetPhysicalDeviceQueueFamilyProperties(engine->physicalDevice, &qfCount, nullptr);
    if (qfCount == 0) return failInit();
    std::vector<VkQueueFamilyProperties> qfProps(qfCount); vkGetPhysicalDeviceQueueFamilyProperties(engine->physicalDevice, &qfCount, qfProps.data());
    bool foundQueueFamily = false;
    for (uint32_t i = 0; i < qfCount; i++) {
        if (qfProps[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
            VkBool32 support = VK_FALSE;
            if (vkGetPhysicalDeviceSurfaceSupportKHR(engine->physicalDevice, i, engine->surface, &support) == VK_SUCCESS && support) {
                engine->queueFamilyIndex = i;
                foundQueueFamily = true;
                break;
            }
        }
    }
    if (!foundQueueFamily) return failInit();
    float priority = 1.0f; VkDeviceQueueCreateInfo qInfo = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qInfo.queueFamilyIndex = engine->queueFamilyIndex; qInfo.queueCount = 1; qInfo.pQueuePriorities = &priority;
    std::vector<const char*> devExt = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    VkDeviceCreateInfo devInfo = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    devInfo.queueCreateInfoCount = 1; devInfo.pQueueCreateInfos = &qInfo; devInfo.enabledExtensionCount = (uint32_t)devExt.size(); devInfo.ppEnabledExtensionNames = devExt.data();
    if (vkCreateDevice(engine->physicalDevice, &devInfo, nullptr, &engine->device) != VK_SUCCESS) return failInit();
    vkGetDeviceQueue(engine->device, engine->queueFamilyIndex, 0, &engine->graphicsQueue);
    if (!createSwapchain(engine)) return failInit();
    if (!createRenderPass(engine)) return failInit();
    if (!createOffscreenRenderPass(engine)) return failInit();
    if (!createOffscreenResources(engine)) return failInit();
    if (!createFramebuffers(engine)) return failInit();
    if (!createCommandBuffers(engine)) return failInit();
    if (!createSyncObjects(engine)) return failInit();
    {
        uint32_t imageIndex = 0;
        VkResult acqRes = vkAcquireNextImageKHR(engine->device, engine->swapchain, UINT64_MAX, engine->imageAvailableSemaphore, VK_NULL_HANDLE, &imageIndex);
        if ((acqRes == VK_SUCCESS || acqRes == VK_SUBOPTIMAL_KHR) && imageIndex < engine->commandBuffers.size()) {
            VkCommandBufferBeginInfo beginInfo = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
            vkBeginCommandBuffer(engine->commandBuffers[imageIndex], &beginInfo);
            VkRenderPassBeginInfo offRpb = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
            offRpb.renderPass = engine->offscreenRenderPass; offRpb.framebuffer = engine->offscreenFramebuffer; offRpb.renderArea.extent = engine->swapchainExtent;
            VkClearValue clearColor = {{{engine->bgColor[0], engine->bgColor[1], engine->bgColor[2], engine->bgColor[3]}}};
            offRpb.clearValueCount = 1; offRpb.pClearValues = &clearColor;
            vkCmdBeginRenderPass(engine->commandBuffers[imageIndex], &offRpb, VK_SUBPASS_CONTENTS_INLINE);
            vkCmdEndRenderPass(engine->commandBuffers[imageIndex]);
            VkRenderPassBeginInfo rpBegin = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
            rpBegin.renderPass = engine->renderPass; rpBegin.framebuffer = engine->framebuffers[imageIndex]; rpBegin.renderArea.extent = engine->swapchainExtent;
            VkClearValue blackClear = {{{0.0f, 0.0f, 0.0f, 1.0f}}};
            rpBegin.clearValueCount = 1; rpBegin.pClearValues = &blackClear;
            vkCmdBeginRenderPass(engine->commandBuffers[imageIndex], &rpBegin, VK_SUBPASS_CONTENTS_INLINE);
            vkCmdEndRenderPass(engine->commandBuffers[imageIndex]);
            vkEndCommandBuffer(engine->commandBuffers[imageIndex]);
            VkSubmitInfo submit = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
            VkSemaphore waitSem[] = {engine->imageAvailableSemaphore}; VkPipelineStageFlags waitStages[] = {VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT};
            submit.waitSemaphoreCount = 1; submit.pWaitSemaphores = waitSem; submit.pWaitDstStageMask = waitStages;
            submit.commandBufferCount = 1; submit.pCommandBuffers = &engine->commandBuffers[imageIndex];
            VkSemaphore sigSem[] = {engine->renderFinishedSemaphore}; submit.signalSemaphoreCount = 1; submit.pSignalSemaphores = sigSem;
            vkResetFences(engine->device, 1, &engine->inFlightFence);
            if (vkQueueSubmit(engine->graphicsQueue, 1, &submit, engine->inFlightFence) != VK_SUCCESS) return failInit();
            VkPresentInfoKHR present = {VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
            present.waitSemaphoreCount = 1; present.pWaitSemaphores = sigSem; present.swapchainCount = 1; present.pSwapchains = &engine->swapchain; present.pImageIndices = &imageIndex;
            vkQueuePresentKHR(engine->graphicsQueue, &present);
            vkWaitForFences(engine->device, 1, &engine->inFlightFence, VK_TRUE, UINT64_MAX);
            vkQueueWaitIdle(engine->graphicsQueue);
        }
    }
    VkDeviceSize bufferSize = sizeof(Vertex) * 1000000;
    createBuffer(engine, bufferSize, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, engine->vertexBuffer, engine->vertexBufferMemory);
    createBuffer(engine, engine->atlas.width * engine->atlas.height * 4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, engine->atlasStagingBuffer, engine->atlasStagingMemory);
    if (engine->vertexBuffer == VK_NULL_HANDLE || engine->vertexBufferMemory == VK_NULL_HANDLE ||
        engine->atlasStagingBuffer == VK_NULL_HANDLE || engine->atlasStagingMemory == VK_NULL_HANDLE) return failInit();
    if (FT_Init_FreeType(&engine->ftLibrary)) return failInit();
    engine->atlas.init();
    const char* fontPaths[] = {
            "/system/fonts/Roboto-Regular.ttf",
            "/system/fonts/NotoSansCJK-Regular.ttc",
            "/system/fonts/NotoSansJP-Regular.otf",
            "/system/fonts/NotoSansSymbols-Regular-Subsetted.ttf",
            "/system/fonts/NotoSansSymbols-Regular.ttf",
            "/system/fonts/DroidSansFallback.ttf"
    };
    for (const char* path : fontPaths) {
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        if (file.is_open()) {
            std::streampos endPos = file.tellg();
            if (endPos <= 0) continue;
            size_t size = static_cast<size_t>(endPos);
            std::vector<uint8_t> buffer(size);
            file.seekg(0, std::ios::beg);
            if (!file.read((char*)buffer.data(), static_cast<std::streamsize>(size))) continue;
            engine->fallbackFontData.push_back(std::move(buffer));
            FT_Face face;
            if (FT_New_Memory_Face(engine->ftLibrary, engine->fallbackFontData.back().data(), size, 0, &face) == 0) {
                FT_Set_Pixel_Sizes(face, 0, 48); engine->fallbackFaces.push_back(face); engine->fallbackHbFonts.push_back(hb_ft_font_create(face, nullptr)); engine->fallbackFontScales.push_back(1.0f);
            } else engine->fallbackFontData.pop_back();
        }
    }
    std::vector<uint8_t> emojiBuffer = loadAsset(engine, "fonts/NotoColorEmoji.ttf");
    if (!emojiBuffer.empty()) {
        engine->fallbackFontData.push_back(std::move(emojiBuffer));
        FT_Face face = nullptr;
        if (FT_New_Memory_Face(engine->ftLibrary, engine->fallbackFontData.back().data(), engine->fallbackFontData.back().size(), 0, &face) == 0) {
            float emScale = 1.0f;
            if (FT_HAS_FIXED_SIZES(face)) { FT_Select_Size(face, 0); if (face->size->metrics.y_ppem > 0) emScale = 48.0f / (float)face->size->metrics.y_ppem; }
            else FT_Set_Pixel_Sizes(face, 0, 48);
            engine->fallbackFaces.push_back(face);
            if (face != nullptr) { engine->fallbackHbFonts.push_back(hb_ft_font_create(face, nullptr)); engine->fallbackFontScales.push_back(emScale); }
        } else engine->fallbackFontData.pop_back();
    }
    if (!createTextTexture(engine)) return failInit();
    if (!createDescriptors(engine)) return failInit();
    if (!createPipelineLayout(engine)) return failInit();
    if (!createGraphicsPipeline(engine)) return failInit();
    return true;
}
std::string GetResString(Engine* engine, const char* resName) {
    if (!engine || !engine->app || !engine->app->activity || !engine->app->activity->vm) return resName;
    JniEnvScope scope(engine->app->activity->vm);
    JNIEnv* env = scope.env;
    if (!env) return resName;
    jclass activityClass = env->GetObjectClass(engine->app->activity->clazz);
    if (!activityClass || env->ExceptionCheck()) {
        env->ExceptionClear();
        return resName;
    }
    jmethodID getStrMethod = env->GetMethodID(activityClass, "getStringResourceByName", "(Ljava/lang/String;)Ljava/lang/String;");
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        getStrMethod = nullptr;
    }
    std::string result = resName;
    if (getStrMethod) {
        jstring jResName = utf8ToJString(env, resName ? resName : "");
        if (jResName) {
            jstring jResult = (jstring)env->CallObjectMethod(engine->app->activity->clazz, getStrMethod, jResName);
            if (!env->ExceptionCheck() && jResult) {
                result = jstringToUtf8(env, jResult);
                env->DeleteLocalRef(jResult);
            } else if (env->ExceptionCheck()) {
                env->ExceptionClear();
            }
            env->DeleteLocalRef(jResName);
        }
    }
    env->DeleteLocalRef(activityClass);
    return result;
}
void updateTextVertices(Engine* engine) {
    float scale = engine->currentFontSize / 48.0f; float baselineOffset = engine->lineHeight * 0.8f; engine->maxLineWidth = engine->gutterWidth;
    std::vector<Vertex> bgVertices; std::vector<Vertex> lineVertices; std::vector<Vertex> charVertices; std::vector<Vertex> cursorVertices;
    std::vector<Vertex> gutterBgVertices; std::vector<Vertex> gutterTextVertices;
    float whiteU = 1.0f / engine->atlas.width; float whiteV = 1.0f / engine->atlas.height;
    auto addRect = [&](std::vector<Vertex>& verts, float rx, float ry, float rw, float rh, float r, float g, float b, float a) {
        verts.push_back({{rx, ry}, {whiteU, whiteV}, 0.0f, {r, g, b, a}}); verts.push_back({{rx, ry + rh}, {whiteU, whiteV}, 0.0f, {r, g, b, a}});
        verts.push_back({{rx + rw, ry}, {whiteU, whiteV}, 0.0f, {r, g, b, a}}); verts.push_back({{rx + rw, ry}, {whiteU, whiteV}, 0.0f, {r, g, b, a}});
        verts.push_back({{rx, ry + rh}, {whiteU, whiteV}, 0.0f, {r, g, b, a}}); verts.push_back({{rx + rw, ry + rh}, {whiteU, whiteV}, 0.0f, {r, g, b, a}});
    };
    float textR = engine->textColor[0], textG = engine->textColor[1], textB = engine->textColor[2], textA = engine->textColor[3];
    float cursorWidth = std::max(2.0f, 4.0f * scale);
    if (engine->searchQuery.empty()) {
        engine->cachedSearchMatches.clear();
        engine->cachedSearchMatchesQuery.clear();
        engine->cachedSearchMatchesEpoch = engine->editEpoch;
    } else if (engine->cachedSearchMatchesEpoch != engine->editEpoch ||
               engine->cachedSearchMatchesQuery != engine->searchQuery ||
               engine->cachedSearchMatchesCase != engine->searchMatchCase ||
               engine->cachedSearchMatchesWholeWord != engine->searchWholeWord ||
               engine->cachedSearchMatchesRegex != engine->searchRegex) {
        engine->cachedSearchMatches.clear();
        engine->cachedSearchMatchesEpoch = engine->editEpoch;
        engine->cachedSearchMatchesQuery = engine->searchQuery;
        engine->cachedSearchMatchesCase = engine->searchMatchCase;
        engine->cachedSearchMatchesWholeWord = engine->searchWholeWord;
        engine->cachedSearchMatchesRegex = engine->searchRegex;
        size_t docLen = engine->pt.length();
        if (engine->searchRegex) {
            const std::regex* rePtr = getCompiledSearchRegex(engine, engine->searchQuery, engine->searchMatchCase);
            if (rePtr) {
                std::string fullText = engine->pt.getRange(0, docLen);
                try {
                    const std::regex& re = *rePtr;
                    const auto& reInfo = engine->cachedRegexInfo;
                    bool endsWithDollar = reInfo.endsWithDollar;
                    auto searchStart = fullText.cbegin(); std::smatch m; size_t currentOffset = 0; std::regex_constants::match_flag_type flags = std::regex_constants::match_default;
                    while (std::regex_search(searchStart, fullText.cend(), m, re, flags)) {
                        size_t matchPos = currentOffset + (size_t)m.position(); size_t matchLen = (size_t)m.length();
                        bool matchedBolGrp = false;
                        size_t anchorLen = MiuCore::computeMatchAnchorLen(m, reInfo, &matchedBolGrp);
                        size_t contentPos = matchPos + anchorLen; size_t contentLen = matchLen - anchorLen; bool shouldHighlight = true;
                        if (matchedBolGrp && anchorLen == 1 && matchPos < fullText.size() && fullText[matchPos] == '\r' &&
                            matchPos + 1 < fullText.size() && fullText[matchPos + 1] == '\n') {
                            shouldHighlight = false;
                        }
                        if (shouldHighlight && (!MiuCore::isUtf8CharBoundary(fullText, matchPos) || !MiuCore::isUtf8CharBoundary(fullText, contentPos))) {
                            shouldHighlight = false;
                        }
                        if (shouldHighlight && endsWithDollar) {
                            bool isAtLineEnd = false;
                            if (contentPos + contentLen >= fullText.size()) isAtLineEnd = true;
                            else {
                                char c = fullText[contentPos + contentLen];
                                if (c == '\r' || c == '\n') { isAtLineEnd = true; if (contentLen == 0 && c == '\n' && contentPos + contentLen > 0 && fullText[contentPos + contentLen - 1] == '\r') isAtLineEnd = false; }
                            }
                            if (!isAtLineEnd) shouldHighlight = false;
                            if (shouldHighlight && contentPos > 0 && contentPos < fullText.size()) { if (fullText[contentPos] == '\n' && fullText[contentPos - 1] == '\r') shouldHighlight = false; }
                        }
                        if (shouldHighlight && matchedBolGrp && endsWithDollar && contentLen == 0) {
                            size_t globalPos = contentPos;
                            if (globalPos == fullText.size() && !fullText.empty()) { bool isAfterNewline = false; if (globalPos > 0) { char c = fullText[globalPos - 1]; if (c == '\r' || c == '\n') isAfterNewline = true; } if (!isAfterNewline) shouldHighlight = false; }
                        }
                        if (shouldHighlight && !engine->cachedSearchMatches.empty()) { const auto& last = engine->cachedSearchMatches.back(); if (last.first == contentPos && (last.second - last.first) == 0 && contentLen == 0) shouldHighlight = false; }
                        if (shouldHighlight) engine->cachedSearchMatches.push_back({ contentPos, contentPos + contentLen });
                        size_t step = matchLen;
                        if (step == 0) { bool isBolCaret = (matchedBolGrp && !(flags & std::regex_constants::match_not_bol)); if (isBolCaret) step = 0; else step = MiuCore::utf8CharLenAt(fullText, matchPos); }
                        if (step == 0 && (flags & std::regex_constants::match_not_bol)) step = MiuCore::utf8CharLenAt(fullText, matchPos);
                        size_t relativeAdvance = (size_t)m.position() + step; size_t remaining = (size_t)std::distance(searchStart, fullText.cend());
                        if (relativeAdvance > remaining) break;
                        if (relativeAdvance == 0) {
                            flags |= std::regex_constants::match_not_bol;
                        } else {
                            std::advance(searchStart, relativeAdvance);
                            currentOffset += relativeAdvance;
                            if (relativeAdvance > 0) flags |= std::regex_constants::match_prev_avail;
                            bool atBol = (currentOffset == 0) ||
                                         (fullText[currentOffset - 1] == '\n') ||
                                         (fullText[currentOffset - 1] == '\r' && (currentOffset >= fullText.size() || fullText[currentOffset] != '\n'));
                            if (!atBol) flags |= std::regex_constants::match_not_bol;
                            else flags &= ~std::regex_constants::match_not_bol;
                        }
                    }
                } catch (...) {}
            }
        } else {
            size_t currentSearchPos = 0;
            while (currentSearchPos < docLen) {
                size_t matchLen = 0; size_t found = findText(engine, currentSearchPos, engine->searchQuery, true, engine->searchMatchCase, engine->searchWholeWord, false, &matchLen);
                if (found == std::string::npos || found < currentSearchPos) break;
                engine->cachedSearchMatches.push_back({found, found + matchLen});
                if (matchLen == 0) currentSearchPos = found + 1; else currentSearchPos = found + matchLen;
            }
        }
    }
    const auto& searchMatches = engine->cachedSearchMatches;
    std::vector<std::pair<size_t, size_t>> autoMatches; auto [autoStr, isWholeWord] = getHighlightTarget(engine);
    if (!autoStr.empty() && autoStr != engine->searchQuery) {
        size_t currentSearchPos = 0; size_t docLen = engine->pt.length();
        while (currentSearchPos < docLen) {
            size_t matchLen = 0; size_t found = findText(engine, currentSearchPos, autoStr, true, true, isWholeWord, false, &matchLen);
            if (found == std::string::npos || found < currentSearchPos) break;
            autoMatches.push_back({found, found + matchLen});
            if (matchLen == 0) currentSearchPos = found + 1; else currentSearchPos = found + matchLen;
        }
    }
    size_t b1 = std::string::npos, b2 = std::string::npos;
    if (engine->cursors.size() == 1 && !engine->cursors[0].hasSelection()) {
        getAdjacentBrackets(engine, engine->cursors[0].head, b1, b2);
    }

    float winH = 5000.0f;
    if (engine->app->window != nullptr) { winH = (float)ANativeWindow_getHeight(engine->app->window); }
    float winW = getEditorWinW(engine);
    float visibleH = getEditorVisibleH(engine);

    addRect(gutterBgVertices, 0.0f, 0.0f, engine->gutterWidth, winH, engine->gutterBgColor[0], engine->gutterBgColor[1], engine->gutterBgColor[2], engine->gutterBgColor[3]);
    float gutterTextR = engine->gutterTextColor[0], gutterTextG = engine->gutterTextColor[1], gutterTextB = engine->gutterTextColor[2];

    int currentVisRow = 0;
    for (int lineIdx = 0; lineIdx < (int)engine->lineStarts.size(); ++lineIdx) {
        if (lineIdx >= (int)engine->lineCaches.size()) break;
        int rowCnt = getVisualRowCountForLine(engine, lineIdx);
        float firstLineTop = engine->topMargin - engine->scrollY + currentVisRow * engine->lineHeight;
        float lastLineBottom = firstLineTop + rowCnt * engine->lineHeight;
        if (lastLineBottom < -engine->lineHeight || firstLineTop > winH + engine->lineHeight) {
            currentVisRow += rowCnt;
            continue;
        }
        ensureLineWrapped(engine, lineIdx);
        LineCache& cache = engine->lineCaches[lineIdx];
        size_t lineStart = engine->lineStarts[lineIdx];
        size_t lineEnd = (lineIdx + 1 < (int)engine->lineStarts.size()) ? engine->lineStarts[lineIdx + 1] : engine->pt.length();
        size_t textEnd = lineEnd;
        if (textEnd > lineStart && engine->pt.charAt(textEnd - 1) == '\n') textEnd--;
        if (textEnd > lineStart && engine->pt.charAt(textEnd - 1) == '\r') textEnd--;

        if (engine->currentSyntax.active && (textEnd - lineStart) <= 10000) {
            int inBlkState = checkInBlockComment(engine, lineIdx);
            if (cache.syntaxEditEpoch != 1 || cache.syntaxDefEpoch != engine->syntaxEpoch || cache.syntaxInBlock != inBlkState) {
                std::string lineStr = engine->pt.getRange(lineStart, textEnd - lineStart);
                cache.syntaxColors.clear();
                scanSyntaxHighlighting(lineStr, engine->currentSyntax, inBlkState, cache.syntaxColors, engine->isDarkMode);
                cache.syntaxEditEpoch = 1;
                cache.syntaxDefEpoch = engine->syntaxEpoch;
                cache.syntaxInBlock = inBlkState;
            }
        } else if (!cache.syntaxColors.empty() || cache.syntaxEditEpoch != 0) {
            cache.syntaxColors.clear();
            cache.syntaxEditEpoch = 0;
        }
        const auto& lineSyntaxColors = cache.syntaxColors;

        // Draw gutter line number at the first visual row of this logical line
        if (firstLineTop + engine->lineHeight >= 0.0f && firstLineTop <= winH && !engine->fallbackFaces.empty()) {
            std::string lineNumStr = std::to_string(lineIdx + 1); float numWidth = 0.0f;
            for (char c : lineNumStr) {
                uint32_t cp = c; int fontIdx = getFontIndexForChar(engine, cp, 0); uint32_t glyphIdx = FT_Get_Char_Index(engine->fallbackFaces[fontIdx], cp); uint64_t key = ((uint64_t)fontIdx << 32) | glyphIdx;
                if (engine->atlas.glyphs.count(key) == 0 && !engine->fallbackFaces.empty()) engine->atlas.loadGlyph(engine, fontIdx, glyphIdx);
                if (engine->atlas.glyphs.count(key) > 0) numWidth += engine->atlas.glyphs[key].advance * scale; else numWidth += engine->charWidth;
            }
            float rightMargin = engine->charWidth * 0.5f; float numX = engine->gutterWidth - rightMargin - numWidth; if (numX < engine->leftMargin + rightMargin * 0.5f) numX = engine->leftMargin + rightMargin * 0.5f;
            float gutterLineY = firstLineTop + baselineOffset;
            for (char c : lineNumStr) {
                uint32_t cp = c; int fontIdx = getFontIndexForChar(engine, cp, 0); uint32_t glyphIdx = FT_Get_Char_Index(engine->fallbackFaces[fontIdx], cp); uint64_t key = ((uint64_t)fontIdx << 32) | glyphIdx;
                if (engine->atlas.glyphs.count(key) > 0) {
                    GlyphInfo& info = engine->atlas.glyphs[key]; float xpos = numX + info.bearingX * scale; float ypos = gutterLineY - info.bearingY * scale; float w = info.width * scale; float h = info.height * scale;
                    gutterTextVertices.push_back({{xpos, ypos}, {info.u0, info.v0}, 0.0f, {gutterTextR, gutterTextG, gutterTextB, 1.0f}}); gutterTextVertices.push_back({{xpos, ypos + h}, {info.u0, info.v1}, 0.0f, {gutterTextR, gutterTextG, gutterTextB, 1.0f}});
                    gutterTextVertices.push_back({{xpos + w, ypos}, {info.u1, info.v0}, 0.0f, {gutterTextR, gutterTextG, gutterTextB, 1.0f}}); gutterTextVertices.push_back({{xpos + w, ypos}, {info.u1, info.v0}, 0.0f, {gutterTextR, gutterTextG, gutterTextB, 1.0f}});
                    gutterTextVertices.push_back({{xpos, ypos + h}, {info.u0, info.v1}, 0.0f, {gutterTextR, gutterTextG, gutterTextB, 1.0f}}); gutterTextVertices.push_back({{xpos + w, ypos + h}, {info.u1, info.v1}, 0.0f, {gutterTextR, gutterTextG, gutterTextB, 1.0f}});
                    numX += info.advance * scale;
                } else numX += engine->charWidth;
            }
        }

        size_t numSegs = cache.wrapSegments.size();
        for (size_t subIdx = 0; subIdx < numSegs; ++subIdx) {
            int visRow = currentVisRow + (int)subIdx;
            float lineY = engine->topMargin + baselineOffset - engine->scrollY + visRow * engine->lineHeight;
            if (lineY < -engine->lineHeight || lineY > winH + engine->lineHeight) continue;

            const auto& seg = cache.wrapSegments[subIdx];
            float effScrollX = engine->wordWrapEnabled ? 0.0f : engine->scrollX;
            float x = engine->gutterWidth - effScrollX;

            for (const auto& match : searchMatches) {
                if (match.first == match.second) {
                    if (match.first >= seg.byteStart && (match.first < seg.byteEnd || (subIdx + 1 == numSegs && match.first == seg.byteEnd))) {
                        float drawX = engine->gutterWidth;
                        for (size_t gi = seg.glyphStart; gi < seg.glyphEnd && gi < cache.glyphs.size(); ++gi) {
                            const auto& sg = cache.glyphs[gi];
                            if (sg.cluster >= match.first) break;
                            drawX += sg.xAdvance * scale;
                        }
                        drawX -= effScrollX; float bgY = lineY - engine->lineHeight * 0.8f;
                        addRect(bgVertices, drawX, bgY, engine->charWidth, engine->lineHeight, 1.0f, 1.0f, 0.0f, 0.4f);
                    }
                }
            }

            for (size_t gi = seg.glyphStart; gi < seg.glyphEnd && gi < cache.glyphs.size(); ++gi) {
                const auto& sg = cache.glyphs[gi];
                uint64_t key = ((uint64_t)sg.fontIndex << 32) | sg.glyphIndex;
                if (engine->atlas.glyphs.count(key) == 0) engine->atlas.loadGlyph(engine, sg.fontIndex, sg.glyphIndex);

                bool isSelected = false;
                for (const auto& cur : engine->cursors) {
                    if (cur.hasSelection() && sg.cluster >= cur.start() && sg.cluster < cur.end()) {
                        isSelected = true; break;
                    }
                }

                bool isSearchResult = false;
                for (const auto& match : searchMatches) { if (match.first < match.second && sg.cluster >= match.first && sg.cluster < match.second) { isSearchResult = true; break; } }
                bool isAutoHlResult = false;
                for (const auto& match : autoMatches) { if (match.first < match.second && sg.cluster >= match.first && sg.cluster < match.second) { isAutoHlResult = true; break; } }
                bool isBracketMatch = (!sg.isIME && (sg.cluster == b1 || sg.cluster == b2));

                if (sg.isIME) {
                    float bgY = lineY - engine->lineHeight * 0.8f; addRect(bgVertices, x, bgY, sg.xAdvance * scale, engine->lineHeight, 0.2f, 0.6f, 1.0f, 0.3f);
                    float underY = lineY + engine->lineHeight * 0.1f; addRect(lineVertices, x, underY, sg.xAdvance * scale, 2.0f, textR, textG, textB, 1.0f);
                } else if (isSelected) {
                    float bgY = lineY - engine->lineHeight * 0.8f; addRect(bgVertices, x, bgY, sg.xAdvance * scale, engine->lineHeight, engine->selColor[0], engine->selColor[1], engine->selColor[2], engine->selColor[3]);
                } else if (isSearchResult) {
                    float bgY = lineY - engine->lineHeight * 0.8f; addRect(bgVertices, x, bgY, sg.xAdvance * scale, engine->lineHeight, 1.0f, 1.0f, 0.0f, 0.4f);
                } else if (isAutoHlResult) {
                    float bgY = lineY - engine->lineHeight * 0.8f; addRect(bgVertices, x, bgY, sg.xAdvance * scale, engine->lineHeight, engine->autoHlColor[0], engine->autoHlColor[1], engine->autoHlColor[2], engine->autoHlColor[3]);
                }
                if (isBracketMatch) {
                    float bgY = lineY - engine->lineHeight * 0.8f;
                    addRect(bgVertices, x, bgY, sg.xAdvance * scale, engine->lineHeight, engine->caretColor[0], engine->caretColor[1], engine->caretColor[2], 0.22f);
                    float underY = lineY + engine->lineHeight * 0.12f;
                    addRect(lineVertices, x, underY, sg.xAdvance * scale, std::max(2.0f, 3.0f * scale), engine->caretColor[0], engine->caretColor[1], engine->caretColor[2], 0.85f);
                }

                float glyphR = textR, glyphG = textG, glyphB = textB, glyphA = textA;
                if (!sg.isIME && sg.cluster >= lineStart && (sg.cluster - lineStart) < lineSyntaxColors.size()) {
                    const auto& sc = lineSyntaxColors[sg.cluster - lineStart];
                    if (sc.a > 0.0f) {
                        glyphR = sc.r; glyphG = sc.g; glyphB = sc.b; glyphA = sc.a;
                    }
                }

                if (engine->atlas.glyphs.count(key) > 0) {
                    GlyphInfo& info = engine->atlas.glyphs[key]; float isColorFlag = info.isColor ? 1.0f : 0.0f;
                    float xpos = x + sg.xOffset * scale + info.bearingX * scale; float ypos = lineY - sg.yOffset * scale - info.bearingY * scale; float w = info.width * scale; float h = info.height * scale;
                    charVertices.push_back({{xpos, ypos}, {info.u0, info.v0}, isColorFlag, {glyphR, glyphG, glyphB, glyphA}}); charVertices.push_back({{xpos, ypos + h}, {info.u0, info.v1}, isColorFlag, {glyphR, glyphG, glyphB, glyphA}});
                    charVertices.push_back({{xpos + w, ypos}, {info.u1, info.v0}, isColorFlag, {glyphR, glyphG, glyphB, glyphA}}); charVertices.push_back({{xpos + w, ypos}, {info.u1, info.v0}, isColorFlag, {glyphR, glyphG, glyphB, glyphA}});
                    charVertices.push_back({{xpos, ypos + h}, {info.u0, info.v1}, isColorFlag, {glyphR, glyphG, glyphB, glyphA}}); charVertices.push_back({{xpos + w, ypos + h}, {info.u1, info.v1}, isColorFlag, {glyphR, glyphG, glyphB, glyphA}});
                }
                x += sg.xAdvance * scale;
                float absoluteX = x + effScrollX;
                if (absoluteX > engine->maxLineWidth) engine->maxLineWidth = absoluteX;
            }

            if (subIdx + 1 == numSegs && lineEnd > lineStart) {
                char lastChar = engine->pt.charAt(lineEnd - 1);
                if (lastChar == '\n' || lastChar == '\r') {
                    size_t newlinePos = lineEnd - 1; uint64_t nlKey = 0xFFFFFFFFFFFFFFFD; bool skipDraw = false;
                    if (lastChar == '\n') { if (newlinePos > lineStart && engine->pt.charAt(newlinePos - 1) == '\r') { newlinePos--; nlKey = 0xFFFFFFFFFFFFFFFF; } else nlKey = 0xFFFFFFFFFFFFFFFD; }
                    else if (lastChar == '\r') { if (lineEnd < engine->pt.length() && engine->pt.charAt(lineEnd) == '\n') skipDraw = true; else nlKey = 0xFFFFFFFFFFFFFFFE; }
                    if (!skipDraw) {
                        bool isNewlineSelected = false;
                        for (const auto& cur : engine->cursors) {
                            if (cur.hasSelection() && newlinePos >= cur.start() && newlinePos < cur.end()) {
                                isNewlineSelected = true; break;
                            }
                        }
                        bool isNewlineMatched = false; for (const auto& match : searchMatches) { if (match.first < match.second && match.first <= newlinePos && match.second > newlinePos) { isNewlineMatched = true; break; } }
                        bool isNewlineAutoMatched = false; for (const auto& match : autoMatches) { if (match.first < match.second && match.first <= newlinePos && match.second > newlinePos) { isNewlineAutoMatched = true; break; } }
                        if (isNewlineSelected) { float bgY = lineY - engine->lineHeight * 0.8f; addRect(bgVertices, x, bgY, engine->charWidth, engine->lineHeight, engine->selColor[0], engine->selColor[1], engine->selColor[2], engine->selColor[3]); }
                        else if (isNewlineMatched) { float bgY = lineY - engine->lineHeight * 0.8f; addRect(bgVertices, x, bgY, engine->charWidth, engine->lineHeight, 1.0f, 1.0f, 0.0f, 0.4f); }
                        else if (isNewlineAutoMatched) { float bgY = lineY - engine->lineHeight * 0.8f; addRect(bgVertices, x, bgY, engine->charWidth, engine->lineHeight, engine->autoHlColor[0], engine->autoHlColor[1], engine->autoHlColor[2], engine->autoHlColor[3]); }
                        if (engine->atlas.glyphs.count(nlKey) > 0) {
                            GlyphInfo& info = engine->atlas.glyphs[nlKey]; float nlR = engine->textColor[0], nlG = engine->textColor[1], nlB = engine->textColor[2], nlA = engine->textColor[3] * 0.3f;
                            float targetSize = engine->charWidth * 1.0f; float iconScale = targetSize / info.width; float w = info.width * iconScale, h = info.height * iconScale;
                            float xpos = x + (engine->charWidth - w) * 0.5f; float rowCenterY = engine->topMargin - engine->scrollY + visRow * engine->lineHeight + engine->lineHeight * 0.5f; float ypos = rowCenterY - h * 0.5f;
                            charVertices.push_back({{xpos, ypos}, {info.u0, info.v0}, 0.0f, {nlR, nlG, nlB, nlA}}); charVertices.push_back({{xpos, ypos + h}, {info.u0, info.v1}, 0.0f, {nlR, nlG, nlB, nlA}});
                            charVertices.push_back({{xpos + w, ypos}, {info.u1, info.v0}, 0.0f, {nlR, nlG, nlB, nlA}}); charVertices.push_back({{xpos + w, ypos}, {info.u1, info.v0}, 0.0f, {nlR, nlG, nlB, nlA}});
                            charVertices.push_back({{xpos, ypos + h}, {info.u0, info.v1}, 0.0f, {nlR, nlG, nlB, nlA}}); charVertices.push_back({{xpos + w, ypos + h}, {info.u1, info.v1}, 0.0f, {nlR, nlG, nlB, nlA}});
                        }
                    }
                }
            }
        }

        for (const auto& c : engine->cursors) {
            size_t vPos = c.head;
            if (vPos >= lineStart && (lineIdx + 1 >= (int)engine->lineStarts.size() || vPos < engine->lineStarts[lineIdx + 1])) {
                int cLine = 0, cSub = 0, cVisRow = 0; float cx = 0.0f;
                getVisualPosForDocPos(engine, vPos, cLine, cSub, cVisRow, cx);
                float curY = engine->topMargin - engine->scrollY + cVisRow * engine->lineHeight;
                float effScrollX = engine->wordWrapEnabled ? 0.0f : engine->scrollX;
                float curX = cx - effScrollX;
                if (curY >= engine->topMargin && curY < visibleH && curX + cursorWidth > engine->gutterWidth && curX < winW) {
                    addRect(cursorVertices, curX, curY, cursorWidth, engine->lineHeight, engine->caretColor[0], engine->caretColor[1], engine->caretColor[2], engine->caretColor[3]);
                }
            }
        }
        if (engine->isDraggingSelection) {
            size_t dPos = engine->dragDropTargetPos;
            if (dPos >= lineStart && (lineIdx + 1 >= (int)engine->lineStarts.size() || dPos < engine->lineStarts[lineIdx + 1])) {
                int cLine = 0, cSub = 0, cVisRow = 0; float cx = 0.0f;
                getVisualPosForDocPos(engine, dPos, cLine, cSub, cVisRow, cx);
                float curY = engine->topMargin - engine->scrollY + cVisRow * engine->lineHeight;
                float effScrollX = engine->wordWrapEnabled ? 0.0f : engine->scrollX;
                float curX = cx - effScrollX;
                if (curY >= engine->topMargin && curY < visibleH && curX + cursorWidth > engine->gutterWidth && curX < winW) {
                    addRect(cursorVertices, curX, curY, cursorWidth, engine->lineHeight, engine->caretColor[0], engine->caretColor[1], engine->caretColor[2], 0.6f);
                }
            }
        }
        currentVisRow += (int)numSegs;
    }

    std::vector<Vertex> vertices;
    vertices.insert(vertices.end(), bgVertices.begin(), bgVertices.end()); vertices.insert(vertices.end(), lineVertices.begin(), lineVertices.end());
    vertices.insert(vertices.end(), charVertices.begin(), charVertices.end()); vertices.insert(vertices.end(), cursorVertices.begin(), cursorVertices.end());
    vertices.insert(vertices.end(), gutterBgVertices.begin(), gutterBgVertices.end()); vertices.insert(vertices.end(), gutterTextVertices.begin(), gutterTextVertices.end());
    int totalVisRows = getTotalVisualRows(engine);
    float contentH = totalVisRows * engine->lineHeight + engine->topMargin + engine->lineHeight;
    float maxScrollY = std::max(0.0f, contentH - visibleH);
    float maxScrollX = engine->wordWrapEnabled ? 0.0f : std::max(0.0f, engine->maxLineWidth - winW + engine->charWidth * 2.0f);
    float sbThickness = 12.0f; float minBarLen = 40.0f; float sbR = engine->isDarkMode ? 1.0f : 0.0f; float sbG = engine->isDarkMode ? 1.0f : 0.0f; float sbB = engine->isDarkMode ? 1.0f : 0.0f; float sbA = 0.25f;
    if (maxScrollY > 0.0f) {
        float displayAreaH = visibleH - engine->topMargin; float viewportRatio = std::min(1.0f, displayAreaH / (contentH - engine->topMargin));
        float barHeight = std::max(minBarLen, displayAreaH * viewportRatio); float scrollRatio = std::clamp(engine->scrollY / maxScrollY, 0.0f, 1.0f); float barY = engine->topMargin + scrollRatio * (displayAreaH - barHeight);
        addRect(vertices, winW - sbThickness - 4.0f, barY, sbThickness, barHeight, sbR, sbG, sbB, sbA);
    }
    if (maxScrollX > 0.0f) {
        float displayAreaW = winW - engine->gutterWidth; float contentW = displayAreaW + maxScrollX; float viewportRatio = std::min(1.0f, displayAreaW / contentW);
        float barWidth = std::max(minBarLen, displayAreaW * viewportRatio); float scrollRatio = std::clamp(engine->scrollX / maxScrollX, 0.0f, 1.0f); float barX = engine->gutterWidth + scrollRatio * (displayAreaW - barWidth);
        addRect(vertices, barX, visibleH - sbThickness - 4.0f, barWidth, sbThickness, sbR, sbG, sbB, sbA);
    }
    engine->vertexCount = static_cast<uint32_t>(vertices.size());
    if (engine->vertexCount == 0) return;
    if (engine->vertexCount > 1000000) engine->vertexCount = 1000000;
    void* data = nullptr;
    if (engine->vertexBufferMemory == VK_NULL_HANDLE ||
        vkMapMemory(engine->device, engine->vertexBufferMemory, 0, sizeof(Vertex) * engine->vertexCount, 0, &data) != VK_SUCCESS || !data) {
        engine->vertexCount = 0;
        return;
    }
    memcpy(data, vertices.data(), sizeof(Vertex) * engine->vertexCount);
    vkUnmapMemory(engine->device, engine->vertexBufferMemory);
}
static bool recreateSurfaceAndSwapchain(Engine* engine) {
    if (!engine || engine->instance == VK_NULL_HANDLE || engine->device == VK_NULL_HANDLE) return false;
    if (!engine->app || !engine->app->window) return false;
    vkDeviceWaitIdle(engine->device);
    destroySwapchainDependents(engine, true);
    if (engine->surface != VK_NULL_HANDLE) {
        vkDestroySurfaceKHR(engine->instance, engine->surface, nullptr);
        engine->surface = VK_NULL_HANDLE;
    }
    VkAndroidSurfaceCreateInfoKHR surfInfo = {VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR};
    surfInfo.window = engine->app->window;
    if (vkCreateAndroidSurfaceKHR(engine->instance, &surfInfo, nullptr, &engine->surface) != VK_SUCCESS || engine->surface == VK_NULL_HANDLE) {
        engine->surface = VK_NULL_HANDLE;
        return false;
    }
    VkBool32 support = VK_FALSE;
    if (vkGetPhysicalDeviceSurfaceSupportKHR(engine->physicalDevice, engine->queueFamilyIndex, engine->surface, &support) != VK_SUCCESS || !support) {
        vkDestroySurfaceKHR(engine->instance, engine->surface, nullptr);
        engine->surface = VK_NULL_HANDLE;
        return false;
    }
    recreateSwapchain(engine);
    return engine->swapchain != VK_NULL_HANDLE && !engine->commandBuffers.empty();
}
static void recreateSignaledFence(Engine* engine) {
    if (!engine || engine->device == VK_NULL_HANDLE) return;
    vkDeviceWaitIdle(engine->device);
    if (engine->inFlightFence != VK_NULL_HANDLE) {
        vkDestroyFence(engine->device, engine->inFlightFence, nullptr);
        engine->inFlightFence = VK_NULL_HANDLE;
    }
    VkFenceCreateInfo fenceInfo = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    vkCreateFence(engine->device, &fenceInfo, nullptr, &engine->inFlightFence);
}
void renderFrame(Engine* engine) {
    if (!engine || engine->device == VK_NULL_HANDLE || !engine->isWindowReady || !engine->app || !engine->app->window) return;
    auto scheduleRedrawIfReady = [&](int frames) {
        if (engine->isWindowReady && engine->app && engine->app->window != nullptr) {
            requestNativeRedraw(frames);
        }
    };
    if (engine->swapchain == VK_NULL_HANDLE || engine->commandBuffers.empty()) {
        bool recovered = false;
        if (engine->surface == VK_NULL_HANDLE) {
            recovered = recreateSurfaceAndSwapchain(engine);
        } else {
            recreateSwapchain(engine);
            recovered = (engine->swapchain != VK_NULL_HANDLE && !engine->commandBuffers.empty());
        }
        if (!recovered) {
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
            scheduleRedrawIfReady(2);
            return;
        }
    }
    if (engine->inFlightFence == VK_NULL_HANDLE) {
        recreateSignaledFence(engine);
        if (engine->inFlightFence == VK_NULL_HANDLE) {
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
            scheduleRedrawIfReady(2);
            return;
        }
    }
    vkWaitForFences(engine->device, 1, &engine->inFlightFence, VK_TRUE, UINT64_MAX);
    uint32_t imageIndex = 0;
    VkResult result = vkAcquireNextImageKHR(engine->device, engine->swapchain, UINT64_MAX, engine->imageAvailableSemaphore, VK_NULL_HANDLE, &imageIndex);
    if (result == VK_ERROR_SURFACE_LOST_KHR) {
        if (!recreateSurfaceAndSwapchain(engine)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
            scheduleRedrawIfReady(2);
        } else {
            scheduleRedrawIfReady(3);
        }
        return;
    }
    if (result == VK_ERROR_OUT_OF_DATE_KHR) {
        recreateSwapchain(engine);
        if (engine->swapchain == VK_NULL_HANDLE || engine->commandBuffers.empty()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
            scheduleRedrawIfReady(2);
        } else {
            scheduleRedrawIfReady(3);
        }
        return;
    }
    if ((result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) || imageIndex >= engine->commandBuffers.size()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
        scheduleRedrawIfReady(2);
        return;
    }
    vkResetCommandBuffer(engine->commandBuffers[imageIndex], 0);
    VkCommandBufferBeginInfo beginInfo = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    vkBeginCommandBuffer(engine->commandBuffers[imageIndex], &beginInfo);
    float snapBgColor[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
    float snapTextColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    float snapEditorW = 0.0f;
    float snapEditorH = 0.0f;
    float snapTopMargin = 0.0f;
    uint32_t snapVertexCount = 0;
    {
        std::lock_guard<std::mutex> lock(g_engineMutex);
        updateTextVertices(engine);
        for (int i = 0; i < 4; ++i) {
            snapBgColor[i] = engine->bgColor[i];
            snapTextColor[i] = engine->textColor[i];
        }
        snapEditorW = engine->editorWidthOverride;
        snapEditorH = engine->editorHeightOverride;
        snapTopMargin = engine->topMargin;
        snapVertexCount = engine->vertexCount;
        if (engine->atlas.isDirty) {
            vkDeviceWaitIdle(engine->device); uint32_t dy = engine->atlas.dirtyMinY; uint32_t dh = engine->atlas.dirtyMaxY - engine->atlas.dirtyMinY; uint32_t dw = engine->atlas.width;
            if (dh > 0) {
                void* mapData = nullptr;
                if (engine->atlasStagingMemory != VK_NULL_HANDLE &&
                    vkMapMemory(engine->device, engine->atlasStagingMemory, 0, engine->atlas.width * engine->atlas.height * 4, 0, &mapData) == VK_SUCCESS && mapData != nullptr) {
                    uint8_t* dst = (uint8_t*)mapData; const uint8_t* src = engine->atlas.pixels.data();
                    for (uint32_t row = 0; row < dh; ++row) memcpy(dst + ((dy + row) * dw) * 4, src + ((dy + row) * engine->atlas.width) * 4, dw * 4);
                    vkUnmapMemory(engine->device, engine->atlasStagingMemory);
                    VkImageMemoryBarrier barrier = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER}; barrier.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL; barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
                    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; barrier.image = engine->fontImage;
                    barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; barrier.subresourceRange.levelCount = 1; barrier.subresourceRange.layerCount = 1;
                    barrier.srcAccessMask = VK_ACCESS_SHADER_READ_BIT; barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
                    vkCmdPipelineBarrier(engine->commandBuffers[imageIndex], VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
                    VkBufferImageCopy region = {}; region.bufferOffset = dy * dw * 4; region.bufferRowLength = 0; region.bufferImageHeight = 0;
                    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; region.imageSubresource.layerCount = 1; region.imageOffset = {0, (int32_t)dy, 0}; region.imageExtent = {dw, dh, 1};
                    vkCmdCopyBufferToImage(engine->commandBuffers[imageIndex], engine->atlasStagingBuffer, engine->fontImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
                    barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
                    vkCmdPipelineBarrier(engine->commandBuffers[imageIndex], VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
                }
            }
            engine->atlas.isDirty = false;
        }
    }
    VkRenderPassBeginInfo offscreenRpBegin = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    offscreenRpBegin.renderPass = engine->offscreenRenderPass; offscreenRpBegin.framebuffer = engine->offscreenFramebuffer; offscreenRpBegin.renderArea.extent = engine->swapchainExtent;
    VkClearValue clearColor = {{{snapBgColor[0], snapBgColor[1], snapBgColor[2], snapBgColor[3]}}}; offscreenRpBegin.clearValueCount = 1; offscreenRpBegin.pClearValues = &clearColor;
    vkCmdBeginRenderPass(engine->commandBuffers[imageIndex], &offscreenRpBegin, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(engine->commandBuffers[imageIndex], VK_PIPELINE_BIND_POINT_GRAPHICS, engine->graphicsPipeline);
    VkViewport viewport = {0.0f, 0.0f, (float)engine->swapchainExtent.width, (float)engine->swapchainExtent.height, 0.0f, 1.0f}; vkCmdSetViewport(engine->commandBuffers[imageIndex], 0, 1, &viewport);
    uint32_t editorClipW = engine->swapchainExtent.width;
    if (snapEditorW > 0.0f && (uint32_t)snapEditorW < editorClipW) {
        editorClipW = std::max(1u, (uint32_t)snapEditorW);
    }
    uint32_t editorClipH = engine->swapchainExtent.height;
    if (snapEditorH > 0.0f && (uint32_t)snapEditorH < editorClipH) {
        editorClipH = std::max(1u, (uint32_t)snapEditorH);
    }
    VkRect2D editorScissor = {{0, 0}, {editorClipW, editorClipH}};
    vkCmdSetScissor(engine->commandBuffers[imageIndex], 0, 1, &editorScissor);
    if (snapVertexCount > 0) {
        VkDeviceSize offsets[] = {0}; vkCmdBindVertexBuffers(engine->commandBuffers[imageIndex], 0, 1, &engine->vertexBuffer, offsets);
        vkCmdBindDescriptorSets(engine->commandBuffers[imageIndex], VK_PIPELINE_BIND_POINT_GRAPHICS, engine->pipelineLayout, 0, 1, &engine->descriptorSet, 0, nullptr);
        PushConstants pc = {}; pc.screenWidth = (float)engine->swapchainExtent.width; pc.screenHeight = (float)engine->swapchainExtent.height;
        pc.color[0] = snapTextColor[0]; pc.color[1] = snapTextColor[1]; pc.color[2] = snapTextColor[2]; pc.color[3] = snapTextColor[3];
        vkCmdPushConstants(engine->commandBuffers[imageIndex], engine->pipelineLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PushConstants), &pc);
        vkCmdDraw(engine->commandBuffers[imageIndex], snapVertexCount, 1, 0, 0);
    }
    vkCmdEndRenderPass(engine->commandBuffers[imageIndex]);
    VkRenderPassBeginInfo swapchainRpBegin = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    swapchainRpBegin.renderPass = engine->renderPass; swapchainRpBegin.framebuffer = engine->framebuffers[imageIndex]; swapchainRpBegin.renderArea.extent = engine->swapchainExtent;
    VkClearValue blackClear = {{{0.0f, 0.0f, 0.0f, 1.0f}}};
    swapchainRpBegin.clearValueCount = 1; swapchainRpBegin.pClearValues = &blackClear;
    vkCmdBeginRenderPass(engine->commandBuffers[imageIndex], &swapchainRpBegin, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(engine->commandBuffers[imageIndex], VK_PIPELINE_BIND_POINT_GRAPHICS, engine->blurPipeline);
    vkCmdSetViewport(engine->commandBuffers[imageIndex], 0, 1, &viewport);
    VkRect2D fullScissor = {{0, 0}, engine->swapchainExtent};
    vkCmdSetScissor(engine->commandBuffers[imageIndex], 0, 1, &fullScissor);
    vkCmdBindDescriptorSets(engine->commandBuffers[imageIndex], VK_PIPELINE_BIND_POINT_GRAPHICS, engine->blurPipelineLayout, 0, 1, &engine->blurDescriptorSet, 0, nullptr);
    BlurPushConstants blurPc; blurPc.topMargin = snapTopMargin; blurPc.screenHeight = (float)engine->swapchainExtent.height;
    vkCmdPushConstants(engine->commandBuffers[imageIndex], engine->blurPipelineLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(BlurPushConstants), &blurPc);
    vkCmdDraw(engine->commandBuffers[imageIndex], 3, 1, 0, 0);
    vkCmdEndRenderPass(engine->commandBuffers[imageIndex]);
    vkEndCommandBuffer(engine->commandBuffers[imageIndex]);
    VkSubmitInfo submit = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
    VkSemaphore waitSem[] = {engine->imageAvailableSemaphore}; VkPipelineStageFlags waitStages[] = {VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT};
    submit.waitSemaphoreCount = 1; submit.pWaitSemaphores = waitSem; submit.pWaitDstStageMask = waitStages;
    submit.commandBufferCount = 1; submit.pCommandBuffers = &engine->commandBuffers[imageIndex];
    VkSemaphore sigSem[] = {engine->renderFinishedSemaphore}; submit.signalSemaphoreCount = 1; submit.pSignalSemaphores = sigSem;
    vkResetFences(engine->device, 1, &engine->inFlightFence);
    VkResult submitRes = vkQueueSubmit(engine->graphicsQueue, 1, &submit, engine->inFlightFence);
    if (submitRes != VK_SUCCESS) {
        recreateSignaledFence(engine);
        if (submitRes == VK_ERROR_SURFACE_LOST_KHR) {
            if (!recreateSurfaceAndSwapchain(engine)) {
                std::this_thread::sleep_for(std::chrono::milliseconds(16));
                scheduleRedrawIfReady(2);
            } else {
                scheduleRedrawIfReady(3);
            }
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
            scheduleRedrawIfReady(2);
        }
        return;
    }
    VkPresentInfoKHR present = {VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    present.waitSemaphoreCount = 1; present.pWaitSemaphores = sigSem; present.swapchainCount = 1; present.pSwapchains = &engine->swapchain; present.pImageIndices = &imageIndex;
    VkResult presentResult = vkQueuePresentKHR(engine->graphicsQueue, &present);
    if (presentResult == VK_ERROR_SURFACE_LOST_KHR) {
        if (!recreateSurfaceAndSwapchain(engine)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
            scheduleRedrawIfReady(2);
        } else {
            scheduleRedrawIfReady(3);
        }
    } else if (presentResult == VK_ERROR_OUT_OF_DATE_KHR || presentResult == VK_SUBOPTIMAL_KHR) {
        recreateSwapchain(engine);
        scheduleRedrawIfReady(3);
    }
}
void showKeyboardFromCpp(Engine* engine) {
    if (!engine || !engine->app || !engine->app->activity || !engine->app->activity->vm) return;
    engine->isKeyboardShowing = true;
    JniEnvScope scope(engine->app->activity->vm);
    JNIEnv* env = scope.env;
    if (!env) return;
    jclass activityClass = env->GetObjectClass(engine->app->activity->clazz);
    if (!activityClass || env->ExceptionCheck()) {
        env->ExceptionClear();
        return;
    }
    jmethodID showImeMethod = env->GetMethodID(activityClass, "showSoftwareKeyboard", "()V");
    if (!env->ExceptionCheck() && showImeMethod) {
        env->CallVoidMethod(engine->app->activity->clazz, showImeMethod);
    }
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->DeleteLocalRef(activityClass);
}
void dismissKeyboardFromCpp(Engine* engine) {
    if (!engine || !engine->app || !engine->app->activity || !engine->app->activity->vm) return;
    engine->isKeyboardShowing = false;
    JniEnvScope scope(engine->app->activity->vm);
    JNIEnv* env = scope.env;
    if (!env) return;
    jclass activityClass = env->GetObjectClass(engine->app->activity->clazz);
    if (!activityClass || env->ExceptionCheck()) {
        env->ExceptionClear();
        return;
    }
    jmethodID hideImeMethod = env->GetMethodID(activityClass, "hideSoftwareKeyboard", "()V");
    if (!env->ExceptionCheck() && hideImeMethod) {
        env->CallVoidMethod(engine->app->activity->clazz, hideImeMethod);
    }
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->DeleteLocalRef(activityClass);
}
void checkKeyboardVisibility(Engine* engine) {
    if (engine->isKeyboardShowing && !engine->cursors.empty() && engine->app->window != nullptr) {
        size_t pos = engine->cursors.back().head;
        float caretY = getYFromPos(engine, pos);
        float displayY = caretY - engine->scrollY;
        float visibleH = getEditorVisibleH(engine);
        bool isOutsideY = (displayY + engine->lineHeight < engine->topMargin) || (displayY > visibleH);
        if (isOutsideY) {
            dismissKeyboardFromCpp(engine);
        }
    }
}
static int32_t handleInput(struct android_app* app, AInputEvent* event) {
    Engine* engine = (Engine*)app->userData;
    if (!engine) return 0;
    requestNativeRedraw(2);
    std::lock_guard<std::mutex> lock(g_engineMutex);
    if (AInputEvent_getType(event) == AINPUT_EVENT_TYPE_MOTION) {
        int32_t action = AMotionEvent_getAction(event) & AMOTION_EVENT_ACTION_MASK;
        if (action == AMOTION_EVENT_ACTION_DOWN) {
            drainImeQueueLocked(engine);
        }
        size_t pointerCount = AMotionEvent_getPointerCount(event);

        int32_t source = AInputEvent_getSource(event);
        bool isMouse = (source & AINPUT_SOURCE_MOUSE) == AINPUT_SOURCE_MOUSE;
        bool isPrimaryBtn = (AMotionEvent_getButtonState(event) & AMOTION_EVENT_BUTTON_PRIMARY) != 0;
        int32_t metaState = AMotionEvent_getMetaState(event);
        bool isAlt = (metaState & AMETA_ALT_ON) != 0;
        bool isShift = (metaState & AMETA_SHIFT_ON) != 0;

        float x = AMotionEvent_getX(event, 0); float y = AMotionEvent_getY(event, 0);
        if (action == AMOTION_EVENT_ACTION_DOWN && engine->isHelpShowing) {
            engine->isHelpShowing = false;
            engine->ignoreTouchUntilUp = true;
            if (app->activity && app->activity->vm) {
                JniEnvScope scope(app->activity->vm);
                JNIEnv* env = scope.env;
                if (env) {
                    jclass activityClass = env->GetObjectClass(app->activity->clazz);
                    if (activityClass && !env->ExceptionCheck()) {
                        jmethodID closeHelpMid = env->GetMethodID(activityClass, "closeHelpUI", "()V");
                        if (!env->ExceptionCheck() && closeHelpMid) {
                            env->CallVoidMethod(app->activity->clazz, closeHelpMid);
                        }
                        if (env->ExceptionCheck()) env->ExceptionClear();
                        env->DeleteLocalRef(activityClass);
                    } else if (env->ExceptionCheck()) {
                        env->ExceptionClear();
                    }
                }
            }
            return 1;
        }
        if (engine->ignoreTouchUntilUp) {
            if (action == AMOTION_EVENT_ACTION_UP || action == AMOTION_EVENT_ACTION_CANCEL) {
                engine->ignoreTouchUntilUp = false;
            }
            return 1;
        }
        float winW = getEditorWinW(engine);
        float visibleH = getEditorVisibleH(engine);
        if ((x > winW || y > visibleH) && !engine->isDragging && !engine->isSelecting && !engine->isSelectingGutter && !engine->isDraggingSelection && !engine->isRectSelecting) {
            return 0;
        }

        // ピンチズーム（2本指タッチ）
        if (pointerCount >= 2) {
            float x0 = AMotionEvent_getX(event, 0); float y0 = AMotionEvent_getY(event, 0); float x1 = AMotionEvent_getX(event, 1); float y1 = AMotionEvent_getY(event, 1);
            float dx = x1 - x0; float dy = y1 - y0; float distance = std::sqrt(dx * dx + dy * dy);
            if (action == AMOTION_EVENT_ACTION_POINTER_DOWN) { engine->isPinching = true; engine->lastPinchDistance = distance; engine->isDragging = false; engine->isSelecting = false; engine->isSelectingGutter = false; engine->isDraggingSelection = false; }
            else if (action == AMOTION_EVENT_ACTION_MOVE && engine->isPinching) {
                if (engine->lastPinchDistance > 0.0f) {
                    float ratio = distance / engine->lastPinchDistance; float newSize = engine->currentFontSize * ratio;
                    if (newSize < 16.0f) newSize = 16.0f; if (newSize > 200.0f) newSize = 200.0f;
                    engine->currentFontSize = newSize; float scale = newSize / 48.0f; engine->lineHeight = 60.0f * scale; engine->charWidth = 24.0f * scale;
                    for (auto& lc : engine->lineCaches) lc.isWrapped = false;
                    updateGutterWidth(engine); engine->lastPinchDistance = distance; ensureCaretVisible(engine);
                }
            } else if (action == AMOTION_EVENT_ACTION_POINTER_UP) {
                engine->isPinching = false; int upIndex = (AMotionEvent_getAction(event) & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT; int remainIndex = (upIndex == 0) ? 1 : 0;
                if (remainIndex < pointerCount) { engine->lastTouchX = AMotionEvent_getX(event, remainIndex); engine->lastTouchY = AMotionEvent_getY(event, remainIndex); }
            }
            return 1;
        }

        if (engine->isPinching) {
            if (action == AMOTION_EVENT_ACTION_UP) { engine->isPinching = false; engine->isDragging = false; }
            engine->lastTouchX = AMotionEvent_getX(event, 0); engine->lastTouchY = AMotionEvent_getY(event, 0); return 1;
        }

        if (action == AMOTION_EVENT_ACTION_SCROLL && isMouse) {
            if ((metaState & AMETA_CTRL_ON) != 0 || (metaState & AMETA_META_ON) != 0) {
                return 0;
            }
            float scrollY = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_VSCROLL, 0);
            float scrollX = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_HSCROLL, 0);
            engine->scrollY -= scrollY * engine->lineHeight * 3.0f;
            if (!engine->wordWrapEnabled) {
                engine->scrollX -= scrollX * engine->charWidth * 5.0f;
            } else {
                engine->scrollX = 0.0f;
            }
            if (engine->scrollX < 0.0f) engine->scrollX = 0.0f;
            if (engine->scrollY < 0.0f) engine->scrollY = 0.0f;
            if (app->window != nullptr) {
                float visibleH = getEditorVisibleH(engine);
                int totalVisRows = getTotalVisualRows(engine);
                float contentH = totalVisRows * engine->lineHeight + engine->topMargin + engine->lineHeight;
                float maxScrollY = std::max(0.0f, contentH - visibleH);
                float maxScrollX = engine->wordWrapEnabled ? 0.0f : std::max(0.0f, engine->maxLineWidth - winW + engine->charWidth * 2.0f);
                if (engine->scrollY > maxScrollY) engine->scrollY = maxScrollY;
                if (engine->scrollX > maxScrollX) engine->scrollX = maxScrollX;
            }
            return 1;
        }

        if (action == AMOTION_EVENT_ACTION_DOWN) {
            int64_t now = getCurrentTimeMs();
            if (now - engine->lastClickTime < 400 && std::abs(x - engine->lastClickX) < 30.0f && std::abs(y - engine->lastClickY) < 30.0f) engine->clickCount++; else engine->clickCount = 1;
            engine->lastClickTime = now; engine->lastClickX = x; engine->lastClickY = y;
            engine->isDragging = false; engine->lastTouchX = x; engine->lastTouchY = y;
            engine->unconsumedDownSwipe = 0.0f; engine->didDismissKeyboardInPan = false;
            engine->isFlinging = false; engine->velocityX = 0.0f; engine->velocityY = 0.0f; engine->lastMoveTime = now;

            if (x < engine->gutterWidth && y >= engine->topMargin) {
                engine->isSelectingGutter = true;
                engine->isSelecting = false;
                engine->isDraggingSelection = false;
                size_t targetPos = getDocPosFromPoint(engine, engine->gutterWidth + 10.0f, y);
                int lineIdx = getLineIdx(engine, targetPos);
                if (isShift && !engine->cursors.empty()) {
                    selectLinesRange(engine, engine->gutterAnchorLine, lineIdx);
                } else {
                    engine->gutterAnchorLine = lineIdx;
                    selectLinesRange(engine, lineIdx, lineIdx);
                }
            } else if (isMouse && isPrimaryBtn) {
                size_t targetPos = getDocPosFromPoint(engine, x, y);
                if (isAlt) {
                    engine->isRectSelecting = true;
                    engine->isSelecting = true;
                    engine->isDraggingSelection = false;
                    engine->rectAnchorPos = targetPos;
                    engine->rectAnchorX = x + (engine->wordWrapEnabled ? 0.0f : engine->scrollX);
                    engine->cursors.clear();
                    engine->cursors.push_back({ targetPos, targetPos, engine->rectAnchorX });
                    ensureCaretVisible(engine);
                } else if (!isShift && engine->clickCount == 1 && isPointInSelection(engine, targetPos)) {
                    engine->isDraggingSelection = true;
                    engine->dragDropTargetPos = targetPos;
                    engine->isSelecting = false;
                } else {
                    engine->isRectSelecting = false;
                    engine->isDraggingSelection = false;
                    engine->isSelecting = true;
                    if (engine->clickCount >= 3) {
                        selectLineAt(engine, targetPos);
                    } else if (engine->clickCount == 2) {
                        selectWordAt(engine, targetPos);
                    } else if (isShift && !engine->cursors.empty()) {
                        engine->cursors.back().head = targetPos;
                        engine->cursors.back().desiredX = getXFromPos(engine, targetPos);
                    } else {
                        engine->cursors.clear();
                        engine->cursors.push_back({ targetPos, targetPos, getXFromPos(engine, targetPos) });
                    }
                    ensureCaretVisible(engine);
                }
            } else {
                engine->isSelecting = false;
                engine->isSelectingGutter = false;
                engine->isDraggingSelection = false;
            }
        } else if (action == AMOTION_EVENT_ACTION_MOVE) {
            int64_t now = getCurrentTimeMs(); float dx = x - engine->lastTouchX; float dy = y - engine->lastTouchY; int64_t dt = now - engine->lastMoveTime;
            if (dt > 0) { float instVelX = dx / (float)dt; float instVelY = dy / (float)dt; engine->velocityX = engine->velocityX * 0.4f + instVelX * 0.6f; engine->velocityY = engine->velocityY * 0.4f + instVelY * 0.6f; }
            engine->lastMoveTime = now;

            if (engine->isSelectingGutter) {
                size_t targetPos = getDocPosFromPoint(engine, engine->gutterWidth + 10.0f, y);
                int headLine = getLineIdx(engine, targetPos);
                selectLinesRange(engine, engine->gutterAnchorLine, headLine);
                engine->lastTouchX = x; engine->lastTouchY = y;
                return 1;
            }

            if (engine->isDraggingSelection && isMouse && isPrimaryBtn) {
                engine->dragDropTargetPos = getDocPosFromPoint(engine, x, y);
                engine->lastTouchX = x; engine->lastTouchY = y;
                return 1;
            }

            if (engine->isRectSelecting && isMouse && isPrimaryBtn) {
                size_t targetPos = getDocPosFromPoint(engine, x, y);
                int anchorLine = getLineIdx(engine, engine->rectAnchorPos);
                int headLine = getLineIdx(engine, targetPos);
                float headX = x + (engine->wordWrapEnabled ? 0.0f : engine->scrollX);
                int step = (headLine >= anchorLine) ? 1 : -1;
                engine->cursors.clear();
                for (int l = anchorLine; ; l += step) {
                    size_t aPos = getPosFromLineAndX(engine, l, engine->rectAnchorX);
                    size_t hPos = getPosFromLineAndX(engine, l, headX);
                    engine->cursors.push_back({ hPos, aPos, headX });
                    if (l == headLine) break;
                }
                ensureCaretVisible(engine);
                engine->lastTouchX = x; engine->lastTouchY = y;
                return 1;
            }

            if (engine->isSelecting && isMouse && isPrimaryBtn) {
                if (!engine->cursors.empty()) {
                    size_t targetPos = getDocPosFromPoint(engine, x, y);
                    engine->cursors.back().head = targetPos;
                    engine->cursors.back().desiredX = getXFromPos(engine, targetPos);
                    ensureCaretVisible(engine);
                }
                engine->lastTouchX = x; engine->lastTouchY = y;
                return 1;
            }

            if (!engine->isDragging && !engine->isSelecting && (std::abs(x - engine->lastClickX) > 10.0f || std::abs(y - engine->lastClickY) > 10.0f)) { engine->isDragging = true; engine->lastTouchX = x; engine->lastTouchY = y; dx = 0.0f; dy = 0.0f; }
            if (engine->isDragging) {
                float prevScrollY = engine->scrollY;
                if (!engine->wordWrapEnabled) engine->scrollX -= dx; else engine->scrollX = 0.0f;
                engine->scrollY -= dy;
                if (engine->scrollX < 0.0f) engine->scrollX = 0.0f;
                if (engine->scrollY < 0.0f) engine->scrollY = 0.0f;
                if (app->window != nullptr) {
                    float visibleH = getEditorVisibleH(engine);
                    int totalVisRows = getTotalVisualRows(engine);
                    float contentH = totalVisRows * engine->lineHeight + engine->topMargin + engine->lineHeight;
                    float maxScrollY = std::max(0.0f, contentH - visibleH);
                    float maxScrollX = engine->wordWrapEnabled ? 0.0f : std::max(0.0f, engine->maxLineWidth - winW + engine->charWidth * 2.0f);
                    if (engine->scrollY > maxScrollY) engine->scrollY = maxScrollY;
                    if (engine->scrollX > maxScrollX) engine->scrollX = maxScrollX;
                }
                engine->lastTouchX = x; engine->lastTouchY = y; checkKeyboardVisibility(engine);
                if (engine->isKeyboardShowing && !engine->didDismissKeyboardInPan && !isMouse) {
                    bool atTopBefore = (prevScrollY <= 0.5f);
                    bool atTopAfter = (engine->scrollY <= 0.5f);
                    if (dy > 0.0f && atTopAfter) {
                        engine->unconsumedDownSwipe += atTopBefore ? dy : (dy * 0.6f);
                    } else if (dy < 0.0f) {
                        engine->unconsumedDownSwipe = std::max(0.0f, engine->unconsumedDownSwipe + dy);
                    }
                    float totalDx = x - engine->lastClickX;
                    float totalDy = y - engine->lastClickY;
                    float swipeThreshold = std::max(36.0f, engine->lineHeight * 0.75f);
                    if ((engine->unconsumedDownSwipe >= swipeThreshold * 0.8f || (atTopAfter && totalDy >= swipeThreshold)) &&
                        std::abs(totalDy) > std::abs(totalDx)) {
                        engine->didDismissKeyboardInPan = true;
                        dismissKeyboardFromCpp(engine);
                    }
                }
            }

        } else if (action == AMOTION_EVENT_ACTION_UP) {
            if (engine->isSelectingGutter) {
                engine->isSelectingGutter = false;
            } else if (engine->isDraggingSelection) {
                engine->isDraggingSelection = false;
                if (std::abs(x - engine->lastClickX) > 6.0f || std::abs(y - engine->lastClickY) > 6.0f) {
                    performDragMove(engine, engine->dragDropTargetPos);
                } else {
                    size_t targetPos = engine->dragDropTargetPos;
                    engine->cursors.clear();
                    engine->cursors.push_back({ targetPos, targetPos, getXFromPos(engine, targetPos) });
                    ensureCaretVisible(engine);
                }
            } else if (engine->isSelecting) {
                engine->isSelecting = false;
                showKeyboardFromCpp(engine);

            } else if (!engine->isDragging) {
                showKeyboardFromCpp(engine);

                size_t targetPos = getDocPosFromPoint(engine, x, y);
                if (engine->clickCount >= 3) selectLineAt(engine, targetPos);
                else if (engine->clickCount == 2) selectWordAt(engine, targetPos);
                else { engine->cursors.clear(); engine->cursors.push_back({ targetPos, targetPos, getXFromPos(engine, targetPos) }); }
                ensureCaretVisible(engine);

            } else {
                if (engine->isKeyboardShowing && !engine->didDismissKeyboardInPan && !isMouse) {
                    float totalDx = x - engine->lastClickX;
                    float totalDy = y - engine->lastClickY;
                    float minQuickDy = std::max(24.0f, engine->lineHeight * 0.45f);
                    if (engine->scrollY <= 0.5f && totalDy >= minQuickDy && engine->velocityY > 0.35f && std::abs(totalDy) > std::abs(totalDx)) {
                        engine->didDismissKeyboardInPan = true;
                        dismissKeyboardFromCpp(engine);
                    }
                }
                float speed = std::sqrt(engine->velocityX * engine->velocityX + engine->velocityY * engine->velocityY);
                if (speed > 0.5f) { engine->isFlinging = true; engine->lastMoveTime = getCurrentTimeMs(); }
            }
            engine->isDragging = false;
        }
        return 1;
    }
    return 0;
}
static void onAppCmd(struct android_app* app, int32_t cmd) {
    Engine* engine = (Engine*)app->userData;
    if (!engine) return;
    requestNativeRedraw(3);
    std::lock_guard<std::mutex> lock(g_engineMutex);
    switch (cmd) {
        case APP_CMD_INIT_WINDOW: if (app->window != nullptr) { LOGI("ウィンドウ生成。Vulkan初期化開始。"); updateThemeColors(engine); if (initVulkan(engine)) { engine->isWindowReady = true; rebuildLineStarts(engine); updateGutterWidth(engine); for (auto& c : engine->cursors) c.desiredX = getXFromPos(engine, c.head); updateTitleBarIfNeeded(engine); } } break;
        case APP_CMD_CONFIG_CHANGED:
            engine->cachedUntitled.clear();
            engine->lastTitleStr.clear();
            updateThemeColors(engine);
            updateTitleBarIfNeeded(engine);
            if (engine->isWindowReady) recreateSwapchain(engine);
            break;
        case APP_CMD_WINDOW_RESIZED:
        case APP_CMD_WINDOW_REDRAW_NEEDED: if (engine->isWindowReady) recreateSwapchain(engine); break;
        case APP_CMD_TERM_WINDOW: LOGI("ウィンドウ破棄。"); engine->isWindowReady = false; cleanupVulkan(engine); break;
    }
}
void updateTitleBarIfNeeded(Engine* engine) {
    if (!engine) return;
    if (engine->cachedUntitled.empty()) {
        engine->cachedUntitled = GetResString(engine, "untitled");
        if (engine->cachedUntitled.empty()) engine->cachedUntitled = "untitled";
    }
    std::string titleStr;
    if (!engine->displayFileName.empty()) titleStr = engine->displayFileName;
    else if (!engine->currentFilePath.empty()) { size_t slashPos = engine->currentFilePath.find_last_of("/\\"); if (slashPos != std::string::npos) titleStr = engine->currentFilePath.substr(slashPos + 1); else titleStr = engine->cachedUntitled; }
    else titleStr = engine->cachedUntitled;
    if (engine->isDirty) titleStr = "*" + titleStr;
    if (engine->lastTitleStr != titleStr) {
        engine->lastTitleStr = titleStr; LOGI("Title changed to: %s", titleStr.c_str());
        if (!engine->app || !engine->app->activity || !engine->app->activity->vm) return;
        JniEnvScope scope(engine->app->activity->vm);
        JNIEnv* env = scope.env;
        if (!env) return;
        jclass clazz = env->GetObjectClass(engine->app->activity->clazz);
        if (!clazz || env->ExceptionCheck()) {
            env->ExceptionClear();
            return;
        }
        jmethodID mid = env->GetMethodID(clazz, "setOverlayTitle", "(Ljava/lang/String;)V");
        if (!env->ExceptionCheck() && mid) {
            jstring jTitle = utf8ToJString(env, titleStr);
            if (jTitle) {
                env->CallVoidMethod(engine->app->activity->clazz, mid, jTitle);
                if (env->ExceptionCheck()) env->ExceptionClear();
                env->DeleteLocalRef(jTitle);
            }
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
        env->DeleteLocalRef(clazz);
    }
}
void android_main(struct android_app* app) {
    Engine engine = {};
    engine.app = app;
    engine.previewNonce = generateRandomHexNonce();
    app->userData = &engine;
    app->onAppCmd = onAppCmd;
    app->onInputEvent = handleInput;
    engine.pt.initEmpty();
    rebuildLineStarts(&engine);
    engine.cursors.push_back({0, 0, 0.0f});
    g_nativeLooper.store(ALooper_forThread(), std::memory_order_release);
    requestNativeRedraw(3);
    {
        std::lock_guard<std::mutex> lock(g_engineMutex);
        g_engine = &engine;
        g_engineActive.store(true, std::memory_order_release);
    }
    g_engineReadyCv.notify_all();
    auto computePollTimeoutMs = [&]() -> int {
        if (!engine.isWindowReady) return -1;
        if (g_pendingFrames.load(std::memory_order_acquire) > 0 ||
            engine.isFlinging ||
            engine.isAsyncParsing.load(std::memory_order_acquire) ||
            hasPendingImeEvents()) {
            return 0;
        }
        return -1;
    };
    while (true) {
        int events;
        struct android_poll_source* source;
        int timeout = computePollTimeoutMs();
        while (ALooper_pollOnce(timeout, nullptr, &events, (void**)&source) >= 0) {
            if (source != nullptr) source->process(app, source);
            if (app->destroyRequested != 0) {
                g_engineActive.store(false, std::memory_order_release);
                g_nativeLooper.store(nullptr, std::memory_order_release);
                clearImeQueue();
                std::lock_guard<std::mutex> lock(g_engineMutex);
                stopAsyncParsing(&engine);
                engine.isWindowReady = false;
                cleanupVulkan(&engine);
                if (g_engine == &engine) {
                    g_engine = nullptr;
                }
                return;
            }
            timeout = computePollTimeoutMs();
            if (timeout == 0) break;
        }
        if (engine.isWindowReady) {
            bool shouldRender = false;
            {
                std::lock_guard<std::mutex> lock(g_engineMutex);
                if (engine.isFlinging) {
                    shouldRender = true;
                    int64_t now = getCurrentTimeMs(); int64_t dt = now - engine.lastMoveTime;
                    if (dt > 0) {
                        if (dt > 50) dt = 50;
                        if (!engine.wordWrapEnabled) {
                            engine.scrollX -= engine.velocityX * dt;
                        } else {
                            engine.scrollX = 0.0f;
                            engine.velocityX = 0.0f;
                        }
                        engine.scrollY -= engine.velocityY * dt;
                        float friction = std::pow(0.998f, (float)dt); engine.velocityX *= friction; engine.velocityY *= friction;
                        if (engine.app->window != nullptr) {
                            float winW = getEditorWinW(&engine); float visibleH = getEditorVisibleH(&engine);
                            int totalVisRows = getTotalVisualRows(&engine);
                            float contentH = totalVisRows * engine.lineHeight + engine.topMargin + engine.lineHeight;
                            float maxScrollY = std::max(0.0f, contentH - visibleH);
                            float maxScrollX = engine.wordWrapEnabled ? 0.0f : std::max(0.0f, engine.maxLineWidth - winW + engine.charWidth * 2.0f);
                            if (engine.scrollX < 0.0f) { engine.scrollX = 0.0f; engine.velocityX = 0.0f; } else if (engine.scrollX > maxScrollX) { engine.scrollX = maxScrollX; engine.velocityX = 0.0f; }
                            if (engine.scrollY < 0.0f) { engine.scrollY = 0.0f; engine.velocityY = 0.0f; } else if (engine.scrollY > maxScrollY) { engine.scrollY = maxScrollY; engine.velocityY = 0.0f; }
                            checkKeyboardVisibility(&engine);
                        }
                        if (std::abs(engine.velocityX) < 0.02f && std::abs(engine.velocityY) < 0.02f) engine.isFlinging = false;
                        engine.lastMoveTime = now;
                    }
                }
                size_t prevLines = engine.lineStarts.size();
                pollAsyncParsing(&engine);
                if (engine.lineStarts.size() != prevLines) shouldRender = true;
                drainImeQueueLocked(&engine, true);
                int pending = g_pendingFrames.load(std::memory_order_acquire);
                if (pending > 0) {
                    shouldRender = true;
                    g_pendingFrames.compare_exchange_strong(pending, pending - 1, std::memory_order_acq_rel);
                }
            }
            if (shouldRender) {
                renderFrame(&engine);
            }
        }
    }
}

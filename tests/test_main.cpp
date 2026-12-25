#include <windows.h>
#include <objbase.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <limits>
#include <string>
#include <thread>
#include <vector>

#include "domain/edit/crop_geometry.h"
#include "domain/edit/edit_geometry.h"
#include "domain/edit/save_pipeline.h"
#include "domain/image/exif_transform.h"
#include "domain/image/image_loader.h"
#include "domain/image/jpeg_header_probe.h"
#include "domain/image/jpeg_lossless.h"
#include "domain/image/metadata_fixer.h"
#include "domain/image/wic_transform.h"
#include "domain/media/folder_index.h"
#include "domain/media/media_list.h"
#include "foundation/platform/file_commit.h"
#include "foundation/platform/path_utils.h"
#include "presentation/design/context_menu.h"
#include "presentation/design/edit_overlay_layout.h"
#include "presentation/interaction/navigation_coalescer.h"
#include "presentation/design/components/interaction_policy.h"
#include "presentation/design/video_edit_layout.h"
#include "presentation/design/ui_theme.h"
#include "presentation/interaction/view_state.h"
#include "presentation/interaction/video_input.h"
#include "presentation/design/video_layout.h"
#include "presentation/design/window_text.h"
#include "presentation/render/ui_renderer.h"
#include "domain/video/edit/video_edit_state.h"
#include "domain/video/export/video_export_plan.h"
#include "domain/video/playback/playback_render_gate.h"
#include "domain/video/playback/video_command_timeout.h"
#include "domain/video/playback/video_seek_state.h"
#include "domain/video/playback/video_switch_gate.h"

namespace {

using Microsoft::WRL::ComPtr;
using mediapeek::NavigationCoalescer;

int failures = 0;
std::wstring g_testDirectory;

std::wstring TestPath(const wchar_t* name) {
    return g_testDirectory + L"\\" + name;
}

bool CreateJpeg(const std::wstring& path, uint32_t width, uint32_t height) {
    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&factory)))) {
        return false;
    }
    ComPtr<IWICStream> stream;
    if (FAILED(factory->CreateStream(&stream)) ||
        FAILED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE))) {
        return false;
    }
    ComPtr<IWICBitmapEncoder> encoder;
    if (FAILED(factory->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, &encoder)) ||
        FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache))) {
        return false;
    }
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2> properties;
    if (FAILED(encoder->CreateNewFrame(&frame, &properties)) ||
        FAILED(frame->Initialize(properties.Get())) || FAILED(frame->SetSize(width, height))) {
        return false;
    }
    WICPixelFormatGUID format = GUID_WICPixelFormat8bppGray;
    if (FAILED(frame->SetPixelFormat(&format))) {
        return false;
    }
    std::vector<uint8_t> pixels(static_cast<size_t>(width) * height);
    for (uint32_t y = 0; y < height; ++y) {
        for (uint32_t x = 0; x < width; ++x) {
            pixels[static_cast<size_t>(y) * width + x] =
                static_cast<uint8_t>((x * 5 + y * 3) & 0xFF);
        }
    }
    if (FAILED(frame->WritePixels(height, width,
                                  static_cast<UINT>(pixels.size()), pixels.data())) ||
        FAILED(frame->Commit()) || FAILED(encoder->Commit())) {
        return false;
    }
    return true;
}

bool CreateColorJpeg(const std::wstring& path, uint32_t width, uint32_t height) {
    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&factory)))) {
        return false;
    }
    ComPtr<IWICStream> stream;
    if (FAILED(factory->CreateStream(&stream)) ||
        FAILED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE))) {
        return false;
    }
    ComPtr<IWICBitmapEncoder> encoder;
    if (FAILED(factory->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, &encoder)) ||
        FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache))) {
        return false;
    }
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2> properties;
    if (FAILED(encoder->CreateNewFrame(&frame, &properties)) ||
        FAILED(frame->Initialize(properties.Get())) || FAILED(frame->SetSize(width, height))) {
        return false;
    }
    WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
    if (FAILED(frame->SetPixelFormat(&format))) {
        return false;
    }
    std::vector<uint8_t> pixels(static_cast<size_t>(width) * height * 3);
    for (uint32_t y = 0; y < height; ++y) {
        for (uint32_t x = 0; x < width; ++x) {
            const size_t offset = (static_cast<size_t>(y) * width + x) * 3;
            const bool left = x < width / 2;
            const bool top = y < height / 2;
            uint8_t red = 0;
            uint8_t green = 0;
            uint8_t blue = 0;
            if (left && top) {
                red = 250;
            } else if (!left && top) {
                green = 200;
            } else if (left && !top) {
                blue = 240;
            } else {
                red = 250;
                green = 250;
            }
            pixels[offset + 0] = blue;
            pixels[offset + 1] = green;
            pixels[offset + 2] = red;
        }
    }
    if (FAILED(frame->WritePixels(height, width * 3, static_cast<UINT>(pixels.size()),
                                  pixels.data())) ||
        FAILED(frame->Commit()) || FAILED(encoder->Commit())) {
        return false;
    }
    return true;
}

bool CreatePng(const std::wstring& path, uint32_t width, uint32_t height) {
    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&factory)))) {
        return false;
    }
    ComPtr<IWICStream> stream;
    if (FAILED(factory->CreateStream(&stream)) ||
        FAILED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE))) {
        return false;
    }
    ComPtr<IWICBitmapEncoder> encoder;
    if (FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) ||
        FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache))) {
        return false;
    }
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2> properties;
    if (FAILED(encoder->CreateNewFrame(&frame, &properties)) ||
        FAILED(frame->Initialize(properties.Get())) || FAILED(frame->SetSize(width, height))) {
        return false;
    }
    WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
    if (FAILED(frame->SetPixelFormat(&format))) {
        return false;
    }
    std::vector<uint8_t> pixels(static_cast<size_t>(width) * height * 4);
    for (uint32_t y = 0; y < height; ++y) {
        for (uint32_t x = 0; x < width; ++x) {
            const size_t offset = (static_cast<size_t>(y) * width + x) * 4;
            const bool left = x < width / 2;
            const bool top = y < height / 2;
            if (left && top) {
                pixels[offset + 0] = 0;
                pixels[offset + 1] = 0;
                pixels[offset + 2] = 250;
            } else if (!left && top) {
                pixels[offset + 0] = 0;
                pixels[offset + 1] = 200;
                pixels[offset + 2] = 0;
            } else if (left && !top) {
                pixels[offset + 0] = 240;
                pixels[offset + 1] = 0;
                pixels[offset + 2] = 0;
            } else {
                pixels[offset + 0] = 0;
                pixels[offset + 1] = 250;
                pixels[offset + 2] = 250;
            }
            pixels[offset + 3] = 255;
        }
    }
    if (FAILED(frame->WritePixels(height, width * 4, static_cast<UINT>(pixels.size()),
                                  pixels.data())) ||
        FAILED(frame->Commit()) || FAILED(encoder->Commit())) {
        return false;
    }
    return true;
}

bool ReadRgba(const std::wstring& path, std::vector<uint8_t>& pixels, uint32_t& width,
              uint32_t& height) {
    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&factory)))) {
        return false;
    }
    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                                   WICDecodeMetadataCacheOnDemand, &decoder))) {
        return false;
    }
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, &frame))) {
        return false;
    }
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA,
                                     WICBitmapDitherTypeNone, nullptr, 0.0,
                                     WICBitmapPaletteTypeCustom))) {
        return false;
    }
    UINT sourceWidth = 0;
    UINT sourceHeight = 0;
    if (FAILED(converter->GetSize(&sourceWidth, &sourceHeight))) {
        return false;
    }
    width = sourceWidth;
    height = sourceHeight;
    pixels.resize(static_cast<size_t>(width) * height * 4);
    return SUCCEEDED(converter->CopyPixels(nullptr, width * 4,
                                           static_cast<UINT>(pixels.size()), pixels.data()));
}

struct Point {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
};

Point MapOrientation(int orientation, int width, int height, int x, int y) {
    const bool swaps = orientation >= 5;
    Point result;
    result.width = swaps ? height : width;
    result.height = swaps ? width : height;
    switch (orientation) {
        case 2:
            result.x = width - 1 - x;
            result.y = y;
            break;
        case 3:
            result.x = width - 1 - x;
            result.y = height - 1 - y;
            break;
        case 4:
            result.x = x;
            result.y = height - 1 - y;
            break;
        case 5:
            result.x = y;
            result.y = x;
            break;
        case 6:
            result.x = height - 1 - y;
            result.y = x;
            break;
        case 7:
            result.x = height - 1 - y;
            result.y = width - 1 - x;
            break;
        case 8:
            result.x = y;
            result.y = width - 1 - x;
            break;
        default:
            result.x = x;
            result.y = y;
            break;
    }
    return result;
}

void Expect(bool condition, const char* name) {
    if (!condition) {
        std::printf("FAIL: %s\n", name);
        ++failures;
    }
}

void ExpectNear(float actual, float expected, float epsilon, const char* name) {
    if (std::abs(actual - expected) > epsilon) {
        std::printf("FAIL: %s (actual=%.4f expected=%.4f)\n", name, actual, expected);
        ++failures;
    }
}

void TestPathUtils() {
    using mediapeek::ClassifyMediaExtension;
    using mediapeek::MediaKind;
    Expect(ClassifyMediaExtension(L"C:\\photos\\a.JPG") == MediaKind::Image, "JPG classification");
    Expect(ClassifyMediaExtension(L"clip.MKV") == MediaKind::Video, "MKV classification");
    Expect(ClassifyMediaExtension(L"song.FLAC") == MediaKind::Audio, "FLAC classification");
    Expect(ClassifyMediaExtension(L"song.mp3") == MediaKind::Audio, "MP3 classification");
    Expect(ClassifyMediaExtension(L"song.m4a") == MediaKind::Audio, "M4A classification");
    Expect(ClassifyMediaExtension(L"song.ogg") == MediaKind::Audio, "OGG classification");
    Expect(ClassifyMediaExtension(L"song.opus") == MediaKind::Audio, "OPUS classification");
    Expect(ClassifyMediaExtension(L"song.wav") == MediaKind::Audio, "WAV classification");
    Expect(ClassifyMediaExtension(L"song.wma") == MediaKind::Audio, "WMA classification");
    Expect(ClassifyMediaExtension(L"song.wavx") == MediaKind::Unknown,
           "audio suffix is not an extension");
    Expect(mediapeek::IsSupportedAudioExtension(L"a.flac"), "audio extension query");
    Expect(!mediapeek::IsSupportedAudioExtension(L"a.mp4"), "video is not audio");
    Expect(ClassifyMediaExtension(L"folder.with.dot\\file") == MediaKind::Unknown,
           "directory dot is not an extension");
    Expect(mediapeek::GetFileName(L"C:\\photos\\a.png") == L"a.png", "file name");
    Expect(mediapeek::GetParentDirectory(L"C:\\photos\\a.png") == L"C:\\photos", "parent directory");
    Expect(mediapeek::GetParentDirectory(L"C:\\a.png") == L"C:\\", "drive root parent");
}

void TestViewStateFit() {
    mediapeek::ViewState state;
    state.SetViewport(1000.0f, 800.0f, 40.0f, 20.0f);
    state.SetImage(400, 200);
    Expect(state.IsFitMode(), "fit mode after image set");
    ExpectNear(state.Zoom(), 2.4f, 0.001f, "fit zoom");

    const D2D1::Matrix3x2F transform = state.Transform();
    const float centerX = transform._31 + 200.0f * transform._11 + 100.0f * transform._21;
    const float centerY = transform._32 + 200.0f * transform._12 + 100.0f * transform._22;
    ExpectNear(centerX, 500.0f, 0.01f, "image center x");
    ExpectNear(centerY, 420.0f, 0.01f, "image center y");
}

void TestViewStateZoomAnchor() {
    mediapeek::ViewState state;
    state.SetViewport(1000.0f, 800.0f, 40.0f, 20.0f);
    state.SetImage(400, 200);
    state.SetActualSize();
    ExpectNear(state.Zoom(), 1.0f, 0.001f, "actual size zoom");

    const float anchorX = 620.0f;
    const float anchorY = 330.0f;
    state.ZoomAt(anchorX, anchorY, 2.0f);
    ExpectNear(state.Zoom(), 2.0f, 0.001f, "zoom factor");
    const D2D1::Matrix3x2F transform = state.Transform();
    const float determinant = transform._11 * transform._22 - transform._12 * transform._21;
    const float dx = anchorX - transform._31;
    const float dy = anchorY - transform._32;
    const float imageX = (dx * transform._22 - dy * transform._21) / determinant;
    const float imageY = (dy * transform._11 - dx * transform._12) / determinant;
    const float screenX = imageX * transform._11 + imageY * transform._21 + transform._31;
    const float screenY = imageX * transform._12 + imageY * transform._22 + transform._32;
    ExpectNear(screenX, anchorX, 0.01f, "anchor x preserved");
    ExpectNear(screenY, anchorY, 0.01f, "anchor y preserved");
}

mediapeek::MediaItem MakeItem(const wchar_t* path) {
    mediapeek::MediaItem item;
    item.path = path;
    item.name = mediapeek::GetFileName(path);
    item.kind = mediapeek::MediaKind::Image;
    return item;
}

void TestMediaListLoadingState() {
    using mediapeek::MediaList;
    MediaList list;
    list.Reset();
    Expect(list.IsLoading(), "media list loading after reset");
    Expect(list.CurrentItem() == nullptr, "media list has no current item while loading");
    Expect(!list.Next().has_value(), "media list next blocked while loading");
    Expect(!list.MarkCurrentPendingDelete().has_value(),
           "media list delete blocked while loading");
    Expect(list.VisibleCount() == 0, "media list visible count while loading");

    std::vector<mediapeek::MediaItem> items;
    items.push_back(MakeItem(L"C:\\images\\a.jpg"));
    items.push_back(MakeItem(L"C:\\images\\b.jpg"));
    list.ApplyItems(std::move(items), L"C:\\images\\a.jpg");
    Expect(list.CurrentItem() != nullptr, "media list loaded before second reset");
    list.Reset();
    Expect(list.IsLoading(), "media list reloading state");
    Expect(list.CurrentItem() == nullptr, "media list non-empty reset clears current");
    Expect(!list.MarkCurrentPendingDelete().has_value(),
           "media list non-empty reset blocks delete");
    Expect(list.VisibleCount() == 0, "media list non-empty reset hides items");
}

void TestMediaListMissingTarget() {
    using mediapeek::MediaList;
    MediaList list;
    list.Reset();
    std::vector<mediapeek::MediaItem> items;
    items.push_back(MakeItem(L"C:\\images\\a.jpg"));
    items.push_back(MakeItem(L"C:\\images\\b.jpg"));
    list.ApplyItems(std::move(items), L"C:\\images\\missing.jpg");
    Expect(!list.IsLoading(), "media list missing target loaded");
    Expect(!list.TargetFound(), "media list missing target flag");
    Expect(list.CurrentItem() != nullptr && list.CurrentItem()->path == L"C:\\images\\a.jpg",
           "media list missing target falls back to nearest item");
    Expect(list.Next() == L"C:\\images\\b.jpg", "media list missing target can navigate");
}

void TestMediaListNavigationAndDelete() {
    using mediapeek::MediaList;
    MediaList list;
    list.Reset();
    std::vector<mediapeek::MediaItem> items;
    items.push_back(MakeItem(L"C:\\images\\a.jpg"));
    items.push_back(MakeItem(L"C:\\images\\b.jpg"));
    items.push_back(MakeItem(L"C:\\images\\c.jpg"));
    list.ApplyItems(std::move(items), L"C:\\images\\b.jpg");
    Expect(!list.IsLoading(), "media list loaded");
    Expect(list.TargetFound(), "media list target found");
    Expect(list.CurrentItem() != nullptr && list.CurrentItem()->path == L"C:\\images\\b.jpg",
           "media list target index");
    Expect(list.VisibleOrdinal() == 2, "media list visible ordinal");
    Expect(list.Next() == L"C:\\images\\c.jpg", "media list next");
    Expect(list.Previous() == L"C:\\images\\b.jpg", "media list previous");

    const auto pending = list.MarkCurrentPendingDelete();
    Expect(pending.has_value() && pending->path == L"C:\\images\\b.jpg",
           "media list pending delete path");
    Expect(pending.has_value() && pending->hasNext, "media list pending delete advance");
    list.CommitDelete(pending->token);
    Expect(list.VisibleCount() == 2, "media list visible count after commit");
    Expect(!list.Next().has_value(), "media list next after last visible");
    Expect(list.Previous() == L"C:\\images\\a.jpg", "media list skip deleted item");
}

void TestMediaListMultiStepNavigation() {
    using mediapeek::MediaList;
    MediaList list;
    list.Reset();
    std::vector<mediapeek::MediaItem> items;
    for (int index = 0; index < 14; ++index) {
        const std::wstring path = L"C:\\videos\\v" + std::to_wstring(index) + L".mp4";
        items.push_back(MakeItem(path.c_str()));
    }
    list.ApplyItems(std::move(items), L"C:\\videos\\v0.mp4");

    std::optional<std::wstring> target;
    for (int index = 0; index < 12; ++index) {
        target = list.Next();
    }
    Expect(target.has_value() && *target == L"C:\\videos\\v12.mp4",
           "media list multi-step target");
    Expect(list.VisibleOrdinal() == 13, "media list multi-step ordinal");

    for (int index = 0; index < 3; ++index) {
        target = list.Previous();
    }
    Expect(target.has_value() && *target == L"C:\\videos\\v9.mp4",
           "media list multi-step previous");
}

void TestMediaListRollback() {
    using mediapeek::MediaList;
    MediaList list;
    list.Reset();
    std::vector<mediapeek::MediaItem> items;
    items.push_back(MakeItem(L"C:\\images\\a.jpg"));
    items.push_back(MakeItem(L"C:\\images\\b.jpg"));
    items.push_back(MakeItem(L"C:\\images\\c.jpg"));
    list.ApplyItems(std::move(items), L"C:\\images\\a.jpg");

    const auto first = list.MarkCurrentPendingDelete();
    Expect(first.has_value(), "media list first pending");
    const size_t restored = list.RollbackDelete(first->token);
    Expect(restored == 0, "media list rollback index");
    Expect(list.VisibleCount() == 3, "media list rollback visible count");
    Expect(list.CurrentItem() != nullptr && list.CurrentItem()->path == L"C:\\images\\b.jpg",
           "media list rollback keeps current");

    const auto second = list.MarkCurrentPendingDelete();
    const auto third = list.MarkCurrentPendingDelete();
    Expect(second.has_value() && third.has_value(), "media list consecutive pending");
    list.RollbackDelete(third->token);
    Expect(list.CurrentItem() != nullptr && list.CurrentItem()->path == L"C:\\images\\c.jpg",
           "media list rollback at end restores current");
}

void TestMediaListClear() {
    using mediapeek::MediaList;
    MediaList list;
    list.Reset();
    std::vector<mediapeek::MediaItem> items;
    items.push_back(MakeItem(L"C:\\images\\a.jpg"));
    items.push_back(MakeItem(L"C:\\images\\b.jpg"));
    list.ApplyItems(std::move(items), L"C:\\images\\a.jpg");
    const auto pending = list.MarkCurrentPendingDelete();
    Expect(pending.has_value(), "media list pending before clear");

    list.Clear();
    Expect(list.IsLoading(), "media list clear loading");
    Expect(list.VisibleCount() == 0, "media list clear visible count");
    Expect(!list.TargetFound(), "media list clear target");
    Expect(list.CurrentItem() == nullptr, "media list clear current");
    Expect(!list.GetPathByToken(pending->token), "media list clear tokens");
    Expect(list.RollbackDelete(pending->token) == 0, "media list clear rollback no-op");
}

void TestMediaListPendingAcrossRescan() {
    using mediapeek::MediaList;
    MediaList list;
    list.Reset();
    std::vector<mediapeek::MediaItem> items;
    items.push_back(MakeItem(L"C:\\images\\a.jpg"));
    items.push_back(MakeItem(L"C:\\images\\b.jpg"));
    items.push_back(MakeItem(L"C:\\images\\c.jpg"));
    list.ApplyItems(std::move(items), L"C:\\images\\a.jpg");
    const auto pending = list.MarkCurrentPendingDelete();
    Expect(pending.has_value(), "media list pending before rescan");

    list.Reset();
    std::vector<mediapeek::MediaItem> rescan;
    rescan.push_back(MakeItem(L"C:\\images\\a.jpg"));
    rescan.push_back(MakeItem(L"C:\\images\\b.jpg"));
    rescan.push_back(MakeItem(L"C:\\images\\c.jpg"));
    list.ApplyItems(std::move(rescan), L"C:\\images\\b.jpg");
    Expect(list.VisibleCount() == 2, "media list pending state restored after rescan");
    list.CommitDelete(pending->token);
    Expect(list.VisibleCount() == 2, "media list pending commit after rescan");

    list.Reset();
    std::vector<mediapeek::MediaItem> afterDelete;
    afterDelete.push_back(MakeItem(L"C:\\images\\a.jpg"));
    afterDelete.push_back(MakeItem(L"C:\\images\\b.jpg"));
    afterDelete.push_back(MakeItem(L"C:\\images\\c.jpg"));
    list.ApplyItems(std::move(afterDelete), L"C:\\images\\b.jpg");
    Expect(list.TargetFound(), "media list rescan target found");
    Expect(list.VisibleCount() == 2, "media list deleted path not resurrected");
}

void TestVideoSeekRatio() {
    using mediapeek::ComputeVideoBarLayout;
    using mediapeek::ComputeVideoSeekRatio;
    using mediapeek::ComputeVideoVolumeRatio;
    using mediapeek::FormatVideoSpeedLabel;
    const float width = 1000.0f;
    const float height = 800.0f;
    const float dpi = 1.0f;
    const mediapeek::VideoBarLayout layout =
        ComputeVideoBarLayout(width, height, dpi, true);
    Expect(layout.seek.right > layout.seek.left, "video seek rect valid");
    Expect(layout.time.right <= layout.seek.left, "video time left of seek on same row");
    Expect(layout.seek.right <= layout.volume.left, "video seek left of volume on same row");
    Expect(layout.speed.right > layout.speed.left, "video speed chip valid");
    Expect(layout.speed.right <= layout.repeat.left, "video speed chip before repeat");
    Expect(layout.repeat.right <= layout.volume.left, "video buttons group fits panel");
    Expect(FormatVideoSpeedLabel(1.0) == L"1×", "video speed label integer");
    Expect(FormatVideoSpeedLabel(1.25) == L"1.25×", "video speed label hundredths");
    Expect(FormatVideoSpeedLabel(0.75) == L"0.75×", "video speed label three quarters");
    Expect(FormatVideoSpeedLabel(2.0) == L"2×", "video speed label double");
    Expect(mediapeek::kVideoSpeedPresetCount == 6, "video speed preset count");
    Expect(mediapeek::kVideoSpeedPresets[0] == 2.0 &&
               mediapeek::kVideoSpeedPresets[mediapeek::kVideoSpeedPresetCount - 1] == 0.5,
           "video speed presets ordered fast to slow");
    const mediapeek::VideoBarLayout speedLayout =
        ComputeVideoBarLayout(width, height, dpi, false, true);
    Expect(speedLayout.speedPopup.bottom < speedLayout.speed.top &&
               speedLayout.speed.top - speedLayout.speedPopup.bottom <= 8.5f,
           "video speed popup anchors near speed chip");
    Expect(speedLayout.speedOptions[0].top >= speedLayout.speedPopup.top &&
               speedLayout.speedOptions[mediapeek::kVideoSpeedPresetCount - 1].bottom <=
                   speedLayout.speedPopup.bottom,
           "video speed options inside popup");
    Expect(speedLayout.speedOptions[0].bottom <= speedLayout.speedOptions[1].top,
           "video speed options stacked downward");
    const float left = layout.seek.left;
    const float right = layout.seek.right;
    Expect(std::abs(ComputeVideoSeekRatio(layout, left) - 0.0) < 0.0001,
           "video seek ratio left");
    Expect(std::abs(ComputeVideoSeekRatio(layout, (left + right) * 0.5f) - 0.5) < 0.001,
           "video seek ratio middle");
    Expect(std::abs(ComputeVideoSeekRatio(layout, right) - 1.0) < 0.0001,
           "video seek ratio right");
    Expect(std::abs(ComputeVideoSeekRatio(layout, 0.0f) - 0.0) < 0.0001,
           "video seek ratio clamped low");
    Expect(std::abs(ComputeVideoSeekRatio(layout, 2000.0f) - 1.0) < 0.0001,
           "video seek ratio clamped high");
    const mediapeek::VideoBarLayout narrow = ComputeVideoBarLayout(300.0f, height, dpi, false);
    Expect(narrow.seek.right > narrow.seek.left, "video seek rect narrow");
    Expect(std::abs(ComputeVideoSeekRatio(narrow,
                                          (narrow.seek.left + narrow.seek.right) * 0.5f) -
                    0.5) < 0.001,
           "video seek ratio narrow width");
    const float trackTop = layout.volumeTrack.top;
    const float trackBottom = layout.volumeTrack.bottom;
    Expect(trackBottom > trackTop, "video volume track valid");
    Expect(layout.volumePopup.bottom < layout.volume.top &&
               layout.volume.top - layout.volumePopup.bottom <= 8.5f,
           "video volume popup anchors near volume icon");
    Expect(std::abs(ComputeVideoVolumeRatio(layout, trackBottom) - 0.0) < 0.0001,
           "video volume ratio bottom");
    Expect(std::abs(ComputeVideoVolumeRatio(layout, (trackTop + trackBottom) * 0.5f) -
                    0.5) < 0.001,
           "video volume ratio middle");
    Expect(std::abs(ComputeVideoVolumeRatio(layout, trackTop) - 1.0) < 0.0001,
           "video volume ratio top");
    const float slide = mediapeek::VideoBarSlideOffset(0.5f, 1.0f);
    Expect(std::abs(slide - (mediapeek::kVideoBarHeightDip + mediapeek::kVideoBarBottomDip) * 0.5f) <
               0.0001f,
           "video bar slide offset half");
    mediapeek::VideoBarLayout shifted = layout;
    mediapeek::TranslateVideoBarLayout(shifted, slide);
    Expect(std::abs((shifted.panel.top - layout.panel.top) - slide) < 0.0001f &&
               std::abs((shifted.volume.top - layout.volume.top) - slide) < 0.0001f &&
               std::abs((shifted.speed.top - layout.speed.top) - slide) < 0.0001f,
           "video bar layout translated downward");
    mediapeek::VideoBarLayout shiftedPopup = speedLayout;
    mediapeek::TranslateVideoBarLayout(shiftedPopup, slide);
    Expect(std::abs((shiftedPopup.speedPopup.top - speedLayout.speedPopup.top) - slide) <
                   0.0001f &&
               std::abs((shiftedPopup.speedOptions[0].top - speedLayout.speedOptions[0].top) -
                        slide) < 0.0001f,
           "video speed popup translated downward");
}

void TestVideoSwitchGate() {
    using mediapeek::PlaybackRenderGate;
    using mediapeek::VideoCommandTimeoutIsFatal;
    using mediapeek::VideoCommandTimeoutMs;
    using mediapeek::VideoSwitchGate;
    VideoSwitchGate gate;
    gate.BeginRequest(1, L"C:\\a.mp4");
    Expect(gate.Switching(), "gate switching after request");
    Expect(gate.Accepts(1), "gate accepts current request");
    Expect(!gate.Accepts(2), "gate rejects stale request");
    gate.ClearDisplayed();
    Expect(gate.Switching(), "gate switching without displayed frame");
    gate.MarkFirstFrame();
    Expect(!gate.Switching(), "gate settles after first frame");
    Expect(gate.displayed_path() == L"C:\\a.mp4", "gate displayed path");
    gate.BeginRequest(2, L"C:\\b.mp4");
    Expect(gate.Switching(), "gate switching to next path");
    Expect(gate.displayed_path() == L"C:\\a.mp4", "gate keeps placeholder path");
    gate.BeginResume(2, L"C:\\b.mp4");
    Expect(gate.Switching(), "gate switching while resuming same path");
    gate.MarkFirstFrame();
    Expect(!gate.Switching(), "gate settles after resume first frame");
    gate.Reset();
    Expect(!gate.Switching(), "gate reset idle");
    Expect(!gate.Accepts(2), "gate reset rejects old request");

    Expect(VideoCommandTimeoutMs("loadfile") == 2000, "loadfile timeout");
    Expect(VideoCommandTimeoutMs("stop") == 2000, "stop timeout");
    Expect(VideoCommandTimeoutMs("set") == 500, "set timeout");
    Expect(VideoCommandTimeoutMs("seek") == 5000, "seek timeout");
    Expect(VideoCommandTimeoutMs("") == 500, "empty timeout");
    Expect(VideoCommandTimeoutIsFatal("loadfile"), "loadfile timeout fatal");
    Expect(VideoCommandTimeoutIsFatal("stop"), "stop timeout fatal");
    Expect(!VideoCommandTimeoutIsFatal("seek"), "seek timeout nonfatal");
    Expect(!VideoCommandTimeoutIsFatal("set"), "set timeout nonfatal");

    PlaybackRenderGate renderGate;
    Expect(renderGate.ShouldPullFrames(false), "playing pulls frames");
    renderGate.SetIntentPaused(true);
    Expect(!renderGate.ShouldPullFrames(false), "paused stops pulling frames");
    Expect(renderGate.ShouldPullFrames(true), "paused still allows first frame");
    renderGate.SetIntentPaused(false);
    Expect(renderGate.ShouldPullFrames(false), "resume pulls frames");
    renderGate.SetIntentPaused(true);
    renderGate.Reset();
    Expect(!renderGate.intent_paused(), "render gate reset");
}

void TestVideoSeekState() {
    using mediapeek::kVideoSeekCommandFlags;
    using mediapeek::ResolveRelativeSeekTarget;
    using mediapeek::VideoSeekState;
    Expect(std::string(kVideoSeekCommandFlags) == "absolute+exact",
           "video seek flags are exact absolute");
    Expect(std::abs(ResolveRelativeSeekTarget(10.0, 60.0, 5.0) - 15.0) < 1e-6,
           "relative seek forward target");
    Expect(std::abs(ResolveRelativeSeekTarget(2.0, 60.0, -5.0) - 0.0) < 1e-6,
           "relative seek clamps at start");
    Expect(std::abs(ResolveRelativeSeekTarget(58.0, 60.0, 5.0) - 60.0) < 1e-6,
           "relative seek clamps at end");
    Expect(std::abs(ResolveRelativeSeekTarget(10.0, 0.0, 5.0) - 15.0) < 1e-6,
           "relative seek without known duration");
    const double nanDelta =
        ResolveRelativeSeekTarget(10.0, 60.0, std::numeric_limits<double>::quiet_NaN());
    Expect(std::abs(nanDelta - 10.0) < 1e-6, "relative seek ignores non-finite delta");

    VideoSeekState state;
    state.Begin(15.0);
    Expect(state.pending(), "seek pending after begin");
    Expect(std::abs(state.EffectivePosition(10.0) - 15.0) < 1e-6,
           "pending target overrides stale engine position");
    Expect(!state.ObserveEnginePosition(10.0),
           "stale engine position does not settle pending seek");
    Expect(state.pending(), "pending seek survives stale engine position");
    const double accumulated =
        ResolveRelativeSeekTarget(state.EffectivePosition(10.0), 60.0, 5.0);
    Expect(std::abs(accumulated - 20.0) < 1e-6,
           "rapid seek accumulates from optimistic target");
    state.Begin(accumulated);
    Expect(state.ObserveEnginePosition(19.8), "engine position settles pending seek");
    Expect(!state.pending(), "seek settled after convergence");
    Expect(std::abs(state.EffectivePosition(19.8) - 19.8) < 1e-6,
           "effective position follows settled engine position");
    state.Begin(40.0);
    state.Cancel();
    Expect(!state.pending(), "seek cancel clears pending state");
    Expect(std::abs(state.EffectivePosition(19.8) - 19.8) < 1e-6,
           "seek cancel restores confirmed position");
    state.Begin(std::numeric_limits<double>::quiet_NaN());
    Expect(std::abs(state.target()) < 1e-6, "non-finite seek target is sanitized");
    Expect(!state.ObserveEnginePosition(std::numeric_limits<double>::quiet_NaN()),
           "non-finite engine position never settles pending seek");
}

void TestVideoBarHitTest() {
    using mediapeek::ComputeVideoBarLayout;
    using mediapeek::HitTestVideoBar;
    using mediapeek::HitTestVideoSpeedOption;
    using mediapeek::IsOverVideoContent;
    using mediapeek::VideoBarHit;
    constexpr uint32_t width = 1000;
    constexpr uint32_t height = 800;
    constexpr float dpi = 1.0f;
    const auto centerX = [](const D2D1_RECT_F& rect) {
        return static_cast<int>((rect.left + rect.right) * 0.5f);
    };
    const auto centerY = [](const D2D1_RECT_F& rect) {
        return static_cast<int>((rect.top + rect.bottom) * 0.5f);
    };
    const mediapeek::VideoBarLayout layout = ComputeVideoBarLayout(width, height, dpi, false);
    Expect(HitTestVideoBar(centerX(layout.play), centerY(layout.play), width, height, dpi) ==
               VideoBarHit::PlayButton,
           "video hit play button");
    Expect(HitTestVideoBar(centerX(layout.previous), centerY(layout.previous), width, height,
                           dpi) == VideoBarHit::Previous,
           "video hit previous button");
    Expect(HitTestVideoBar(centerX(layout.next), centerY(layout.next), width, height, dpi) ==
               VideoBarHit::Next,
           "video hit next button");
    Expect(HitTestVideoBar(centerX(layout.repeat), centerY(layout.repeat), width, height,
                           dpi) == VideoBarHit::Repeat,
           "video hit repeat button");
    Expect(HitTestVideoBar(centerX(layout.speed), centerY(layout.speed), width, height,
                           dpi) == VideoBarHit::Speed,
           "video hit speed chip");
    Expect(HitTestVideoBar(centerX(layout.volume), centerY(layout.volume), width, height,
                           dpi) == VideoBarHit::Volume,
           "video hit volume button");
    Expect(HitTestVideoBar(centerX(layout.seek), centerY(layout.seek), width, height, dpi) ==
               VideoBarHit::SeekBar,
           "video hit seek bar");
    Expect(HitTestVideoBar(centerX(layout.time), centerY(layout.time), width, height, dpi) ==
               VideoBarHit::None,
           "video hit time zone");
    Expect(HitTestVideoBar(static_cast<int>(layout.panel.left) - 4, centerY(layout.play),
                           width, height, dpi) == VideoBarHit::None,
           "video hit outside bar");
    Expect(HitTestVideoBar(centerX(layout.volume),
                           static_cast<int>(layout.panel.top) - 4, width, height, dpi) ==
               VideoBarHit::None,
           "video hit content area");
    const mediapeek::VideoBarLayout popupLayout = ComputeVideoBarLayout(width, height, dpi, true);
    Expect(HitTestVideoBar(centerX(popupLayout.volumeTrack),
                           centerY(popupLayout.volumeTrack), width, height, dpi, true) ==
               VideoBarHit::VolumeSlider,
           "video volume popup slider");
    Expect(HitTestVideoBar(centerX(popupLayout.volumeTrack),
                           centerY(popupLayout.volumeTrack), width, height, dpi, false) ==
               VideoBarHit::None,
           "video volume popup hidden");
    const mediapeek::VideoBarLayout speedLayout =
        ComputeVideoBarLayout(width, height, dpi, false, true);
    Expect(HitTestVideoBar(centerX(speedLayout.speedOptions[3]),
                           centerY(speedLayout.speedOptions[3]), width, height, dpi, false,
                           0.0f, true) == VideoBarHit::SpeedOption,
           "video speed popup option hit");
    Expect(HitTestVideoSpeedOption(speedLayout, centerX(speedLayout.speedOptions[3]),
                                   centerY(speedLayout.speedOptions[3])) == 3,
           "video speed option index");
    Expect(HitTestVideoBar(centerX(speedLayout.speedOptions[3]),
                           centerY(speedLayout.speedOptions[3]), width, height, dpi, false,
                           0.0f, false) == VideoBarHit::None,
           "video speed popup hidden");
    Expect(HitTestVideoBar(centerX(speedLayout.speedPopup),
                           static_cast<int>(speedLayout.speedPopup.top) + 1, width, height,
                           dpi, false, 0.0f, true) == VideoBarHit::None,
           "video speed popup padding not an option");
    Expect(HitTestVideoBar(centerX(layout.speed), centerY(layout.speed), width, height, dpi) ==
               VideoBarHit::Speed,
           "video hit speed chip without popup");
    Expect(IsOverVideoContent(static_cast<int>(layout.panel.top) - 10, height, dpi),
           "video content area");
    Expect(!IsOverVideoContent(static_cast<int>(layout.panel.bottom), height, dpi),
           "video bar area");
    const mediapeek::VideoBarLayout layout2x = ComputeVideoBarLayout(width, height, 2.0f, false);
    Expect(HitTestVideoBar(centerX(layout2x.play), centerY(layout2x.play), width, height,
                           2.0f) == VideoBarHit::PlayButton,
           "video hit play button at 2x dpi");
    Expect(HitTestVideoBar(centerX(layout2x.speed), centerY(layout2x.speed), width, height,
                           2.0f) == VideoBarHit::Speed,
           "video hit speed chip at 2x dpi");
}

void TestWindowText() {
    using mediapeek::BuildTrackWindowTitle;
    using mediapeek::BuildWindowTitle;
    Expect(BuildWindowTitle(L"") == L"MediaPeek", "window title empty");
    Expect(BuildWindowTitle(L"C:\\photos\\a.png") == L"MediaPeek    a.png",
           "window title file");
    Expect(BuildTrackWindowTitle(L"", L"") == L"MediaPeek", "track title empty");
    Expect(BuildTrackWindowTitle(L"曲名", L"艺人") == L"MediaPeek    曲名 · 艺人",
           "track title with artist");
    Expect(BuildTrackWindowTitle(L"曲名", L"") == L"MediaPeek    曲名",
           "track title without artist");
}

void TestCropGeometry() {
    using namespace mediapeek;
    const CropRect full = MakeFullCrop(400.0f, 200.0f);
    Expect(full.left == 0.0f && full.top == 0.0f && full.right == 400.0f &&
               full.bottom == 200.0f,
           "crop full rect");
    Expect(CropIsFull(full, 400.0f, 200.0f), "crop full detection");

    const CropRect moved = MoveCrop(CropRect{100.0f, 50.0f, 300.0f, 150.0f}, 400.0f, 400.0f,
                                    400.0f, 200.0f);
    ExpectNear(moved.left, 200.0f, 0.01f, "crop move clamp x");
    ExpectNear(moved.top, 100.0f, 0.01f, "crop move clamp y");
    ExpectNear(moved.right, 400.0f, 0.01f, "crop move keep width");

    const CropRect resized = ResizeCrop(CropRect{100.0f, 50.0f, 300.0f, 150.0f},
                                        CropHit::BottomRight, 50.0f, 25.0f, 0.0f, 400.0f,
                                        200.0f, 16.0f);
    ExpectNear(resized.right, 350.0f, 0.01f, "crop resize width");
    ExpectNear(resized.bottom, 175.0f, 0.01f, "crop resize height");

    const CropRect aspectResized =
        ResizeCrop(CropRect{100.0f, 50.0f, 300.0f, 150.0f}, CropHit::BottomRight, 50.0f, 0.0f,
                   1.0f, 400.0f, 200.0f, 16.0f);
    ExpectNear(aspectResized.right - aspectResized.left,
               aspectResized.bottom - aspectResized.top, 0.01f, "crop aspect square");

    const CropRect fitted = FitCropAspect(400.0f, 200.0f, 1.0f);
    ExpectNear(fitted.left, 100.0f, 0.01f, "crop fit left");
    ExpectNear(fitted.right, 300.0f, 0.01f, "crop fit right");

    const CropRect square{100.0f, 50.0f, 300.0f, 150.0f};
    Expect(HitTestCrop(square, 101.0f, 51.0f, 8.0f) == CropHit::TopLeft,
           "crop hit top left");
    Expect(HitTestCrop(square, 200.0f, 100.0f, 8.0f) == CropHit::Move, "crop hit move");
    Expect(HitTestCrop(square, 300.0f, 100.0f, 8.0f) == CropHit::Right, "crop hit right");

    const CropRect rotated =
        RotateCropClockwise(CropRect{0.0f, 0.0f, 0.5f, 0.25f});
    ExpectNear(rotated.left, 0.75f, 0.001f, "crop rotate left");
    ExpectNear(rotated.top, 0.0f, 0.001f, "crop rotate top");
    ExpectNear(rotated.right, 1.0f, 0.001f, "crop rotate right");
    ExpectNear(rotated.bottom, 0.5f, 0.001f, "crop rotate bottom");
    const CropRect flipped = FlipCropHorizontal(CropRect{0.0f, 0.0f, 0.5f, 0.25f});
    ExpectNear(flipped.left, 0.5f, 0.001f, "crop flip left");
    ExpectNear(flipped.right, 1.0f, 0.001f, "crop flip right");

    const CropRect pixel{10.0f, 20.0f, 110.0f, 70.0f};
    const CropRect clockwise = RotateCropRectClockwise(pixel, 200.0f);
    ExpectNear(clockwise.left, 130.0f, 0.001f, "pixel crop cw left");
    ExpectNear(clockwise.top, 10.0f, 0.001f, "pixel crop cw top");
    ExpectNear(clockwise.right, 180.0f, 0.001f, "pixel crop cw right");
    ExpectNear(clockwise.bottom, 110.0f, 0.001f, "pixel crop cw bottom");
    const CropRect counterClockwise = RotateCropRectCounterClockwise(pixel, 400.0f);
    ExpectNear(counterClockwise.left, 20.0f, 0.001f, "pixel crop ccw left");
    ExpectNear(counterClockwise.top, 290.0f, 0.001f, "pixel crop ccw top");
    ExpectNear(counterClockwise.right, 70.0f, 0.001f, "pixel crop ccw right");
    ExpectNear(counterClockwise.bottom, 390.0f, 0.001f, "pixel crop ccw bottom");
    const CropRect pixelFlipH = FlipCropRectHorizontal(pixel, 400.0f);
    ExpectNear(pixelFlipH.left, 290.0f, 0.001f, "pixel crop flip h left");
    ExpectNear(pixelFlipH.right, 390.0f, 0.001f, "pixel crop flip h right");
    const CropRect pixelFlipV = FlipCropRectVertical(pixel, 200.0f);
    ExpectNear(pixelFlipV.top, 130.0f, 0.001f, "pixel crop flip v top");
    ExpectNear(pixelFlipV.bottom, 180.0f, 0.001f, "pixel crop flip v bottom");
    const CropRect restored = RotateCropRectCounterClockwise(clockwise, 200.0f);
    ExpectNear(restored.left, pixel.left, 0.001f, "pixel crop rotate roundtrip left");
    ExpectNear(restored.top, pixel.top, 0.001f, "pixel crop rotate roundtrip top");
    ExpectNear(restored.right, pixel.right, 0.001f, "pixel crop rotate roundtrip right");
    ExpectNear(restored.bottom, pixel.bottom, 0.001f, "pixel crop rotate roundtrip bottom");

    const CropRect scaled =
        ScaleCropRect(CropRect{100.0f, 50.0f, 300.0f, 150.0f}, 400.0f, 200.0f, 200.0f, 100.0f);
    ExpectNear(scaled.left, 50.0f, 0.001f, "crop scale left");
    ExpectNear(scaled.top, 25.0f, 0.001f, "crop scale top");
    ExpectNear(scaled.right, 150.0f, 0.001f, "crop scale right");
    ExpectNear(scaled.bottom, 75.0f, 0.001f, "crop scale bottom");
    const CropRect degenerate =
        ScaleCropRect(CropRect{10.0f, 20.0f, 30.0f, 40.0f}, 0.0f, 0.0f, 200.0f, 100.0f);
    ExpectNear(degenerate.left, 10.0f, 0.001f, "crop scale degenerate");
}

void TestD2DMatrixOrder() {
    const D2D1_MATRIX_3X2_F scaleThenTranslate =
        D2D1::Matrix3x2F::Scale(2.0f, 2.0f) * D2D1::Matrix3x2F::Translation(10.0f, 0.0f);
    const float x = 1.0f * scaleThenTranslate._11 + 0.0f * scaleThenTranslate._21 +
                    scaleThenTranslate._31;
    ExpectNear(x, 12.0f, 0.001f, "d2d matrix order");
}

void TestEditOverlayLayout() {
    using namespace mediapeek;
    const EditOverlayLayout layout =
        ComputeEditOverlayLayout(1280.0f, 720.0f, 56.0f, 1.0f, false, true);
    ExpectNear(layout.cropBar.top, 720.0f - 22.0f - 38.0f, 0.001f, "crop bar top");
    ExpectNear(layout.cropBar.bottom - layout.cropBar.top, 38.0f, 0.001f, "crop bar height");
    Expect(layout.cropTransforms[0].left > layout.cropBar.left, "crop transform inside bar");
    Expect(layout.cropTransforms[4].right < layout.cropRatios[0].left,
           "crop transforms before ratios");
    Expect(layout.cropRatios[5].right < layout.cropCancel.left, "crop ratios before cancel");
    Expect(layout.cropCancel.right < layout.cropApply.left, "crop cancel before apply");
    Expect(layout.cropBar.right <= 1280.0f, "crop bar within content");
    for (int index = 0; index < 5; ++index) {
        ExpectNear(layout.cropTransforms[index].top, layout.cropBar.top + 6.0f, 0.001f,
                   "crop transform top");
        ExpectNear(layout.cropTransforms[index].bottom, layout.cropBar.bottom - 6.0f, 0.001f,
                   "crop transform bottom");
    }
    Expect(layout.anglePopup.bottom <= layout.cropBar.top, "angle popup above crop bar");
    const EditOverlayLayout narrow =
        ComputeEditOverlayLayout(640.0f, 480.0f, 56.0f, 1.0f, false, true);
    Expect(narrow.cropBar.left >= 8.0f && narrow.cropBar.right <= 640.0f,
           "crop bar fits minimum window");

    const EditOverlayLayout normal =
        ComputeEditOverlayLayout(1280.0f, 720.0f, 56.0f, 1.0f, false, false);
    Expect(normal.toolbarItems[4].top > normal.toolbarItems[3].top,
           "toolbar delete below save as");
    Expect(normal.toolbarItems[4].bottom <= normal.toolbar.bottom,
           "toolbar delete inside dock");
    const D2D1_RECT_F& track = normal.angleTrack;
    const EditOverlayHit angleHit =
        HitTestEditOverlay(normal, EditPopup::Angle, false,
                           (track.left + track.right) * 0.5f,
                           (track.top + track.bottom) * 0.5f);
    Expect(angleHit.insidePopup, "angle track inside popup");
    Expect(angleHit.action == EditAction::None, "angle track has no click action");

    const VideoEditLayout video = ComputeVideoEditLayout(1280.0f, 720.0f, 56.0f, 1.0f);
    ExpectNear(video.dock.bottom - video.dock.top, 208.0f, 0.001f, "video dock height");
    const D2D1_RECT_F& editRect = video.dockItems[0];
    Expect(HitTestVideoDock(video, (editRect.left + editRect.right) * 0.5f,
                            (editRect.top + editRect.bottom) * 0.5f) ==
               VideoDockAction::Edit,
           "video dock edit hit");
    const D2D1_RECT_F& resetRect = video.dockItems[1];
    Expect(HitTestVideoDock(video, (resetRect.left + resetRect.right) * 0.5f,
                            (resetRect.top + resetRect.bottom) * 0.5f) ==
               VideoDockAction::Reset,
           "video dock reset hit");
    const D2D1_RECT_F& deleteRect = video.dockItems[4];
    Expect(HitTestVideoDock(video, (deleteRect.left + deleteRect.right) * 0.5f,
                            (deleteRect.top + deleteRect.bottom) * 0.5f) ==
               VideoDockAction::Delete,
           "video dock delete hit");
    Expect(HitTestVideoDock(video, 100.0f, 100.0f) == VideoDockAction::None,
           "video dock outside ignored");

    const VideoCropLayout cropBar = ComputeVideoCropLayout(1280.0f, 720.0f, 1.0f);
    ExpectNear(VideoCropReservedPixels(1.0f), 60.0f, 0.001f, "video crop reserved");
    Expect(cropBar.bar.left >= 8.0f && cropBar.bar.right <= 1280.0f,
           "video crop bar within window");
    Expect(cropBar.ratios[5].right < cropBar.lengthChip.left,
           "video crop ratios before length");
    Expect(cropBar.lengthChip.right < cropBar.readout.left,
           "video crop length before readout");
    Expect(cropBar.ratios[5].right < cropBar.cancel.left, "video crop ratios before cancel");
    Expect(cropBar.cancel.right < cropBar.apply.left, "video crop cancel before apply");
    const VideoTrimLayout trimBar = ComputeVideoTrimLayout(1280.0f, 720.0f, 1.0f);
    ExpectNear(trimBar.bar.bottom - trimBar.bar.top, 64.0f, 0.001f, "video trim bar height");
    Expect(trimBar.track.left > trimBar.readout.right, "video trim track after readout");
    Expect(trimBar.track.right < trimBar.cropTool.left, "video trim track before crop tool");
    Expect(trimBar.cropTool.right < trimBar.cancel.left, "video trim crop tool before cancel");
    Expect(trimBar.cancel.right < trimBar.apply.left, "video trim cancel before apply");

    const D2D1_RECT_F landscape =
        ComputeVideoContentRect(1000.0f, 600.0f, 56.0f, 0.0f, 1920, 1080);
    ExpectNear(landscape.left, 16.4444f, 0.01f, "content rect landscape left");
    ExpectNear(landscape.right - landscape.left, 967.1111f, 0.01f,
               "content rect landscape width");
    ExpectNear(landscape.bottom - landscape.top, 544.0f, 0.001f,
               "content rect landscape height");
    const D2D1_RECT_F portrait =
        ComputeVideoContentRect(1000.0f, 600.0f, 0.0f, 0.0f, 1080, 1920);
    ExpectNear(portrait.right - portrait.left, 337.5f, 0.001f,
               "content rect portrait width");
    ExpectNear(portrait.bottom - portrait.top, 600.0f, 0.001f,
               "content rect portrait height");
    const D2D1_RECT_F cropped =
        ComputeVideoContentRect(1000.0f, 600.0f, 56.0f, 60.0f, 1920, 1080);
    ExpectNear(cropped.bottom, 600.0f - 60.0f, 0.001f, "content rect bottom inset");
    ExpectNear((cropped.left + cropped.right) * 0.5f, 500.0f, 0.001f,
               "content rect centered");
}

void TestVideoCanvasFrameGeometry() {
    using namespace mediapeek;
    constexpr float width = 1000.0f;
    constexpr float height = 600.0f;
    constexpr float topBar = 56.0f;
    constexpr float bottomInset = 60.0f;

    const D2D1_RECT_F contentSource =
        ComputeVideoContentRect(width, height - topBar, 0.0f, 0.0f, 1920, 1080);
    const D2D1_RECT_F browseRect =
        ComputeVideoContentRect(width, height, topBar, 0.0f, 1920, 1080);
    const D2D1_RECT_F editRect =
        ComputeVideoContentRect(width, height, topBar, bottomInset, 1920, 1080);

    // 浏览无裁剪帧：整幅源矩形映射到浏览画面矩形，底色与纹理黑边同色。
    const VideoCanvasFrame browse = ComputeVideoBrowseFrame(width, height, topBar, 1920, 1080, nullptr);
    ExpectNear(browse.destination.left, browseRect.left, 0.001f, "browse frame destination left");
    ExpectNear(browse.destination.bottom, browseRect.bottom, 0.001f, "browse frame destination bottom");
    ExpectNear(browse.source.left, contentSource.left, 0.001f, "browse frame source left");
    ExpectNear(browse.source.bottom, contentSource.bottom, 0.001f, "browse frame source bottom");
    ExpectNear(browse.contentSource.right - browse.contentSource.left,
               contentSource.right - contentSource.left, 0.001f, "browse frame content source width");
    ExpectNear(browse.backdropAlpha, 1.0f, 0.001f, "browse frame backdrop alpha");
    Expect(browse.backdropColor == 0x000000, "browse frame backdrop color");

    // 浏览裁剪帧：源矩形为裁剪子区域，画面居中放大且底色取深空背景。
    const VideoCropRect crop{0.25f, 0.25f, 0.75f, 0.75f};
    const VideoCanvasFrame cropped =
        ComputeVideoBrowseFrame(width, height, topBar, 1920, 1080, &crop);
    ExpectNear(cropped.source.left - contentSource.left,
               (contentSource.right - contentSource.left) * 0.25f, 0.01f,
               "crop frame source left");
    ExpectNear(cropped.source.right - contentSource.left,
               (contentSource.right - contentSource.left) * 0.75f, 0.01f,
               "crop frame source right");
    ExpectNear((cropped.destination.left + cropped.destination.right) * 0.5f, width * 0.5f, 0.01f,
               "crop frame centered x");
    ExpectNear((cropped.destination.top + cropped.destination.bottom) * 0.5f,
               topBar + (height - topBar) * 0.5f, 0.01f, "crop frame centered y");
    ExpectNear((cropped.destination.right - cropped.destination.left) /
                   (cropped.destination.bottom - cropped.destination.top),
               960.0f / 540.0f, 0.001f, "crop frame aspect preserved");
    ExpectNear(cropped.destination.bottom - cropped.destination.top, height - topBar, 0.01f,
               "crop frame fills content height");
    Expect(cropped.backdropColor == kDarkCanvasColor, "crop frame backdrop color");
    // 裁剪帧下裁剪框映射覆盖整个画面：终态裁剪框即整个放大画面。
    const D2D1_RECT_F cropMapped = MapVideoCropFrame(crop, cropped);
    ExpectNear(cropMapped.left, cropped.destination.left, 0.01f, "crop frame map left");
    ExpectNear(cropMapped.right, cropped.destination.right, 0.01f, "crop frame map right");
    ExpectNear(cropMapped.top, cropped.destination.top, 0.01f, "crop frame map top");
    ExpectNear(cropMapped.bottom, cropped.destination.bottom, 0.01f, "crop frame map bottom");

    // 编辑画布帧：底部让出编辑底栏，不铺底色遮罩。
    const VideoCanvasFrame edit =
        ComputeVideoEditFrame(width, height, topBar, bottomInset, 1920, 1080);
    ExpectNear(edit.destination.bottom, editRect.bottom, 0.001f, "edit frame destination bottom");
    ExpectNear(edit.destination.left, editRect.left, 0.001f, "edit frame destination left");
    ExpectNear(edit.source.left, contentSource.left, 0.001f, "edit frame source left");
    ExpectNear(edit.backdropAlpha, 0.0f, 0.001f, "edit frame backdrop alpha");

    // 编辑画布帧下裁剪框按比例落在画面内，与裁剪命中区域一致。
    const D2D1_RECT_F editCrop = MapVideoCropFrame(crop, edit);
    const float editWidth = editRect.right - editRect.left;
    const float editHeight = editRect.bottom - editRect.top;
    ExpectNear(editCrop.left, editRect.left + editWidth * 0.25f, 0.01f, "edit crop map left");
    ExpectNear(editCrop.right, editRect.left + editWidth * 0.75f, 0.01f, "edit crop map right");
    ExpectNear(editCrop.top, editRect.top + editHeight * 0.25f, 0.01f, "edit crop map top");
    ExpectNear(editCrop.bottom, editRect.top + editHeight * 0.75f, 0.01f, "edit crop map bottom");

    // 插值端点与中点：几何、透明度与底色连续变化。
    const VideoCanvasFrame start = LerpVideoCanvasFrame(browse, edit, 0.0f);
    const VideoCanvasFrame end = LerpVideoCanvasFrame(browse, edit, 1.0f);
    ExpectNear(start.destination.bottom, browse.destination.bottom, 0.001f, "lerp start");
    ExpectNear(end.destination.bottom, edit.destination.bottom, 0.001f, "lerp end");
    const VideoCanvasFrame mid = LerpVideoCanvasFrame(cropped, edit, 0.5f);
    ExpectNear(mid.destination.bottom,
               (cropped.destination.bottom + edit.destination.bottom) * 0.5f, 0.001f,
               "lerp midpoint destination");
    ExpectNear(mid.source.left, (cropped.source.left + edit.source.left) * 0.5f, 0.001f,
               "lerp midpoint source");
    ExpectNear(mid.backdropAlpha, 0.5f, 0.001f, "lerp midpoint backdrop alpha");
    const VideoCanvasFrame colorMid = LerpVideoCanvasFrame(
        cropped, VideoCanvasFrame{browse.destination, browse.source, browse.contentSource, 0.0f,
                                  0x000000},
        0.5f);
    Expect(((colorMid.backdropColor >> 16) & 0xFF) == 0x04 &&
               ((colorMid.backdropColor >> 8) & 0xFF) == 0x04 &&
               (colorMid.backdropColor & 0xFF) == 0x04,
           "lerp midpoint backdrop color");

    // 退出无裁剪的终点帧与整幅浏览几何完全一致；进入终点与编辑画布稳态一致。
    ExpectNear(edit.destination.top, browseRect.top, 0.001f, "edit frame top aligns browse top");
    const VideoCanvasFrame exitTarget = ComputeVideoBrowseFrame(width, height, topBar, 1920, 1080, nullptr);
    ExpectNear(exitTarget.destination.left, browse.destination.left, 0.001f,
               "exit target aligns browse frame");
    // 源矩形与裁剪预览一致：过渡帧源区域等于旧裁剪预览公式的源区域。
    const float videoLeft = browseRect.left;
    const float videoTop = browseRect.top - topBar;
    const float videoWidth = browseRect.right - browseRect.left;
    const float videoHeight = browseRect.bottom - browseRect.top;
    ExpectNear(cropped.source.left, videoLeft + crop.left * videoWidth, 0.01f,
               "crop frame source matches preview formula left");
    ExpectNear(cropped.source.top, videoTop + crop.top * videoHeight, 0.01f,
               "crop frame source matches preview formula top");
}

void TestEditToolbarAvailability() {
    using mediapeek::EditAction;
    using mediapeek::EditToolbarActionEnabled;

    // 不可编辑格式（WebP/GIF 等）：工具条仍常驻，仅删除可用。
    Expect(EditToolbarActionEnabled(EditAction::Delete, false, true, false),
           "delete enabled for non-editable media");
    Expect(!EditToolbarActionEnabled(EditAction::ToggleCrop, false, true, false),
           "crop disabled for non-editable media");
    Expect(!EditToolbarActionEnabled(EditAction::Reset, false, true, false),
           "reset disabled for non-editable media");
    Expect(!EditToolbarActionEnabled(EditAction::Save, false, true, false),
           "save disabled for non-editable media");
    Expect(!EditToolbarActionEnabled(EditAction::SaveAs, false, true, false),
           "save as disabled for non-editable media");

    // 可编辑照片：编辑类按钮全部可用。
    Expect(EditToolbarActionEnabled(EditAction::ToggleCrop, true, true, false),
           "crop enabled for editable media");
    Expect(EditToolbarActionEnabled(EditAction::Reset, true, true, false),
           "reset enabled for editable media");
    Expect(EditToolbarActionEnabled(EditAction::Save, true, true, false),
           "save enabled for editable media");
    Expect(EditToolbarActionEnabled(EditAction::SaveAs, true, true, false),
           "save as enabled for editable media");
    Expect(EditToolbarActionEnabled(EditAction::Delete, true, true, false),
           "delete enabled for editable media");

    // 无当前媒体：所有按钮都不可用。
    Expect(!EditToolbarActionEnabled(EditAction::Delete, false, false, false),
           "delete disabled without media");
    Expect(!EditToolbarActionEnabled(EditAction::Save, true, false, false),
           "save disabled without media");

    // 保存或静默重载期间全部禁用，避免并发写盘与会话破坏。
    Expect(!EditToolbarActionEnabled(EditAction::Delete, true, true, true),
           "delete disabled while busy");
    Expect(!EditToolbarActionEnabled(EditAction::Save, true, true, true),
           "save disabled while busy");
    Expect(!EditToolbarActionEnabled(EditAction::CropApply, true, true, false),
           "non-toolbar action not exposed by toolbar helper");
}

void TestMediaContextMenu() {
    using mediapeek::ComputeMediaContextMenuLayout;
    using mediapeek::HitTestMediaContextMenu;
    using mediapeek::kMediaContextMenuItems;
    using mediapeek::MediaContextCommand;
    constexpr float dpi = 1.0f;

    const mediapeek::MediaContextMenuLayout layout =
        ComputeMediaContextMenuLayout(100.0f, 100.0f, 1000.0f, 800.0f, dpi, true);
    Expect(layout.visible, "context menu visible");
    // 8 个普通项与 2 条分隔线。
    Expect(layout.visibleCount == 10, "context menu media row count");
    ExpectNear(layout.panel.bottom - layout.panel.top, 284.0f, 0.001f,
               "context menu media height");
    Expect(HitTestMediaContextMenu(layout, layout.items[0].left + 2.0f,
                                   layout.items[0].top + 2.0f) == 0,
           "context menu hit copy file");
    Expect(HitTestMediaContextMenu(layout, layout.items[5].left + 2.0f,
                                   layout.items[5].top + 2.0f) == -1,
           "context menu separator not interactive");
    Expect(HitTestMediaContextMenu(layout, 500.0f, 500.0f) == -1,
           "context menu blank not interactive");
    Expect(kMediaContextMenuItems[0].command == MediaContextCommand::CopyFile &&
               kMediaContextMenuItems[6].command == MediaContextCommand::OpenFile &&
               kMediaContextMenuItems[7].command == MediaContextCommand::OpenFolder &&
               kMediaContextMenuItems[9].command == MediaContextCommand::DeleteCurrent,
           "context menu command order");
    Expect(std::wstring(kMediaContextMenuItems[9].label) == L"删除" &&
               kMediaContextMenuItems[9].danger,
           "context menu delete label");

    const mediapeek::MediaContextMenuLayout emptyLayout =
        ComputeMediaContextMenuLayout(100.0f, 100.0f, 1000.0f, 800.0f, dpi, false);
    Expect(emptyLayout.visibleCount == 2 && emptyLayout.visibleIndices[0] == 6 &&
               emptyLayout.visibleIndices[1] == 7,
           "context menu empty state keeps open entries");

    const mediapeek::MediaContextMenuLayout flipped =
        ComputeMediaContextMenuLayout(990.0f, 790.0f, 1000.0f, 800.0f, dpi, true);
    Expect(flipped.panel.right <= 992.0f && flipped.panel.bottom <= 792.0f,
           "context menu clamped inside window");
    Expect(flipped.panel.left < 990.0f && flipped.panel.top < 790.0f,
           "context menu flips at edges");
}

void TestPropertyPanelLayout() {
    using mediapeek::ComputePropertyPanelLayout;
    const mediapeek::PropertyPanelLayout layout =
        ComputePropertyPanelLayout(7, 1000.0f, 800.0f, 1.0f);
    Expect(layout.visible && layout.rowCount == 7, "property panel visible rows");
    ExpectNear(layout.panel.left, 270.0f, 0.001f, "property panel left");
    ExpectNear(layout.panel.right, 730.0f, 0.001f, "property panel right");
    ExpectNear(layout.panel.top, 260.0f, 0.001f, "property panel top");
    ExpectNear(layout.panel.bottom, 540.0f, 0.001f, "property panel bottom");
    ExpectNear(layout.labels[0].top, layout.title.bottom + 6.0f, 0.001f,
               "property panel first row");
    ExpectNear(layout.values[0].left, 360.0f, 0.001f, "property panel value column");
    Expect(!ComputePropertyPanelLayout(0, 1000.0f, 800.0f, 1.0f).visible,
           "property panel hidden without rows");
    const mediapeek::PropertyPanelLayout narrow =
        ComputePropertyPanelLayout(8, 320.0f, 800.0f, 1.0f);
    Expect(narrow.panel.right <= 296.001f, "property panel narrow clamp");
}

void TestChromeLayout() {
    using mediapeek::ChromeButton;
    using mediapeek::ComputeChromeLayout;
    using mediapeek::HitTestChromeButton;
    const mediapeek::ChromeLayout layout = ComputeChromeLayout(1100.0f, 760.0f, 1.0f);
    ExpectNear(layout.titleBar.bottom, 42.0f, 0.001f, "chrome title bar height");
    ExpectNear(layout.closeButton.left, 1054.0f, 0.001f, "chrome close left");
    ExpectNear(layout.maximizeButton.left, 1008.0f, 0.001f, "chrome maximize left");
    ExpectNear(layout.minimizeButton.left, 962.0f, 0.001f, "chrome minimize left");
    Expect(HitTestChromeButton(layout, 1077.0f, 21.0f) == ChromeButton::Close,
           "chrome close hit");
    Expect(HitTestChromeButton(layout, 1031.0f, 21.0f) == ChromeButton::Maximize,
           "chrome maximize hit");
    Expect(HitTestChromeButton(layout, 985.0f, 21.0f) == ChromeButton::Minimize,
           "chrome minimize hit");
    Expect(HitTestChromeButton(layout, 933.0f, 21.0f) == ChromeButton::None,
           "chrome delete area removed");
    Expect(HitTestChromeButton(layout, 600.0f, 21.0f) == ChromeButton::None,
           "chrome caption area");
    Expect(HitTestChromeButton(layout, 600.0f, 100.0f) == ChromeButton::None,
           "chrome content area");
}

void TestViewStateRotation() {
    mediapeek::ViewState state;
    state.SetViewport(1000.0f, 800.0f, 40.0f, 20.0f);
    state.SetImage(400, 200);
    state.RotateClockwise();
    Expect(state.RotationDegrees() == 90, "rotation degrees");
    ExpectNear(state.OrientedWidth(), 200.0f, 0.001f, "oriented width");
    ExpectNear(state.OrientedHeight(), 400.0f, 0.001f, "oriented height");
    ExpectNear(state.Zoom(), 1.8f, 0.001f, "fit zoom after rotation");
}

void TestEditGeometry() {
    using namespace mediapeek;
    EditState identity;
    Expect(EditStateIsIdentity(identity, 400, 200), "edit identity");
    EditGeometry geometry = ComputeEditGeometry(identity, 400, 200, 400, 200);
    Expect(geometry.outputWidth == 400 && geometry.outputHeight == 200,
           "geometry identity size");

    EditState rotated;
    rotated.rotationQuarterTurns = 1;
    geometry = ComputeEditGeometry(rotated, 400, 200, 400, 200);
    Expect(geometry.outputWidth == 200 && geometry.outputHeight == 400,
           "geometry rotate size");
    const D2D1_POINT_2F origin = D2D1::Point2F(0.0f, 0.0f);
    const float x = origin.x * geometry.textureToOutput._11 +
                    origin.y * geometry.textureToOutput._21 + geometry.textureToOutput._31;
    const float y = origin.x * geometry.textureToOutput._12 +
                    origin.y * geometry.textureToOutput._22 + geometry.textureToOutput._32;
    ExpectNear(x, 200.0f, 0.01f, "geometry rotate origin x");
    ExpectNear(y, 0.0f, 0.01f, "geometry rotate origin y");

    EditState flipped;
    flipped.flipHorizontal = true;
    geometry = ComputeEditGeometry(flipped, 400, 200, 400, 200);
    Expect(geometry.outputWidth == 400 && geometry.outputHeight == 200,
           "geometry flip size");
    const D2D1_POINT_2F flipOrigin =
        D2D1::Point2F(geometry.textureToOutput._31, geometry.textureToOutput._32);
    ExpectNear(flipOrigin.x, 400.0f, 0.01f, "geometry flip origin");

    EditState crop;
    crop.cropLeft = 0.25f;
    crop.cropTop = 0.25f;
    crop.cropRight = 0.75f;
    crop.cropBottom = 0.75f;
    geometry = ComputeEditGeometry(crop, 400, 200, 400, 200);
    Expect(geometry.outputWidth == 200 && geometry.outputHeight == 100,
           "geometry crop size");
    Expect(geometry.cropX == 100 && geometry.cropY == 50, "geometry crop offset");
    const D2D1_POINT_2F cropOrigin =
        D2D1::Point2F(geometry.textureToOutput._31, geometry.textureToOutput._32);
    ExpectNear(cropOrigin.x, -100.0f, 0.01f, "geometry crop origin x");
    ExpectNear(cropOrigin.y, -50.0f, 0.01f, "geometry crop origin y");

    EditState angle;
    angle.angleDegrees = 45.0;
    geometry = ComputeEditGeometry(angle, 400, 200, 400, 200);
    Expect(geometry.outputWidth > 0 && geometry.outputHeight > 0 &&
               geometry.outputWidth < 400,
           "geometry angle crop");
    Expect(!EditStateIsIdentity(rotated, 400, 200), "edit rotated not identity");

    // 自由角度与裁剪合成：输出尺寸必须等于裁剪尺寸，裁剪框必须落在画布内。
    EditState angleCrop;
    angleCrop.angleDegrees = 30.0;
    angleCrop.cropLeft = 0.2f;
    angleCrop.cropTop = 0.2f;
    angleCrop.cropRight = 0.8f;
    angleCrop.cropBottom = 0.8f;
    geometry = ComputeEditGeometry(angleCrop, 400, 200, 400, 200);
    Expect(geometry.canvasWidth > 0 && geometry.canvasHeight > 0, "angle crop canvas");
    Expect(geometry.outputWidth == geometry.cropWidth &&
               geometry.outputHeight == geometry.cropHeight,
           "angle crop output matches crop");
    Expect(geometry.cropX + geometry.cropWidth <= geometry.canvasWidth,
           "angle crop width inside canvas");
    Expect(geometry.cropY + geometry.cropHeight <= geometry.canvasHeight,
           "angle crop height inside canvas");

    // 45° 正方形：内接画布边长为 floor(边长 / (cos45 + sin45))。
    EditState squareAngle;
    squareAngle.angleDegrees = 45.0;
    geometry = ComputeEditGeometry(squareAngle, 400, 400, 400, 400);
    Expect(geometry.canvasWidth == 282 && geometry.canvasHeight == 282,
           "angle square inscribed canvas");

    // 全裁剪时源中心必须映射到输出中心，预览与保存共用同一矩阵。
    const float centerX = 200.0f * geometry.textureToOutput._11 +
                          200.0f * geometry.textureToOutput._21 + geometry.textureToOutput._31;
    const float centerY = 200.0f * geometry.textureToOutput._12 +
                          200.0f * geometry.textureToOutput._22 + geometry.textureToOutput._32;
    ExpectNear(centerX, static_cast<float>(geometry.outputWidth) * 0.5f, 1.0f,
               "angle center x");
    ExpectNear(centerY, static_cast<float>(geometry.outputHeight) * 0.5f, 1.0f,
               "angle center y");

    // 角度归零后画布恢复到原始尺寸，裁剪坐标与比例一致。
    angleCrop.angleDegrees = 0.0;
    geometry = ComputeEditGeometry(angleCrop, 400, 200, 400, 200);
    Expect(geometry.canvasWidth == 400 && geometry.canvasHeight == 200,
           "angle reset canvas");
    Expect(geometry.cropX == 80 && geometry.cropY == 40, "angle reset crop origin");
    Expect(geometry.cropWidth == 240 && geometry.cropHeight == 120, "angle reset crop size");
}

void TestDihedralComposition() {
    using namespace mediapeek;
    const int width = 2;
    const int height = 3;
    for (int source = 1; source <= 8; ++source) {
        for (int user = 1; user <= 8; ++user) {
            const Dihedral composed =
                ComposeDihedral(ToDihedral(user), ToDihedral(source));
            for (int y = 0; y < height; ++y) {
                for (int x = 0; x < width; ++x) {
                    const Point first = MapOrientation(source, width, height, x, y);
                    const Point second = MapOrientation(user, first.width, first.height,
                                                        first.x, first.y);
                    const Point combined =
                        MapOrientation(static_cast<int>(composed), width, height, x, y);
                    if (second.width != combined.width || second.height != combined.height ||
                        second.x != combined.x || second.y != combined.y) {
                        Expect(false, "dihedral composition matrix");
                    }
                }
            }
        }
    }
    Expect(ComposeDihedral(Dihedral::Rotate90, Dihedral::Rotate90) ==
               Dihedral::Rotate180,
           "dihedral rotate twice");
    Expect(ComposeDihedral(Dihedral::FlipHorizontal, Dihedral::FlipHorizontal) ==
               Dihedral::Identity,
           "dihedral flip twice");
}

void TestJpegLossless() {
    using namespace mediapeek;
    const std::wstring sourcePath = TestPath(L"lossless-source.jpg");
    const std::wstring rotatedPath = TestPath(L"lossless-rotated.jpg");
    const std::wstring fixedPath = TestPath(L"lossless-fixed.jpg");
    Expect(CreateJpeg(sourcePath, 64, 48), "create jpeg fixture");
    std::vector<uint8_t> sourceBytes;
    std::wstring error;
    Expect(ReadWholeFile(sourcePath, sourceBytes, error), "read jpeg fixture");

    JpegHeaderInfo header;
    Expect(ProbeJpegHeader(sourceBytes.data(), sourceBytes.size(), header),
           "probe jpeg header");
    Expect(header.width == 64 && header.height == 48 && header.componentCount == 1,
           "jpeg header dimensions");

    JpegInspection inspection;
    Expect(InspectJpegBytes(sourceBytes, Dihedral::Rotate90, inspection, error),
           "inspect jpeg");
    Expect(inspection.perfect, "jpeg rotate perfect");

    std::vector<uint8_t> rotatedBytes;
    bool perfect = false;
    Expect(TransformJpegBytes(sourceBytes, Dihedral::Rotate90, rotatedBytes, perfect, error),
           "transform jpeg");
    Expect(perfect && !rotatedBytes.empty(), "transform jpeg perfect output");
    Expect(WriteWholeFile(rotatedPath, rotatedBytes.data(), rotatedBytes.size(), error),
           "write rotated jpeg");

    std::vector<uint8_t> sourcePixels;
    std::vector<uint8_t> rotatedPixels;
    uint32_t sourceWidth = 0;
    uint32_t sourceHeight = 0;
    uint32_t rotatedWidth = 0;
    uint32_t rotatedHeight = 0;
    Expect(ReadRgba(sourcePath, sourcePixels, sourceWidth, sourceHeight), "decode source jpeg");
    Expect(ReadRgba(rotatedPath, rotatedPixels, rotatedWidth, rotatedHeight),
           "decode rotated jpeg");
    Expect(sourceWidth == 64 && sourceHeight == 48, "source jpeg size");
    Expect(rotatedWidth == 48 && rotatedHeight == 64, "rotated jpeg size");
    int mismatches = 0;
    for (uint32_t y = 0; y < rotatedHeight; ++y) {
        for (uint32_t x = 0; x < rotatedWidth; ++x) {
            const uint32_t sourceX = y;
            const uint32_t sourceY = 47 - x;
            const size_t sourceOffset =
                (static_cast<size_t>(sourceY) * sourceWidth + sourceX) * 4;
            const size_t rotatedOffset =
                (static_cast<size_t>(y) * rotatedWidth + x) * 4;
            for (int channel = 0; channel < 4; ++channel) {
                const int difference =
                    std::abs(static_cast<int>(sourcePixels[sourceOffset + channel]) -
                             static_cast<int>(rotatedPixels[rotatedOffset + channel]));
                if (difference > 1) {
                    ++mismatches;
                }
            }
        }
    }
    Expect(mismatches == 0, "jpeg lossless pixel equality");

    std::vector<uint8_t> fixedBytes;
    Expect(FixJpegMetadataBytes(rotatedBytes, 48, 64, fixedBytes, error),
           "fix jpeg metadata");
    Expect(WriteWholeFile(fixedPath, fixedBytes.data(), fixedBytes.size(), error),
           "write fixed jpeg");
    std::vector<uint8_t> fixedPixels;
    uint32_t fixedWidth = 0;
    uint32_t fixedHeight = 0;
    Expect(ReadRgba(fixedPath, fixedPixels, fixedWidth, fixedHeight), "decode fixed jpeg");
    Expect(fixedWidth == 48 && fixedHeight == 64, "fixed jpeg size");
    DeleteFileW(sourcePath.c_str());
    DeleteFileW(rotatedPath.c_str());
    DeleteFileW(fixedPath.c_str());
}

void TestWicTransform() {
    using namespace mediapeek;
    const std::wstring sourcePath = TestPath(L"transform-source.png");
    const std::wstring outputPath = TestPath(L"transform-output.png");
    Expect(CreatePng(sourcePath, 64, 64), "create png fixture");
    SourceCaps caps;
    caps.container = SourceContainer::Png;
    caps.bitsPerComponent = 8;
    caps.componentCount = 4;
    caps.hasAlpha = false;
    caps.orientation = 1;
    caps.logicalWidth = 64;
    caps.logicalHeight = 64;
    RgbaBitmap loaded;
    std::wstring error;
    Expect(LoadOrientedRgba(sourcePath, caps, loaded, error), "load png rgba");
    Expect(loaded.width == 64 && loaded.height == 64, "loaded png size");
    if (!loaded.pixels.empty()) {
        Expect(loaded.pixels[0] >= 245 && loaded.pixels[1] <= 5 && loaded.pixels[2] <= 5,
               "loaded png red channel");
    }
    RgbaBitmap scaled;
    scaled = loaded;
    Expect(EncodeRgba(sourcePath, outputPath, scaled, SourceContainer::Png, 0.95, error),
           "encode png rgba");
    std::vector<uint8_t> outputPixels;
    uint32_t outputWidth = 0;
    uint32_t outputHeight = 0;
    Expect(ReadRgba(outputPath, outputPixels, outputWidth, outputHeight), "decode output png");
    Expect(outputWidth == 64 && outputHeight == 64, "output png size");
    if (outputPixels.size() >= 4) {
        Expect(outputPixels[0] >= 245 && outputPixels[1] <= 5 && outputPixels[2] <= 5,
               "output png red channel");
    }
    DeleteFileW(sourcePath.c_str());
    DeleteFileW(outputPath.c_str());
}

void TestJpegReencodeColors() {
    using namespace mediapeek;
    const std::wstring sourcePath = TestPath(L"reencode-source.jpg");
    const std::wstring outputPath = TestPath(L"reencode-output.jpg");
    Expect(CreateColorJpeg(sourcePath, 64, 64), "create color jpeg fixture");
    SourceCaps caps;
    caps.container = SourceContainer::Jpeg;
    caps.bitsPerComponent = 8;
    caps.componentCount = 3;
    caps.orientation = 1;
    caps.logicalWidth = 64;
    caps.logicalHeight = 64;
    RgbaBitmap loaded;
    std::wstring error;
    Expect(LoadOrientedRgba(sourcePath, caps, loaded, error), "load color jpeg");
    RgbaBitmap scaled;
    scaled = loaded;
    Expect(EncodeRgba(sourcePath, outputPath, scaled, SourceContainer::Jpeg, 0.95, error),
           "encode color jpeg");
    Expect(FixJpegMetadataFile(outputPath, 64, 64, error), "fix color jpeg metadata");
    std::vector<uint8_t> pixels;
    uint32_t width = 0;
    uint32_t height = 0;
    Expect(ReadRgba(outputPath, pixels, width, height), "decode color jpeg output");
    Expect(width == 64 && height == 64, "color jpeg output size");
    const auto sample = [&pixels, width](uint32_t x, uint32_t y, int channel) {
        return static_cast<int>(pixels[(static_cast<size_t>(y) * width + x) * 4 + channel]);
    };
    Expect(sample(5, 5, 0) > 235 && sample(5, 5, 1) < 20 && sample(5, 5, 2) < 20,
           "color jpeg red");
    Expect(sample(58, 5, 0) < 20 && sample(58, 5, 1) > 180 && sample(58, 5, 2) < 20,
           "color jpeg green");
    Expect(sample(5, 58, 0) < 20 && sample(5, 58, 1) < 20 && sample(5, 58, 2) > 225,
           "color jpeg blue");
    Expect(sample(58, 58, 0) > 235 && sample(58, 58, 1) > 235 && sample(58, 58, 2) < 20,
           "color jpeg yellow");
    DeleteFileW(sourcePath.c_str());
    DeleteFileW(outputPath.c_str());
}

void TestFileCommit() {
    using namespace mediapeek;
    const std::wstring sourcePath = TestPath(L"commit-source.bin");
    const std::wstring tempPath = TestPath(L"commit-temp.bin");
    const std::string original = "original";
    const std::string replacement = "replacement";
    std::wstring error;
    Expect(WriteWholeFile(sourcePath, reinterpret_cast<const uint8_t*>(original.data()),
                          original.size(), error),
           "write commit source");
    SourceLock lock;
    Expect(lock.Open(sourcePath, error), "open source lock");
    Expect(WriteWholeFile(tempPath, reinterpret_cast<const uint8_t*>(replacement.data()),
                          replacement.size(), error),
           "write commit temp");
    Expect(CommitOverwrite(lock, tempPath, error), "commit overwrite");
    std::vector<uint8_t> content;
    Expect(ReadWholeFile(sourcePath, content, error), "read committed file");
    Expect(std::string(content.begin(), content.end()) == replacement,
           "commit overwrite content");
    DeleteFileW(sourcePath.c_str());
    DeleteFileW(tempPath.c_str());
}

void TestJpegLosslessNonPerfect() {
    using namespace mediapeek;
    const std::wstring oddPath = TestPath(L"lossless-odd.jpg");
    const std::wstring alignedPath = TestPath(L"lossless-aligned.jpg");
    Expect(CreateJpeg(oddPath, 1000, 667), "create odd jpeg fixture");
    std::vector<uint8_t> oddBytes;
    std::wstring error;
    Expect(ReadWholeFile(oddPath, oddBytes, error), "read odd jpeg fixture");
    JpegInspection inspection;
    Expect(InspectJpegBytes(oddBytes, Dihedral::Rotate90, inspection, error),
           "inspect odd jpeg");
    Expect(!inspection.perfect, "odd jpeg rotate not perfect");
    std::vector<uint8_t> output;
    bool perfect = true;
    Expect(TransformJpegBytes(oddBytes, Dihedral::Rotate90, output, perfect, error),
           "transform odd jpeg returns without error");
    Expect(!perfect && output.empty(), "odd jpeg refused lossless transform");

    Expect(CreateJpeg(alignedPath, 96, 64), "create aligned jpeg fixture");
    std::vector<uint8_t> alignedBytes;
    Expect(ReadWholeFile(alignedPath, alignedBytes, error), "read aligned jpeg fixture");
    Expect(InspectJpegBytes(alignedBytes, Dihedral::Rotate90, inspection, error) &&
               inspection.perfect,
           "aligned jpeg rotate perfect");
    DeleteFileW(oddPath.c_str());
    DeleteFileW(alignedPath.c_str());
}

void TestExifMetadataFixer() {
    using namespace mediapeek;
    std::vector<uint8_t> tiff;
    const auto put16 = [&tiff](uint16_t value) {
        tiff.push_back(static_cast<uint8_t>(value & 0xFF));
        tiff.push_back(static_cast<uint8_t>((value >> 8) & 0xFF));
    };
    const auto put32 = [&tiff](uint32_t value) {
        for (int shift = 0; shift < 32; shift += 8) {
            tiff.push_back(static_cast<uint8_t>((value >> shift) & 0xFF));
        }
    };
    tiff.push_back('I');
    tiff.push_back('I');
    put16(42);
    put32(8);
    put16(2);
    put16(0x0112);  // Orientation
    put16(3);
    put32(1);
    put16(6);
    put16(0);
    put16(0x8769);  // Exif 子 IFD 指针
    put16(4);
    put32(1);
    put32(38);
    put32(0);       // IFD0 next
    put16(2);
    put16(0xA002);  // PixelXDimension
    put16(4);
    put32(1);
    put32(1000);
    put16(0xA003);  // PixelYDimension
    put16(4);
    put32(1);
    put32(667);
    put32(0);

    std::vector<uint8_t> jpeg = {0xFF, 0xD8, 0xFF, 0xE1};
    const std::vector<uint8_t> payloadPrefix = {'E', 'x', 'i', 'f', 0, 0};
    const uint16_t segmentLength = static_cast<uint16_t>(payloadPrefix.size() + tiff.size() + 2);
    jpeg.push_back(static_cast<uint8_t>(segmentLength >> 8));
    jpeg.push_back(static_cast<uint8_t>(segmentLength & 0xFF));
    jpeg.insert(jpeg.end(), payloadPrefix.begin(), payloadPrefix.end());
    jpeg.insert(jpeg.end(), tiff.begin(), tiff.end());
    jpeg.push_back(0xFF);
    jpeg.push_back(0xD9);

    std::vector<uint8_t> output;
    std::wstring error;
    Expect(FixJpegMetadataBytes(jpeg, 800, 600, output, error), "fix exif metadata bytes");
    const size_t tiffStart = 12;  // SOI(2) + 标记(2) + 长度(2) + "Exif\0\0"(6)
    const auto read16 = [&output](size_t offset) {
        return static_cast<uint16_t>(output[offset] |
                                     (static_cast<uint16_t>(output[offset + 1]) << 8));
    };
    const auto read32 = [&output](size_t offset) {
        return static_cast<uint32_t>(output[offset]) |
               (static_cast<uint32_t>(output[offset + 1]) << 8) |
               (static_cast<uint32_t>(output[offset + 2]) << 16) |
               (static_cast<uint32_t>(output[offset + 3]) << 24);
    };
    Expect(read32(tiffStart + 4) == 8, "exif ifd0 offset");
    const size_t ifd0 = tiffStart + 8;
    Expect(read16(ifd0) == 2, "exif ifd0 entries");
    Expect(read16(ifd0 + 2) == 0x0112 && read16(ifd0 + 10) == 1, "exif orientation reset");
    Expect(read32(ifd0 + 26) == 0, "exif next ifd cleared");
    const size_t subIfd = tiffStart + 38;
    Expect(read16(subIfd) == 2, "exif sub ifd entries");
    Expect(read16(subIfd + 2) == 0xA002 && read32(subIfd + 10) == 800,
           "exif sub ifd width");
    Expect(read16(subIfd + 14) == 0xA003 && read32(subIfd + 22) == 600,
           "exif sub ifd height");
}

void TestSaveOnWorkerThread() {
    using namespace mediapeek;
    const std::wstring sourcePath = TestPath(L"worker-source.png");
    const std::wstring outputPath = TestPath(L"worker-output.png");
    Expect(CreatePng(sourcePath, 64, 48), "create worker png fixture");
    SaveTask task;
    task.sourcePath = sourcePath;
    task.destinationPath = outputPath;
    task.caps.container = SourceContainer::Png;
    task.caps.bitsPerComponent = 8;
    task.caps.componentCount = 4;
    task.caps.storedWidth = 64;
    task.caps.storedHeight = 48;
    task.caps.logicalWidth = 64;
    task.caps.logicalHeight = 48;
    task.state.cropRight = 0.5f;
    task.state.cropBottom = 0.5f;
    std::atomic<bool> cancelled{false};
    SaveOutcome outcome;
    // 工作线程不预先初始化 COM；ExecuteSaveTask 必须自行初始化，否则 WIC 保存会失败。
    std::thread worker([&outcome, &task, &cancelled] {
        outcome = ExecuteSaveTask(task, cancelled, SaveProgress{});
    });
    worker.join();
    Expect(outcome.ok, "worker thread save ok");
    std::vector<uint8_t> pixels;
    uint32_t width = 0;
    uint32_t height = 0;
    Expect(ReadRgba(outputPath, pixels, width, height) && width == 32 && height == 24,
           "worker thread save size");
    DeleteFileW(sourcePath.c_str());
    DeleteFileW(outputPath.c_str());
}

void TestSaveWithFreeAngle() {
    using namespace mediapeek;
    const std::wstring sourcePath = TestPath(L"angle-source.png");
    const std::wstring outputPath = TestPath(L"angle-output.png");
    Expect(CreatePng(sourcePath, 64, 48), "create angle png fixture");
    SaveTask task;
    task.sourcePath = sourcePath;
    task.destinationPath = outputPath;
    task.caps.container = SourceContainer::Png;
    task.caps.bitsPerComponent = 8;
    task.caps.componentCount = 4;
    task.caps.storedWidth = 64;
    task.caps.storedHeight = 48;
    task.caps.logicalWidth = 64;
    task.caps.logicalHeight = 48;
    task.state.angleDegrees = 30.0;
    task.state.cropLeft = 0.2f;
    task.state.cropTop = 0.2f;
    task.state.cropRight = 0.8f;
    task.state.cropBottom = 0.8f;
    std::atomic<bool> cancelled{false};
    const SaveOutcome outcome = ExecuteSaveTask(task, cancelled, SaveProgress{});
    Expect(outcome.ok, "angle save ok");
    // 保存结果必须与预览共用同一几何：输出尺寸等于裁剪后的画布尺寸。
    const EditGeometry geometry = ComputeEditGeometry(task.state, 64, 48, 64, 48);
    Expect(outcome.width == geometry.outputWidth && outcome.height == geometry.outputHeight,
           "angle save size matches geometry");
    std::vector<uint8_t> pixels;
    uint32_t width = 0;
    uint32_t height = 0;
    Expect(ReadRgba(outputPath, pixels, width, height) && width == geometry.outputWidth &&
               height == geometry.outputHeight,
           "angle output decode size");
    DeleteFileW(sourcePath.c_str());
    DeleteFileW(outputPath.c_str());
}

void TestSaveAsOutputContainer() {
    using namespace mediapeek;
    const std::wstring sourcePath = TestPath(L"saveas-source.jpg");
    const std::wstring outputPath = TestPath(L"saveas-output.png");
    Expect(CreateColorJpeg(sourcePath, 32, 32), "create saveas jpeg fixture");
    SaveTask task;
    task.sourcePath = sourcePath;
    task.destinationPath = outputPath;
    task.caps.container = SourceContainer::Jpeg;
    task.caps.jpegHeaderValid = true;
    task.caps.bitsPerComponent = 8;
    task.caps.componentCount = 3;
    task.caps.storedWidth = 32;
    task.caps.storedHeight = 32;
    task.caps.logicalWidth = 32;
    task.caps.logicalHeight = 32;
    task.caps.orientation = 6;
    task.state.cropRight = 0.5f;
    task.state.cropBottom = 0.5f;
    task.allowLossyJpeg = true;
    std::atomic<bool> cancelled{false};
    const SaveOutcome outcome = ExecuteSaveTask(task, cancelled, SaveProgress{});
    Expect(outcome.ok, "save as png succeeds");
    std::vector<uint8_t> bytes;
    std::wstring error;
    Expect(ReadWholeFile(outputPath, bytes, error), "read save as png");
    Expect(bytes.size() > 8 && bytes[0] == 0x89 && bytes[1] == 'P' && bytes[2] == 'N' &&
               bytes[3] == 'G',
           "save as output is png container");
    uint16_t orientation = 0;
    Expect(ReadOrientationFromFile(outputPath, orientation, error) && orientation == 1,
           "save as png orientation normalized");
    DeleteFileW(sourcePath.c_str());
    DeleteFileW(outputPath.c_str());
}

void TestNavigationCoalescer() {
    NavigationCoalescer coalescer;
    Expect(coalescer.AddWheelDelta(-120) == 1, "coalescer next one");
    Expect(coalescer.TakePendingSteps() == 1, "coalescer take one");
    Expect(coalescer.TakePendingSteps() == 0, "coalescer take clears");
    Expect(coalescer.AddWheelDelta(-360) == 3, "coalescer next three");
    Expect(coalescer.has_pending(), "coalescer pending");
    Expect(coalescer.TakePendingSteps() == 3, "coalescer take three");
    Expect(!coalescer.has_pending(), "coalescer pending cleared");

    Expect(coalescer.AddWheelDelta(-60) == 0, "coalescer partial");
    Expect(coalescer.AddWheelDelta(-60) == 1, "coalescer partial completes");
    Expect(coalescer.TakePendingSteps() == 1, "coalescer partial take");
    Expect(coalescer.AddWheelDelta(120) == -1, "coalescer previous one");
    Expect(coalescer.TakePendingSteps() == -1, "coalescer previous take");

    coalescer.AddWheelDelta(-60);
    Expect(coalescer.AddWheelDelta(60) == 0, "coalescer direction reset");
    Expect(coalescer.TakePendingSteps() == 0, "coalescer direction reset pending");

    coalescer.AddWheelDelta(-240);
    coalescer.Clear();
    Expect(coalescer.TakePendingSteps() == 0, "coalescer clear");

    NavigationCoalescer burst;
    for (int index = 0; index < 12; ++index) {
        Expect(burst.AddWheelDelta(-120) == 1, "coalescer burst step");
    }
    Expect(burst.TakePendingSteps() == 12, "coalescer burst final steps");
}

void TestVideoEditStateGeometry() {
    using namespace mediapeek;
    const PixelCrop full =
        SnapCropToEvenPixels(VideoCropRect{0.0f, 0.0f, 1.0f, 1.0f}, 1921, 1081);
    Expect(full.x == 0 && full.y == 0 && full.width == 1920 && full.height == 1080,
           "video full crop even");

    const PixelCrop interior =
        SnapCropToEvenPixels(VideoCropRect{0.1f, 0.1f, 0.5f, 0.5f}, 1000, 800);
    Expect(interior.x == 100 && interior.y == 80, "video interior crop origin");
    Expect(interior.width == 400 && interior.height == 320, "video interior crop size");

    const PixelCrop tiny =
        SnapCropToEvenPixels(VideoCropRect{0.9f, 0.9f, 0.91f, 0.91f}, 100, 100);
    Expect(tiny.width >= 16 && tiny.height >= 16, "video crop minimum size");
    Expect(tiny.x + tiny.width <= 100 && tiny.y + tiny.height <= 100,
           "video crop stays inside");

    VideoEditState state;
    state.hasTrim = true;
    state.trimIn = 1.0;
    state.trimOut = 5.0;
    const VideoEditGeometry geometry =
        ComputeVideoEditGeometry(state, 1920, 1080, 10.0, 30.0);
    Expect(geometry.outputWidth == 1920 && geometry.outputHeight == 1080,
           "video trim output size");
    ExpectNear(static_cast<float>(geometry.outputDuration), 4.0f, 0.001f,
               "video trim output duration");

    std::wstring error;
    Expect(ValidateTrimRange(1.0, 5.0, 10.0, 30.0, error), "video trim range valid");
    Expect(!ValidateTrimRange(5.0, 5.0, 10.0, 30.0, error), "video trim zero length");
    Expect(!ValidateTrimRange(0.0, 0.05, 10.0, 30.0, error), "video trim too short");
    Expect(!ValidateTrimRange(0.0, 11.0, 10.0, 30.0, error), "video trim beyond duration");
    Expect(!ValidateTrimRange(-0.5, 5.0, 10.0, 30.0, error), "video trim negative in");

    VideoEditState identity;
    Expect(VideoEditStateIsIdentity(identity, 10.0), "video edit identity");
    identity.hasTrim = true;
    identity.trimIn = 0.0;
    identity.trimOut = 10.0;
    Expect(VideoEditStateIsIdentity(identity, 10.0), "video trim full identity");
    identity.trimOut = 9.0;
    Expect(!VideoEditStateIsIdentity(identity, 10.0), "video trim non identity");
}

void TestVideoExportPlan() {
    using namespace mediapeek;
    const std::wstring sourcePath = TestPath(L"video-plan-source.mp4");
    const std::wstring targetPath = TestPath(L"video-plan-target.mp4");
    const auto writeFixture = [](const std::wstring& path) {
        HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            return false;
        }
        const char data[4] = {0, 0, 0, 0};
        DWORD written = 0;
        const BOOL ok = WriteFile(file, data, sizeof(data), &written, nullptr);
        CloseHandle(file);
        return ok != FALSE && written == sizeof(data);
    };
    Expect(writeFixture(sourcePath) && writeFixture(targetPath),
           "create video plan fixtures");

    VideoProbeInfo probe;
    probe.readable = true;
    probe.editable = true;
    probe.duration = 10.0;
    probe.displayWidth = 1920;
    probe.displayHeight = 1080;
    probe.averageFrameRate = 30.0;
    probe.videoStreams = 1;
    probe.audioStreams = 1;
    probe.audioChannels = 2;
    probe.videoCodec = "h264";
    probe.audioCodec = "aac";
    probe.sourceVideoBitrate = 8'000'000;

    VideoEditState state;
    state.hasTrim = true;
    state.trimIn = 1.0;
    state.trimOut = 5.0;

    bool same = false;
    std::wstring error;
    Expect(SameFileIdentity(sourcePath, sourcePath, same, error) && same,
           "video same identity");
    Expect(SameFileIdentity(sourcePath, targetPath, same, error) && !same,
           "video different identity");
    Expect(EnsureOverwriteSupported(sourcePath, error), "video overwrite supported");

    SetFileAttributesW(sourcePath.c_str(), FILE_ATTRIBUTE_READONLY);
    Expect(!EnsureOverwriteSupported(sourcePath, error), "video overwrite readonly rejected");
    SetFileAttributesW(sourcePath.c_str(), FILE_ATTRIBUTE_NORMAL);

    Expect(EnsureDiskSpace(g_testDirectory, 0, error), "video disk space zero");
    Expect(!EnsureDiskSpace(g_testDirectory, 1ull << 60, error),
           "video disk space insufficient");
    Expect(EstimateVideoExportBytes(probe, state) > 0, "video export estimate positive");

    VideoExportRequest request;
    Expect(BuildVideoExportRequest(sourcePath, targetPath, probe, state, request, error),
           "video build request");
    Expect(!request.overwrite && request.sourcePath == sourcePath &&
               request.targetPath == targetPath,
           "video build request fields");
    Expect(BuildVideoExportRequest(sourcePath, sourcePath, probe, state, request, error) &&
               request.overwrite,
           "video build overwrite request");

    const VideoEditState identityState;
    Expect(!BuildVideoExportRequest(sourcePath, targetPath, probe, identityState, request,
                                    error),
           "video reject identity");
    probe.editable = false;
    Expect(!BuildVideoExportRequest(sourcePath, targetPath, probe, state, request, error),
           "video reject non editable");

    DeleteFileW(sourcePath.c_str());
    DeleteFileW(targetPath.c_str());
}

void TestInteractionPolicy() {
    using namespace mediapeek::interaction;
    Expect(kHoverHintDelayMs == 1000, "interaction hint delay");
    Expect(kWheelSettleMs == 120, "interaction wheel settle");
    Expect(kEditTransitionMs == 260, "interaction edit transition");
    Expect(kVideoBarIdleMs == 3000, "interaction video bar idle");
    Expect(kToastHoldMs == 2000 && kToastFadeInMs == 160 && kToastFadeOutMs == 220,
           "interaction toast timing");
    Expect(kCounterHoldMs == 1000 && kCounterFadeOutMs == 200, "interaction counter timing");
    Expect(IsActionable(State::Default) && IsActionable(State::Hover) &&
               IsActionable(State::Pressed) && IsActionable(State::Selected) &&
               IsActionable(State::Dragging),
           "interaction actionable states");
    Expect(!IsActionable(State::Disabled) && !IsActionable(State::Busy),
           "interaction blocked states");
    Expect(ResolveEsc(true, false, false, false) == EscAction::CloseLayer,
           "interaction esc closes layer");
    Expect(ResolveEsc(false, true, false, false) == EscAction::CancelDrag,
           "interaction esc cancels drag");
    Expect(ResolveEsc(false, false, true, false) == EscAction::ExitFullscreen,
           "interaction esc exits fullscreen");
    Expect(ResolveEsc(false, false, false, false) == EscAction::CloseWindow,
           "interaction esc closes window");
    Expect(ResolveEsc(false, false, true, true) == EscAction::Consumed,
           "interaction esc locked consumes");
    Expect(ResolveEsc(false, false, false, true) == EscAction::Consumed,
           "interaction esc busy consumes");
}

}  // namespace

void TestBackgroundServiceShutdown() {
    mediapeek::ImageLoader loader(nullptr, WM_APP + 40);
    Expect(loader.Shutdown(), "image loader bounded shutdown");
    Expect(!loader.abandoned(), "image loader joined");

    mediapeek::FolderIndex index(nullptr, WM_APP + 41);
    Expect(index.Shutdown(), "folder index bounded shutdown");
    Expect(!index.abandoned(), "folder index joined");

    mediapeek::FolderIndex cleared(nullptr, WM_APP + 42);
    cleared.Reset();
    Expect(cleared.IsLoading(), "folder index reset loading");
    Expect(cleared.VisibleCount() == 0, "folder index reset visible count");
    Expect(cleared.Shutdown(), "folder index reset shutdown");
}

int RunAssociationTests();
int RunAudioTagTests(const std::wstring& directory);
int RunAudioQueueTests();
int RunAudioLayoutTests();
int RunAudioSessionTests();
int RunAudioScanTests(const std::wstring& directory);
int RunSmoothScrollTests();

int main() {
    wchar_t tempPath[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tempPath);
    g_testDirectory = std::wstring(tempPath) + L"MediaPeekTests-" +
                      std::to_wstring(GetCurrentProcessId());
    CreateDirectoryW(g_testDirectory.c_str(), nullptr);
    const HRESULT comResult = CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    TestPathUtils();
    TestMediaListLoadingState();
    TestMediaListMissingTarget();
    TestMediaListNavigationAndDelete();
    TestMediaListMultiStepNavigation();
    TestMediaListRollback();
    TestMediaListClear();
    TestMediaListPendingAcrossRescan();
    TestVideoSeekRatio();
    TestVideoSwitchGate();
    TestVideoSeekState();
    TestVideoBarHitTest();
    TestNavigationCoalescer();
    TestMediaContextMenu();
    TestPropertyPanelLayout();
    TestChromeLayout();
    TestWindowText();
    TestViewStateFit();
    TestViewStateZoomAnchor();
    TestViewStateRotation();
    TestCropGeometry();
    TestD2DMatrixOrder();
    TestEditOverlayLayout();
    TestVideoCanvasFrameGeometry();
    TestEditToolbarAvailability();
    TestEditGeometry();
    TestDihedralComposition();
    TestJpegLossless();
    TestJpegLosslessNonPerfect();
    TestExifMetadataFixer();
    TestSaveOnWorkerThread();
    TestSaveWithFreeAngle();
    TestSaveAsOutputContainer();
    TestWicTransform();
    TestJpegReencodeColors();
    TestFileCommit();
    TestInteractionPolicy();
    TestBackgroundServiceShutdown();
    TestVideoEditStateGeometry();
    TestVideoExportPlan();
    failures += RunAssociationTests();
    failures += RunAudioTagTests(g_testDirectory);
    failures += RunAudioQueueTests();
    failures += RunAudioLayoutTests();
    failures += RunAudioSessionTests();
    failures += RunAudioScanTests(g_testDirectory);
    failures += RunSmoothScrollTests();

    if (SUCCEEDED(comResult)) {
        CoUninitialize();
    }
    RemoveDirectoryW(g_testDirectory.c_str());
    if (failures == 0) {
        std::printf("All tests passed\n");
        return 0;
    }
    std::printf("%d test(s) failed\n", failures);
    return 1;
}

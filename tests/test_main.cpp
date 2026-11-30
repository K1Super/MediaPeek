#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "media/media_list.h"
#include "platform/path_utils.h"
#include "ui/ui_theme.h"
#include "ui/video_input.h"
#include "ui/video_layout.h"
#include "ui/view_state.h"
#include "ui/window_text.h"

namespace {

int failures = 0;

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
    using mediapeek::ComputeVideoSeekRatio;
    const uint32_t width = 1000;
    const float dpi = 1.0f;
    const float left = mediapeek::kVideoSeekLeftDip;
    const float right = static_cast<float>(width) - mediapeek::kVideoSeekRightPaddingDip;
    Expect(std::abs(ComputeVideoSeekRatio(left, width, dpi) - 0.0) < 0.0001,
           "video seek ratio left");
    Expect(std::abs(ComputeVideoSeekRatio((left + right) * 0.5f, width, dpi) - 0.5) < 0.001,
           "video seek ratio middle");
    Expect(std::abs(ComputeVideoSeekRatio(right, width, dpi) - 1.0) < 0.0001,
           "video seek ratio right");
    Expect(std::abs(ComputeVideoSeekRatio(0.0f, width, dpi) - 0.0) < 0.0001,
           "video seek ratio clamped low");
    Expect(std::abs(ComputeVideoSeekRatio(2000.0f, width, dpi) - 1.0) < 0.0001,
           "video seek ratio clamped high");
    Expect(std::abs(ComputeVideoSeekRatio(500.0f, 200, dpi)) < 0.0001,
           "video seek ratio narrow width");
}

void TestVideoBarHitTest() {
    using mediapeek::HitTestVideoBar;
    using mediapeek::IsOverVideoContent;
    using mediapeek::VideoBarHit;
    constexpr uint32_t width = 1000;
    constexpr uint32_t height = 800;
    constexpr float dpi = 1.0f;
    Expect(HitTestVideoBar(20, 780, width, height, dpi) == VideoBarHit::PlayButton,
           "video hit play button");
    Expect(HitTestVideoBar(120, 780, width, height, dpi) == VideoBarHit::None,
           "video hit time zone");
    Expect(HitTestVideoBar(400, 780, width, height, dpi) == VideoBarHit::SeekBar,
           "video hit seek bar");
    Expect(HitTestVideoBar(400, 700, width, height, dpi) == VideoBarHit::None,
           "video hit content area");
    Expect(HitTestVideoBar(990, 780, width, height, dpi) == VideoBarHit::None,
           "video hit bar padding");
    Expect(IsOverVideoContent(700, height, dpi), "video content area");
    Expect(!IsOverVideoContent(780, height, dpi), "video bar area");
    Expect(HitTestVideoBar(40, 780, width, height, 2.0f) == VideoBarHit::PlayButton,
           "video hit play button at 2x dpi");
}

void TestWindowText() {
    using mediapeek::BuildMetaText;
    using mediapeek::BuildWindowTitle;
    Expect(BuildWindowTitle(L"") == L"MediaPeek", "window title empty");
    Expect(BuildWindowTitle(L"C:\\photos\\a.png") == L"MediaPeek    a.png",
           "window title file");
    Expect(BuildMetaText(true, 2, 5, false, true, 1.25f) == L"2 / 5    125%",
           "meta image zoom");
    Expect(BuildMetaText(true, 3, 8, true, false, 2.0f) == L"3 / 8", "meta video");
    Expect(BuildMetaText(false, 0, 0, false, true, 0.66f) == L"66%", "meta no index");
    Expect(BuildMetaText(false, 0, 0, false, false, 1.0f).empty(), "meta empty");
}

void TestChromeLayout() {
    using mediapeek::ChromeButton;
    using mediapeek::ComputeChromeLayout;
    using mediapeek::HitTestChromeButton;
    const mediapeek::ChromeLayout layout = ComputeChromeLayout(1100.0f, 760.0f, 1.0f);
    ExpectNear(layout.titleBar.bottom, 56.0f, 0.001f, "chrome title bar height");
    ExpectNear(layout.closeButton.left, 1054.0f, 0.001f, "chrome close left");
    ExpectNear(layout.maximizeButton.left, 1008.0f, 0.001f, "chrome maximize left");
    ExpectNear(layout.minimizeButton.left, 962.0f, 0.001f, "chrome minimize left");
    Expect(HitTestChromeButton(layout, 1077.0f, 28.0f) == ChromeButton::Close,
           "chrome close hit");
    Expect(HitTestChromeButton(layout, 1031.0f, 28.0f) == ChromeButton::Maximize,
           "chrome maximize hit");
    Expect(HitTestChromeButton(layout, 985.0f, 28.0f) == ChromeButton::Minimize,
           "chrome minimize hit");
    Expect(HitTestChromeButton(layout, 933.0f, 28.0f) == ChromeButton::Delete,
           "chrome delete hit");
    Expect(HitTestChromeButton(layout, 600.0f, 28.0f) == ChromeButton::None,
           "chrome caption area");
    Expect(HitTestChromeButton(layout, 600.0f, 100.0f) == ChromeButton::None,
           "chrome content area");
    const mediapeek::ChromeLayout scaled = ComputeChromeLayout(2200.0f, 1520.0f, 2.0f);
    Expect(HitTestChromeButton(scaled, 1866.0f, 56.0f) == ChromeButton::Delete,
           "chrome delete hit at 2x dpi");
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

}  // namespace

int main() {
    TestPathUtils();
    TestMediaListLoadingState();
    TestMediaListMissingTarget();
    TestMediaListNavigationAndDelete();
    TestMediaListRollback();
    TestMediaListPendingAcrossRescan();
    TestVideoSeekRatio();
    TestVideoBarHitTest();
    TestChromeLayout();
    TestWindowText();
    TestViewStateFit();
    TestViewStateZoomAnchor();
    TestViewStateRotation();
    if (failures == 0) {
        std::printf("All tests passed\n");
        return 0;
    }
    std::printf("%d test(s) failed\n", failures);
    return 1;
}

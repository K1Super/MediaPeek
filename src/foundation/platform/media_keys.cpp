#include "foundation/platform/media_keys.h"

#include <SystemMediaTransportControlsInterop.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.h>
#include <winrt/base.h>

#include <algorithm>

namespace mediapeek {

struct SystemMediaControls::Impl {
    HWND window = nullptr;
    UINT buttonMessage = 0;
    bool available = false;
    winrt::Windows::Media::SystemMediaTransportControls controls{nullptr};
    winrt::event_token buttonToken{};
    bool hasButtonToken = false;
};

namespace {

int64_t SecondsToTicks(double seconds) {
    if (seconds < 0.0) {
        return 0;
    }
    const double ticks = seconds * 10000000.0;
    return static_cast<int64_t>(std::min(ticks, 9.0e15));
}

MediaKeyCommand MapButton(winrt::Windows::Media::SystemMediaTransportControlsButton button) {
    using Button = winrt::Windows::Media::SystemMediaTransportControlsButton;
    switch (button) {
        case Button::Play:
            return MediaKeyCommand::Play;
        case Button::Pause:
            return MediaKeyCommand::Pause;
        case Button::Next:
            return MediaKeyCommand::Next;
        case Button::Previous:
            return MediaKeyCommand::Previous;
        case Button::Stop:
            return MediaKeyCommand::Stop;
        default:
            return MediaKeyCommand::None;
    }
}

}  // namespace

SystemMediaControls::SystemMediaControls() : impl_(std::make_unique<Impl>()) {}

SystemMediaControls::~SystemMediaControls() { Shutdown(); }

bool SystemMediaControls::Initialize(HWND window, UINT buttonMessage) {
    Shutdown();
    if (window == nullptr) {
        return false;
    }
    try {
        auto interop = winrt::get_activation_factory<
            winrt::Windows::Media::SystemMediaTransportControls,
            ISystemMediaTransportControlsInterop>();
        if (!interop) {
            return false;
        }
        winrt::Windows::Media::SystemMediaTransportControls controls{nullptr};
        winrt::check_hresult(interop->GetForWindow(
            window, winrt::guid_of<winrt::Windows::Media::SystemMediaTransportControls>(),
            winrt::put_abi(controls)));
        if (!controls) {
            return false;
        }
        impl_->window = window;
        impl_->buttonMessage = buttonMessage;
        impl_->controls = controls;
        impl_->controls.IsEnabled(false);
        impl_->controls.IsPlayEnabled(true);
        impl_->controls.IsPauseEnabled(true);
        impl_->controls.IsStopEnabled(true);
        impl_->controls.IsNextEnabled(true);
        impl_->controls.IsPreviousEnabled(true);
        impl_->buttonToken = impl_->controls.ButtonPressed(
            [window, buttonMessage](
                winrt::Windows::Media::SystemMediaTransportControls const&,
                winrt::Windows::Media::SystemMediaTransportControlsButtonPressedEventArgs const&
                    args) {
                const MediaKeyCommand command = MapButton(args.Button());
                if (command != MediaKeyCommand::None) {
                    PostMessageW(window, buttonMessage, static_cast<WPARAM>(command), 0);
                }
            });
        impl_->hasButtonToken = true;
        impl_->available = true;
        return true;
    } catch (...) {
        Shutdown();
        return false;
    }
}

void SystemMediaControls::Shutdown() {
    if (!impl_) {
        return;
    }
    if (impl_->available && impl_->controls) {
        try {
            if (impl_->hasButtonToken) {
                impl_->controls.ButtonPressed(impl_->buttonToken);
            }
            impl_->controls.IsEnabled(false);
        } catch (...) {
        }
    }
    impl_->hasButtonToken = false;
    impl_->available = false;
    impl_->controls = nullptr;
    impl_->window = nullptr;
    impl_->buttonMessage = 0;
}

bool SystemMediaControls::available() const { return impl_ && impl_->available; }

void SystemMediaControls::Update(const std::wstring& title, const std::wstring& artist,
                                 const std::wstring& album, double durationSeconds,
                                 double positionSeconds, bool playing, bool paused) {
    if (!available()) {
        return;
    }
    try {
        auto updater = impl_->controls.DisplayUpdater();
        updater.Type(winrt::Windows::Media::MediaPlaybackType::Music);
        auto music = updater.MusicProperties();
        music.Title(title);
        music.Artist(artist);
        music.AlbumTitle(album);
        updater.Update();

        winrt::Windows::Media::SystemMediaTransportControlsTimelineProperties timeline;
        const winrt::Windows::Foundation::TimeSpan start{0};
        const int64_t durationTicks = SecondsToTicks(durationSeconds);
        const int64_t positionTicks =
            std::min(SecondsToTicks(positionSeconds), durationTicks);
        const winrt::Windows::Foundation::TimeSpan duration{durationTicks};
        const winrt::Windows::Foundation::TimeSpan position{positionTicks};
        timeline.StartTime(start);
        timeline.MinSeekTime(start);
        timeline.EndTime(duration);
        timeline.MaxSeekTime(duration);
        timeline.Position(position);
        impl_->controls.UpdateTimelineProperties(timeline);
        impl_->controls.PlaybackStatus(
            playing ? winrt::Windows::Media::MediaPlaybackStatus::Playing
                    : (paused ? winrt::Windows::Media::MediaPlaybackStatus::Paused
                              : winrt::Windows::Media::MediaPlaybackStatus::Stopped));
        impl_->controls.IsEnabled(true);
    } catch (...) {
        Shutdown();
    }
}

void SystemMediaControls::Clear() {
    if (!available()) {
        return;
    }
    try {
        impl_->controls.IsEnabled(false);
        impl_->controls.DisplayUpdater().ClearAll();
    } catch (...) {
        Shutdown();
    }
}

}  // namespace mediapeek

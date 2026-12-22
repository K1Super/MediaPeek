#include <windows.h>

#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "domain/audio/audio_scan.h"
#include "foundation/messages/app_messages.h"
#include "audio_fixture_builder.h"

namespace {

int failures = 0;

void Check(bool condition, const char* message) {
    if (!condition) {
        std::printf("FAILED: %s\n", message);
        ++failures;
    }
}

bool WriteBytes(const std::wstring& path, const std::vector<uint8_t>& bytes) {
    HANDLE handle = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        return false;
    }
    DWORD written = 0;
    const bool ok = bytes.empty() ||
                    (WriteFile(handle, bytes.data(), static_cast<DWORD>(bytes.size()),
                               &written, nullptr) != FALSE &&
                     written == bytes.size());
    CloseHandle(handle);
    return ok;
}

struct ScanCapture {
    bool gotBatch = false;
    uint64_t batchGeneration = 0;
    std::wstring batchDirectory;
    std::wstring batchTarget;
    std::vector<std::wstring> batchPaths;
    bool gotTags = false;
    uint64_t tagGeneration = 0;
    bool tagPathPresent = false;
    bool done = false;
    uint64_t doneGeneration = 0;
};

void DrainMessage(MSG& message, ScanCapture& capture, uint64_t generation) {
    if (message.message == mediapeek::WM_APP_AUDIO_SCAN_BATCH) {
        std::unique_ptr<mediapeek::AudioScanBatch> batch(
            reinterpret_cast<mediapeek::AudioScanBatch*>(message.lParam));
        if (batch && batch->generation == generation) {
            capture.gotBatch = true;
            capture.batchGeneration = batch->generation;
            capture.batchDirectory = batch->directory;
            capture.batchTarget = batch->targetPath;
            capture.batchPaths.clear();
            for (const mediapeek::AudioTrackInfo& track : batch->tracks) {
                capture.batchPaths.push_back(track.path);
            }
        }
        return;
    }
    if (message.message == mediapeek::WM_APP_AUDIO_TAGS_BATCH) {
        std::unique_ptr<mediapeek::AudioTagBatch> batch(
            reinterpret_cast<mediapeek::AudioTagBatch*>(message.lParam));
        if (batch && batch->generation == generation) {
            capture.gotTags = true;
            capture.tagGeneration = batch->generation;
            for (const mediapeek::AudioTagUpdate& update : batch->updates) {
                capture.tagPathPresent = capture.tagPathPresent || !update.path.empty();
            }
        }
        return;
    }
    if (message.message == mediapeek::WM_APP_AUDIO_SCAN_DONE) {
        std::unique_ptr<mediapeek::AudioScanDone> done(
            reinterpret_cast<mediapeek::AudioScanDone*>(message.lParam));
        if (done && done->generation == generation) {
            capture.done = true;
            capture.doneGeneration = done->generation;
        }
    }
}

void PumpUntilDone(HWND window, ScanCapture& capture, uint64_t generation,
                   DWORD timeoutMs) {
    const ULONGLONG deadline = GetTickCount64() + timeoutMs;
    while (!capture.done && GetTickCount64() < deadline) {
        MSG message{};
        while (PeekMessageW(&message, window, 0, 0, PM_REMOVE)) {
            DrainMessage(message, capture, generation);
        }
        if (!capture.done) {
            Sleep(2);
        }
    }
    // 回收超时后仍可能到达的消息，避免堆对象泄漏。
    MSG message{};
    while (PeekMessageW(&message, window, 0, 0, PM_REMOVE)) {
        DrainMessage(message, capture, generation);
    }
}

std::wstring Join(const std::wstring& directory, const wchar_t* name) {
    return directory + L"\\" + name;
}

}  // namespace

int RunAudioScanTests(const std::wstring& directory) {
    const std::wstring dirA = Join(directory, L"audio_scan_a");
    const std::wstring dirB = Join(directory, L"audio_scan_b");
    CreateDirectoryW(dirA.c_str(), nullptr);
    CreateDirectoryW(dirB.c_str(), nullptr);

    const std::wstring fileA = Join(dirA, L"a.flac");
    const std::wstring fileB = Join(dirA, L"b.flac");
    const std::wstring fileC = Join(dirB, L"c.mp3");
    const auto flacA = audio_fixture::BuildFlac(
        44100, 2, 16, 88200, {{"TITLE", "First"}, {"ARTIST", "Tester"}}, {});
    const auto flacB = audio_fixture::BuildFlac(
        44100, 2, 16, 44100, {{"TITLE", "Second"}}, {});
    Check(WriteBytes(fileA, flacA) && WriteBytes(fileB, flacB) &&
              WriteBytes(fileC, std::vector<uint8_t>{'I', 'D', '3', 0}),
          "audio scan fixtures written");

    HWND window = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
                                  GetModuleHandleW(nullptr), nullptr);
    Check(window != nullptr, "audio scan test window created");
    if (window == nullptr) {
        DeleteFileW(fileA.c_str());
        DeleteFileW(fileB.c_str());
        DeleteFileW(fileC.c_str());
        RemoveDirectoryW(dirA.c_str());
        RemoveDirectoryW(dirB.c_str());
        return failures;
    }

    {
        mediapeek::AudioScan scanner(window);
        ScanCapture first;
        scanner.Request(dirA, L"", 1);
        PumpUntilDone(window, first, 1, 5000);
        Check(first.gotBatch && first.batchGeneration == 1,
              "audio scan accepts first generation batch");
        Check(first.batchDirectory == dirA, "audio scan first batch directory");
        Check(first.batchPaths.size() == 2 && first.batchPaths[0] == fileA &&
                  first.batchPaths[1] == fileB,
              "audio scan first batch logical order");
        Check(first.gotTags && first.tagGeneration == 1 && first.tagPathPresent,
              "audio scan first generation tags carry path identity");
        Check(first.done && first.doneGeneration == 1,
              "audio scan first generation completes");

        ScanCapture second;
        scanner.Request(dirB, fileC, 2);
        PumpUntilDone(window, second, 2, 5000);
        Check(second.gotBatch && second.batchGeneration == 2,
              "audio scan accepts subsequent generation batch");
        Check(second.batchDirectory == dirB && second.batchTarget == fileC,
              "audio scan second batch directory and target");
        Check(second.batchPaths.size() == 1 && second.batchPaths[0] == fileC,
              "audio scan second batch paths");
        Check(second.done && second.doneGeneration == 2,
              "audio scan second generation completes");
        Check(scanner.Shutdown(), "audio scan bounded shutdown");
    }

    DestroyWindow(window);
    DeleteFileW(fileA.c_str());
    DeleteFileW(fileB.c_str());
    DeleteFileW(fileC.c_str());
    RemoveDirectoryW(dirA.c_str());
    RemoveDirectoryW(dirB.c_str());

    if (failures == 0) {
        std::printf("Audio scan tests passed\n");
    }
    return failures;
}

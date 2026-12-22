#include <windows.h>
#include <objbase.h>

#include <cstdio>
#include <string>

#include "foundation/diagnostics/perf.h"
#include "domain/image/wic_decoder.h"

int wmain(int argc, wchar_t** argv) {
    if (argc < 2) {
        std::wprintf(L"usage: MediaPeekBench <image-path> [iterations]\n");
        return 2;
    }
    const std::wstring path = argv[1];
    int iterations = argc >= 3 ? _wtoi(argv[2]) : 5;
    if (iterations <= 0) {
        iterations = 1;
    }

    const HRESULT comResult = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(comResult)) {
        std::wprintf(L"COM initialization failed: 0x%08X\n",
                     static_cast<unsigned int>(comResult));
        return 1;
    }

    int result = 0;
    for (int index = 0; index < iterations; ++index) {
        mediapeek::Stopwatch stopwatch;
        mediapeek::ImageData image;
        std::wstring error;
        if (!mediapeek::DecodeImageWithWic(path, image, error)) {
            std::wprintf(L"decode failed: %s\n", error.c_str());
            result = 1;
            break;
        }
        const double totalMs = stopwatch.ElapsedMs();
        std::wprintf(
            L"iteration=%d decode_ms=%.2f total_ms=%.2f width=%u height=%u orientation=%u bytes=%zu\n",
            index + 1, image.decodeMs, totalMs, image.width, image.height,
            image.sourceOrientation, image.pixels.size());
    }

    CoUninitialize();
    return result;
}

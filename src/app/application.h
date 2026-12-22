#pragma once

#include <windows.h>

#include <memory>
#include <string>
#include <vector>

#include "app/single_instance.h"
#include "ui/shell/main_window.h"

namespace mediapeek {

class Application {
public:
    int Run(HINSTANCE instance, const std::vector<std::wstring>& arguments);

private:
    SingleInstance singleInstance_;
    std::unique_ptr<MainWindow> window_;
};

}  // namespace mediapeek

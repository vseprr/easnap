#pragma once

#include <windows.h>

#include <functional>
#include <optional>
#include <string>

#include "platform/image_output.h"

namespace easnap::app {
struct AppSettings;
} // namespace easnap::app

namespace easnap::ui {

/// The image Save dialog's text in the active language.
[[nodiscard]] platform::SaveImageDialogText SaveImageDialogLabels();
/// Where a finished image is saved.
struct ImageSaveDestination {
    std::wstring path;
    /// Straight into the screenshots folder, without the dialog.
    bool quick{false};
};
/// Where to save a finished image as Settings ask: a new name in the
/// screenshots folder with quick save, otherwise the place chosen in the Save
/// dialog; nothing when the dialog was cancelled. `allow_quick` false always
/// asks: after a quick save that failed, the dialog offers every other place.
/// `before_dialog` runs just before the dialog opens, for windows that must
/// not cover it. Without settings the dialog opens in its own folder. The
/// file is written afterwards, on a worker (platform/image_export.h).
[[nodiscard]] std::optional<ImageSaveDestination> ChooseImageDestination(
    HWND owner, const app::AppSettings* settings, bool allow_quick, const std::function<void()>& before_dialog = {});
/// A save to `destination` succeeded: the folder chosen in the dialog is
/// where the next dialog opens.
void RecordImageSaved(app::AppSettings* settings, const ImageSaveDestination& destination);

} // namespace easnap::ui

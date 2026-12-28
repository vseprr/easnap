#include "ui/image_destination.h"

#include "app/app_settings.h"
#include "platform/files.h"
#include "strings/strings.h"

namespace easnap::ui {
platform::SaveImageDialogText SaveImageDialogLabels() {
    return {strings::Get(IDS_SHELL_SAVE_IMAGE_TITLE), strings::Get(IDS_SHELL_FILE_TYPE_PNG), strings::Get(IDS_SHELL_FILE_TYPE_JPEG)};
}
std::optional<ImageSaveDestination> ChooseImageDestination(HWND owner, const app::AppSettings* settings,
                                                           bool allow_quick,
                                                           const std::function<void()>& before_dialog) {
    const std::wstring suggested = platform::TimestampedFileName(L"Easnap", L"png");
    // Quick save: straight into the chosen folder. If that folder is gone, or
    // the file cannot be written there, the dialog offers every other place.
    if (allow_quick && settings != nullptr && settings->quick_save_images && !settings->image_folder.empty()) {
        std::wstring quick = platform::UniqueFilePath(settings->image_folder, suggested);
        if (!quick.empty()) { return ImageSaveDestination{std::move(quick), true}; }
    }
    const std::wstring initial = settings != nullptr ? settings->ImageStartDirectory() : std::wstring();
    if (before_dialog) { before_dialog(); }
    auto chosen = platform::ShowSaveImageDialog(owner, suggested, initial, SaveImageDialogLabels());
    if (!chosen) { return std::nullopt; }
    return ImageSaveDestination{std::move(*chosen), false};
}
void RecordImageSaved(app::AppSettings* settings, const ImageSaveDestination& destination) {
    if (settings != nullptr && !destination.quick) {
        settings->last_image_directory = platform::DirectoryOf(destination.path);
    }
}
} // namespace easnap::ui

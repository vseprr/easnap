# ---------------------------------------------------------------------------
# easnap-desktop : the notification-area capture application (Win32, C++20)
# ---------------------------------------------------------------------------

configure_file(resources/easnap_version.h.in generated/easnap_version.h @ONLY)
configure_file(resources/portable-readme.txt.in generated/README.txt @ONLY)
target_include_directories(easnap_project_options INTERFACE
    "${CMAKE_CURRENT_BINARY_DIR}/generated")

# Localized text: the string tables and their accessor. An interface library,
# so the application and every test that creates production windows compile
# the same resource script and read the same tables.
add_library(easnap_strings INTERFACE)
target_sources(easnap_strings INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/strings.rc"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/strings/strings.cpp")
target_include_directories(easnap_strings INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources")

# The shared controls and window helpers of ui/. One list, so the application
# and every test that creates production windows compile the same files; the
# paths are absolute because tests/CMakeLists.txt reads it too.
set(EASNAP_CONTROL_SOURCES
    src/ui/animation.h
    src/ui/animation.cpp
    src/ui/buttons.h
    src/ui/buttons.cpp
    src/ui/capture_exclusion.h
    src/ui/capture_exclusion.cpp
    src/ui/form_controls.h
    src/ui/form_controls.cpp
    src/ui/image_destination.h
    src/ui/image_destination.cpp
    src/ui/native_window.h
    src/ui/native_window.cpp
    src/ui/pointer.h
    src/ui/pointer.cpp
    src/ui/popup_menu.h
    src/ui/popup_menu.cpp
    src/ui/tooltip.h
    src/ui/tooltip.cpp)
list(TRANSFORM EASNAP_CONTROL_SOURCES PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/")

# The screenshot editor, compiled by the application and by every test that
# opens it. A source list for the same reason.
set(EASNAP_EDITOR_SOURCES
    src/editor/annotation_document.h
    src/editor/annotation_document.cpp
    src/editor/annotation_gesture.h
    src/editor/annotation_gesture.cpp
    src/editor/annotation_renderer.h
    src/editor/annotation_renderer.cpp
    src/editor/annotation_tools.h
    src/editor/annotation_palette.h
    src/editor/screenshot_editor.h
    src/editor/screenshot_editor.cpp
    src/editor/screenshot_editor_input.cpp
    src/editor/toolbar_item.h
    src/editor/toolbar_item.cpp
    src/editor/editor_toolbar.h
    src/editor/editor_toolbar.cpp
    src/editor/editor_context_panel.h
    src/editor/editor_context_panel.cpp
    src/editor/text_annotation_editor.h
    src/editor/text_annotation_editor.cpp
    src/editor/key_commands.h
    src/editor/editor_export.h
    src/editor/editor_export.cpp
    src/editor/context_panel_layout.h
    src/editor/context_panel_layout.cpp
    src/editor/image_painter.h
    src/editor/image_painter.cpp
    src/editor/image_viewport.h
    src/editor/image_viewport.cpp
    src/editor/redaction_renderer.h
    src/editor/redaction_renderer.cpp
    src/editor/mosaic.h
    src/editor/mosaic.cpp)
list(TRANSFORM EASNAP_EDITOR_SOURCES PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/")

set(EASNAP_SOURCES
    src/main.cpp
    src/app/session_transitions.h
    src/app/session_transitions.cpp
    src/app/recording_workflow.h
    src/app/recording_workflow.cpp
    src/app/recording_completion.h
    src/app/recording_completion.cpp
    src/app/recording_finalizer.h
    src/app/recording_finalizer.cpp
    src/app/scrollshot_status.h
    src/app/scrollshot_status.cpp
    src/app/display_change.h
    src/app/display_change.cpp
    src/app/trim_workflow.h
    src/app/trim_workflow.cpp
    src/app/trim_flow.h
    src/app/trim_flow.cpp
    src/app/external_video.h
    src/app/external_video.cpp
    src/app/command_line.h
    src/app/command_line.cpp
    src/app/video_handover.h
    src/app/video_handover.cpp
    src/app/app_settings.h
    src/app/appearance_theme.h
    src/app/app_settings.cpp
    src/app/session_state.h
    src/app/session_state.cpp
    src/app/tray_shell.h
    src/app/tray_shell.cpp
    src/ui/capture_mode.h
    src/ui/control_ids.h
    src/ui/ui_theme.h
    src/ui/ui_theme.cpp
    ${EASNAP_CONTROL_SOURCES}
    src/ui/image_export_outcome.h
    src/ui/image_export_outcome.cpp
    src/ui/icons.h
    src/ui/icons.cpp
    src/ui/message_dialog.h
    src/ui/message_dialog.cpp
    src/ui/window_chrome.h
    src/ui/window_chrome.cpp
    src/ui/tray_icon.h
    src/ui/tray_icon.cpp
    src/ui/tray_menu.h
    src/ui/tray_menu.cpp
    src/ui/about_dialog.h
    src/ui/about_dialog.cpp
    src/platform/paint_buffer.h
    src/ui/overlay.h
    src/ui/overlay.cpp
    src/ui/capture_magnifier.h
    src/ui/capture_magnifier.cpp
    src/ui/capture_workspace.h
    src/ui/capture_workspace.cpp
    src/ui/recording_controls.h
    src/ui/recording_controls.cpp
    src/ui/scrollshot_controls.h
    src/ui/scrollshot_controls.cpp
    src/ui/island_layout.h
    src/ui/island_layout.cpp
    src/ui/scrollshot_layout.h
    src/ui/scrollshot_layout.cpp
    src/ui/pin_layout.h
    src/ui/pin_layout.cpp
    src/ui/pinned_images.h
    src/ui/pinned_images.cpp
    src/strings/strings.h
    src/ui/trim_window.h
    src/ui/trim_window.cpp
    src/ui/timeline_accessibility.cpp
    src/ui/timeline_accessibility.h
    src/ui/trim_layout.h
    src/ui/trim_layout.cpp
    src/ui/region_selector.h
    src/ui/region_selector.cpp
    ${EASNAP_EDITOR_SOURCES}
    src/capture/capture_provider.h
    src/capture/capture_provider.cpp
    src/capture/recording_capture_worker.h
    src/capture/recording_capture_worker.cpp
    src/scrollshot/stitch_engine.h
    src/scrollshot/stitch_engine.cpp
    src/scrollshot/scrollshot_session.h
    src/scrollshot/scrollshot_session.cpp
    src/media/audio_format.h
    src/media/audio_delivery_barrier.h
    src/media/audio_resampler.h
    src/media/audio_resampler.cpp
    src/media/dual_audio_mixer.h
    src/media/dual_audio_mixer.cpp
    src/media/dual_audio_provider.cpp
    src/media/audio_queue.h
    src/media/frame_queue.h
    src/media/media_types.h
    src/media/media_interfaces.h
    src/media/media_foundation_writer.h
    src/media/media_foundation_writer.cpp
    src/media/gif_encoder.h
    src/media/gif_encoder.cpp
    src/media/gif_exporter.cpp
    src/media/mf_d3d_device.h
    src/media/mf_video_aperture.h
    src/media/mf_d3d_device.cpp
    src/media/media_preview.h
    src/media/preview_process.cpp
    src/media/preview_host_protocol.h
    src/media/preview_transport.h
    src/media/preview_transport.cpp
    src/media/mp4_trim_exporter.cpp
    src/media/video_support.h
    src/media/video_support.cpp
    src/media/video_probe.h
    src/media/video_probe.cpp
    src/media/temp_session.h
    src/media/wasapi_audio_provider.h
    src/media/wasapi_audio_provider.cpp
    src/recording/recording_session.h
    src/recording/recording_session.cpp
    src/recording/audio_timeline.h
    src/recording/audio_timeline.cpp
    src/platform/app_messages.h
    src/platform/window_class.h
    src/platform/diagnostics.h
    src/platform/diagnostics.cpp
    src/platform/image_export.h
    src/platform/image_export.cpp
    src/platform/startup_entry.h
    src/platform/startup_entry.cpp
    src/ui/settings_dialog.h
    src/ui/settings_dialog.cpp
    src/platform/saturating_counter.h
    src/platform/bgra_image.h
    src/platform/bgra_image.cpp
    src/platform/files.h
    src/platform/files.cpp
    src/platform/graphics_device.h
    src/platform/graphics_device.cpp
    src/platform/image_output.h
    src/platform/image_output.cpp
    src/platform/screen_geometry.h
    src/platform/screen_geometry.cpp
    src/platform/system_info.h
    src/platform/system_info.cpp
    src/platform/platform_utils.h
    src/platform/platform_utils.cpp)

set(EASNAP_RESOURCES
    resources/easnap.rc
    resources/resource.h)

add_executable(easnap-desktop WIN32 ${EASNAP_SOURCES} ${EASNAP_RESOURCES})

# A Media Foundation driver can block inside Shutdown. Keep the native player
# in an owned process so transport recovery and editor close remain bounded.
add_executable(EasnapPreviewHost WIN32
    resources/preview_host.rc
    src/media/preview_host_main.cpp
    src/media/preview_host_protocol.h
    src/media/media_preview.cpp
    src/platform/app_messages.h
    src/platform/window_class.h
    src/media/mf_video_aperture.h
    src/platform/paint_buffer.h
    src/media/preview_video_endpoint.cpp
    src/media/preview_transport.cpp
    src/platform/diagnostics.cpp
    src/platform/bgra_image.cpp
    src/platform/files.cpp
    src/platform/graphics_device.cpp
    src/platform/image_output.cpp
    src/platform/screen_geometry.cpp
    src/platform/system_info.cpp
    src/platform/platform_utils.cpp)
target_include_directories(EasnapPreviewHost PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources")
target_link_libraries(EasnapPreviewHost PRIVATE easnap_project_options
    d3d11 d2d1 dwrite dxgi dxguid windowscodecs
    mfplat mfuuid mfreadwrite mfplay shlwapi comctl32 shell32
    ole32 oleaut32 uuid user32 gdi32 advapi32 propsys)
# The retained still is a layered child; Windows requires an 8+-aware manifest.
# Embed the project's Windows 10 baseline in the helper that owns that HWND.
# The same manifest declares per-monitor v2 DPI awareness (see easnap.manifest).
target_sources(EasnapPreviewHost PRIVATE resources/preview_host.manifest)
add_dependencies(easnap-desktop EasnapPreviewHost)

set_target_properties(easnap-desktop PROPERTIES OUTPUT_NAME "Easnap")
easnap_keep_release_symbols(easnap-desktop Easnap)
easnap_keep_release_symbols(EasnapPreviewHost EasnapPreviewHost)

target_include_directories(easnap-desktop PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources")

target_link_libraries(easnap-desktop PRIVATE easnap_project_options easnap_strings)

# Native graphics, media, shell, theme and accessibility dependencies.
# The supervised preview helper has its own narrower link set above.
target_link_libraries(easnap-desktop PRIVATE
    uxtheme gdiplus oleacc
    d3d11
    d2d1
    dwrite
    dxgi
    dxguid
    windowscodecs
    mfplat
    mfuuid
    wmcodecdspuuid
    mfreadwrite
    mfplay
    shlwapi
    comctl32
    shell32
    ole32
    oleaut32
    uuid
    user32
    gdi32
    advapi32
    propsys dwmapi uiautomationcore)

# Windows N and KN editions have no Media Foundation until the Media Feature
# Pack is installed. Loading it on first use lets Easnap start there; the
# Record mode then explains what is missing (platform::MediaFoundationAvailable).
if(MSVC)
    target_link_options(easnap-desktop PRIVATE /DELAYLOAD:mfplat.dll /DELAYLOAD:mfreadwrite.dll)
    target_link_libraries(easnap-desktop PRIVATE delayimp)
endif()

# Per-monitor v2 DPI awareness is declared in resources/easnap.manifest. Do not
# set VS_DPI_AWARE: it embeds per-monitor v1, which a process cannot raise
# afterwards, so the shipped binaries ran in a different mode than the tests.
# platform::EnableDpiAwareness remains for manifest-less test executables.
# Common controls v6 come from a linker manifest dependency in main.cpp.
target_sources(easnap-desktop PRIVATE resources/easnap.manifest)
if(MSVC)
    target_link_options(easnap-desktop PRIVATE
        "/MANIFESTUAC:level='asInvoker' uiAccess='false'")
endif()

# Keep the source tree layout visible inside Visual Studio.
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES ${EASNAP_SOURCES} ${EASNAP_RESOURCES})

install(TARGETS easnap-desktop EasnapPreviewHost RUNTIME DESTINATION bin)
install(FILES "${PROJECT_SOURCE_DIR}/LICENSE"
    "${CMAKE_CURRENT_BINARY_DIR}/generated/README.txt" DESTINATION .)

if(EASNAP_BUILD_TESTS)
    add_subdirectory(tests)
endif()

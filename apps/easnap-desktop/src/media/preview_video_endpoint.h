// Easnap - exact first and final video positions for disk-backed preview seeking.
#pragma once

#include <windows.h>

#include <cstdint>
#include <string>

#include "media/media_types.h"

namespace easnap::media {

struct PreviewVideoEndpoint final {
    /// Zero in a recording; later in a file whose video is delayed.
    MediaTime first_frame_position{0};
    MediaTime last_frame_position{0};
    MediaTime video_end{0};
    uint32_t samples_examined{0};
};

// Reads the first native compressed sample, then those from the final seekable
// GOP through EOS; samples_examined counts the latter.
// No decoder or whole-source scan is used. This does not change presentation
// duration: AAC can legitimately extend beyond the final video frame, and
// frames that start at or after the presentation's end are left out.
// The caller must initialize COM and Media Foundation. Reads are synchronous;
// an event-count bound and an inter-call deadline bound local scanning work.
// On failure endpoint remains empty; no guessed timestamp is returned.
[[nodiscard]] HRESULT ReadPreviewVideoEndpoint(
    const std::wstring& path, MediaTime presentation_duration,
    PreviewVideoEndpoint& endpoint) noexcept;

}  // namespace easnap::media

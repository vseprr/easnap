// Easnap - how the screenshot editor puts its image on the screen.
//
// The painter owns the Direct2D target, the bitmap of the image with its pixel
// effects applied, and the rows of a tall document that bitmap holds. It
// decides nothing about the session: what to show comes with every call, and
// the changed pixels go back to the editor, which knows the windows.
#pragma once

#include <windows.h>

#include <d2d1.h>

#include <cstdint>

#include "editor/annotation_document.h"
#include "editor/image_viewport.h"
#include "editor/redaction_renderer.h"
#include "platform/bgra_image.h"
#include "platform/platform_utils.h"

namespace easnap::editor {

/// What one paint shows.
struct ImageScene {
    const platform::BgraImage& source;  ///< The untouched capture.
    const AnnotationDocument& document;
    const Annotation* pending{nullptr};   ///< The stroke being drawn, if any.
    const Annotation* selected{nullptr};  ///< The annotation with a frame and handles, if any.
    const ImageView& view;
    float scale{1.0f};          ///< DPI scale of the monitor.
    bool document_mode{false};  ///< Only the rows in view are needed.
};

class ImagePainter {
public:
    /// Forgets the image of the session that ended; the target stays.
    void ForgetImage();
    /// Another image takes its place: the effects are computed anew.
    void InvalidateEffects() noexcept { effects_revision_ = UINT64_MAX; }
    /// Releases every Direct2D resource.
    void ReleaseDevice();

    /// Brings base() and its bitmap up to date with the effects of `document`
    /// and of `pending`. Returns the image pixels that may have changed;
    /// empty when none did.
    RECT UpdateEffects(const platform::BgraImage& source, const AnnotationDocument& document, const Annotation* pending);
    /// The image with blur, pixelation and spotlights applied. Every other
    /// annotation is drawn on top of it.
    [[nodiscard]] const platform::BgraImage& base() const noexcept { return redaction_.image(); }

    /// Draws `scene` into the part `client` of `dc`, whose origin is the
    /// desktop point `origin`. Call UpdateEffects first.
    void Paint(HDC dc, POINT origin, const RECT& client, const ImageScene& scene);

private:
    /// Makes the bitmap hold image rows [first, end) and returns the rows it
    /// actually covers from `first` on, or 0 on failure.
    [[nodiscard]] int EnsureRows(int first, int end);

    ComPtr<ID2D1DCRenderTarget> target_;
    ComPtr<ID2D1Bitmap> bitmap_;
    ComPtr<ID2D1SolidColorBrush> brush_;
    RedactionRenderer redaction_;
    uint64_t effects_revision_{UINT64_MAX};
    /// Image rows the bitmap currently holds. A document taller than one
    /// bitmap may be is uploaded in the band that is being shown.
    int band_top_{0};
    int band_rows_{0};
};

}  // namespace easnap::editor

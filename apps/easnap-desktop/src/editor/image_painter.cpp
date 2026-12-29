// Easnap - how the screenshot editor puts its image on the screen.
#include "editor/image_painter.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

#include "editor/annotation_renderer.h"
#include "editor/annotation_tools.h"
#include "editor/editor_export.h"
#include "platform/graphics_device.h"
#include "platform/screen_geometry.h"

namespace easnap::editor {
namespace {

/// Rows of each preview band of a document taller than kWholeBitmapRows.
constexpr int kPreviewBandRows = 4096;

}  // namespace

void ImagePainter::ForgetImage() {
    InvalidateEffects();
    redaction_.Reset();
    bitmap_.Reset();
    band_top_ = band_rows_ = 0;
}

void ImagePainter::ReleaseDevice() {
    target_.Reset();
    bitmap_.Reset();
    brush_.Reset();
}

RECT ImagePainter::UpdateEffects(const platform::BgraImage& source, const AnnotationDocument& document, const Annotation* pending) {
    const bool effect_preview = pending != nullptr && IsBaseEffect(pending->tool);
    if ((effects_revision_ == document.revision() && !effect_preview) || source.empty()) { return {}; }
    std::vector<RedactionEffect> effects;
    const auto add = [&](const Annotation& a) {
        if (!IsBaseEffect(a.tool) || a.points.empty()) { return; }
        RedactionEffect effect;
        effect.box = a.bounds();
        effect.strength = a.style.strength;
        if (a.tool == ToolId::Spotlight) {
            effect.kind = RedactionKind::Spotlight;
            effect.dim = a.style.opacity / 100;
            effect.corner_radius = 16 * a.style.image_scale;
            effect.outline = a.style.shape == SpotlightShape::Ellipse ? RedactionOutline::Ellipse : a.style.shape == SpotlightShape::Rounded ? RedactionOutline::Rounded
                                                                                                                                             : RedactionOutline::Rectangle;
        } else {
            effect.kind = a.style.effect == EffectMode::Pixelate ? RedactionKind::Pixelate : RedactionKind::Blur;
            if (a.style.method == EffectMethod::Brush) {
                effect.brush = true;
                effect.brush_path = a.points;
                effect.brush_radius = a.style.brush_size / 2;
            }
        }
        effects.push_back(std::move(effect));
    };
    for (const auto& a : document.annotations()) { add(a); }
    if (effect_preview) { add(*pending); }
    effects_revision_ = effect_preview ? UINT64_MAX : document.revision();
    // Only the pixels an edit can influence are recomputed and uploaded.
    const RECT changed = redaction_.Update(source, std::move(effects));
    if (::IsRectEmpty(&changed)) { return changed; }
    // The bitmap holds rows [band_top_, band_top_ + band_rows_): the whole
    // picture for a screenshot, the band on show for a tall document.
    const LONG top = std::max<LONG>(changed.top, band_top_), bottom = std::min<LONG>(changed.bottom, band_top_ + band_rows_);
    if (bitmap_ && bottom > top) {
        const auto& image = redaction_.image();
        const D2D1_RECT_U target{static_cast<UINT32>(changed.left), static_cast<UINT32>(top - band_top_), static_cast<UINT32>(changed.right), static_cast<UINT32>(bottom - band_top_)};
        if (FAILED(bitmap_->CopyFromMemory(&target, image.row(top) + changed.left, static_cast<UINT32>(image.stride_bytes())))) {
            bitmap_.Reset();
            band_rows_ = 0;
        }
    }
    return changed;
}

int ImagePainter::EnsureRows(int first, int end) {
    const auto& image = redaction_.image();
    if (!target_ || image.empty() || first < 0 || first >= image.height || end <= first) { return 0; }
    end = std::min(end, image.height);
    const int limit = static_cast<int>(std::min<UINT32>(target_->GetMaximumBitmapSize(), 16384u));
    if (image.height <= std::min(kWholeBitmapRows, limit)) {
        if (!bitmap_) {
            bitmap_ = platform::CreateD2DBitmapForTarget(target_.Get(), image);
            band_top_ = 0;
            band_rows_ = bitmap_ ? image.height : 0;
        }
        return bitmap_ ? end - first : 0;
    }
    if (bitmap_ && first >= band_top_ && first < band_top_ + band_rows_) {
        return std::min(end, band_top_ + band_rows_) - first;
    }
    // Centre the band on what is wanted, so scrolling a little reuses it.
    const int rows = std::min({kPreviewBandRows, limit, image.height});
    const int top = std::clamp(first - (rows - std::min(end - first, rows)) / 2, 0, image.height - rows);
    if (!bitmap_) {
        const D2D1_BITMAP_PROPERTIES properties = D2D1::BitmapProperties(
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), 96.0f, 96.0f);
        if (FAILED(target_->CreateBitmap(D2D1::SizeU(static_cast<UINT32>(image.width), static_cast<UINT32>(rows)),
                                         properties, &bitmap_))) {
            bitmap_.Reset();
        }
    } else {
        // Draw calls already issued still refer to the rows about to be replaced.
        target_->Flush();
    }
    if (!bitmap_ ||
        FAILED(bitmap_->CopyFromMemory(nullptr, image.row(top), static_cast<UINT32>(image.stride_bytes())))) {
        bitmap_.Reset();
        band_rows_ = 0;
        return 0;
    }
    band_top_ = top;
    band_rows_ = rows;
    return std::min(end, band_top_ + band_rows_) - first;
}

void ImagePainter::Paint(HDC dc, POINT desktop, const RECT& client, const ImageScene& scene) {
    if (!target_) {
        const auto properties = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
                                                             D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), 96.0f, 96.0f);
        if (FAILED(platform::GraphicsEnvironment::Get().d2d_factory()->CreateDCRenderTarget(&properties, &target_))) { return; }
        target_->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::White), &brush_);
    }
    if (platform::IsEmptyRect(client) || FAILED(target_->BindDC(dc, &client))) { return; }
    // Where image pixel (0, 0) falls in this paint, and which image rows the
    // paint can show. A screenshot shows all of its rows.
    const D2D1_POINT_2F view_origin = scene.view.origin();
    const float zoom = scene.view.zoom;
    const float origin_x = view_origin.x - static_cast<float>(desktop.x + client.left);
    const float origin_y = view_origin.y - static_cast<float>(desktop.y + client.top);
    int first_row = 0;
    int end_row = scene.source.height;
    if (scene.document_mode) {
        first_row = std::clamp(static_cast<int>(std::floor(-origin_y / zoom)) - 1, 0, scene.source.height);
        end_row = std::clamp(static_cast<int>(std::ceil((static_cast<float>(platform::RectHeight(client)) - origin_y) / zoom)) + 1,
                             first_row, scene.source.height);
    }
    if (EnsureRows(first_row, std::max(end_row, first_row + 1)) <= 0 || !bitmap_ || !brush_) { return; }
    target_->BeginDraw();
    const D2D1::Matrix3x2F translation = D2D1::Matrix3x2F::Translation(origin_x, origin_y);
    target_->SetTransform(zoom == 1.0f ? translation : D2D1::Matrix3x2F::Scale(zoom, zoom) * translation);
    target_->PushAxisAlignedClip(D2D1::RectF(0, 0, static_cast<float>(scene.source.width), static_cast<float>(scene.source.height)), D2D1_ANTIALIAS_MODE_ALIASED);
    if (band_top_ == 0 && band_rows_ == scene.source.height && zoom == 1.0f) {
        target_->DrawBitmap(bitmap_.Get());
    } else {
        // Reduced pictures are filtered; enlarged ones keep their pixels sharp.
        const auto filter = zoom > 1.0f ? D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR
                                        : D2D1_BITMAP_INTERPOLATION_MODE_LINEAR;
        const float width = static_cast<float>(scene.source.width);
        for (int row = first_row; row < end_row;) {
            const int covered = EnsureRows(row, end_row);
            if (covered <= 0 || !bitmap_) { break; }
            target_->DrawBitmap(bitmap_.Get(),
                                D2D1::RectF(0, static_cast<float>(row), width, static_cast<float>(row + covered)), 1.0f, filter,
                                D2D1::RectF(0, static_cast<float>(row - band_top_), width, static_cast<float>(row - band_top_ + covered)));
            row += covered;
        }
    }
    for (const auto& annotation : scene.document.annotations()) {
        DrawAnnotation(target_.Get(), annotation, brush_.Get(), false);
    }
    if (scene.pending != nullptr && !IsBaseEffect(scene.pending->tool)) {
        DrawAnnotation(target_.Get(), *scene.pending, brush_.Get(), true);
    }
    if (scene.selected != nullptr) {
        // Frame and handles keep their size on screen at every scale of the view.
        DrawSelectionChrome(target_.Get(), brush_.Get(), *scene.selected, scene.scale / zoom);
    }
    target_->PopAxisAlignedClip();
    if (FAILED(target_->EndDraw())) {
        bitmap_.Reset();
        brush_.Reset();
        target_.Reset();
        band_rows_ = 0;
    }
}

}  // namespace easnap::editor

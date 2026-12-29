// Easnap - the pointer gesture in progress on the image.
#include "editor/annotation_gesture.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "editor/annotation_renderer.h"
#include "editor/annotation_tools.h"

namespace easnap::editor {

std::optional<size_t> HandleAt(const Annotation& annotation, D2D1_POINT_2F point, float reach) {
    const auto handles = annotation.Handles();
    for (size_t i = 0; i < handles.size(); ++i) {
        if (std::hypot(point.x - handles[i].x, point.y - handles[i].y) <= reach) { return i; }
    }
    return std::nullopt;
}

RECT AnnotationDamage(const Annotation& annotation, bool selected, float scale, float zoom) {
    const auto bounds = annotation.bounds();
    // Stroke ends, arrow heads and the mosaic brush reach past the points.
    float pad = std::max(annotation.style.brush_size, annotation.style.thickness * 6.0f) + 3.0f;
    // Glyphs overhang their layout box, and outlined text is stroked around it.
    if (IsTextTool(annotation.tool)) { pad += annotation.FontPixels(); }
    // The selection frame and its handles keep their size on screen.
    if (selected) { pad += kSelectionReach * scale / zoom; }
    // Antialiasing reaches one screen pixel further.
    pad += 1.0f / zoom;
    return RECT{static_cast<LONG>(std::floor(bounds.left - pad)), static_cast<LONG>(std::floor(bounds.top - pad)),
                static_cast<LONG>(std::ceil(bounds.right + pad)), static_cast<LONG>(std::ceil(bounds.bottom + pad))};
}

void AnnotationGesture::Reset() {
    pending_ = {};
    has_pending_ = drawing_ = transforming_ = false;
}

void AnnotationGesture::BeginTransform(Annotation original, D2D1_POINT_2F point, std::optional<size_t> handle) {
    original_ = std::move(original);
    origin_ = point;
    handle_ = handle;
    transforming_ = true;
}

Annotation AnnotationGesture::Transformed(D2D1_POINT_2F point, int width, int height) const {
    Annotation updated = original_;
    if (!handle_) {
        const float dx = point.x - origin_.x;
        const float dy = point.y - origin_.y;
        for (auto& q : updated.points) {
            q.x += dx;
            q.y += dy;
        }
        return updated;
    }
    const auto handles = original_.Handles();
    const D2D1_POINT_2F q{std::clamp(point.x, 0.0f, static_cast<float>(width)), std::clamp(point.y, 0.0f, static_cast<float>(height))};
    if (handles.size() == 2) {
        updated.points[*handle_ == 0 ? 0 : updated.points.size() - 1] = q;
    } else {
        updated.points = {handles[(*handle_ + 2) % 4], q};
    }
    return updated;
}

void AnnotationGesture::BeginStroke(Annotation annotation) {
    pending_ = std::move(annotation);
    has_pending_ = drawing_ = true;
}

std::optional<RECT> AnnotationGesture::ExtendStroke(D2D1_POINT_2F point, float scale, float zoom) {
    if (!has_pending_ || !drawing_) { return std::nullopt; }
    const auto last = pending_.points.back();
    if (point.x == last.x && point.y == last.y) { return std::nullopt; }
    if (IsFreehand(pending_)) {
        const float pad = std::max(pending_.style.brush_size / 2, pending_.style.thickness) + 3;
        pending_.points.push_back(point);
        return RECT{static_cast<LONG>(std::floor(std::min(last.x, point.x) - pad)), static_cast<LONG>(std::floor(std::min(last.y, point.y) - pad)),
                    static_cast<LONG>(std::ceil(std::max(last.x, point.x) + pad)), static_cast<LONG>(std::ceil(std::max(last.y, point.y) + pad))};
    }
    const RECT before = PendingDamage(scale, zoom);
    pending_.points.back() = point;
    const RECT after = PendingDamage(scale, zoom);
    RECT damage{};
    ::UnionRect(&damage, &before, &after);
    return damage;
}

std::optional<Annotation> AnnotationGesture::FinishStroke() {
    drawing_ = has_pending_ = false;
    const auto box = NormalizedD2DRect(pending_.points.front(), pending_.points.back());
    if (!IsFreehand(pending_) && box.right - box.left < 2 && box.bottom - box.top < 2) { return std::nullopt; }
    return std::exchange(pending_, {});
}

RECT AnnotationGesture::CancelStroke(float scale, float zoom) {
    const RECT damage = PendingDamage(scale, zoom);
    drawing_ = has_pending_ = false;
    pending_ = {};
    return damage;
}

}  // namespace easnap::editor

// Easnap - the pointer gesture in progress on the image: a stroke being drawn,
// or an annotation being moved or resized.
//
// Pure state in image coordinates. The editor decides what a press starts,
// owns the document and repaints the pixels a step returns.
#pragma once

#include <windows.h>

#include <d2d1.h>

#include <optional>

#include "editor/annotation_document.h"

namespace easnap::editor {

/// The handle of `annotation` within `reach` image pixels of `point`.
[[nodiscard]] std::optional<size_t> HandleAt(const Annotation& annotation, D2D1_POINT_2F point, float reach);

/// Image pixels that showing `annotation` can touch: its bounds, its strokes
/// and their antialiasing at `zoom`, and with `selected` the selection frame
/// and handles, which keep their size on a screen of DPI scale `scale`.
[[nodiscard]] RECT AnnotationDamage(const Annotation& annotation, bool selected, float scale, float zoom);

class AnnotationGesture {
public:
    /// Forgets the gesture without a trace.
    void Reset();

    /// An annotation is being moved or resized.
    [[nodiscard]] bool transforming() const noexcept { return transforming_; }
    /// A stroke is being drawn.
    [[nodiscard]] bool drawing() const noexcept { return drawing_; }
    [[nodiscard]] bool active() const noexcept { return transforming_ || drawing_; }
    /// The stroke being drawn, or null.
    [[nodiscard]] const Annotation* pending() const noexcept { return has_pending_ ? &pending_ : nullptr; }
    void ForgetPending() noexcept { has_pending_ = false; }

    /// Starts moving `original` from `point`, or resizing it by `handle`.
    void BeginTransform(Annotation original, D2D1_POINT_2F point, std::optional<size_t> handle);
    /// The annotation as it was when the transform began.
    [[nodiscard]] const Annotation& original() const noexcept { return original_; }
    /// The annotation with the pointer at `point`. A handle stays inside the
    /// image of `width` x `height`.
    [[nodiscard]] Annotation Transformed(D2D1_POINT_2F point, int width, int height) const;
    void EndTransform() noexcept { transforming_ = false; }

    /// Starts drawing `annotation`.
    void BeginStroke(Annotation annotation);
    /// Takes the stroke to `point`. Returns the image pixels to repaint;
    /// nothing when no stroke is drawn or it did not move.
    [[nodiscard]] std::optional<RECT> ExtendStroke(D2D1_POINT_2F point, float scale, float zoom);
    /// Ends the stroke. Nothing when it is too small to be meant.
    [[nodiscard]] std::optional<Annotation> FinishStroke();
    /// Drops the stroke and returns the image pixels it covered.
    [[nodiscard]] RECT CancelStroke(float scale, float zoom);
    /// The image pixels the stroke covers.
    [[nodiscard]] RECT PendingDamage(float scale, float zoom) const { return AnnotationDamage(pending_, false, scale, zoom); }

private:
    Annotation pending_;
    bool has_pending_{false};
    bool drawing_{false};
    bool transforming_{false};
    Annotation original_;
    D2D1_POINT_2F origin_{};         ///< Where the transform began.
    std::optional<size_t> handle_;  ///< The handle dragged; none moves the whole annotation.
};

}  // namespace easnap::editor

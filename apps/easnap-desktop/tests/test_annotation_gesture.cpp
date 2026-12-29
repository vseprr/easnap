// Easnap unit tests - the stroke, move and resize gestures of the editor.
//
// Pure state in image coordinates: no window, device or document is used.

#include "editor/annotation_gesture.h"

#include <cstdio>
#include <optional>

using easnap::editor::Annotation;
using easnap::editor::AnnotationDamage;
using easnap::editor::AnnotationGesture;
using easnap::editor::HandleAt;
using easnap::editor::ToolId;

namespace {

int g_pass = 0;
int g_fail = 0;
const char* g_case = "";

void Check(bool condition, const char* expression, const char* file, int line) {
    if (condition) {
        ++g_pass;
    } else {
        ++g_fail;
        std::fprintf(stderr, "FAIL  %s:%d  [%s]  %s\n", file, line, g_case, expression);
    }
}

#define CHECK(expr) Check((expr), #expr, __FILE__, __LINE__)

[[nodiscard]] Annotation Make(ToolId tool, D2D1_POINT_2F from, D2D1_POINT_2F to) {
    Annotation annotation;
    annotation.tool = tool;
    annotation.points = {from, to};
    return annotation;
}

[[nodiscard]] bool At(D2D1_POINT_2F point, float x, float y) { return point.x == x && point.y == y; }

[[nodiscard]] bool Covers(const RECT& damage, D2D1_POINT_2F point) {
    return damage.left <= point.x && damage.top <= point.y && damage.right > point.x && damage.bottom > point.y;
}

void TestMove() {
    g_case = "move";
    AnnotationGesture gesture;
    CHECK(!gesture.active());
    const Annotation box = Make(ToolId::Rectangle, {10, 20}, {110, 70});
    gesture.BeginTransform(box, {50, 40}, std::nullopt);
    CHECK(gesture.transforming() && !gesture.drawing() && gesture.active());
    // Every step starts from the original, so steps do not add up; a move may
    // leave the image.
    static_cast<void>(gesture.Transformed({500, 500}, 200, 100));
    const Annotation moved = gesture.Transformed({-50, 45}, 200, 100);
    CHECK(At(moved.points.front(), -90, 25) && At(moved.points.back(), 10, 75));
    CHECK(gesture.original().Same(box));
    gesture.EndTransform();
    CHECK(!gesture.active());
}

void TestResize() {
    g_case = "resize";
    AnnotationGesture gesture;
    const Annotation box = Make(ToolId::Rectangle, {10, 20}, {110, 70});
    const auto handles = box.Handles();
    CHECK(handles.size() == 4);
    constexpr D2D1_POINT_2F kOpposite[]{{110, 70}, {10, 70}, {10, 20}, {110, 20}};
    for (size_t i = 0; i < handles.size(); ++i) {
        const auto found = HandleAt(box, {handles[i].x + 3, handles[i].y - 3}, 5.0f);
        CHECK(found && *found == i);
        // The opposite corner stays, and the dragged one stops at the image.
        gesture.BeginTransform(box, handles[i], i);
        const Annotation resized = gesture.Transformed({900, -30}, 200, 100);
        CHECK(resized.points.size() == 2);
        CHECK(At(resized.points.front(), kOpposite[i].x, kOpposite[i].y));
        CHECK(At(resized.points.back(), 200, 0));
    }
    CHECK(!HandleAt(box, {60, 45}, 5.0f));

    const Annotation line = Make(ToolId::Line, {10, 20}, {110, 70});
    gesture.BeginTransform(line, {10, 20}, size_t{0});
    CHECK(At(gesture.Transformed({30, 5}, 200, 100).points.front(), 30, 5));
    CHECK(At(gesture.Transformed({30, 5}, 200, 100).points.back(), 110, 70));
    gesture.BeginTransform(line, {110, 70}, size_t{1});
    CHECK(At(gesture.Transformed({30, 5}, 200, 100).points.front(), 10, 20));
    CHECK(At(gesture.Transformed({30, 5}, 200, 100).points.back(), 30, 5));
}

void TestStroke() {
    g_case = "stroke";
    AnnotationGesture gesture;
    CHECK(!gesture.ExtendStroke({1, 1}, 1.0f, 1.0f));

    // A shape keeps two points; the damage covers where its end was and is.
    gesture.BeginStroke(Make(ToolId::Rectangle, {10, 10}, {10, 10}));
    CHECK(gesture.drawing() && gesture.pending() != nullptr);
    CHECK(!gesture.ExtendStroke({10, 10}, 1.0f, 1.0f));  // It did not move.
    CHECK(gesture.ExtendStroke({80, 60}, 1.0f, 1.0f).has_value());
    const auto damage = gesture.ExtendStroke({40, 30}, 1.0f, 1.0f);
    CHECK(damage && Covers(*damage, {80, 60}) && Covers(*damage, {10, 10}));
    const auto shape = gesture.FinishStroke();
    CHECK(shape && shape->points.size() == 2 && At(shape->points.back(), 40, 30));
    CHECK(!gesture.active() && gesture.pending() == nullptr);

    // A pen stroke collects its points and repaints only the last piece.
    gesture.BeginStroke(Make(ToolId::Pen, {10, 10}, {10, 10}));
    CHECK(gesture.ExtendStroke({100, 10}, 1.0f, 1.0f).has_value());
    const auto piece = gesture.ExtendStroke({100, 90}, 1.0f, 1.0f);
    CHECK(piece && Covers(*piece, {100, 50}) && !Covers(*piece, {10, 10}));
    const auto pen = gesture.FinishStroke();
    CHECK(pen && pen->points.size() == 4);

    // A click makes a dot with the pen, but no shape.
    gesture.BeginStroke(Make(ToolId::Pen, {10, 10}, {10, 10}));
    CHECK(gesture.FinishStroke().has_value());
    gesture.BeginStroke(Make(ToolId::Rectangle, {10, 10}, {11, 11}));
    CHECK(!gesture.FinishStroke());
    CHECK(!gesture.active() && gesture.pending() == nullptr);
    gesture.BeginStroke(Make(ToolId::Rectangle, {10, 10}, {12, 10}));  // The smallest shape.
    CHECK(gesture.FinishStroke().has_value());
}

void TestCancel() {
    g_case = "cancel";
    AnnotationGesture gesture;
    gesture.BeginStroke(Make(ToolId::Ellipse, {10, 10}, {90, 60}));
    const RECT covered = gesture.CancelStroke(1.0f, 1.0f);
    CHECK(Covers(covered, {10, 10}) && Covers(covered, {90, 60}));
    CHECK(!gesture.active() && gesture.pending() == nullptr);

    gesture.BeginStroke(Make(ToolId::Ellipse, {10, 10}, {90, 60}));
    gesture.ForgetPending();
    CHECK(gesture.pending() == nullptr && !gesture.ExtendStroke({5, 5}, 1.0f, 1.0f));
    gesture.Reset();
    CHECK(!gesture.active());
}

void TestDamage() {
    g_case = "damage";
    const Annotation box = Make(ToolId::Rectangle, {100, 100}, {200, 150});
    const RECT plain = AnnotationDamage(box, false, 1.0f, 1.0f);
    const RECT selected = AnnotationDamage(box, true, 1.0f, 1.0f);
    const RECT reduced = AnnotationDamage(box, true, 1.0f, 0.25f);
    CHECK(Covers(plain, {100, 100}) && Covers(plain, {200, 150}));
    // The handles reach further, and further still in a reduced view.
    CHECK(selected.left < plain.left && selected.bottom > plain.bottom);
    CHECK(reduced.left < selected.left && reduced.bottom > selected.bottom);
}

}  // namespace

int main() {
    TestMove();
    TestResize();
    TestStroke();
    TestCancel();
    TestDamage();
    std::printf("annotation gesture: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}

#include "ui/icons.h"

#include <objidl.h>

#include <algorithm>
#include <array>
#include <gdiplus.h>

#include "ui/ui_theme.h"

namespace easnap::ui {
namespace {

/// What every icon draws with: GDI+ graphics already scaled to the 24-unit
/// grid, the round-capped stroke pen in the icon colour, and that colour.
///
/// The set follows one rule book (docs/ui/design-system.md): centre lines lie
/// on whole units between 3 and 21, so that at 24 pixels every straight edge
/// falls on a pixel edge; corners are rounded by 2 units; a shape is solid only
/// where it stands for a solid thing (a recording dot, a media key).
struct IconCanvas {
    Gdiplus::Graphics& graphics;
    Gdiplus::Pen& pen;
    COLORREF color;

    [[nodiscard]] Gdiplus::Color Ink(BYTE alpha = 255) const {
        return Gdiplus::Color(alpha, GetRValue(color), GetGValue(color), GetBValue(color));
    }
    void Line(float x, float y, float xx, float yy) { graphics.DrawLine(&pen, x, y, xx, yy); }
    /// Joined strokes through the points; the ends stay open.
    template <std::size_t N>
    void Strokes(const Gdiplus::PointF (&points)[N]) { graphics.DrawLines(&pen, points, static_cast<INT>(N)); }
    template <std::size_t N>
    void Outline(const Gdiplus::PointF (&points)[N]) { graphics.DrawPolygon(&pen, points, static_cast<INT>(N)); }
    /// A filled polygon whose corners the pen rounds.
    template <std::size_t N>
    void Solid(const Gdiplus::PointF (&points)[N]) {
        const Gdiplus::SolidBrush fill(Ink());
        graphics.FillPolygon(&fill, points, static_cast<INT>(N));
        Outline(points);
    }
    void Stroke(const Gdiplus::GraphicsPath& path) { graphics.DrawPath(&pen, &path); }
    void Box(float x, float y, float xx, float yy, float radius) {
        Gdiplus::GraphicsPath path;
        AddRoundBox(path, x, y, xx, yy, radius);
        Stroke(path);
    }
    void Ellipse(float x, float y, float xx, float yy) { graphics.DrawEllipse(&pen, x, y, xx - x, yy - y); }
    void Circle(float x, float y, float radius) { Ellipse(x - radius, y - radius, x + radius, y + radius); }
    /// Degrees run clockwise from three o'clock.
    void Arc(float x, float y, float radius, float start, float sweep) {
        graphics.DrawArc(&pen, x - radius, y - radius, 2 * radius, 2 * radius, start, sweep);
    }
    void Dot(float x, float y, float radius) {
        const Gdiplus::SolidBrush fill(Ink());
        graphics.FillEllipse(&fill, x - radius, y - radius, 2 * radius, 2 * radius);
    }
    static void AddRoundBox(Gdiplus::GraphicsPath& path, float x, float y, float xx, float yy, float radius) {
        const float d = 2 * radius;
        path.AddArc(x, y, d, d, 180, 90);
        path.AddArc(xx - d, y, d, d, 270, 90);
        path.AddArc(xx - d, yy - d, d, d, 0, 90);
        path.AddArc(x, yy - d, d, d, 90, 90);
        path.CloseFigure();
    }
};

void DrawIconNone(IconCanvas&) {}
void DrawIconRecord(IconCanvas& canvas) {
    canvas.Circle(12, 12, 9);
    canvas.Dot(12, 12, 4.5f);
}
void DrawIconPause(IconCanvas& canvas) {
    canvas.Solid({{6, 5}, {8, 5}, {8, 19}, {6, 19}});
    canvas.Solid({{16, 5}, {18, 5}, {18, 19}, {16, 19}});
}
void DrawIconPlay(IconCanvas& canvas) {
    canvas.Solid({{7, 4}, {20, 12}, {7, 20}});
}
void DrawIconStop(IconCanvas& canvas) {
    canvas.Solid({{6, 6}, {18, 6}, {18, 18}, {6, 18}});
}
void DrawIconSystemAudio(IconCanvas& canvas) {
    canvas.Outline({{11, 5}, {7, 9}, {3, 9}, {3, 15}, {7, 15}, {11, 19}});
    canvas.Arc(12, 12, 4.5f, -45, 90);
    canvas.Arc(12, 12, 9, -45, 90);
}
void DrawIconMicrophone(IconCanvas& canvas) {
    canvas.Box(9, 3, 15, 14, 3);
    canvas.Arc(12, 11, 7, 0, 180);
    canvas.Line(12, 18, 12, 21);
    canvas.Line(8, 21, 16, 21);
}
void DrawIconCursor(IconCanvas& canvas) {
    canvas.Outline({{4, 4}, {11, 21}, {13.5f, 13.5f}, {21, 11}});
}
void DrawIconCopy(IconCanvas& canvas) {
    canvas.Box(9, 9, 21, 21, 2);
    Gdiplus::GraphicsPath back;
    back.AddArc(3, 11, 4, 4, 90, 90);
    back.AddArc(3, 3, 4, 4, 180, 90);
    back.AddArc(11, 3, 4, 4, 270, 90);
    canvas.Stroke(back);
}
void DrawIconSave(IconCanvas& canvas) {
    canvas.Line(12, 3, 12, 15);
    canvas.Strokes({{7, 10}, {12, 15}, {17, 10}});
    Gdiplus::GraphicsPath tray;
    tray.AddLine(21.0f, 16.0f, 21.0f, 19.0f);
    tray.AddArc(17, 17, 4, 4, 0, 90);
    tray.AddArc(3, 17, 4, 4, 90, 90);
    tray.AddLine(3.0f, 19.0f, 3.0f, 16.0f);
    canvas.Stroke(tray);
}
void DrawIconDiscard(IconCanvas& canvas) {
    canvas.Line(6, 6, 18, 18);
    canvas.Line(6, 18, 18, 6);
}
void DrawIconClear(IconCanvas& canvas) {
    canvas.Line(4, 6, 20, 6);
    Gdiplus::GraphicsPath handle;
    handle.AddArc(9, 3, 2, 2, 180, 90);
    handle.AddArc(13, 3, 2, 2, 270, 90);
    handle.AddLine(15.0f, 4.0f, 15.0f, 6.0f);
    handle.StartFigure();
    handle.AddLine(9.0f, 4.0f, 9.0f, 6.0f);
    canvas.Stroke(handle);
    Gdiplus::GraphicsPath bin;
    bin.AddLine(6.0f, 6.0f, 6.0f, 19.0f);
    bin.AddArc(6, 17, 4, 4, 180, -90);
    bin.AddArc(14, 17, 4, 4, 90, -90);
    bin.AddLine(18.0f, 19.0f, 18.0f, 6.0f);
    canvas.Stroke(bin);
    canvas.Line(10, 11, 10, 16);
    canvas.Line(14, 11, 14, 16);
}
void DrawIconAppearance(IconCanvas& canvas) {
    canvas.Circle(12, 12, 9);
    const Gdiplus::SolidBrush fill(canvas.Ink());
    canvas.graphics.FillPie(&fill, 3, 3, 18, 18, -90, 180);
}
void DrawIconPen(IconCanvas& canvas) {
    canvas.Outline({{3, 21}, {4.5f, 15.5f}, {16.5f, 3.5f}, {20.5f, 7.5f}, {8.5f, 19.5f}});
    canvas.Line(13.5f, 6.5f, 17.5f, 10.5f);
}
void DrawIconArrow(IconCanvas& canvas) {
    canvas.Line(5, 19, 19, 5);
    canvas.Strokes({{9, 5}, {19, 5}, {19, 15}});
}
void DrawIconRectangle(IconCanvas& canvas) {
    canvas.Box(3, 5, 21, 19, 1);
}
void DrawIconEllipse(IconCanvas& canvas) {
    canvas.Ellipse(3, 5, 21, 19);
}
/// The picture's own squares: solid ones between faint ones.
void DrawIconMosaic(IconCanvas& canvas) {
    const Gdiplus::SolidBrush solid(canvas.Ink()), faint(canvas.Ink(88));
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column) {
            canvas.graphics.FillRectangle((row + column) % 2 == 0 ? &solid : &faint, 3 + column * 6, 3 + row * 6, 6, 6);
        }
    }
}
void DrawIconUndo(IconCanvas& canvas) {
    canvas.Strokes({{8, 4}, {3, 9}, {8, 14}});
    Gdiplus::GraphicsPath tail;
    tail.AddLine(3.0f, 9.0f, 15.0f, 9.0f);
    tail.AddArc(9, 9, 12, 11, 270, 180);
    tail.AddLine(15.0f, 20.0f, 10.0f, 20.0f);
    canvas.Stroke(tail);
}
void DrawIconRedo(IconCanvas& canvas) {
    canvas.Strokes({{16, 4}, {21, 9}, {16, 14}});
    Gdiplus::GraphicsPath tail;
    tail.AddLine(21.0f, 9.0f, 9.0f, 9.0f);
    tail.AddArc(3, 9, 12, 11, 270, -180);
    tail.AddLine(9.0f, 20.0f, 14.0f, 20.0f);
    canvas.Stroke(tail);
}
void DrawIconCheck(IconCanvas& canvas) {
    canvas.Strokes({{4, 12}, {10, 18}, {20, 6}});
}
/// Ends as handles set the line apart from the arrow at a glance.
void DrawIconLine(IconCanvas& canvas) {
    canvas.Line(7, 17, 17, 7);
    canvas.Circle(5, 19, 2);
    canvas.Circle(19, 5, 2);
}
void DrawIconDroplet(IconCanvas& canvas) {
    Gdiplus::GraphicsPath drop;
    drop.AddBezier(12.0f, 3.0f, 14.5f, 7.0f, 19.0f, 9.5f, 19.0f, 14.0f);
    drop.AddArc(5, 7, 14, 14, 0, 180);
    drop.AddBezier(5.0f, 14.0f, 5.0f, 9.5f, 9.5f, 7.0f, 12.0f, 3.0f);
    drop.CloseFigure();
    canvas.Stroke(drop);
    canvas.Arc(12, 14, 3, 90, 90);
}
void DrawIconTag(IconCanvas& canvas) {
    canvas.Outline({{3, 4}, {4, 3}, {12, 3}, {21, 12}, {12, 21}, {3, 12}});
    canvas.Dot(8, 8, 1.5f);
}
/// A lamp hung over the picture and the light it throws.
void DrawIconSpotlight(IconCanvas& canvas) {
    canvas.Line(12, 3, 12, 6);
    Gdiplus::GraphicsPath shade;
    shade.AddArc(5, 6, 14, 14, 180, 180);
    shade.CloseFigure();
    canvas.Stroke(shade);
    canvas.Line(12, 17, 12, 21);
    canvas.Line(7, 17, 5, 20.5f);
    canvas.Line(17, 17, 19, 20.5f);
}
/// A rubber stamp.
void DrawIconWatermark(IconCanvas& canvas) {
    Gdiplus::GraphicsPath handle;
    handle.AddBezier(10.0f, 13.0f, 10.0f, 10.5f, 8.0f, 9.5f, 8.0f, 7.0f);
    handle.AddArc(8, 3, 8, 8, 180, 180);
    handle.AddBezier(16.0f, 7.0f, 16.0f, 9.5f, 14.0f, 10.5f, 14.0f, 13.0f);
    canvas.Stroke(handle);
    canvas.Box(4, 13, 20, 17, 1.5f);
    canvas.Line(5, 21, 19, 21);
}
void DrawIconText(IconCanvas& canvas) {
    canvas.Strokes({{5, 7}, {5, 4}, {19, 4}, {19, 7}});
    canvas.Line(12, 4, 12, 20);
    canvas.Line(9, 20, 15, 20);
}
/// Text on a filled label: the letter is cut out in the island's colour.
void DrawIconTextFill(IconCanvas& canvas) {
    Gdiplus::GraphicsPath label;
    IconCanvas::AddRoundBox(label, 2, 2, 22, 22, 4);
    const Gdiplus::SolidBrush fill(canvas.Ink());
    canvas.graphics.FillPath(&fill, &label);
    const COLORREF panel = theme::Current().panel;
    canvas.pen.SetColor(Gdiplus::Color(255, GetRValue(panel), GetGValue(panel), GetBValue(panel)));
    canvas.Line(7, 7, 17, 7);
    canvas.Line(12, 7, 12, 17);
}
void DrawIconTextOutline(IconCanvas& canvas) {
    canvas.Outline({{4, 4}, {20, 4}, {20, 9}, {15, 9}, {15, 20}, {9, 20}, {9, 9}, {4, 9}});
}
void DrawIconBrush(IconCanvas& canvas) {
    canvas.Strokes({{9.5f, 11.5f}, {18, 3.5f}, {20.5f, 6}, {12.5f, 14.5f}});
    Gdiplus::GraphicsPath tip;
    tip.AddBezier(8.0f, 13.0f, 4.5f, 13.0f, 6.0f, 18.5f, 3.0f, 20.0f);
    tip.AddBezier(3.0f, 20.0f, 6.5f, 22.0f, 12.0f, 21.0f, 12.0f, 17.0f);
    tip.AddBezier(12.0f, 17.0f, 12.0f, 14.5f, 10.5f, 13.0f, 8.0f, 13.0f);
    tip.CloseFigure();
    canvas.Stroke(tip);
}
/// A selection: corners with a dash between them.
void DrawIconRegion(IconCanvas& canvas) {
    Gdiplus::GraphicsPath corners;
    corners.AddArc(4, 4, 4, 4, 180, 90);
    corners.StartFigure();
    corners.AddArc(16, 4, 4, 4, 270, 90);
    corners.StartFigure();
    corners.AddArc(16, 16, 4, 4, 0, 90);
    corners.StartFigure();
    corners.AddArc(4, 16, 4, 4, 90, 90);
    canvas.Stroke(corners);
    canvas.Line(10.5f, 4, 13.5f, 4);
    canvas.Line(10.5f, 20, 13.5f, 20);
    canvas.Line(4, 10.5f, 4, 13.5f);
    canvas.Line(20, 10.5f, 20, 13.5f);
}
void DrawIconRoundedRectangle(IconCanvas& canvas) {
    canvas.Box(3, 5, 21, 19, 5);
}
void DrawIconChevronDown(IconCanvas& canvas) {
    canvas.Strokes({{6, 9}, {12, 15}, {18, 9}});
}
void DrawIconMinimize(IconCanvas& canvas) {
    canvas.Line(6, 12, 18, 12);
}
void DrawIconMaximize(IconCanvas& canvas) {
    canvas.Box(6, 6, 18, 18, 1.5f);
}
void DrawIconHelp(IconCanvas& canvas) {
    canvas.Circle(12, 12, 9);
    Gdiplus::GraphicsPath mark;
    mark.AddBezier(9.2f, 9.2f, 9.6f, 7.6f, 10.7f, 7.0f, 12.0f, 7.0f);
    mark.AddBezier(12.0f, 7.0f, 13.7f, 7.0f, 14.8f, 8.1f, 14.8f, 9.5f);
    mark.AddBezier(14.8f, 9.5f, 14.8f, 11.6f, 12.0f, 11.6f, 12.0f, 13.5f);
    canvas.Stroke(mark);
    canvas.Dot(12, 17, 1.25f);
}
/// A camera: one picture.
void DrawIconScreenshot(IconCanvas& canvas) {
    Gdiplus::GraphicsPath body;
    body.AddArc(3, 7, 4, 4, 180, 90);
    body.AddLine(8.0f, 7.0f, 9.5f, 4.0f);
    body.AddLine(14.5f, 4.0f, 16.0f, 7.0f);
    body.AddArc(17, 7, 4, 4, 270, 90);
    body.AddArc(17, 16, 4, 4, 0, 90);
    body.AddArc(3, 16, 4, 4, 90, 90);
    body.CloseFigure();
    canvas.Stroke(body);
    canvas.Circle(12, 13, 3.5f);
}
/// A page longer than the screen and the way it is scrolled.
void DrawIconScrollshot(IconCanvas& canvas) {
    canvas.Box(3, 3, 12, 21, 2);
    canvas.Line(6.5f, 8, 8.5f, 8);
    canvas.Line(6.5f, 12, 8.5f, 12);
    canvas.Line(18, 4, 18, 20);
    canvas.Strokes({{15.5f, 6.5f}, {18, 4}, {20.5f, 6.5f}});
    canvas.Strokes({{15.5f, 17.5f}, {18, 20}, {20.5f, 17.5f}});
}
/// The bracket that opens the kept range and the way it runs.
void DrawIconTrimIn(IconCanvas& canvas) {
    canvas.Strokes({{8, 4}, {4, 4}, {4, 20}, {8, 20}});
    canvas.Line(10, 12, 20, 12);
    canvas.Strokes({{16, 8}, {20, 12}, {16, 16}});
}
/// The bracket that closes it.
void DrawIconTrimOut(IconCanvas& canvas) {
    canvas.Strokes({{16, 4}, {20, 4}, {20, 20}, {16, 20}});
    canvas.Line(14, 12, 4, 12);
    canvas.Strokes({{8, 8}, {4, 12}, {8, 16}});
}
void DrawIconPin(IconCanvas& canvas) {
    canvas.Line(8, 3, 16, 3);
    canvas.Outline({{9, 3}, {9, 9}, {6, 13}, {6, 15}, {18, 15}, {18, 13}, {15, 9}, {15, 3}});
    canvas.Line(12, 15, 12, 21);
}

/// One row of the icon table: the icon and the function that draws it.
struct IconPainter {
    Icon icon;
    void (*draw)(IconCanvas&);
};
constexpr std::array kIconPainters{
    IconPainter{Icon::None, DrawIconNone},
    IconPainter{Icon::Record, DrawIconRecord},
    IconPainter{Icon::Pause, DrawIconPause},
    IconPainter{Icon::Play, DrawIconPlay},
    IconPainter{Icon::Stop, DrawIconStop},
    IconPainter{Icon::SystemAudio, DrawIconSystemAudio},
    IconPainter{Icon::Microphone, DrawIconMicrophone},
    IconPainter{Icon::Cursor, DrawIconCursor},
    IconPainter{Icon::Copy, DrawIconCopy},
    IconPainter{Icon::Save, DrawIconSave},
    IconPainter{Icon::Discard, DrawIconDiscard},
    IconPainter{Icon::Appearance, DrawIconAppearance},
    IconPainter{Icon::Pen, DrawIconPen},
    IconPainter{Icon::Arrow, DrawIconArrow},
    IconPainter{Icon::Rectangle, DrawIconRectangle},
    IconPainter{Icon::Ellipse, DrawIconEllipse},
    IconPainter{Icon::Text, DrawIconText},
    IconPainter{Icon::Mosaic, DrawIconMosaic},
    IconPainter{Icon::Undo, DrawIconUndo},
    IconPainter{Icon::Redo, DrawIconRedo},
    IconPainter{Icon::Clear, DrawIconClear},
    IconPainter{Icon::Check, DrawIconCheck},
    IconPainter{Icon::Line, DrawIconLine},
    IconPainter{Icon::Droplet, DrawIconDroplet},
    IconPainter{Icon::Tag, DrawIconTag},
    IconPainter{Icon::Spotlight, DrawIconSpotlight},
    IconPainter{Icon::Watermark, DrawIconWatermark},
    IconPainter{Icon::TextFill, DrawIconTextFill},
    IconPainter{Icon::TextOutline, DrawIconTextOutline},
    IconPainter{Icon::Brush, DrawIconBrush},
    IconPainter{Icon::Region, DrawIconRegion},
    IconPainter{Icon::RoundedRectangle, DrawIconRoundedRectangle},
    IconPainter{Icon::ChevronDown, DrawIconChevronDown},
    IconPainter{Icon::Minimize, DrawIconMinimize},
    IconPainter{Icon::Maximize, DrawIconMaximize},
    IconPainter{Icon::Help, DrawIconHelp},
    IconPainter{Icon::Screenshot, DrawIconScreenshot},
    IconPainter{Icon::Scrollshot, DrawIconScrollshot},
    IconPainter{Icon::TrimIn, DrawIconTrimIn},
    IconPainter{Icon::TrimOut, DrawIconTrimOut},
    IconPainter{Icon::Pin, DrawIconPin},
};
static_assert(kIconPainters.size() == kIconCount, "one painter per Icon value");
constexpr bool IconPaintersInEnumOrder() {
    for (std::size_t i = 0; i < kIconPainters.size(); ++i) {
        if (static_cast<std::size_t>(kIconPainters[i].icon) != i) { return false; }
    }
    return true;
}
static_assert(IconPaintersInEnumOrder(), "kIconPainters is indexed by Icon");

} // namespace

void DrawIcon(HDC dc, const RECT& r, Icon icon, COLORREF color) {
    static const ULONG_PTR token = [] { ULONG_PTR result{}; Gdiplus::GdiplusStartupInput input;
        Gdiplus::GdiplusStartup(&result,&input,nullptr); return result; }();
    if (!token) { return; }
    Gdiplus::Graphics graphics(dc);
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    // Whole units are pixel edges, not pixel centres: a two-unit stroke on a
    // whole unit fills two pixels instead of smearing over three.
    graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    graphics.TranslateTransform(static_cast<float>(r.left), static_cast<float>(r.top));
    graphics.ScaleTransform((r.right - r.left) / theme::kIconGrid, (r.bottom - r.top) / theme::kIconGrid);
    Gdiplus::Pen pen(Gdiplus::Color(255, GetRValue(color), GetGValue(color), GetBValue(color)), theme::kIconStroke);
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    const auto index = static_cast<std::size_t>(icon);
    if (index >= kIconPainters.size()) { return; }
    IconCanvas canvas{graphics, pen, color};
    kIconPainters[index].draw(canvas);
}

} // namespace easnap::ui
